#include "SceneView.h"

#include "viewservice/ViewRenderer.h"

#include "native/testing/NativeBackend.h"
#include "render/Camera.h"
#include "render/RtDevice.h"
#include "render/RhiMetal.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLoggingCategory>
#include <QMouseEvent>
#include <QMutex>
#include <QOffscreenSurface>
#include <QPainter>
#include <QPixmap>
#include <QPlatformSurfaceEvent>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QWaitCondition>
#include <QWheelEvent>
#include <QWindow>
#if QT_CONFIG(vulkan)
#include <QVulkanInstance>
#endif
#include <rhi/qrhi.h>

#include <atomic>
#include <cmath>

Q_LOGGING_CATEGORY(lcView, "obc.nativeview")

namespace obc::nativeview {

namespace {

enum class Api { Vulkan, OpenGL, Metal };

Api chosenApi()
{
    const QString env = qEnvironmentVariable("OBC_RHI").toLower();
    if (env == QLatin1String("gl") || env == QLatin1String("opengl"))
        return Api::OpenGL;
    if (render::metalNative())
        return Api::Metal;
#if QT_CONFIG(vulkan)
    return Api::Vulkan;
#else
    return Api::OpenGL;
#endif
}

#if QT_CONFIG(vulkan)
// One instance for every view, created on the GUI thread.
QVulkanInstance *sharedVulkanInstance()
{
    static QVulkanInstance *inst = [] {
        auto *i = new QVulkanInstance;
        render::prepareRtInstance(i); // Vulkan 1.1 when ray-traced reflections are asked for
        if (!i->create()) {
            delete i;
            return static_cast<QVulkanInstance *>(nullptr);
        }
        return i;
    }();
    return inst;
}
#endif

} // namespace

// --- the render thread ----------------------------------------------------------------------

class RenderLoop : public QThread
{
public:
    RenderLoop(QWindow *window, Api api, QOffscreenSurface *fallback, std::shared_ptr<native::ViewFeed> feed,
               const SceneView::Options &options)
        : m_window(window), m_api(api), m_fallback(fallback), m_feed(std::move(feed)), m_options(options)
    {
        m_feed->setWakeUp([this] { wake(); });
    }
    ~RenderLoop() override
    {
        m_feed->setWakeUp({}); // no commit may call into a dying loop
        stop();
    }

    void wake()
    {
        QMutexLocker lock(&m_mutex);
        m_wake = true;
        m_cond.wakeAll();
    }
    void stop()
    {
        {
            QMutexLocker lock(&m_mutex);
            m_stop = true;
            m_cond.wakeAll();
        }
        wait();
    }
    void setExposed(bool on)
    {
        m_exposed = on;
        wake();
    }
    void setSurfaceSize(QSize devicePixels)
    {
        QMutexLocker lock(&m_mutex);
        m_surfaceSize = devicePixels;
        m_wake = true;
        m_cond.wakeAll();
    }
    void setOffscreenSize(QSize s)
    {
        QMutexLocker lock(&m_mutex);
        m_offscreenSize = s;
        m_wake = true;
        m_cond.wakeAll();
    }
    // Valid once the thread has created it (waitReady()).
    ViewRenderer *renderer() const { return m_renderer.load(); }
    bool waitReady(int ms)
    {
        QMutexLocker lock(&m_mutex);
        QDeadlineTimer d(ms);
        while (!m_ready)
            if (!m_readyCond.wait(&m_mutex, d))
                return false;
        return m_renderer.load() != nullptr;
    }
    QString backendName() const
    {
        QMutexLocker lock(&m_mutex);
        return m_backendName;
    }
    void setObserver(std::function<void(const FrameStats &, qint64, qint64, double)> f)
    {
        QMutexLocker lock(&m_mutex);
        m_observer = std::move(f);
    }

protected:
    void run() override;

private:
    bool createRhi();
    void renderOffscreen(ViewRenderer &vr);
    bool ensureOffscreenTarget(QSize size);
    void releaseOffscreenTarget();

