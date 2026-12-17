#include "GfxChannels.h"

#include "Runtime.h"
#include "SceneMirror.h"
#include "Stage.h"

#include "codec/LiveChannels.h"
#include "render/AssetLibrary.h"
#include "render/LiveInputs.h"
#include "render/LiveScene.h"
#include "render/SceneEvaluator.h"

#include <QElapsedTimer>
#include <QLoggingCategory>
#include <QMutex>
#include <QThreadPool>

#include <atomic>

#include <cmath>

Q_LOGGING_CATEGORY(lcGfx, "obc.gfx")

namespace obc::native {

namespace {

bool sameClockList(const QList<DirectorClock> &a, const QList<DirectorClock> &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const DirectorClock &x = a[i], &y = b[i];
        const bool stops = (std::isnan(x.stopAt) && std::isnan(y.stopAt)) || x.stopAt == y.stopAt;
        if (x.path != y.path || x.baseTime != y.baseTime || x.direction != y.direction || !stops || (x.direction != 0 && x.baseNs != y.baseNs))
            return false;
    }
    return true;
}

} // namespace

// --- the process's GFX scenes ----------------------------------------------------------

namespace {

QHash<QString, double> timesAt(const QList<DirectorClock> &clocks, qint64 nowNs, QHash<QString, double> times = {})
{
    for (const DirectorClock &c : clocks)
        times.insert(c.path, c.timeAt(nowNs));
    return times;
}

QThreadPool &buildPool()
{
    static QThreadPool pool;
    return pool;
}

QThreadPool &aheadPool()
{
    static QThreadPool pool;
    return pool;
}

} // namespace

// A mirror built on a worker for a new scene of the channel.
struct GfxBuild {
    std::atomic<bool> done{false};
    std::shared_ptr<const SceneSource> source;
    std::shared_ptr<const codec::Element> mainCamera;
    std::unique_ptr<SceneMirror> mirror;
};

struct GfxScenes::Channel {
    mutable QMutex mutex;
    Job job;
    std::shared_ptr<GfxBuild> build;
    // Shown.
    std::unique_ptr<SceneMirror> mirror;
    std::shared_ptr<const SceneSource> mirrorSource;
    std::shared_ptr<const codec::Element> mirrorMainCamera;
    std::shared_ptr<render::EvaluatedScene> evaluated;
    QHash<QString, double> times;
    // Evaluated ahead for the next frame (frame()'s nextNs).
    std::shared_ptr<render::EvaluatedScene> ahead;
    QHash<QString, double> aheadTimes;
    quint64 aheadSerial = 0;
    bool aheadQueued = false;
    quint64 evaluatedSerial = 0; // the job the evaluation was made for
    bool full = true;            // the next evaluation is a full one (a new mirror, new settings)
    quint64 version = 0;
    quint64 evaluations = 0;
};

GfxScenes &GfxScenes::instance()
{
    static GfxScenes scenes;
    return scenes;
}

GfxScenes::GfxScenes()
{
    for (auto &c : m_channels)
        c = std::make_unique<Channel>();
    buildPool().setMaxThreadCount(2);
    aheadPool().setMaxThreadCount(2);
    render::gfx::setSource([](int channel, qint64 timeNs) { return GfxScenes::instance().frame(channel, timeNs); },
                           [](int channel, qint64 nextNs) { GfxScenes::instance().ahead(channel, nextNs); });
}

GfxScenes::~GfxScenes()
{
    render::gfx::setSource({});
    aheadPool().waitForDone();
    buildPool().waitForDone();
}

void GfxScenes::setJob(int channel, Job job)
{
    if (channel < 1 || channel > 32)
        return;
    Channel &c = *m_channels[channel];
    std::unique_ptr<SceneMirror> retired;
    {
        QMutexLocker lock(&c.mutex);
        c.job = std::move(job);
        if (!c.job.source) {
            // Cleared: nothing is shown from now on (the mirror goes off the lock).
            retired = std::move(c.mirror);
            c.mirrorSource.reset();
            c.mirrorMainCamera.reset();
            c.evaluated.reset();
            c.ahead.reset();
            c.build.reset();
            c.full = true;
        }
    }
}

void GfxScenes::clearOwner(const void *owner)
{
    for (int n = 1; n <= 32; ++n) {
        bool mine = false;
        {
            QMutexLocker lock(&m_channels[n]->mutex);
            mine = m_channels[n]->job.owner == owner;
        }
        if (mine)
            setJob(n, {});
    }
}

quint64 GfxScenes::evaluations(int channel) const
{
    if (channel < 1 || channel > 32)
        return 0;
    QMutexLocker lock(&m_channels[channel]->mutex);
    return m_channels[channel]->evaluations;
}

