#include "ViewRenderer.h"

#include "RibbonEdit.h"

#include "native/SceneMirror.h"
#include "render/AssetLibrary.h"
#include "render/LiveScene.h"
#include "render/SceneEvaluator.h"

#include "codec/SceneData.h"

#include <QElapsedTimer>
#include <QFile>
#include <QMutexLocker>
#include <QThreadPool>
#include <rhi/qrhi.h>

#include <cstring>

namespace obc::nativeview {

using native::SceneMirror;
using native::ViewDelta;
using render::Mat4d;

namespace {

QShader loadShader(const QString &name)
{
    QFile f(QStringLiteral(":/obcviewservice/shaders/") + name + QStringLiteral(".qsb"));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

struct CompositeUniforms {
    float corr[16];
    float rect[4];
    float flags[4];
};
struct OverlayUniforms {
    float corr[16];
    float view[4];
};

Mat4d worldOf(const render::LiveNode *n)
{
    Mat4d m = Mat4d::identity();
    QList<const render::LiveNode *> chain;
    for (; n; n = n->parent)
        chain.prepend(n);
    for (const render::LiveNode *k : chain)
        m = m * k->localMatrix();
    return m;
}

} // namespace

// A mirror built on a worker (NF§2.3: the render thread keeps drawing the
// previous one meanwhile).
struct ViewRenderer::Build {
    std::atomic<bool> done{false};
    std::unique_ptr<SceneMirror> mirror;
    qint64 scene = 0;
    // The evaluation of the warm-up, the base of the first frame's fast update.
    render::EvaluatedScene evaluated;
    native::ViewState view;
    bool evaluatedOk = false;
};

ViewRenderer::ViewRenderer(QRhi *rhi, std::shared_ptr<native::ViewFeed> feed)
    : m_rhi(rhi), m_feed(std::move(feed)), m_scene(std::make_unique<render::SceneRenderer>(rhi))
{
    if (!m_scene->isValid())
        m_error = QStringLiteral("scene shaders missing");
}

ViewRenderer::~ViewRenderer()
{
    delete m_compositePs;
    delete m_linePs;
    delete m_triPs;
    delete m_compositeSrb;
    delete m_overlaySrb;
    delete m_quad;
    delete m_compositeUbuf;
    delete m_overlayUbuf;
    delete m_overlayVbuf;
    delete m_sampler;
    delete m_dummy;
    m_scene.reset();
}

bool ViewRenderer::isValid() const { return m_error.isEmpty(); }

void ViewRenderer::setInteraction(const ViewInteraction &i)
{
    QMutexLocker lock(&m_mutex);
    m_interaction = i;
    m_interactionChanged = true;
}

QString ViewRenderer::statusLine() const
{
    QMutexLocker lock(&m_mutex);
    return m_status;
}

native::ViewState ViewRenderer::viewState() const
{
    QMutexLocker lock(&m_mutex);
    return m_publishedView;
}

QRect ViewRenderer::frameRectInView() const
{
    QMutexLocker lock(&m_mutex);
    return m_publishedFrame;
}

void ViewRenderer::setOnAir(bool on)
{
    QMutexLocker lock(&m_mutex);
    if (m_onAir == on)
        return;
    m_onAir = on;
    m_interactionChanged = true;
}

bool ViewRenderer::grabPending() const
{
    QMutexLocker lock(&m_mutex);
    return m_grab.requested && !m_grab.done;
}

bool ViewRenderer::wantsFrame(qint64 nowNs)
{
    if (m_dirty || m_overlayDirty || m_feed->hasPending() || (m_build && m_build->done) || m_stats.pendingUploads > 0 || m_settle > 0 || m_continuous)
        return true;
    {
        QMutexLocker lock(&m_mutex);
        if (m_interactionChanged || (m_grab.requested && !m_grab.recorded))
            return true;
    }
    for (const native::DirectorClock &c : m_clocks)
        if (c.runningAt(nowNs))
            return true;
    if (m_particles)
        return true; // particles on the wall clock: every frame moves them
    return m_wasRunning; // one more frame at the final time
}

// A replaced mirror is destroyed on a worker: tearing down a large plugin
// host would cost the render thread a frame (NF§2.2).
void ViewRenderer::retire(std::unique_ptr<SceneMirror> mirror)
{
    if (!mirror)
        return;
    SceneMirror *m = mirror.release();
    QThreadPool::globalInstance()->start([m] { delete m; });
}

void ViewRenderer::startBuild(std::shared_ptr<const native::SceneSource> source)
{
    auto b = std::make_shared<Build>();
    b->scene = source->scene;
    // A finished build not shown yet is superseded: freed on a worker.
    if (m_build)
        QThreadPool::globalInstance()->start([old = std::move(m_build)] {});
    m_build = b;
    m_afterBuild.clear();
    const native::ViewState view = m_view;
    const QHash<QString, double> times = m_times;
    // The decoded images of the shown scene are kept (same QImage → the GPU
    // texture stays resident).
    std::shared_ptr<render::AssetLibrary> seed;
    if (m_mirror)
        seed = std::make_shared<render::AssetLibrary>(m_mirror->assets());
    QThreadPool::globalInstance()->start([b, source, view, times, seed] {
        auto m = std::make_unique<SceneMirror>(source, seed.get());
        if (m->isValid()) {
            // Warm the caches off the render thread: the plugin host, the
            // generated meshes, text rasterization, image decoding.
            render::LiveScene &live = m->live();
            live.applyAnimation(times);
            live.settle();
            render::EvalOptions eo;
            eo.v4 = m->v4Settings();
            if (eo.v4)
                eo.v4->referenceHeight = view.outputSize.height();
            if (eo.v4 && !view.showPostprocessing)
                eo.v4->disablePostEffects();
            eo.camera = view.camera;
            eo.outputSize = view.outputSize; // Window Mask pixels (PWM§3)
            eo.directorTimes = &times;
            eo.forceWireframe = view.wireframe;
            eo.editor = true; // mask sources: FORCE_VISIBLE / selected (RK§1)
            for (qint64 h : view.selection)
                if (const render::LiveNode *n = m->node(h))
                    eo.selectedNodes.append(n);
            b->evaluated = render::SceneEvaluator::evaluate(live, eo);
            for (const render::DrawItem &i : std::as_const(b->evaluated.items))
                i.mesh->contentKey(); // hashed here, not on the render thread
            b->view = view;
            b->evaluatedOk = !view.defaultLighting;
        }
        b->mirror = std::move(m);
        b->done = true;
    });
}

void ViewRenderer::applyDelta(const ViewDelta &d)
{
    if (d.kind != ViewDelta::Clocks)
        m_fullEvaluation = true;
    switch (d.kind) {
    case ViewDelta::Structure:
        if (!d.source) {
            retire(std::move(m_mirror));
            m_build.reset();
            m_nextSource.reset();
            m_afterBuild.clear();
        } else if (m_build && !m_build->done) {
            // One build at a time: the latest source waits (older ones are dropped,
            // on a worker: the last reference may free a whole document).
            if (m_nextSource)
                QThreadPool::globalInstance()->start([old = std::move(m_nextSource)] {});
            m_nextSource = d.source;
            m_afterBuild.clear();
        } else {
            startBuild(d.source);
        }
        m_dirty = true;
        return;
    case ViewDelta::Clocks:
        if (d.scene == m_view.scene || d.scene == 0) {
            m_clocks = d.clocks;
            m_dirty = true;
        }
        return;
    case ViewDelta::View:
        m_view = d.view;
        m_dirty = true;
        m_overlayDirty = true;
        return;
    case ViewDelta::Container:
    case ViewDelta::Values:
    case ViewDelta::Camera:
    case ViewDelta::Light:
    case ViewDelta::Globals:
        if (m_build && (d.scene == m_build->scene || (m_nextSource && d.scene == m_nextSource->scene))) {
            // Kept for the new mirror; the latest value per object is enough
            // (value lists are kept in order).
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
        if (m_mirror && m_mirror->source().scene == d.scene) {
            m_mirror->apply(d);
            m_dirty = true;
            // The globals hold the Live channels' settings (06E4, live-inputs.md LI§3.3): a
            // texture's channel may start or stop being drawn, which the fast update keeps.
            if (d.kind == ViewDelta::Globals)
                m_fullEvaluation = true;
        }
        return;
    }
}

void ViewRenderer::applyDeltas(qint64)
{
    quint64 tx = m_transaction;
    QList<ViewDelta> deltas = m_feed->take(&tx);
    m_transaction = tx;
    bool structure = false;
    static const bool trace = qEnvironmentVariableIntValue("OBC_VIEW_TRACE") != 0;
    SceneMirror *batched = m_mirror.get();
    if (batched)
        batched->beginDeltas();
    for (const ViewDelta &d : std::as_const(deltas)) {
        QElapsedTimer one;
        one.start();
        applyDelta(d);
        structure = structure || d.kind == ViewDelta::Structure;
        if (trace && one.elapsed() > 20)
            qInfo("view: delta kind %d container %lld took %lld ms", int(d.kind), static_cast<long long>(d.container),
                  static_cast<long long>(one.elapsed()));
    }
    if (batched && batched == m_mirror.get())
        batched->endDeltas();
    // Sources and elements are released on a worker (large trees, NF§2.2).
    if (structure)
        QThreadPool::globalInstance()->start([old = std::move(deltas)] {});
    if (m_build && m_build->done) {
        const std::shared_ptr<Build> b = std::move(m_build);
        retire(std::move(m_mirror));
        m_mirror = std::move(b->mirror);
        if (m_mirror && !m_mirror->isValid())
            m_mirror.reset();
        // The worker's evaluation is the base of a fast update when nothing
        // but the clocks changed meanwhile (no full evaluation in this frame).
        const bool sameView = b->view.camera == m_view.camera && b->view.wireframe == m_view.wireframe
                           && b->view.defaultLighting == m_view.defaultLighting
                           && b->view.showPostprocessing == m_view.showPostprocessing;
        if (m_mirror && b->evaluatedOk && sameView && m_afterBuild.isEmpty() && !m_nextSource) {
            m_evaluated = std::move(b->evaluated);
            m_haveEvaluated = true;
            m_fullEvaluation = false;
        } else {
            m_fullEvaluation = true;
            m_haveEvaluated = false;
        }
        QElapsedTimer after;
        after.start();
        if (m_mirror && !m_nextSource) {
            m_mirror->beginDeltas();
            for (const ViewDelta &d : std::as_const(m_afterBuild))
                if (d.scene == m_mirror->source().scene)
                    m_mirror->apply(d);
            m_mirror->endDeltas();
        }
        if (trace && after.elapsed() > 20)
            qInfo("view: %lld deltas after a build took %lld ms", static_cast<long long>(m_afterBuild.size()),
                  static_cast<long long>(after.elapsed()));
        if (m_nextSource) {
            // The deltas after the newer structure are kept for it.
            const QList<ViewDelta> later = m_afterBuild;
            startBuild(std::move(m_nextSource));
            m_nextSource.reset();
            m_afterBuild = later;
        } else {
            m_afterBuild.clear();
        }
        m_dirty = true;
    }
    QMutexLocker lock(&m_mutex);
    m_publishedView = m_view;
}

bool ViewRenderer::evaluate(qint64 nowNs)
{
    if (!m_mirror || (m_view.scene && m_mirror->source().scene != m_view.scene)) {
        m_haveEvaluated = false;
        QMutexLocker lock(&m_mutex);
        m_status.clear();
        return false;
    }
    for (const native::DirectorClock &c : std::as_const(m_clocks))
        m_times.insert(c.path, c.timeAt(nowNs));
    QElapsedTimer t;
    t.start();
    render::LiveScene &live = m_mirror->live();
    live.applyAnimation(m_times);
    m_detail.animMs = t.nsecsElapsed() / 1e6;
    live.settle();
    m_detail.settleMs = t.nsecsElapsed() / 1e6 - m_detail.animMs;
    render::EvalOptions eo;
    eo.v4 = m_mirror->v4Settings();
    if (eo.v4)
        eo.v4->referenceHeight = m_view.outputSize.height(); // pixel-unit effects at the program format's scale
    if (eo.v4 && !m_view.showPostprocessing)
        eo.v4->disablePostEffects();
    eo.camera = m_view.camera;
    eo.outputSize = m_view.outputSize; // Window Mask pixels (PWM§3)
    eo.directorTimes = &m_times;
    eo.forceWireframe = m_view.wireframe;
    eo.editor = true; // mask sources: FORCE_VISIBLE / selected (RK§1)
    for (qint64 h : std::as_const(m_view.selection))
        if (const render::LiveNode *n = m_mirror->node(h))
            eo.selectedNodes.append(n);
    // Playback frames update the previous evaluation in place (matrices,
    // alpha, meshes); anything else evaluates the scene again.
    if (m_fullEvaluation || !m_haveEvaluated || m_view.defaultLighting
        || !render::SceneEvaluator::update(live, eo, m_evaluated))
        m_evaluated = render::SceneEvaluator::evaluate(live, eo);
    m_fullEvaluation = false;
    m_detail.evaluateMs = t.nsecsElapsed() / 1e6 - m_detail.animMs - m_detail.settleMs;
    if (m_view.defaultLighting) {
        // One headlight instead of the scene's lights [I: N-Q7].
        const render::Vec3d forward = m_evaluated.camera.cameraToWorld().mapVector({0, 0, -1}).normalized();
        render::SceneLightInfo l;
        l.type = render::SceneLightInfo::Infinite;
        l.direction = forward;
        l.position = m_evaluated.camera.position;
        m_evaluated.lights = {l};
        render::V4LightInfo v;
        v.direction = forward;
        m_evaluated.v4Lights = {v};
    }
    m_haveEvaluated = true;
    QMutexLocker lock(&m_mutex);
    m_status = m_evaluated.approximations.isEmpty() ? QString()
                                                    : QStringLiteral("Approximate: ") + m_evaluated.approximations.join(QStringLiteral("; "));
    return true;
}

void ViewRenderer::buildOverlays(QSize pixels, QRect frame)
{
    m_overlay.clear();
    ViewInteraction inter;
    bool onAir = false;
    {
        QMutexLocker lock(&m_mutex);
        inter = m_interaction;
        onAir = m_onAir;
        m_interactionChanged = false;
    }
    const render::CameraParams cam = m_haveEvaluated ? m_evaluated.camera
                                                     : (m_mirror ? m_mirror->camera(m_view.camera).value_or(render::CameraParams{})
                                                                 : render::CameraParams{});
    if (m_view.showGrid)
        gridLines(m_overlay, cam, frame);
    if (m_mirror && m_haveEvaluated) {
        render::LiveScene &live = m_mirror->live();
        auto drawBox = [&](qint64 handle, const QColor &c) {
            const render::LiveNode *n = m_mirror->node(handle);
            if (n)
                boxLines(m_overlay, cam, frame, worldOf(n), live.box(*n), c);
        };
        // SHOW_BB is the selection overlay: boxes of the selection and the gizmo, nothing else (NV§2).
        if (m_view.showBoundingBoxes && !m_view.cameraSelected)
            for (qsizetype i = 0; i < m_view.selection.size(); ++i) {
                drawBox(m_view.selection[i], i == 0 ? look::selection : look::selectionOther);
                if (const render::LiveNode *n = m_mirror->node(m_view.selection[i]); n && n->active && n->geometry.isText())
                    if (const auto text = live.textGeometry(*n))
                        boxLines(m_overlay, cam, frame, worldOf(n), text->frame, look::textBox);
            }
        if (m_view.hover)
            drawBox(m_view.hover, look::hover);
        // 2DRibbon "Show Control Points" (PRB§7): the markers of the edited container's ribbon —
        // an editor overlay (never in the scene frame, the key, snapshots or On Air), V3 and V4 alike.
        if (!onAir && !m_view.cameraSelected && !m_view.selection.isEmpty())
            if (const render::LiveNode *n = m_mirror->node(m_view.selection.first());
                n && n->geometry.source == render::LiveGeometry::PluginGeometry && n->geometry.instance && n->geometry.on
                && n->geometry.plugin == QLatin1String("2DRibbon")) {
                const pluginhost::InstanceRecord &inst = *n->geometry.instance;
                if (inst.number(QStringLiteral("drawControlPoints"), 0) != 0) {
                    const RibbonEdit r = RibbonEdit::read([&](const QString &name, double fallback) { return inst.number(name, fallback); });
                    ribbonOverlay(m_overlay, cam, frame, worldOf(n), r, inter.ribbonActive, inter.ribbonShift);
                }
            }
        if (m_view.showBoundingBoxes && !m_view.cameraSelected && !m_view.selection.isEmpty() && inter.gizmoAllowed)
            if (const render::LiveNode *n = m_mirror->node(m_view.selection.first())) {
                const Gizmo g = gizmoFor(cam, frame, worldOf(n), worldOf(n->parent), inter.mode);
                gizmoLines(m_overlay, g, inter.mode, inter.activeAxis);
            }
        const codec::SceneDocument &doc = m_mirror->document();
        if (m_view.showCameras)
            for (int i = 0; i < int(doc.cameras.size()); ++i) {
                if (i + 1 == m_view.camera)
                    continue;
                const render::CameraParams c = render::CameraParams::fromScene(doc.cameras[i], doc.globals);
                iconLines(m_overlay, cam, frame, c.position, c.cameraToWorld().mapVector({0, 0, -1}), look::icons);
            }
        if (m_view.showLights)
            for (const render::SceneLightInfo &l : m_evaluated.lights)
                iconLines(m_overlay, cam, frame, l.position, l.direction, look::icons);
    }
    frameAreas(m_overlay, frame, m_view.showTitleArea, m_view.showSafeArea);
    if (!inter.rubberband.isEmpty())
        m_overlay.rect(inter.rubberband, look::rubberband);
    axisGizmo(m_overlay, cam, pixels);
    m_overlayDirty = false;
}

bool ViewRenderer::createPipelines(QRhiRenderPassDescriptor *rp, int samples)
{
    if (m_rp == rp && m_samples == samples && m_compositePs)
        return true;
    delete m_compositePs;
    delete m_linePs;
    delete m_triPs;
    m_compositePs = m_linePs = m_triPs = nullptr;
    m_rp = rp;
    m_samples = samples;
    QRhi *rhi = m_rhi;
    if (!m_quad) {
        m_quad = rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, 8 * sizeof(float));
        m_quad->create();
        m_compositeUbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(CompositeUniforms));
        m_compositeUbuf->create();
        m_overlayUbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(OverlayUniforms));
        m_overlayUbuf->create();
        m_sampler = rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                    QRhiSampler::ClampToEdge);
        m_sampler->create();
        m_dummy = rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1));
        m_dummy->create();
        m_compositeSrb = rhi->newShaderResourceBindings();
        m_overlaySrb = rhi->newShaderResourceBindings();
        const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
        m_compositeSrb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, stages, m_compositeUbuf),
                                     QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler)});
        m_compositeSrb->create();
        m_srbTexture = m_dummy;
        m_overlaySrb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, stages, m_overlayUbuf)});
        m_overlaySrb->create();
    }
    const QShader cv = loadShader(QStringLiteral("composite.vert")), cf = loadShader(QStringLiteral("composite.frag"));
    const QShader ov = loadShader(QStringLiteral("overlay.vert")), of = loadShader(QStringLiteral("overlay.frag"));
    if (!cv.isValid() || !cf.isValid() || !ov.isValid() || !of.isValid()) {
        m_error = QStringLiteral("view shaders missing");
        return false;
    }
    m_compositePs = rhi->newGraphicsPipeline();
    m_compositePs->setShaderStages({{QRhiShaderStage::Vertex, cv}, {QRhiShaderStage::Fragment, cf}});
    QRhiVertexInputLayout ql;
    ql.setBindings({{2 * sizeof(float)}});
    ql.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}});
    m_compositePs->setVertexInputLayout(ql);
    m_compositePs->setTopology(QRhiGraphicsPipeline::TriangleStrip);
    m_compositePs->setShaderResourceBindings(m_compositeSrb);
    m_compositePs->setRenderPassDescriptor(rp);
    m_compositePs->setSampleCount(samples);
    if (!m_compositePs->create())
        return false;
    QRhiVertexInputLayout ol;
    ol.setBindings({{sizeof(OverlayVertex)}});
    ol.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}, {0, 1, QRhiVertexInputAttribute::Float4, 2 * sizeof(float)}});
    QRhiGraphicsPipeline::TargetBlend blend;
    blend.enable = true;
    blend.srcColor = QRhiGraphicsPipeline::SrcAlpha;
    blend.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
    blend.srcAlpha = QRhiGraphicsPipeline::One;
    blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
    for (QRhiGraphicsPipeline **ps : {&m_linePs, &m_triPs}) {
        *ps = rhi->newGraphicsPipeline();
        (*ps)->setShaderStages({{QRhiShaderStage::Vertex, ov}, {QRhiShaderStage::Fragment, of}});
        (*ps)->setVertexInputLayout(ol);
        (*ps)->setTopology(ps == &m_linePs ? QRhiGraphicsPipeline::Lines : QRhiGraphicsPipeline::Triangles);
        (*ps)->setTargetBlends({blend});
        (*ps)->setShaderResourceBindings(m_overlaySrb);
        (*ps)->setRenderPassDescriptor(rp);
        (*ps)->setSampleCount(samples);
        if (!(*ps)->create())
            return false;
    }
    return true;
}

