#include "LayerRenderer.h"

#include "ProgramClock.h"
#include "native/SceneMirror.h"
#include "render/AssetLibrary.h"
#include "render/LiveScene.h"
#include "render/SceneEvaluator.h"

#include "codec/SceneData.h"

#include <QElapsedTimer>
#include <QLoggingCategory>
#include <QMutexLocker>
#include <QWaitCondition>
#include <QThreadPool>
#include <rhi/qrhi.h>

#include <limits>
#include <thread>

namespace obc::program {

using native::SceneMirror;
using native::ViewDelta;

Q_LOGGING_CATEGORY(lcLayer, "obc.program.layer")

namespace {

QHash<QString, double> timesAt(const QList<native::DirectorClock> &clocks, qint64 nowNs, QHash<QString, double> times = {})
{
    for (const native::DirectorClock &c : clocks)
        times.insert(c.path, c.timeAt(nowNs));
    return times;
}

// Destroys on a worker: tearing down a large plugin host would cost the render thread a frame (NF§2.2).
template<typename T>
void retireOnWorker(T &&p)
{
    if (!p)
        return;
    QThreadPool::globalInstance()->start([old = std::move(p)] {});
}

} // namespace

MirrorBuild::~MirrorBuild() = default;

std::shared_ptr<MirrorBuild> MirrorCache::build(std::shared_ptr<const native::SceneSource> source, int camera)
{
    auto b = std::make_shared<MirrorBuild>();
    b->scene = source->scene;
    b->revision = source->revision;
    b->camera = camera;
    {
        QMutexLocker lock(&m_mutex);
        m_builds.append(b);
    }
    QThreadPool::globalInstance()->start([b, source, camera] {
        auto m = std::make_unique<SceneMirror>(source);
        if (m->isValid()) {
            // The CPU side of "ready to draw" (PO-21): plugin host, generated
            // meshes, text rasterisation, image decoding.
            render::LiveScene &live = m->live();
            const QHash<QString, double> times;
            live.applyAnimation(times);
            live.settle();
            render::EvalOptions eo;
            eo.v4 = m->v4Settings();
            eo.waitForEnvironment = false; // real time: prepared on a worker (R4F)
            eo.camera = camera;
            eo.directorTimes = &times;
            b->evaluated = render::SceneEvaluator::evaluate(live, eo);
            for (const render::DrawItem &i : std::as_const(b->evaluated.items))
                i.mesh->contentKey();
            b->evaluatedOk = true; // the base of the take's first fast update
        }
        b->mirror = std::move(m);
        b->builtNs = native::steadyNowNs();
        b->done = true;
    });
    return b;
}

std::shared_ptr<MirrorBuild> MirrorCache::adopt(qint64 scene, quint64 revision)
{
    QMutexLocker lock(&m_mutex);
    for (qsizetype i = 0; i < m_builds.size(); ++i)
        if (m_builds[i]->scene == scene && m_builds[i]->revision == revision)
            return m_builds.takeAt(i);
    return nullptr;
}

void MirrorCache::expire(qint64 nowNs, qint64 maxAgeNs)
{
    QList<std::shared_ptr<MirrorBuild>> old;
    {
        QMutexLocker lock(&m_mutex);
        for (qsizetype i = 0; i < m_builds.size();) {
            const auto &b = m_builds[i];
            if (b->done && (nowNs - b->builtNs > maxAgeNs || m_builds.size() > 8)) {
                old.append(m_builds.takeAt(i));
                continue;
            }
            ++i;
        }
    }
    for (auto &b : old)
        retireOnWorker(std::move(b));
}

int MirrorCache::size() const
{
    QMutexLocker lock(&m_mutex);
    return int(m_builds.size());
}

struct LayerRenderer::Ahead {
    std::atomic<bool> done{false};
    QMutex mutex;
    QWaitCondition finished;
    qint64 tickNs = 0;
    SceneMirror *mirror = nullptr;
    int camera = 1;
    QSize outputSize{1920, 1080};
    QList<native::DirectorClock> clocks;
    QHash<QString, double> times;
    render::EvaluatedScene evaluated;
    bool haveEvaluated = false;
};

LayerRenderer::LayerRenderer(QRhi *rhi, MirrorCache *cache, const Options &options)
    : m_cache(cache), m_options(options), m_scene(std::make_unique<render::SceneRenderer>(rhi))
{
    if (!m_scene->isValid())
        m_error = QStringLiteral("scene shaders missing");
    if (m_options.evaluateAhead) {
        m_evalPool = std::make_unique<QThreadPool>();
        m_evalPool->setMaxThreadCount(1);
        m_evalPool->setExpiryTimeout(-1);
    }
}

LayerRenderer::~LayerRenderer()
{
    joinAhead();
    m_scene.reset();
    retireOnWorker(std::move(m_mirror));
}

bool LayerRenderer::isValid() const
{
    return m_error.isEmpty();
}

QRhiTexture *LayerRenderer::texture() const
{
    // V4: the output pass's encoded RGBA8 (R4T§5–7), so the scene's tone
    // mapping, colour correction, gamma and limits reach the program frame.
    return m_hasImage ? m_scene->outputTexture() : nullptr;
}

bool LayerRenderer::isV4() const
{
    return m_scene->targetIsV4();
}

bool LayerRenderer::hasContent() const
{
    return m_hasImage && m_mirror != nullptr;
}

qint64 LayerRenderer::scene() const
{
    return m_mirror ? m_mirror->source().scene : 0;
}

void LayerRenderer::startBuild(std::shared_ptr<const native::SceneSource> source)
{
    retireOnWorker(std::move(m_build));
    m_afterBuild.clear();
    if (auto cued = m_cache ? m_cache->adopt(source->scene, source->revision) : nullptr) {
        m_build = std::move(cued);
        return;
    }
    // The decoded images of the shown scene are reused (same QImage → the texture stays resident).
    std::shared_ptr<render::AssetLibrary> seed;
    if (m_mirror && m_mirror->source().scene == source->scene)
        seed = std::make_shared<render::AssetLibrary>(m_mirror->assets());
    auto b = std::make_shared<MirrorBuild>();
    b->scene = source->scene;
    b->revision = source->revision;
    b->camera = m_camera.value(source->scene, 1);
    m_build = b;
    // The director times a little ahead: the first frame's fast update starts from them.
    const QHash<QString, double> times = timesAt(m_clocks.value(source->scene), native::steadyNowNs() + 50'000'000);
    QThreadPool::globalInstance()->start([b, source, seed, times] {
        auto m = std::make_unique<SceneMirror>(source, seed.get());
        if (m->isValid()) {
            // Off the render thread: plugin host, meshes, text, images, and the
            // first evaluation (the base of the first frame's fast update, NF§2.3).
            render::LiveScene &live = m->live();
            live.applyAnimation(times);
            live.settle();
            render::EvalOptions eo;
            eo.v4 = m->v4Settings();
            eo.waitForEnvironment = false; // real time: prepared on a worker (R4F)
            eo.camera = b->camera;
            eo.directorTimes = &times;
            b->evaluated = render::SceneEvaluator::evaluate(live, eo);
            for (const render::DrawItem &i : std::as_const(b->evaluated.items))
                i.mesh->contentKey();
            b->evaluatedOk = true;
        }
        b->mirror = std::move(m);
        b->builtNs = native::steadyNowNs();
        b->done = true;
    });
}

void LayerRenderer::applyDelta(const ViewDelta &d)
{
    switch (d.kind) {
    case ViewDelta::Structure:
        if (!d.source) {
            qCDebug(lcLayer) << this << "cleared";
            // The layer is cleared: at once, in this frame (OO§2.4).
            retireOnWorker(std::move(m_mirror));
            retireOnWorker(std::move(m_build));
            retireOnWorker(std::move(m_incoming));
            m_nextSource.reset();
            m_afterBuild.clear();
            m_hasImage = false;
            m_haveEvaluated = false;
            m_dirty = true;
            m_clocks.clear();
            m_camera.clear();
            m_shownTimes.clear();
        } else if (m_build && !m_build->done) {
            m_nextSource = d.source; // one build at a time: the latest waits
            m_afterBuild.clear();
        } else {
            m_startSource = d.source; // started after this take's View / Clocks deltas (camera, times)
            m_afterBuild.clear();
        }
        return;
    case ViewDelta::Clocks:
        // Kept per scene: the delta may come before the View delta that names
        // the scene, and the old scene keeps its clocks until the switch.
        m_clocks.insert(d.scene, d.clocks);
        if (m_mirror && m_mirror->source().scene == d.scene)
            m_dirty = true;
        return;
    case ViewDelta::View:
        m_view = d.view;
        if (d.view.scene && m_camera.value(d.view.scene, -1) != d.view.camera) {
            m_camera.insert(d.view.scene, d.view.camera);
            if (m_mirror && m_mirror->source().scene == d.view.scene) {
                m_fullEvaluation = true;
                m_dirty = true;
            }
        }
        return;
    case ViewDelta::Container:
    case ViewDelta::Values:
    case ViewDelta::Camera:
    case ViewDelta::Light:
    case ViewDelta::Globals:
        m_fullEvaluation = true;
        if ((m_build && d.scene == m_build->scene) || (m_nextSource && d.scene == m_nextSource->scene)
            || (m_startSource && d.scene == m_startSource->scene)) {
            if (d.kind == ViewDelta::Values) {
                m_afterBuild.append(d);
                return;
            }
            for (ViewDelta &x : m_afterBuild)
                if (x.kind == d.kind && x.scene == d.scene && x.container == d.container && x.index == d.index) {
                    x = d;
                    return;
                }
            m_afterBuild.append(d);
            return;
        }
        if (m_incoming && m_incoming->mirror && m_incoming->scene == d.scene) {
            m_incoming->mirror->apply(d);
            m_incomingHaveEvaluated = false;
            return;
        }
        if (m_mirror && m_mirror->source().scene == d.scene) {
            m_mirror->apply(d);
            m_dirty = true;
        }
        return;
    }
}

void LayerRenderer::apply(QList<ViewDelta> deltas)
{
    if (deltas.isEmpty())
        return;
    joinAhead(); // the mirror changes: the early evaluation is only a base now
    bool structure = false;
    SceneMirror *batched = m_mirror.get();
    if (batched)
        batched->beginDeltas();
    for (const ViewDelta &d : std::as_const(deltas)) {
        applyDelta(d);
        structure = structure || d.kind == ViewDelta::Structure;
    }
    if (batched && batched == m_mirror.get())
        batched->endDeltas();
    if (m_startSource) {
        const QList<ViewDelta> after = m_afterBuild;
        startBuild(std::move(m_startSource));
        m_startSource.reset();
        m_afterBuild = after;
    }
    if (structure)
        retireOnWorker(std::make_unique<QList<ViewDelta>>(std::move(deltas)));
}

bool LayerRenderer::evaluate(SceneMirror &mirror, render::EvaluatedScene &out, bool &haveEvaluated, bool full,
                             const QList<native::DirectorClock> &clocks, int camera, QHash<QString, double> &times, qint64 tickNs)
{
    times = timesAt(clocks, tickNs, times);
    render::LiveScene &live = mirror.live();
    live.applyAnimation(times);
    live.settle();
    render::EvalOptions eo;
    eo.v4 = mirror.v4Settings();
    eo.waitForEnvironment = false; // real time: prepared on a worker (R4F)
    eo.camera = camera;
    eo.directorTimes = &times;
    eo.outputSize = m_outputSize; // Window Mask pixels (PWM§3)
    if (full || !haveEvaluated || !render::SceneEvaluator::update(live, eo, out))
        out = render::SceneEvaluator::evaluate(live, eo);
    haveEvaluated = true;
    return true;
}

void LayerRenderer::launchAhead(qint64 tickNs)
{
    // After the record of this frame the evaluation is no longer needed here:
    // it moves to the worker as the base of the next fast update.
    auto a = std::make_shared<Ahead>();
    a->tickNs = tickNs;
    a->mirror = m_mirror.get();
    a->camera = m_camera.value(scene(), 1);
    a->outputSize = m_outputSize;
    a->clocks = m_clocks.value(scene());
    a->times = std::move(m_shownTimes);
    a->evaluated = std::move(m_evaluated);
    a->haveEvaluated = m_haveEvaluated;
    m_haveEvaluated = false;
    m_ahead = a;
    m_evalPool->start([a] {
        a->times = timesAt(a->clocks, a->tickNs, a->times);
        render::LiveScene &live = a->mirror->live();
        live.applyAnimation(a->times);
        live.settle();
        render::EvalOptions eo;
        eo.v4 = a->mirror->v4Settings();
        eo.waitForEnvironment = false; // real time: prepared on a worker (R4F)
        eo.camera = a->camera;
        eo.directorTimes = &a->times;
        eo.outputSize = a->outputSize;
        if (!a->haveEvaluated || !render::SceneEvaluator::update(live, eo, a->evaluated))
            a->evaluated = render::SceneEvaluator::evaluate(live, eo);
        a->haveEvaluated = true;
        QMutexLocker lock(&a->mutex);
        a->done = true;
        a->finished.wakeAll();
    });
}

bool LayerRenderer::joinAhead(qint64 tickNs)
{
    if (!m_ahead)
        return false;
    if (!m_ahead->done.load(std::memory_order_acquire)) {
        // Sleeps (no CPU) until the worker is done; normally it already is.
        QMutexLocker lock(&m_ahead->mutex);
        while (!m_ahead->done)
            m_ahead->finished.wait(&m_ahead->mutex);
    }
    const std::shared_ptr<Ahead> a = std::move(m_ahead);
    m_evaluated = std::move(a->evaluated);
    m_haveEvaluated = a->haveEvaluated;
    m_shownTimes = std::move(a->times);
    // Usable as this frame's evaluation when it was made for the same mirror
    // and camera and the director times of this tick are the ones it used
    // (times snap to fields: a tick time a few ns off gives the same times).
    if (tickNs < 0 || a->mirror != m_mirror.get() || a->camera != m_camera.value(scene(), 1))
        return false;
    const QHash<QString, double> now = timesAt(m_clocks.value(scene()), tickNs, m_shownTimes);
    return now == m_shownTimes;
}

void LayerRenderer::adoptIncoming()
{
    joinAhead();
    qCDebug(lcLayer) << this << "shows scene" << m_incoming->scene;
    retireOnWorker(std::move(m_mirror));
    m_mirror = std::move(m_incoming->mirror);
    retireOnWorker(std::move(m_incoming));
    m_evaluated = std::move(m_incomingEvaluated);
    m_haveEvaluated = m_incomingHaveEvaluated;
    m_incomingHaveEvaluated = false;
    m_fullEvaluation = false;
    m_hasImage = true;
    m_shownTimes = m_incomingTimes;
    m_incomingTimes.clear();
}

void LayerRenderer::reformat(qint64 periodNs)
{
    m_options.periodNs = periodNs;
    m_dirty = true;
}

bool LayerRenderer::frame(QRhiCommandBuffer *cb, QSize size, qint64 tickNs, LayerFrameStats *stats)
{
    QElapsedTimer timer;
    timer.start();
    *stats = LayerFrameStats{};
    if (!size.isEmpty())
        m_outputSize = size; // the program format's frame: what a Window Mask's percent are of (PWM§3)

    // A finished build becomes the incoming scene (the old content stays meanwhile).
    if (m_build && m_build->done) {
        std::shared_ptr<MirrorBuild> b = std::move(m_build);
        if (m_nextSource) {
            retireOnWorker(std::move(b));
            const QList<ViewDelta> later = m_afterBuild;
            startBuild(std::move(m_nextSource));
            m_nextSource.reset();
            m_afterBuild = later;
        } else if (b->mirror && b->mirror->isValid()) {
            b->mirror->beginDeltas();
            for (const ViewDelta &d : std::as_const(m_afterBuild))
                if (d.scene == b->scene)
                    b->mirror->apply(d);
            b->mirror->endDeltas();
            const bool fresh = m_afterBuild.isEmpty() && b->evaluatedOk && b->camera == m_camera.value(b->scene, 1);
            m_afterBuild.clear();
            retireOnWorker(std::move(m_incoming));
            m_incomingEvaluated = std::move(b->evaluated);
            m_incomingHaveEvaluated = fresh;
            m_incomingTimes.clear();
            m_incoming = std::move(b);
            m_incomingSinceNs = tickNs;
            m_incomingBestPending = std::numeric_limits<int>::max();
            m_incomingStalled = 0;
        } else {
            m_afterBuild.clear();
        }
    }
    stats->applyMs = timer.nsecsElapsed() / 1e6;

    render::RenderOptions ro;
    ro.size = size;
    ro.samples = m_options.samples;
    ro.classicSamples = 8;
    ro.readback = false;
    ro.timeNs = tickNs; // the GFX channels' scenes at the tick's time (GfxPass.h)
    ro.imageChannels = m_options.imageChannels;
    QString e;
    bool recordedCurrent = false;
    if (m_incoming) {
        stats->warming = true;
        SceneMirror &in = *m_incoming->mirror;
        const qint64 is = m_incoming->scene;
        evaluate(in, m_incomingEvaluated, m_incomingHaveEvaluated, false, m_clocks.value(is),
                 m_camera.value(is, 1), m_incomingTimes, tickNs);
        const double evalDone = timer.nsecsElapsed() / 1e6;
        const bool sameEngine = !m_hasImage || (m_incomingEvaluated.engine == render::RenderEngine::V4) == m_scene->targetIsV4();
        // Ready when every texture is resident; textures that are new every
        // frame (animated text) never are: no progress for 10 frames counts as ready.
        const bool stalled = m_incomingStalled >= 10;
        const bool timedOut = tickNs - m_incomingSinceNs > m_options.readyTimeoutNs || stalled;
        ro.uploadBudget = (sameEngine && !timedOut) ? m_options.warmupBudget : 0;
        if (!m_scene->record(cb, m_incomingEvaluated, ro, nullptr, nullptr, &e)) {
            m_error = e;
            return false;
        }
        stats->scenePass = true;
        static const bool trace = qEnvironmentVariableIntValue("OBC_PROGRAM_TRACE") != 0;
        if (trace && timer.nsecsElapsed() / 1e6 > 8)
            qCInfo(lcLayer, "warming #%lld: evaluate %.2f ms (fast %d), record %.2f ms, %d textures pending", static_cast<long long>(is),
                   evalDone - stats->applyMs, int(m_incomingHaveEvaluated), timer.nsecsElapsed() / 1e6 - evalDone, m_scene->pendingUploads());
        const int pending = m_scene->pendingUploads();
        if (pending < m_incomingBestPending) {
            m_incomingBestPending = pending;
            m_incomingStalled = 0;
        } else {
            ++m_incomingStalled;
        }
        if (pending == 0 || ro.uploadBudget == 0) {
            if (timedOut && !stalled)
                qWarning("program layer: scene #%lld switched before all textures were resident (%d pending after %lld ms)",
                         static_cast<long long>(m_incoming->scene), m_scene->pendingUploads(),
                         static_cast<long long>((tickNs - m_incomingSinceNs) / 1'000'000));
            adoptIncoming();
            stats->adopted = true;
            recordedCurrent = true; // the target holds the new scene at this tick
            m_dirty = false;
            m_wasRunning = false;
            for (const native::DirectorClock &c : m_clocks.value(scene()))
                m_wasRunning = m_wasRunning || c.runningAt(tickNs);
        } else {
            m_dirty = true; // the warm-up overwrote the target: the shown scene is drawn again below
        }
    }
    stats->evalMs = timer.nsecsElapsed() / 1e6 - stats->applyMs;
    if (!recordedCurrent && m_mirror) {
        bool running = false;
        const qint64 shown = scene();
        const QList<native::DirectorClock> clocks = m_clocks.value(shown);
        for (const native::DirectorClock &c : clocks)
            running = running || c.runningAt(tickNs);
        const bool hadAhead = m_ahead != nullptr;
        const bool usable = joinAhead(tickNs);
        const bool early = usable && !m_fullEvaluation && !m_dirty;
        static const bool trace = qEnvironmentVariableIntValue("OBC_PROGRAM_TRACE") != 0;
        if (trace) {
            static int n = 0, none = 0, unusable = 0, full = 0, dirty = 0;
            ++n;
            none += hadAhead ? 0 : 1;
            unusable += hadAhead && !usable ? 1 : 0;
            full += usable && m_fullEvaluation ? 1 : 0;
            dirty += usable && m_dirty ? 1 : 0;
            if (n % 600 == 0)
                qCInfo(lcLayer, "ahead over 600 frames: none %d, unusable %d, full %d, dirty %d", none, unusable, full, dirty);
            if (n % 600 == 0)
                none = unusable = full = dirty = 0;
        }
        stats->early = early;
        stats->hadAhead = hadAhead;
        // A Live channel in the frame (LI§4): its newest picture every frame.
        // Particles on the wall clock (SKA§34.2) move every frame, as a running director does.
        const bool changed = running || m_wasRunning || m_dirty || !m_hasImage || m_scene->pendingUploads() > 0 || m_evaluated.environmentPending
                             || m_evaluated.liveChannels() != 0 || m_mirror->live().simulatesParticles();
        if (changed || m_settle > 0) {
            if (!early)
                evaluate(*m_mirror, m_evaluated, m_haveEvaluated, m_fullEvaluation, clocks, m_camera.value(shown, 1), m_shownTimes, tickNs);
            m_fullEvaluation = false;
            stats->evalMs = timer.nsecsElapsed() / 1e6 - stats->applyMs;
            ro.uploadBudget = 0; // the program never shows placeholders (OT§4.4)
            if (!m_scene->record(cb, m_evaluated, ro, nullptr, nullptr, &e)) {
                m_error = e;
                return false;
            }
            stats->scenePass = true;
            m_hasImage = true;
            m_dirty = false;
            if (m_options.evaluateAhead && m_evaluated.liveChannels() != 0) {
                // The GFX channels' scenes for the tick the next frame will have (as launchAhead).
                const qint64 p = m_options.periodNs;
                const qint64 end = monotonicNs() + m_tailNs;
                m_scene->evaluateGfxAhead(end <= tickNs + 2 * p ? tickNs + p : tickNs + p * ((end - tickNs) / p));
            }
            // SSR reads the previous frame: a still frame settles over a few more passes.
            // Its noise is reseeded every frame (SSR, TAA), so such a scene keeps being drawn while still, as the original does.
            m_settle = !m_scene->usesHistory() ? 0 : std::max(changed ? m_scene->settleFrames() - 1 : m_settle - 1, 1);
            if (m_evalPool && running && !m_incoming && !m_build)
            {
                // The next frame's tick (InternalClock::next): k + 1 when this frame
                // completes within a period after it, else the tick current then.
                const qint64 p = m_options.periodNs;
                const qint64 end = monotonicNs() + m_tailNs;
                const qint64 next = end <= tickNs + 2 * p ? tickNs + p : tickNs + p * ((end - tickNs) / p);
                launchAhead(next);
            }
        }
        m_wasRunning = running;
    }
    stats->recordMs = timer.nsecsElapsed() / 1e6 - stats->applyMs - stats->evalMs;
    return true;
}

void LayerRenderer::frameSubmitted()
{
    m_scene->endFrame();
}

} // namespace obc::program