// The channel's scene at `times` (the channel locked): a fast update of the last evaluation when
// possible; an evaluation still held by a renderer (or `copy`) is not changed in place.
std::shared_ptr<render::EvaluatedScene> GfxScenes::evaluate(Channel &c, const QHash<QString, double> &times, bool copy)
{
    const Job &j = c.job;
    render::LiveScene &live = c.mirror->live();
    live.applyAnimation(times);
    live.settle();
    render::EvalOptions eo;
    eo.v4 = c.mirror->v4Settings();
    eo.waitForEnvironment = false; // real time: prepared on a worker (R4F)
    eo.camera = j.mainCamera ? 1 : j.camera;
    eo.directorTimes = &times;
    eo.outputSize = j.size; // Window Mask pixels (PWM§3): of the channel's own frame
    eo.imageChannels = false; // not supported inside a GFX channel's scene (image-channels.md IC§4.8)
    const bool full = c.full || c.evaluatedSerial != j.serial || !c.evaluated;
    std::shared_ptr<render::EvaluatedScene> next = c.evaluated && c.evaluated.use_count() == 1 && !copy ? c.evaluated
                                                   : c.evaluated ? std::make_shared<render::EvaluatedScene>(*c.evaluated)
                                                                 : std::make_shared<render::EvaluatedScene>();
    if (full || !render::SceneEvaluator::update(live, eo, *next))
        *next = render::SceneEvaluator::evaluate(live, eo);
    ++c.evaluations;
    return next;
}

render::gfx::Frame GfxScenes::frame(int channel, qint64 timeNs)
{
    if (channel < 1 || channel > 32)
        return {};
    Channel &c = *m_channels[channel];
    QMutexLocker lock(&c.mutex);
    const Job &j = c.job;
    if (!j.source)
        return {};
    if (j.source != c.mirrorSource || j.mainCamera != c.mirrorMainCamera) {
        // A new scene (or a changed one): built on a worker; the old one is shown meanwhile.
        if (!c.build || c.build->source != j.source || c.build->mainCamera != j.mainCamera) {
            auto b = std::make_shared<GfxBuild>();
            b->source = j.source;
            b->mainCamera = j.mainCamera;
            std::shared_ptr<render::AssetLibrary> seed;
            if (c.mirror && c.mirrorSource && c.mirrorSource->scene == j.source->scene)
                seed = std::make_shared<render::AssetLibrary>(c.mirror->assets()); // decoded images reused
            c.build = b;
            buildPool().start([b, seed] {
                auto m = std::make_unique<SceneMirror>(b->source, seed.get());
                if (m->isValid()) {
                    if (b->mainCamera)
                        m->applyCamera(0, *b->mainCamera);
                    m->live(); // the plugin host, meshes, text, images: off the render threads
                }
                b->mirror = std::move(m);
                b->done.store(true, std::memory_order_release);
            });
        }
        if (c.build->done.load(std::memory_order_acquire)) {
            std::shared_ptr<GfxBuild> b = std::move(c.build);
            if (!b->mirror || !b->mirror->isValid())
                qCWarning(lcGfx).noquote() << "GFX" << channel << ":" << (b->mirror ? b->mirror->error() : QStringLiteral("no scene"));
            std::unique_ptr<SceneMirror> old = std::move(c.mirror);
            c.mirror = b->mirror && b->mirror->isValid() ? std::move(b->mirror) : nullptr;
            c.mirrorSource = b->source;
            c.mirrorMainCamera = b->mainCamera;
            c.evaluated.reset();
            c.ahead.reset();
            c.full = true;
            if (old)
                buildPool().start([m = std::shared_ptr<SceneMirror>(std::move(old))] {}); // torn down off the render thread
        }
    }
    if (!c.mirror)
        return {};
    const QHash<QString, double> times = timesAt(j.clocks, timeNs, c.times);
    const char *how = "cached";
    QElapsedTimer et;
    et.start();
    if (c.ahead && c.aheadSerial == j.serial && c.aheadTimes == times && !c.full) {
        how = "ahead";
        // Evaluated ahead for this frame's time (the previous frame asked for it).
        c.evaluated = std::move(c.ahead);
        c.times = times;
        c.evaluatedSerial = j.serial;
        ++c.version;
    } else if (!c.evaluated || c.evaluatedSerial != j.serial || c.full || times != c.times || c.evaluated->environmentPending) {
        how = "evaluated";
        c.evaluated = evaluate(c, times);
        c.times = times;
        c.evaluatedSerial = j.serial;
        c.full = false;
        ++c.version;
    }
    qCDebug(lcGfx, "GFX %d at %.3f: %s in %.2f ms, version %llu", channel, timeNs / 1e9, how, et.nsecsElapsed() / 1e6,
            static_cast<unsigned long long>(c.version));
    // An evaluation ahead stays for the frame it was made for (another renderer, an editor view,
    // may ask in between at its own time).
    return {c.evaluated, j.size, c.version};
}