bool ViewRenderer::frame(QRhiCommandBuffer *cb, QRhiRenderTarget *target, QRhiTexture *targetTexture, QSize pixels, qint64 nowNs)
{
    QElapsedTimer timer;
    timer.start();
    FrameStats st;
    applyDeltas(nowNs);
    st.applyMs = timer.nsecsElapsed() / 1e6;
    st.transaction = m_transaction;

    bool running = false;
    for (const native::DirectorClock &c : std::as_const(m_clocks))
        running = running || c.runningAt(nowNs);
    // Particles on the wall clock (SKA§34.2) move every frame, as a running director does.
    m_particles = m_mirror && m_mirror->live().simulatesParticles();
    if (running || m_wasRunning || m_particles)
        m_dirty = true;
    m_wasRunning = running;
    const bool v4 = m_mirror ? m_mirror->document().globals.renderEngine.value >= 4 : true;
    const QRect frameR = frameRect(pixels, m_view.displaySize(), v4);
    if (pixels != m_lastPixels || frameR != m_lastFrame) {
        m_dirty = true;
        m_lastPixels = pixels;
        m_lastFrame = frameR;
        QMutexLocker lock(&m_mutex);
        m_publishedFrame = frameR;
    }
    // A sized grab (Snap) renders the scene pass at its own size until it is taken.
    QSize sceneSize = frameR.size();
    QSize grabSize;
    {
        QMutexLocker lock(&m_mutex);
        if (m_grab.requested && !m_grab.recorded && !m_grab.overlays && !m_grab.size.isEmpty())
            grabSize = m_grab.size;
    }
    if (!grabSize.isEmpty())
        sceneSize = grabSize;
    if (sceneSize != m_lastSceneSize) {
        m_dirty = true;
        m_lastSceneSize = sceneSize;
    }
    const bool changed = m_dirty || m_stats.pendingUploads > 0;
    // SSR / TAA read the previous frame and reseed their noise every frame: such a view keeps
    // drawing while it is still, as the original does.
    const bool rerender = changed || m_settle > 0 || m_continuous;
    if (m_dirty) {
        evaluate(nowNs);
        m_overlayDirty = true;
    }
    st.evalMs = timer.nsecsElapsed() / 1e6 - st.applyMs;

    // Grab bookkeeping: a grab waits until everything is resident.
    bool grabNow = false, grabOverlays = false;
    {
        QMutexLocker lock(&m_mutex);
        if (m_grab.requested && !m_grab.recorded && !m_build && !m_feed->hasPending() && m_stats.pendingUploads == 0) {
            grabNow = true;
            grabOverlays = m_grab.overlays;
        }
    }
    const bool sizedGrab = !grabSize.isEmpty();
    QElapsedTimer rec;
    rec.start();
    QRhi *rhi = m_rhi;
    QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
    const bool drawScene = m_haveEvaluated && !frameR.isEmpty();
    if (drawScene && rerender) {
        render::RenderOptions ro;
        ro.classicSamples = 8;
        ro.size = sceneSize;
        ro.readback = false;
        ro.uploadBudget = m_uploadBudget;
        ro.dvePlaceholders = true; // a Live DVE without a signal: its outline (LI§4.2)
        QString e;
        QElapsedTimer sp;
        sp.start();
        const bool recorded = m_scene->record(cb, m_evaluated, ro, nullptr, nullptr, &e);
        st.scenePassMs = sp.nsecsElapsed() / 1e6;
        if (!recorded) {
            m_error = e;
            updates->release();
            return false;
        }
        st.scenePass = true;
        st.items = int(m_evaluated.items.size());
        st.pendingUploads = m_scene->pendingUploads();
        if (st.pendingUploads == 0)
            m_dirty = false;
        // SSR reads the previous frame: a still frame settles over a few more passes.
        m_settle = !m_scene->usesHistory() ? 0 : changed ? m_scene->settleFrames() - 1 : std::max(m_settle - 1, 0);
        // A Live channel in the frame (LI§4): every frame may bring a new picture.
        m_continuous = m_scene->usesHistory() || m_evaluated.liveChannels() != 0;
        // A sized grab reads a settled frame at its size (pending uploads keep it waiting too).
        if (sizedGrab && (m_settle > 0 || st.pendingUploads > 0))
            grabNow = false;
    } else if (!drawScene) {
        m_dirty = false;
        m_settle = 0;
        m_continuous = false;
    }
    if (m_overlayDirty || m_interactionChanged || st.scenePass)
        buildOverlays(pixels, frameR);

    if (!createPipelines(target->renderPassDescriptor(), target->sampleCount())) {
        updates->release();
        return false;
    }
    if (!m_quadUploaded) {
        const float quad[8] = {0, 0, 1, 0, 0, 1, 1, 1};
        updates->uploadStaticBuffer(m_quad, quad);
        m_quadUploaded = true;
    }
    const QMatrix4x4 corr = rhi->clipSpaceCorrMatrix();
    // The scene's output texture: V3 the RGBA8 frame, V4 the bytes of the
    // output pass (R4T§7: encoding, tone mapping, colour correction, limits).
    if (drawScene && m_scene->outputTexture()) {
        if (m_srbTexture != m_scene->outputTexture()) {
            m_srbTexture = m_scene->outputTexture();
            const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
            m_compositeSrb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, stages, m_compositeUbuf),
                                         QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_srbTexture, m_sampler)});
            m_compositeSrb->create();
        }
        CompositeUniforms cu{};
        std::memcpy(cu.corr, corr.constData(), sizeof cu.corr);
        const double W = pixels.width(), H = pixels.height();
        cu.rect[0] = float(frameR.x() / W * 2 - 1);
        cu.rect[1] = float(1 - frameR.y() / H * 2);
        cu.rect[2] = float((frameR.x() + frameR.width()) / W * 2 - 1);
        cu.rect[3] = float(1 - (frameR.y() + frameR.height()) / H * 2);
        cu.flags[0] = 0; // already encoded
        cu.flags[1] = rhi->isYUpInFramebuffer() ? 1 : 0;
        cu.flags[2] = m_view.showKey ? 1 : 0; // key preview (NV§2)
        updates->updateDynamicBuffer(m_compositeUbuf, 0, sizeof cu, &cu);
    }
    OverlayUniforms ou{};
    std::memcpy(ou.corr, corr.constData(), sizeof ou.corr);
    ou.view[0] = float(pixels.width());
    ou.view[1] = float(pixels.height());
    updates->updateDynamicBuffer(m_overlayUbuf, 0, sizeof ou, &ou);
    const qsizetype nTri = m_overlay.triangles.size(), nLine = m_overlay.lines.size();
    const quint32 bytes = quint32((nTri + nLine) * qsizetype(sizeof(OverlayVertex)));
    if (bytes > 0) {
        if (!m_overlayVbuf || m_overlayVbufSize < bytes) {
            delete m_overlayVbuf;
            m_overlayVbufSize = std::max<quint32>(bytes * 2, 64 * 1024);
            m_overlayVbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, m_overlayVbufSize);
            m_overlayVbuf->create();
        }
        if (nTri)
            updates->updateDynamicBuffer(m_overlayVbuf, 0, quint32(nTri * qsizetype(sizeof(OverlayVertex))), m_overlay.triangles.constData());
        if (nLine)
            updates->updateDynamicBuffer(m_overlayVbuf, quint32(nTri * qsizetype(sizeof(OverlayVertex))),
                                         quint32(nLine * qsizetype(sizeof(OverlayVertex))), m_overlay.lines.constData());
    }

    cb->beginPass(target, look::background, {1.0f, 0}, updates);
    const QRhiViewport vp(0, 0, float(pixels.width()), float(pixels.height()));
    if (drawScene && m_scene->outputTexture()) {
        cb->setGraphicsPipeline(m_compositePs);
        cb->setViewport(vp);
        cb->setShaderResources(m_compositeSrb);
        const QRhiCommandBuffer::VertexInput in(m_quad, 0);
        cb->setVertexInput(0, 1, &in);
        cb->draw(4);
    }
    if (nTri) {
        cb->setGraphicsPipeline(m_triPs);
        cb->setViewport(vp);
        cb->setShaderResources(m_overlaySrb);
        const QRhiCommandBuffer::VertexInput in(m_overlayVbuf, 0);
        cb->setVertexInput(0, 1, &in);
        cb->draw(quint32(nTri));
    }
    if (nLine) {
        cb->setGraphicsPipeline(m_linePs);
        cb->setViewport(vp);
        cb->setShaderResources(m_overlaySrb);
        const QRhiCommandBuffer::VertexInput in(m_overlayVbuf, quint32(nTri * qsizetype(sizeof(OverlayVertex))));
        cb->setVertexInput(0, 1, &in);
        cb->draw(quint32(nLine));
    }
    QRhiResourceUpdateBatch *readback = nullptr;
    if (grabNow && (grabOverlays || (drawScene && m_scene->outputTexture()))) {
        m_grabRead = std::make_unique<QRhiReadbackResult>();
        readback = rhi->nextResourceUpdateBatch();
        if (grabOverlays)
            readback->readBackTexture(QRhiReadbackDescription(targetTexture), m_grabRead.get());
        else
            readback->readBackTexture(QRhiReadbackDescription(m_scene->outputTexture()), m_grabRead.get());
        m_grabReadIsScene = !grabOverlays;
        m_grabKeepAlpha = sizedGrab;
        QMutexLocker lock(&m_mutex);
        m_grab.recorded = true;
    } else if (grabNow) {
        // Nothing to show: an empty scene frame.
        QMutexLocker lock(&m_mutex);
        m_grab.recorded = m_grab.done = true;
        m_grab.image = QImage();
    }
    cb->endPass(readback);
    st.recordMs = rec.nsecsElapsed() / 1e6;
    st.cpuMs = timer.nsecsElapsed() / 1e6;
    if (!st.scenePass)
        st.pendingUploads = 0;
    st.animMs = m_detail.animMs;
    st.settleMs = m_detail.settleMs;
    st.evaluateMs = m_detail.evaluateMs;
    m_detail = FrameStats{};
    m_stats = st;
    return true;
}

