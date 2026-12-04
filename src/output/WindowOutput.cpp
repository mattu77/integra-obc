#include "WindowOutput.h"

#include "program/ProgramChannel.h"

#include <QCloseEvent>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPlatformSurfaceEvent>
#include <QScreen>
#if QT_CONFIG(vulkan)
#include <QVulkanInstance>
#endif
#include <QWindow>
#include <rhi/qrhi.h>

#include <cmath>
#include <cstring>

namespace obc::output {

Q_LOGGING_CATEGORY(lcWindow, "obc.output.window")

namespace {

QShader loadShader(const QString &name)
{
    QFile f(QStringLiteral(":/obcoutput/shaders/") + name + QStringLiteral(".qsb"));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

struct WindowUniforms {
    float rect[4];
    qint32 mode[4];
};

} // namespace

QScreen *findScreen(const QString &monitor)
{
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (monitor.isEmpty() || monitor == QLatin1String("primary"))
        return QGuiApplication::primaryScreen();
    bool ok = false;
    const int i = monitor.toInt(&ok);
    if (ok)
        return i >= 0 && i < screens.size() ? screens[i] : nullptr;
    for (QScreen *s : screens)
        if (s->name() == monitor)
            return s;
    return nullptr;
}

QString describeScreens()
{
    QString out;
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (int i = 0; i < screens.size(); ++i) {
        QScreen *s = screens[i];
        const QRect g = s->geometry();
        out += QStringLiteral("%1  %2  %3x%4 at %5,%6  %7 Hz  device pixel ratio %8%9  (%10 %11)\n")
                   .arg(i)
                   .arg(s->name())
                   .arg(int(g.width() * s->devicePixelRatio()))
                   .arg(int(g.height() * s->devicePixelRatio()))
                   .arg(g.x())
                   .arg(g.y())
                   .arg(s->refreshRate(), 0, 'f', 3)
                   .arg(s->devicePixelRatio())
                   .arg(s == QGuiApplication::primaryScreen() ? QStringLiteral("  primary") : QString())
                   .arg(s->manufacturer(), s->model());
    }
    return out;
}

// --- the window (GUI thread) ----------------------------------------------------------------

class ProgramWindow : public QWindow
{
public:
    ProgramWindow(WindowOutput *output, QVulkanInstance *vulkan, bool metal) : m_output(output)
    {
        if (metal) {
            setSurfaceType(QSurface::MetalSurface);
        } else
#if QT_CONFIG(vulkan)
        if (vulkan) {
            setSurfaceType(QSurface::VulkanSurface);
            setVulkanInstance(vulkan);
            // Qt's Wayland Vulkan integration otherwise waits for the frame
            // callback before every present (QWaylandWindow::waitForFrameSync):
            // the swapchain's present mode alone decides about waiting.
            QSurfaceFormat f = format();
            f.setSwapInterval(0);
            setFormat(f);
        } else
#endif
        {
            Q_UNUSED(vulkan);
            setSurfaceType(QSurface::OpenGLSurface);
            QSurfaceFormat core = QSurfaceFormat::defaultFormat();
            core.setVersion(4, 3);
            core.setProfile(QSurfaceFormat::CoreProfile);
            setFormat(core);
        }
        connect(this, &QWindow::screenChanged, this, [this](QScreen *s) {
            if (s)
                m_output->m_refreshHz = s->refreshRate();
        });
    }

protected:
    void exposeEvent(QExposeEvent *) override { m_output->exposed(isExposed(), size() * devicePixelRatio()); }
    void resizeEvent(QResizeEvent *) override { m_output->exposed(isExposed(), size() * devicePixelRatio()); }
    void closeEvent(QCloseEvent *e) override
    {
        // Closing hides the output (OO§3); the program keeps running.
        e->ignore();
        m_output->setVisible(false);
    }
    void keyPressEvent(QKeyEvent *e) override
    {
        // Ctrl+F toggles full screen (NV§4.5); no other keys (no accidental off air).
        if (e->key() == Qt::Key_F && (e->modifiers() & Qt::ControlModifier))
            m_output->setFullScreen(windowStates() & Qt::WindowFullScreen ? false : true);
    }
    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::PlatformSurface
            && static_cast<QPlatformSurfaceEvent *>(e)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
            m_output->surfaceGoing(); // the swapchain goes first
        return QWindow::event(e);
    }

private:
    WindowOutput *m_output;
};

// --- the output -------------------------------------------------------------------------------

WindowOutput::WindowOutput(const WindowConfig &config, program::ProgramChannel *channel) : m_config(config), m_channel(channel)
{
    m_keyPreview = config.keyPreview;
}

WindowOutput::~WindowOutput()
{
    close();
}

program::Clocking WindowOutput::clocking() const
{
    return m_config.vsync && m_config.clockMaster != WindowConfig::ClockMaster::No ? program::Clocking::ProvidesClock
                                                                                   : program::Clocking::Paced;
}

program::OutputRequest WindowOutput::request(const program::VideoFormat &) const
{
    program::OutputRequest r;
    r.pixel = program::OutputRequest::Pixel::ProgramTexture;
    return r;
}

bool WindowOutput::open(const program::VideoFormat &format, QString *error)
{
    m_format = format;
    if (QGuiApplication::platformName() == QLatin1String("offscreen") || QGuiApplication::platformName() == QLatin1String("minimal")) {
        QMutexLocker lock(&m_mutex);
        m_status.state = program::OutputStatus::State::Off;
        m_status.reason = QStringLiteral("headless");
        if (error)
            *error = m_status.reason;
        return false;
    }
    QScreen *screen = findScreen(m_config.monitor);
    if (!screen) {
        QMutexLocker lock(&m_mutex);
        m_status.state = program::OutputStatus::State::Failed;
        m_status.reason = QStringLiteral("monitor \"%1\" not found").arg(m_config.monitor);
        if (error)
            *error = m_status.reason;
        return false;
    }
    m_window = std::make_unique<ProgramWindow>(this, m_channel ? m_channel->vulkanInstance() : nullptr, m_channel && m_channel->isMetal());
    m_window->setTitle(m_config.title);
    m_window->setScreen(screen);
    m_refreshHz = screen->refreshRate();
    QRect g = m_config.geometry;
    if (g.isEmpty()) {
        // Windowed default: the program size scaled to fit half the monitor.
        const QSize avail = screen->availableGeometry().size() / 2;
        const QSize s = format.size.scaled(avail, Qt::KeepAspectRatio);
        g = QRect(screen->availableGeometry().topLeft() + QPoint(40, 40), s);
    }
    m_window->setGeometry(g);
    if (m_config.fullscreen && m_config.hideCursor)
        m_window->setCursor(Qt::BlankCursor);
    {
        QMutexLocker lock(&m_mutex);
        m_status = program::OutputStatus{};
        m_status.state = program::OutputStatus::State::Opening;
    }
    if (m_config.enabled)
        setVisible(true);
    qCInfo(lcWindow).noquote() << m_config.id << "on" << screen->name() << QStringLiteral("(%1 Hz)").arg(screen->refreshRate(), 0, 'f', 3)
                               << (m_config.fullscreen ? "full screen" : "windowed");
    return true;
}

void WindowOutput::close()
{
    if (!m_window)
        return;
    setVisible(false);
    if (m_channel)
        m_channel->runOnRenderThread([this] { releaseSwapChain(); });
    m_window.reset();
    QMutexLocker lock(&m_mutex);
    m_status.state = program::OutputStatus::State::Off;
}

void WindowOutput::setVisible(bool on)
{
    if (!m_window)
        return;
    if (!on) {
        m_visible = false;
        // The swapchain goes before the surface (Wayland drops it on hide).
        // Hidden = no native surface (the swapchain goes first, on the
        // SurfaceAboutToBeDestroyed event); a later show gets a fresh surface
        // and swapchain.
        m_window->destroy();
        QMutexLocker lock(&m_mutex);
        m_status.state = program::OutputStatus::State::Off;
        m_status.reason = QStringLiteral("hidden");
        return;
    }
    if (m_config.fullscreen)
        m_window->showFullScreen();
    else
        m_window->show();
    m_visible = true;
    QMutexLocker lock(&m_mutex);
    m_status.state = program::OutputStatus::State::Running;
    m_status.reason.clear();
}

void WindowOutput::setFullScreen(bool on)
{
    m_config.fullscreen = on;
    if (!m_window || !m_visible)
        return;
    if (on) {
        if (m_config.hideCursor)
            m_window->setCursor(Qt::BlankCursor);
        m_window->showFullScreen();
    } else {
        m_window->unsetCursor();
        m_window->showNormal();
    }
}

void WindowOutput::exposed(bool on, QSize pixels)
{
    {
        QMutexLocker lock(&m_mutex);
        m_pixels = pixels;
    }
    m_exposed = on;
}

void WindowOutput::surfaceGoing()
{
    m_exposed = false;
    if (m_channel)
        m_channel->runOnRenderThread([this] { releaseSwapChain(); }, 1000);
}

void WindowOutput::setOffscreenTarget(QSize size)
{
    m_offscreenSize = size;
    m_visible = true;
    m_exposed = true;
    QMutexLocker lock(&m_mutex);
    m_status.state = program::OutputStatus::State::Running;
    m_status.reason = QStringLiteral("offscreen test target");
}

void WindowOutput::attach(QRhi *rhi)
{
    m_rhi = rhi;
    if (m_offscreenSize.isEmpty())
        return;
    m_offTex = m_rhi->newTexture(QRhiTexture::RGBA8, m_offscreenSize, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
    m_offTex->create();
    m_offRt = m_rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(m_offTex)));
    m_offRp = m_offRt->newCompatibleRenderPassDescriptor();
    m_offRt->setRenderPassDescriptor(m_offRp);
    m_offRt->create();
    m_rp = m_offRp;
    createPipeline();
}