    QWindow *m_window;
    Api m_api;
    QOffscreenSurface *m_fallback;
    std::shared_ptr<native::ViewFeed> m_feed;
    SceneView::Options m_options;
    std::shared_ptr<void> m_rtDevice; // the device of ray-traced reflections (render/RtDevice.h); released after the QRhi
    std::unique_ptr<QRhi> m_rhi;
    std::atomic<ViewRenderer *> m_renderer{nullptr};
    std::atomic<bool> m_exposed{false};
    mutable QMutex m_mutex;
    QWaitCondition m_cond, m_readyCond;
    bool m_stop = false, m_wake = false, m_ready = false;
    QSize m_offscreenSize{1920, 1080};
    QSize m_surfaceSize;
    QString m_backendName;
    std::function<void(const FrameStats &, qint64, qint64, double)> m_observer;
    // Offscreen target.
    QRhiTexture *m_tex = nullptr;
    QRhiRenderBuffer *m_ds = nullptr;
    QRhiTextureRenderTarget *m_rt = nullptr;
    QRhiRenderPassDescriptor *m_rtRp = nullptr;
};

bool RenderLoop::createRhi()
{
#if QT_CONFIG(vulkan)
    if (m_api == Api::Vulkan) {
        QRhiVulkanInitParams params;
        params.inst = sharedVulkanInstance();
        // No `window`: its surface may not exist yet on Wayland; the queue's
        // present support is checked when the swapchain is created.
        if (params.inst)
            m_rhi.reset(render::createVulkanRhi(&params, QRhi::EnableTimestamps, &m_rtDevice));
        if (m_rhi) {
            m_backendName = QStringLiteral("Vulkan");
            return true;
        }
        if (m_window) // a Vulkan window cannot fall back to OpenGL
            return false;
    }
#endif
    if (m_api == Api::Metal) {
        m_rhi.reset(render::createMetalRhi(QRhi::EnableTimestamps));
        if (m_rhi)
            m_backendName = QStringLiteral("Metal");
        return bool(m_rhi);
    }
    QRhiGles2InitParams params;
    QSurfaceFormat core = QSurfaceFormat::defaultFormat();
    core.setVersion(4, 1);
    core.setProfile(QSurfaceFormat::CoreProfile);
    params.format = core;
    params.fallbackSurface = m_fallback;
    params.window = m_window;
    m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params, QRhi::EnableTimestamps));
    if (m_rhi)
        m_backendName = QStringLiteral("OpenGL");
    return bool(m_rhi);
}

bool RenderLoop::ensureOffscreenTarget(QSize size)
{
    if (m_tex && m_tex->pixelSize() == size)
        return true;
    releaseOffscreenTarget();
    m_tex = m_rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
    if (!m_tex->create())
        return false;
    m_ds = m_rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1);
    m_ds->create();
    QRhiTextureRenderTargetDescription desc{QRhiColorAttachment(m_tex)};
    desc.setDepthStencilBuffer(m_ds);
    m_rt = m_rhi->newTextureRenderTarget(desc);
    m_rtRp = m_rt->newCompatibleRenderPassDescriptor();
    m_rt->setRenderPassDescriptor(m_rtRp);
    return m_rt->create();
}

void RenderLoop::releaseOffscreenTarget()
{
    delete m_rt;
    delete m_rtRp;
    delete m_ds;
    delete m_tex;
    m_rt = nullptr;
    m_rtRp = nullptr;
    m_ds = nullptr;
    m_tex = nullptr;
}