void ViewRenderer::frameSubmitted(qint64 nowNs)
{
    m_scene->endFrame();
    m_feed->presented(m_stats.transaction, nowNs);
    if (!m_grabRead)
        return;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_grab.recorded || m_grab.done)
            return;
    }
    m_rhi->finish(); // completes the read-back of this frame
    QImage image;
    const QRhiReadbackResult &r = *m_grabRead;
    if (m_grabReadIsScene) {
        image = m_scene->colourImage(r, m_grabKeepAlpha);
    } else if (!r.data.isEmpty()) {
        const QImage::Format f = r.format == QRhiTexture::BGRA8 ? QImage::Format_ARGB32 : QImage::Format_RGBA8888;
        image = QImage(reinterpret_cast<const uchar *>(r.data.constData()), r.pixelSize.width(), r.pixelSize.height(), f)
                    .convertToFormat(QImage::Format_RGBA8888);
        if (m_rhi->isYUpInFramebuffer())
            image = image.flipped(Qt::Vertical);
        // The swapchain alpha is not meaningful; the view is opaque.
        image = image.convertToFormat(QImage::Format_RGBX8888).convertToFormat(QImage::Format_RGBA8888);
    }
    m_grabRead.reset();
    QMutexLocker lock(&m_mutex);
    m_grab.image = image;
    m_grab.done = true;
}

void ViewRenderer::requestGrab(bool withOverlays, QSize sceneSize)
{
    QMutexLocker lock(&m_mutex);
    m_grab = Grab{};
    m_grab.overlays = withOverlays;
    m_grab.size = withOverlays ? QSize() : sceneSize;
    m_grab.requested = true;
}

bool ViewRenderer::takeGrab(QImage *image)
{
    QMutexLocker lock(&m_mutex);
    if (!m_grab.requested || !m_grab.done)
        return false;
    *image = m_grab.image;
    m_grab = Grab{};
    return true;
}

} // namespace obc::nativeview