void WindowOutput::detach()
{
    releaseSwapChain();
    if (m_offRt) {
        delete m_pipeline;
        m_pipeline = nullptr;
        delete m_offRt;
        delete m_offRp;
        delete m_offTex;
        m_offRt = nullptr;
        m_offRp = nullptr;
        m_offTex = nullptr;
        m_rp = nullptr;
    }
    delete m_pipeline;
    delete m_layoutSrb;
    qDeleteAll(m_srbs);
    m_srbs.clear();
    delete m_ubuf;
    delete m_linear;
    delete m_dummy;
    m_pipeline = nullptr;
    m_layoutSrb = nullptr;
    m_ubuf = nullptr;
    m_linear = nullptr;
    m_dummy = nullptr;
    m_rhi = nullptr;
}

void WindowOutput::releaseSwapChain()
{
    if (!m_sc)
        return;
    m_grabRead.reset();
    delete m_pipeline; // created against the swapchain's render pass
    m_pipeline = nullptr;
    delete m_sc;
    delete m_rp;
    m_sc = nullptr;
    m_rp = nullptr;
    m_scReady = false;
}

void WindowOutput::setClockMaster(bool on)
{
    if (m_master == on)
        return;
    m_master = on;
    m_flagsChanged = true;
    qCInfo(lcWindow).noquote() << m_config.id << (on ? "is the clock master (vsync)" : "presents without waiting (not the clock master)");
}