void RenderLoop::run()
{
    const bool ok = createRhi();
    std::unique_ptr<ViewRenderer> vr;
    if (ok) {
        vr = std::make_unique<ViewRenderer>(m_rhi.get(), m_feed);
        vr->setUploadBudget(m_options.uploadBudget);
        if (!vr->isValid()) {
            qCWarning(lcView) << "view renderer:" << vr->error();
            vr.reset();
        }
    } else {
        qCWarning(lcView) << "no QRhi for the native view";
    }
    m_renderer = vr.get();
    {
        QMutexLocker lock(&m_mutex);
        m_ready = true;
        m_readyCond.wakeAll();
    }
    if (!vr) {
        m_rhi.reset();
        m_rtDevice.reset();
        return;
    }

    QRhiSwapChain *sc = nullptr;
    QRhiRenderBuffer *scDs = nullptr;
    QRhiRenderPassDescriptor *scRp = nullptr;
    bool scReady = false;
    if (m_window) {
        sc = m_rhi->newSwapChain();
        scDs = m_rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, QSize(), 1, QRhiRenderBuffer::UsedWithSwapChainOnly);
        sc->setWindow(m_window);
        sc->setDepthStencil(scDs);
        QRhiSwapChain::Flags flags = QRhiSwapChain::UsedAsTransferSource;
        if (!m_options.vsync)
            flags |= QRhiSwapChain::NoVSync;
        sc->setFlags(flags);
        scRp = sc->newCompatibleRenderPassDescriptor();
        sc->setRenderPassDescriptor(scRp);
    }

    QElapsedTimer frameTimer, workTimer;
    frameTimer.start();
    qint64 workNs = 0;
    while (true) {
        {
            QMutexLocker lock(&m_mutex);
            if (m_stop)
                break;
        }
        const qint64 now = native::steadyNowNs();
        const bool exposed = !m_window || m_exposed.load();
        const bool want = exposed && (m_options.continuous || vr->wantsFrame(now) || (sc && !scReady));
        if (!want) {
            QMutexLocker lock(&m_mutex);
            if (!m_wake && !m_stop)
                m_cond.wait(&m_mutex, QDeadlineTimer(exposed ? 50 : 200));
            m_wake = false;
            continue;
        }
        {
            QMutexLocker lock(&m_mutex);
            m_wake = false;
        }
        QRhiCommandBuffer *cb = nullptr;
        if (sc) {
            // The size from the GUI thread's events (surfacePixelSize() is not
            // defined on every platform before the swapchain exists).
            QSize surface;
            {
                QMutexLocker lock(&m_mutex);
                surface = m_surfaceSize;
            }
            if (surface.isEmpty()) {
                QMutexLocker lock(&m_mutex);
                m_cond.wait(&m_mutex, QDeadlineTimer(50));
                continue;
            }
            if (!scReady || sc->currentPixelSize() != surface) {
                scReady = sc->createOrResize();
                vr->markDirty();
                if (!scReady)
                    continue;
            }
            const QRhi::FrameOpResult r = m_rhi->beginFrame(sc);
            if (r == QRhi::FrameOpSwapChainOutOfDate) {
                scReady = false;
                continue;
            }
            if (r != QRhi::FrameOpSuccess)
                continue;
            cb = sc->currentFrameCommandBuffer();
            workTimer.start(); // the frame's work, without the wait for a swapchain image
            const qint64 t = native::steadyNowNs();
            vr->frame(cb, sc->currentFrameRenderTarget(), nullptr, sc->currentPixelSize(), t);
            m_rhi->endFrame(sc);
        } else {
            QSize size;
            {
                QMutexLocker lock(&m_mutex);
                size = m_offscreenSize;
            }
            if (!ensureOffscreenTarget(size))
                break;
            if (m_rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
                continue;
            workTimer.start();
            vr->frame(cb, m_rt, m_tex, size, native::steadyNowNs());
            m_rhi->endOffscreenFrame();
            workNs = workTimer.nsecsElapsed();
            if (!m_options.continuous) {
                // Pace the headless view like a 60 Hz display.
                const qint64 left = 16'000'000 - frameTimer.nsecsElapsed();
                if (left > 0)
                    QThread::usleep(quint64(left / 1000));
            }
        }
        if (sc)
            workNs = workTimer.nsecsElapsed();
        const qint64 frameNs = frameTimer.nsecsElapsed();
        frameTimer.restart();
        vr->frameSubmitted(native::steadyNowNs());
        std::function<void(const FrameStats &, qint64, qint64, double)> observer;
        {
            QMutexLocker lock(&m_mutex);
            observer = m_observer;
        }
        if (observer)
            observer(vr->lastStats(), frameNs, workNs, cb ? cb->lastCompletedGpuTime() * 1000.0 : 0);
    }
    if (sc) {
        m_rhi->finish();
        delete scRp;
        delete scDs;
        delete sc;
    }
    m_renderer = nullptr;
    vr.reset();
    releaseOffscreenTarget();
    m_rhi.reset();
    m_rtDevice.reset();
}