void GfxScenes::ahead(int channel, qint64 nextNs)
{
    if (channel < 1 || channel > 32)
        return;
    Channel &c = *m_channels[channel];
    QMutexLocker lock(&c.mutex);
    bool running = false;
    for (const DirectorClock &k : std::as_const(c.job.clocks))
        running = running || k.runningAt(nextNs);
    if (!running || c.aheadQueued || !c.mirror || !c.evaluated)
        return;
    c.aheadQueued = true;
    aheadPool().start([this, &c, nextNs] {
        QMutexLocker l(&c.mutex);
        c.aheadQueued = false;
        if (!c.mirror || c.full || !c.evaluated || c.evaluatedSerial != c.job.serial)
            return;
        const QHash<QString, double> next = timesAt(c.job.clocks, nextNs, c.times);
        if (next == c.times)
            return;
        // The base of the fast update is the shown evaluation, which stays as it is: a copy.
        c.ahead = evaluate(c, next, true);
        c.aheadTimes = next;
        c.aheadSerial = c.job.serial;
    });
}

// --- Runtime's GFX table ---------------------------------------------------------------

QList<int> Runtime::gfxUses(const Scene &s) const
{
    QList<int> out;
    Element *doc = const_cast<Scene &>(s).document();
    for (int m = 1; m <= 32; ++m) {
        const Element *rec = codec::mediaChannelRecord(doc, codec::MediaKind::Gfx, m);
        const codec::LiveChannelSettings c = codec::decodeLiveRecord(rec, m, codec::MediaKind::Gfx);
        if (rec && c.target != codec::TargetInactive)
            out.append(m);
    }
    for (codec::ImageZone z : {codec::ImageZone::Background, codec::ImageZone::Foreground})
        if (const int g = codec::decodeImageZone(doc, z).gfx; g > 0 && !out.contains(g))
            out.append(g);
    return out;
}

bool Runtime::gfxCycle(int n) const
{
    // Channel n's scene, directly or through the scenes of the channels it uses, uses n.
    QList<int> pending{n};
    QSet<int> seen;
    while (!pending.isEmpty()) {
        const int m = pending.takeLast();
        if (seen.contains(m))
            continue;
        seen.insert(m);
        const Scene *s = m >= 1 && m <= 32 ? scene(gfx[size_t(m)].instance) : nullptr;
        if (!s)
            continue;
        for (int u : gfxUses(*s)) {
            if (u == n)
                return true;
            pending.append(u);
        }
    }
    return false;
}

void Runtime::publishGfx()
{
    for (int n = 1; n <= 32; ++n) {
        GfxChannelState &st = gfx[size_t(n)];
        Scene *s = scene(st.instance);
        const bool cycle = s && gfxCycle(n);
        if (!s || cycle) {
            if (st.sentInstance) {
                GfxScenes::instance().setJob(n, {});
                st.sentInstance = 0;
                st.sentClocks.clear();
            }
            continue;
        }
        if (!steadyOffsetNs)
            steadyOffsetNs = steadyNowNs() - clock.nsecsElapsed();
        QList<DirectorClock> clocks = stage::clocks(*this, *s);
        for (DirectorClock &c : clocks)
            c.baseNs += steadyOffsetNs;
        const QSize size = st.size.isValid() ? st.size : outputSize;
        Scene *owner = scene(st.owner);
        const int hostCamera = owner ? owner->currentCamera : 1;
        const QString settings = QStringLiteral("%1 %2x%3 %4 %5").arg(st.camera).arg(size.width()).arg(size.height()).arg(hostCamera).arg(st.owner);
        const bool sceneChanged = st.sentInstance != st.instance || st.sentStamp != s->changeStamp || st.sentRevision != s->revision
                                  || st.sentSettings != settings;
        if (!sceneChanged && sameClockList(clocks, st.sentClocks))
            continue;
        render::live::setResolution(codec::GfxPictureBase + n, size);
        if (!gfxRendering) {
            st.sentInstance = st.instance;
            st.sentStamp = s->changeStamp;
            st.sentRevision = s->revision;
            st.sentSettings = settings;
            st.sentClocks = clocks;
            continue;
        }
        GfxScenes::Job job;
        job.owner = this;
        static quint64 serials = 0;
        job.serial = ++serials;
        job.source = sceneChanged || !m_gfxSources.contains(n) ? sceneSource(*s) : m_gfxSources.value(n);
        m_gfxSources.insert(n, job.source);
        job.clocks = clocks;
        job.size = size;
        // GFX§2.3: AUTO the scene's current camera, k its camera k, MAIN_SCENE the camera of the
        // scene that set the channel (its current camera; OBC: not animated by that scene).
        job.camera = st.camera > 0 ? st.camera : s->currentCamera;
        if (st.camera < 0 && owner)
            if (const Element *cam = sceneListItem(*owner, 0x06A9, 0x0270, hostCamera - 1))
                job.mainCamera = std::make_shared<const Element>(*cam);
        GfxScenes::instance().setJob(n, std::move(job));
        st.sentInstance = st.instance;
        st.sentStamp = s->changeStamp;
        st.sentRevision = s->revision;
        st.sentSettings = settings;
        st.sentClocks = clocks;
    }
}

} // namespace obc::native