bool WindowOutput::canBeClockMaster() const
{
    return m_config.vsync && m_config.clockMaster != WindowConfig::ClockMaster::No && m_visible && m_exposed;
}

QRhiSwapChain *WindowOutput::swapChain()
{
    if (!m_rhi || !m_window)
        return nullptr;
    if (!m_visible)
        return nullptr;
    if (!m_exposed) {
        // Occluded or minimised (Wayland withholds frame callbacks): skip (OO§3).
        QMutexLocker lock(&m_mutex);
        ++m_status.framesDropped;
        m_status.state = program::OutputStatus::State::Degraded;
        m_status.reason = QStringLiteral("not exposed");
        return nullptr;
    }
    QSize px;
    {
        QMutexLocker lock(&m_mutex);
        px = m_pixels;
    }
    if (px.isEmpty())
        return nullptr;
    if (!m_sc) {
        m_sc = m_rhi->newSwapChain();
        m_sc->setWindow(m_window.get());
        m_flagsChanged = true;
    }
    if (m_flagsChanged) {
        QRhiSwapChain::Flags flags = QRhiSwapChain::UsedAsTransferSource;
        // Only the master waits for vblanks; every other window presents
        // without blocking the render thread (mailbox / immediate).
        if (!m_master || !m_config.vsync)
            flags |= QRhiSwapChain::NoVSync;
        if (m_scReady)
            m_sc->destroy();
        m_sc->setFlags(flags);
        if (!m_rp) {
            m_rp = m_sc->newCompatibleRenderPassDescriptor();
            m_sc->setRenderPassDescriptor(m_rp);
        }
        m_scReady = false;
        m_flagsChanged = false;
    }
    if (!m_scReady || m_sc->currentPixelSize() != px) {
        m_scReady = m_sc->createOrResize();
        if (!m_scReady) {
            QMutexLocker lock(&m_mutex);
            ++m_status.framesDropped;
            return nullptr;
        }
    }
    if (!m_pipeline && !createPipeline())
        return nullptr;
    return m_sc;
}