// --- the embedded window ------------------------------------------------------------------------

class SceneWindow : public QWindow
{
public:
    SceneWindow(SceneView *view, Api api) : m_view(view)
    {
        if (api == Api::Metal) {
            setSurfaceType(QSurface::MetalSurface);
        } else
#if QT_CONFIG(vulkan)
        if (api == Api::Vulkan) {
            setSurfaceType(QSurface::VulkanSurface);
            setVulkanInstance(sharedVulkanInstance());
        } else
#endif
        {
            setSurfaceType(QSurface::OpenGLSurface);
            QSurfaceFormat core = QSurfaceFormat::defaultFormat();
            core.setVersion(4, 1);
            core.setProfile(QSurfaceFormat::CoreProfile);
            setFormat(core);
        }
        Q_UNUSED(api);
        // Keyboard focus stays with the widgets: the editor's shortcuts keep
        // working, SceneView takes the manipulator keys (NV§4.5).
        setFlag(Qt::WindowDoesNotAcceptFocus);
    }
    RenderLoop *loop = nullptr;

protected:
    void exposeEvent(QExposeEvent *) override
    {
        if (isExposed() && !loop)
            m_view->startLoop();
        if (loop) {
            loop->setSurfaceSize(size() * devicePixelRatio());
            loop->setExposed(isExposed());
        }
    }
    void resizeEvent(QResizeEvent *) override
    {
        if (loop)
            loop->setSurfaceSize(size() * devicePixelRatio());
        m_view->reportSize();
    }
    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::PlatformSurface
            && static_cast<QPlatformSurfaceEvent *>(e)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
            // The swapchain must go before its surface.
            if (loop) {
                loop->stop();
                m_view->m_loop.reset();
                loop = nullptr;
            }
        }
        return QWindow::event(e);
    }
    void mousePressEvent(QMouseEvent *e) override { m_view->mousePress(e); }
    void mouseMoveEvent(QMouseEvent *e) override { m_view->mouseMove(e); }
    void mouseReleaseEvent(QMouseEvent *e) override { m_view->mouseRelease(e); }
    void wheelEvent(QWheelEvent *e) override { m_view->wheel(e); }

private:
    SceneView *m_view;
};

// --- SceneView --------------------------------------------------------------------------------------

SceneView::SceneView(QWidget *parent, native::ViewHost *host, std::shared_ptr<native::ViewFeed> feed)
    : SceneView(parent, host, std::move(feed), Options{})
{
}

SceneView::SceneView(QWidget *parent, native::ViewHost *host, std::shared_ptr<native::ViewFeed> feed, const Options &options)
    : QWidget(parent), m_host(host), m_feed(std::move(feed)), m_options(options)
{
    m_sink.view = this;
    ViewController::Options co;
    co.shortcuts = false; // in process the editor's own shortcuts see the keys (NV§4.5)
    co.focus = false;     // as before S3 (the split view broadcasts them, SV§5.4)
    m_controller = std::make_unique<ViewController>(host, &m_sink, co);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(64, 36);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_offscreen = options.forceOffscreen || QGuiApplication::platformName() == QLatin1String("offscreen")
               || QGuiApplication::platformName() == QLatin1String("minimal");
    if (!m_offscreen) {
        Api api = chosenApi();
#if QT_CONFIG(vulkan)
        if (api == Api::Vulkan && !sharedVulkanInstance())
            api = Api::OpenGL;
#endif
        m_window = new SceneWindow(this, api);
        m_container = QWidget::createWindowContainer(m_window, this);
        m_container->setFocusPolicy(Qt::NoFocus);
        layout->addWidget(m_container);
    } else {
        setMouseTracking(true); // hover over the manipulator
        startLoop();
    }
    auto *status = new QTimer(this);
    connect(status, &QTimer::timeout, this, &SceneView::statusTick);
    status->start(500);
}

SceneView::~SceneView()
{
    m_controller.reset();
    if (m_window)
        m_window->loop = nullptr;
    m_loop.reset();
}

void SceneView::startLoop()
{
    if (m_loop)
        return;
    Api api = chosenApi();
#if QT_CONFIG(vulkan)
    if (api == Api::Vulkan && !sharedVulkanInstance())
        api = Api::OpenGL;
#endif
    if (m_window)
        api = m_window->surfaceType() == QSurface::VulkanSurface ? Api::Vulkan
            : m_window->surfaceType() == QSurface::MetalSurface  ? Api::Metal
                                                                 : Api::OpenGL;
    static QOffscreenSurface *fallback = nullptr; // GL needs one, created on the GUI thread
    if (api == Api::OpenGL && !fallback)
        fallback = QRhiGles2InitParams::newFallbackSurface();
    m_loop = std::make_unique<RenderLoop>(m_window, api, fallback, m_feed, m_options);
    if (m_observer)
        m_loop->setObserver(m_observer);
    if (m_offscreen)
        m_loop->setOffscreenSize(m_offscreenSize);
    if (m_window) {
        m_window->loop = m_loop.get();
        m_loop->setSurfaceSize(m_window->size() * m_window->devicePixelRatio());
        m_loop->setExposed(m_window->isExposed());
    }
    m_loop->start();
    m_loop->waitReady(5000);
    reportSize();
}

QString SceneView::backendName() const
{
    return m_loop ? m_loop->backendName() : QString();
}

ViewRenderer *SceneView::renderer() const
{
    return m_loop ? m_loop->renderer() : nullptr;
}

void SceneView::setOffscreenSize(QSize s)
{
    m_offscreenSize = s;
    if (m_loop)
        m_loop->setOffscreenSize(s);
    reportSize();
}

void SceneView::setFrameObserver(std::function<void(const FrameStats &, qint64, qint64, double)> observer)
{
    m_observer = std::move(observer);
    if (m_loop)
        m_loop->setObserver(m_observer);
}

QSize SceneView::devicePixels() const
{
    if (m_offscreen)
        return m_offscreenSize;
    if (m_window)
        return m_window->size() * m_window->devicePixelRatio();
    return size() * devicePixelRatioF();
}

void SceneView::reportSize()
{
    const QSize s = devicePixels();
    if (s != m_reportedSize && !s.isEmpty()) {
        m_reportedSize = s;
        if (m_host)
            m_host->viewResized(s);
    }
}

void SceneView::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    reportSize();
}

void SceneView::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    reportSize();
}

void SceneView::statusTick()
{
    ViewRenderer *vr = renderer();
    if (!vr || !m_host)
        return;
    const QString s = vr->statusLine();
    if (s != m_status) {
        m_status = s;
        m_host->setViewStatus(s);
    }
}

QImage SceneView::grabFrame(bool withOverlays, int timeoutMs)
{
    return grabImpl(withOverlays, timeoutMs, {});
}

QImage SceneView::grabScene(QSize size, int timeoutMs)
{
    return grabImpl(false, timeoutMs, size);
}

QImage SceneView::grabImpl(bool withOverlays, int timeoutMs, QSize size)
{
    if (!m_loop && m_offscreen)
        startLoop();
    // A window renders once it is exposed; wait for that (GUI events run).
    QElapsedTimer t;
    t.start();
    while (!renderer() && t.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    ViewRenderer *vr = renderer();
    if (!vr)
        return {};
    // The GUI thread keeps handling events while the render thread works
    // (expose and resize events reach the window meanwhile).
    vr->requestGrab(withOverlays, size);
    m_loop->wake();
    QImage image;
    while (!vr->takeGrab(&image)) {
        if (t.elapsed() >= timeoutMs)
            return {};
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(1);
    }
    return image;
}

// --- interaction (NV§4): the shared ViewController ----------------------------------------------

void SceneView::keyPressEvent(QKeyEvent *e)
{
    // The manipulator modes [I: N-Q8]; every other key goes to the editor.
    if (m_controller->keyPress(e->key(), e->modifiers(), e->isAutoRepeat())) {
        e->accept();
        return;
    }
    QWidget::keyPressEvent(e);
}

void SceneView::keyReleaseEvent(QKeyEvent *e)
{
    m_controller->keyRelease(e->key(), e->modifiers(), e->isAutoRepeat());
    QWidget::keyReleaseEvent(e);
}

void SceneView::focusInEvent(QFocusEvent *e)
{
    QWidget::focusInEvent(e);
    m_controller->focusIn();
}

void SceneView::focusOutEvent(QFocusEvent *e)
{
    QWidget::focusOutEvent(e);
    m_controller->focusOut();
}

void SceneView::mousePressEvent(QMouseEvent *e)
{
    if (m_offscreen)
        mousePress(e);
}
void SceneView::mouseMoveEvent(QMouseEvent *e)
{
    if (m_offscreen)
        mouseMove(e);
}
void SceneView::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_offscreen)
        mouseRelease(e);
}
void SceneView::wheelEvent(QWheelEvent *e)
{
    if (m_offscreen)
        wheel(e);
}