void WindowOutput::frameOpResult(int result)
{
    if (result == QRhi::FrameOpSwapChainOutOfDate)
        m_scReady = false;
}

bool WindowOutput::createPipeline()
{
    const QShader vs = loadShader(QStringLiteral("window.vert")), ps = loadShader(QStringLiteral("window.frag"));
    if (!vs.isValid() || !ps.isValid()) {
        qCCritical(lcWindow) << "window shaders missing from the resources";
        return false;
    }
    if (!m_ubuf) {
        m_ubuf = m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(WindowUniforms));
        m_ubuf->create();
        m_linear = m_rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                     QRhiSampler::ClampToEdge);
        m_linear->create();
    }
    if (!m_layoutSrb) {
        // A layout-compatible SRB for the pipeline; frames bind the program texture's own.
        m_dummy = m_rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1));
        m_dummy->create();
        m_layoutSrb = m_rhi->newShaderResourceBindings();
        const auto fs = QRhiShaderResourceBinding::FragmentStage;
        m_layoutSrb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fs, m_ubuf),
                                  QRhiShaderResourceBinding::sampledTexture(1, fs, m_dummy, m_linear)});
        m_layoutSrb->create();
    }
    m_pipeline = m_rhi->newGraphicsPipeline();
    m_pipeline->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, ps}});
    m_pipeline->setVertexInputLayout({});
    m_pipeline->setShaderResourceBindings(m_layoutSrb);
    m_pipeline->setRenderPassDescriptor(m_rp);
    if (!m_pipeline->create()) {
        delete m_pipeline;
        m_pipeline = nullptr;
        return false;
    }
    return true;
}

void WindowOutput::record(QRhiCommandBuffer *cb, const program::ProgramFrameGpu &frame)
{
    if ((!m_sc && !m_offRt) || !m_pipeline)
        return;
    QRhiRenderTarget *rt = m_offRt ? static_cast<QRhiRenderTarget *>(m_offRt) : m_sc->currentFrameRenderTarget();
    const QSize T = rt->pixelSize();
    const QSize P = frame.format.size;
    QRect r;
    switch (m_config.scale) {
    case WindowConfig::Scale::OneToOne:
        r = QRect((T.width() - P.width()) / 2, (T.height() - P.height()) / 2, P.width(), P.height());
        break;
    case WindowConfig::Scale::Stretch:
        r = QRect(QPoint(0, 0), T);
        break;
    case WindowConfig::Scale::Fit: {
        const double s = std::min(double(T.width()) / P.width(), double(T.height()) / P.height());
        const int w = std::max(1, int(std::lround(P.width() * s))), h = std::max(1, int(std::lround(P.height() * s)));
        r = QRect((T.width() - w) / 2, (T.height() - h) / 2, w, h);
        break;
    }
    }
    QRhiShaderResourceBindings *srb = m_srbs.value(frame.program);
    if (!srb) {
        if (m_srbs.size() >= 4) { // the program textures were recreated
            qDeleteAll(m_srbs);
            m_srbs.clear();
        }
        srb = m_rhi->newShaderResourceBindings();
        const auto fs = QRhiShaderResourceBinding::FragmentStage;
        srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fs, m_ubuf),
                          QRhiShaderResourceBinding::sampledTexture(1, fs, frame.program, m_linear)});
        srb->create();
        m_srbs.insert(frame.program, srb);
    }
    const bool yUp = m_rhi->isYUpInFramebuffer();
    WindowUniforms u{};
    u.rect[0] = float(r.x());
    u.rect[1] = float(yUp ? T.height() - r.y() - r.height() : r.y());
    u.rect[2] = float(r.width());
    u.rect[3] = float(r.height());
    u.mode[0] = m_config.scale == WindowConfig::Scale::OneToOne ? 1 : 0;
    u.mode[1] = m_keyPreview ? 1 : 0;
    QRhiResourceUpdateBatch *ub = m_rhi->nextResourceUpdateBatch();
    ub->updateDynamicBuffer(m_ubuf, 0, sizeof u, &u);
    cb->beginPass(rt, Qt::black, {1.0f, 0}, ub);
    cb->setGraphicsPipeline(m_pipeline);
    cb->setViewport(QRhiViewport(0, 0, float(T.width()), float(T.height())));
    cb->setShaderResources(srb);
    cb->draw(3);
    QRhiResourceUpdateBatch *readback = nullptr;
    {
        QMutexLocker lock(&m_mutex);
        m_frameRect = r;
        ++m_status.framesDelivered;
        if (m_status.state == program::OutputStatus::State::Degraded) {
            m_status.state = program::OutputStatus::State::Running;
            m_status.reason.clear();
        }
        if (m_grabRequested && !m_grabRecorded) {
            m_grabRecorded = true;
            m_grabRead = std::make_unique<QRhiReadbackResult>();
            m_grabReadFrame = frame.programFrame;
            m_grabRect = r;
            QRhiReadbackResult *res = m_grabRead.get();
            const qint64 f = frame.programFrame;
            res->completed = [this, res, yUp, f] {
                QImage img;
                if (!res->data.isEmpty()) {
                    const QImage::Format fmt = res->format == QRhiTexture::BGRA8 ? QImage::Format_ARGB32 : QImage::Format_RGBA8888;
                    img = QImage(reinterpret_cast<const uchar *>(res->data.constData()), res->pixelSize.width(), res->pixelSize.height(), fmt)
                              .convertToFormat(QImage::Format_RGBA8888);
                    if (yUp)
                        img = img.flipped(Qt::Vertical);
                    img = img.convertToFormat(QImage::Format_RGBX8888).convertToFormat(QImage::Format_RGBA8888);
                }
                QMutexLocker l(&m_mutex);
                m_grab = img;
                m_grabFrame = f;
                m_grabDone = true;
            };
            readback = m_rhi->nextResourceUpdateBatch();
            // The current back buffer (or the offscreen target): what is presented.
            readback->readBackTexture(m_offTex ? QRhiReadbackDescription(m_offTex) : QRhiReadbackDescription(), res);
        }
    }
    cb->endPass(readback);
}

program::OutputStatus WindowOutput::status() const
{
    QMutexLocker lock(&m_mutex);
    program::OutputStatus s = m_status;
    s.connections = m_master ? 1 : 0;
    return s;
}

void WindowOutput::requestGrab()
{
    QMutexLocker lock(&m_mutex);
    m_grabRequested = true;
    m_grabRecorded = m_grabDone = false;
    m_grab = QImage();
}

bool WindowOutput::takeGrab(QImage *image, qint64 *frame)
{
    QMutexLocker lock(&m_mutex);
    if (!m_grabDone)
        return false;
    *image = m_grab;
    if (frame)
        *frame = m_grabFrame;
    m_grabRequested = m_grabRecorded = m_grabDone = false;
    return true;
}

QRect WindowOutput::frameRect() const
{
    QMutexLocker lock(&m_mutex);
    return m_frameRect;
}

} // namespace obc::output