static QPointF devicePos(const QWindow *w, const QPointF &p)
{
    return w ? p * w->devicePixelRatio() : p;
}

void SceneView::mousePress(QMouseEvent *e)
{
    setFocus(Qt::MouseFocusReason);
    m_controller->mousePress(devicePos(m_window, e->position()), e->button(), e->buttons(), e->modifiers());
}

void SceneView::mouseMove(QMouseEvent *e)
{
    m_controller->mouseMove(devicePos(m_window, e->position()), e->buttons(), e->modifiers());
}

void SceneView::mouseRelease(QMouseEvent *e)
{
    m_controller->mouseRelease(devicePos(m_window, e->position()), e->button(), e->buttons(), e->modifiers());
}

void SceneView::wheel(QWheelEvent *e)
{
    m_controller->wheel(devicePos(m_window, e->position()), e->angleDelta(), e->modifiers());
}

ViewController *SceneView::controller() const
{
    return m_controller.get();
}

// The controller's view of this widget (GUI thread).
native::ViewState SceneView::Sink::viewState() const
{
    ViewRenderer *vr = view->renderer();
    return vr ? vr->viewState() : native::ViewState{};
}
QRect SceneView::Sink::frameRectInView() const
{
    ViewRenderer *vr = view->renderer();
    return vr ? vr->frameRectInView() : QRect();
}
void SceneView::Sink::setInteraction(const ViewInteraction &i)
{
    if (ViewRenderer *vr = view->renderer())
        vr->setInteraction(i);
}
QSize SceneView::Sink::devicePixels() const
{
    return view->devicePixels();
}

// --- registration ------------------------------------------------------------------------------

namespace {

// The backend owns its view control while the widget belongs to the dock:
// whichever goes first, nothing is deleted twice.
class ViewControl : public native::SceneViewControl
{
public:
    explicit ViewControl(SceneView *v) : m_view(v) {}
    ~ViewControl() override { delete m_view.data(); }
    QWidget *widget() const override { return m_view.data(); }
    QImage grabScene(QSize size, int timeoutMs) override
    {
        return m_view ? m_view->grabScene(size, timeoutMs) : QImage();
    }
    QImage grabFrame(bool withOverlays, int timeoutMs) override
    {
        return m_view ? m_view->grabFrame(withOverlays, timeoutMs) : QImage();
    }

private:
    QPointer<SceneView> m_view;
};

} // namespace

void registerSceneView()
{
    native::NativeBackend::setSceneViewFactory([](QWidget *parent, native::ViewHost *host, std::shared_ptr<native::ViewFeed> feed)
                                                   -> std::unique_ptr<native::SceneViewControl> {
        return std::make_unique<ViewControl>(new SceneView(parent, host, std::move(feed)));
    });
}

QPixmap grabWithViews(QWidget *widget)
{
    QPixmap pm = widget->grab();
    QPainter p(&pm);
    for (SceneView *v : widget->findChildren<SceneView *>()) {
        if (!v->isVisible())
            continue;
        const QImage img = v->grabFrame(true, 3000);
        if (img.isNull())
            continue;
        const QRect r(v->mapTo(widget, QPoint(0, 0)), v->size());
        p.drawImage(r, img);
    }
    return pm;
}

} // namespace obc::nativeview
