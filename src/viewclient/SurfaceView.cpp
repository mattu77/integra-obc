#include "SurfaceView.h"

#include "ViewChannelClient.h"

#include "viewchannel/Blitter.h"
#include "viewchannel/VkShare.h"
#include "videocodec/ViewStream.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLoggingCategory>
#include <QMouseEvent>
#include <QMutex>
#include <QOffscreenSurface>
#include <QPlatformSurfaceEvent>
#include <QScreen>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QWaitCondition>
#include <QWheelEvent>
#include <QWindow>
#if OBC_VULKAN
#include <QVulkanDeviceFunctions>
#include <QVulkanInstance>
#endif
#include <rhi/qrhi.h>

#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <thread>
#include <ctime>
#include <unistd.h>
#ifdef Q_OS_WIN
#include "viewchannel/WinCompat.h"
#else
#include <sys/mman.h>
#endif

Q_LOGGING_CATEGORY(lcSurfaceView, "obc.viewclient.surface")

namespace obc::viewclient {

namespace vc = obc::viewchannel;

static qint64 threadCpuNs()
{
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return qint64(ts.tv_sec) * 1'000'000'000LL + ts.tv_nsec;
}

class DecodeLoop;

// Frames the editor keeps requested ahead (SV§3.5 allows 2; one gives the lowest latency) [I].
static int framesAhead(bool encoded = false)
{
    // S6 `encoded`: two, so that render, encode, network and decode overlap (SV§9).
    if (encoded)
        return 2;
    static const int n = std::clamp(qEnvironmentVariableIntValue("OBC_VIEW_FRAMES_AHEAD") ? qEnvironmentVariableIntValue("OBC_VIEW_FRAMES_AHEAD") : 1, 1, 2);
    return n;
}

struct SurfaceView::State {
    QMutex mutex;
    QWaitCondition cond;
    bool wake = false;
    bool stop = false;
    ViewChannelClient *client = nullptr;
    quint32 id = 0;
    QString token;
    QWaitCondition tokenCond;
    // From the renderer.
    bool newBuffers = false;
    vc::SurfaceBuffers buffers;
    QList<int> bufferFds;
    QList<vc::FrameReady> ready;
    int outstanding = 0;
    quint64 requestSeq = 0;
    QString status;
    QString transport;
    // Grabs.
    quint32 nextGrab = 1;
    QHash<quint32, QImage> grabResults;
    QWaitCondition grabCond;
    // The window.
    bool exposed = false;
    QSize surfaceSize;
    quint64 refreshNs = 16'666'667;
    std::function<void(const SurfaceView::Presented &)> observer;
    quint64 presented = 0;
    quint64 inputSeq = 0;
    bool offscreen = false;
    // grabPresented().
    bool capture = false;
    bool redrawRequested = false;
    bool dropSwapChain = false; // the window hides: its surface goes (Wayland)
    QImage captured;
    bool capturedDone = false;
    // S6 `encoded` (SV§9): frames are decoded on their own thread; the newest picture.
    bool encoded = false;
    std::shared_ptr<DecodeLoop> decoder;
    QImage decoded;
    QImage lastDecoded;

    void notify()
    {
        wake = true;
        cond.wakeAll();
    }
};

// --- the decode thread of the encoded transport (S6, SV§9) ----------------------------------------

class DecodeLoop
{
public:
    explicit DecodeLoop(std::weak_ptr<SurfaceView::State> state) : m_state(std::move(state))
    {
        m_thread = std::thread([this] { run(); });
    }
    ~DecodeLoop()
    {
        {
            std::lock_guard lock(m_mutex);
            m_stop = true;
        }
        m_cond.notify_all();
        if (m_thread.joinable())
            m_thread.join();
    }
    void push(vc::FrameReady f)
    {
        {
            std::lock_guard lock(m_mutex);
            m_queue.push_back(std::move(f));
        }
        m_cond.notify_one();
    }

private:
    void run();
    std::weak_ptr<SurfaceView::State> m_state;
    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_cond;
    std::deque<vc::FrameReady> m_queue;
    bool m_stop = false;
    videocodec::ViewStreamDecoder m_decoder;
};

void DecodeLoop::run()
{
    while (true) {
        vc::FrameReady f;
        {
            std::unique_lock lock(m_mutex);
            m_cond.wait(lock, [this] { return m_stop || !m_queue.empty(); });
            if (m_stop)
                return;
            f = std::move(m_queue.front());
            m_queue.pop_front();
        }
        const bool still = f.flags & vc::FrameReady::Still;
        QElapsedTimer t;
        t.start();
        QImage img;
        QString error;
        if (f.codec && !f.packet.isEmpty())
            img = m_decoder.decode(videocodec::StreamCodec(f.codec), f.packet, QSize(int(f.contentWidth), int(f.contentHeight)), &error);
        const quint32 decodeUs = quint32(t.nsecsElapsed() / 1000);
        if (img.isNull() && f.codec && !error.isEmpty() && error != QLatin1String("no picture yet"))
            qCWarning(lcSurfaceView).noquote() << "view stream:" << error;
        auto st = m_state.lock();
        if (!st)
            return;
        std::function<void(const SurfaceView::Presented &)> observer;
        {
            QMutexLocker lock(&st->mutex);
            // A still is unsolicited (no request of ours); every other frame answers one.
            if (!still)
                st->outstanding = std::max(0, st->outstanding - 1);
            if (!img.isNull()) {
                st->lastDecoded = img;
                if (st->offscreen) {
                    ++st->presented;
                    observer = st->observer;
                } else {
                    st->decoded = img;
                    f.packet.clear();
                    f.encodeUs = decodeUs; // carried to the present loop's observer as the decode time
                    st->ready.append(f);
                }
            }
            if (st->offscreen || img.isNull()) {
                // Nothing to present (offscreen, a skipped frame): ask for the next one.
                while (st->outstanding < framesAhead(true)) {
                    vc::FrameRequest q;
                    q.seq = ++st->requestSeq;
                    q.targetPresentNs = vc::monotonicNs();
                    q.refreshNs = st->refreshNs;
                    if (!st->client->send(vc::Type::FrameRequest, st->id, q.encode()))
                        break;
                    ++st->outstanding;
                }
            }
            st->notify();
        }
        if (observer) {
            SurfaceView::Presented p;
            p.presentNs = vc::monotonicNs();
            p.frameNumber = f.frameNumber;
            p.lastInputSeq = f.lastInputSeq;
            p.renderCpuUs = f.renderCpuUs;
            p.renderGpuUs = f.gpuUs;
            p.content = img.size();
            p.target = img.size();
            p.codec = f.codec;
            p.still = still;
            p.packetBytes = quint32(f.packet.size());
            p.encodeUs = f.encodeUs;
            p.decodeUs = decodeUs;
            observer(p);
        }
    }
}

// --- the present thread (SV§4.4) ------------------------------------------------------------------

class PresentLoop : public QThread
{
public:
    PresentLoop(QWindow *window, std::shared_ptr<SurfaceView::State> state, bool vsync)
        : m_window(window), m_state(std::move(state)), m_vsync(vsync)
    {
        setObjectName(QStringLiteral("obc-view-present"));
#if OBC_VULKAN
        m_vulkan = window->surfaceType() == QSurface::VulkanSurface;
#endif
        m_metal = window->surfaceType() == QSurface::MetalSurface;
        if (!m_vulkan && !m_metal)
            m_fallback.reset(QRhiGles2InitParams::newFallbackSurface());
    }
    ~PresentLoop() override { stop(); }
    void stop()
    {
        {
            QMutexLocker lock(&m_state->mutex);
            m_state->stop = true;
            m_state->cond.wakeAll();
        }
        wait();
    }

protected:
    void run() override;

private:
    struct Gen {
        quint32 generation = 0;
        quint32 transport = vc::Shm;
        QSize alloc;
        struct Buf {
#if OBC_VULKAN
            vc::SharedImage image;
#endif
            QRhiTexture *texture = nullptr;
            quint64 offset = 0;
        };
        std::array<Buf, 4> bufs;
        int count = 0;
        void *map = nullptr;
        quint64 mapSize = 0;
        quint32 stride = 0;
#if OBC_VULKAN
        vc::HostBuffer host;
#endif
        bool hostImported = false;
        QRhiTexture *shmTexture = nullptr; // shm: the frame uploaded here
        bool valid = false;
    };
    struct Release {
        quint32 generation = 0, buffer = 0;
        quint64 afterFrame = 0;
    };

    bool createRhi();
    void destroyGen(Gen &g);
    bool importGen(Gen &g, const vc::SurfaceBuffers &b, QList<int> fds, QString *error);
    void sendRelease(quint32 generation, quint32 buffer);
    void topUpRequests(quint64 presentNs);

    QWindow *m_window;
    std::shared_ptr<SurfaceView::State> m_state;
    bool m_vsync;
    bool m_vulkan = false;
    bool m_metal = false;
    std::unique_ptr<QOffscreenSurface> m_fallback;
    std::unique_ptr<QRhi> m_rhi;
#if OBC_VULKAN
    vc::VkContext m_vk;
#endif
    bool m_haveVk = false;
};

bool PresentLoop::createRhi()
{
#if OBC_VULKAN
    if (m_vulkan) {
        QRhiVulkanInitParams params;
        params.inst = editorVulkanInstance();
        params.deviceExtensions = vc::shareDeviceExtensions();
        if (params.inst)
            m_rhi.reset(QRhi::create(QRhi::Vulkan, &params, QRhi::EnableTimestamps));
        if (m_rhi)
            m_haveVk = m_vk.init(m_rhi.get());
        return bool(m_rhi);
    }
#endif
    if (m_metal) {
#ifdef Q_OS_MACOS
        QRhiMetalInitParams params;
        m_rhi.reset(QRhi::create(QRhi::Metal, &params, QRhi::EnableTimestamps));
#endif
        return bool(m_rhi);
    }
    QRhiGles2InitParams params;
    QSurfaceFormat core = QSurfaceFormat::defaultFormat();
    core.setVersion(4, 1);
    core.setProfile(QSurfaceFormat::CoreProfile);
    params.format = core;
    params.fallbackSurface = m_fallback.get();
    params.window = m_window;
    m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params, QRhi::EnableTimestamps));
    return bool(m_rhi);
}

void PresentLoop::destroyGen(Gen &g)
{
    for (auto &b : g.bufs) {
        delete b.texture;
        b.texture = nullptr;
#if OBC_VULKAN
        if (m_haveVk)
            b.image.destroy(m_vk);
#endif
    }
#if OBC_VULKAN
    if (m_haveVk)
        g.host.destroy(m_vk);
#endif
    delete g.shmTexture;
    g.shmTexture = nullptr;
    if (g.map)
        ::munmap(g.map, size_t(g.mapSize));
    g.map = nullptr;
    g.valid = false;
}

bool PresentLoop::importGen(Gen &g, const vc::SurfaceBuffers &b, QList<int> fds, QString *error)
{
    g = Gen{};
    g.generation = b.generation;
    g.alloc = QSize(int(b.allocWidth), int(b.allocHeight));
    g.count = int(std::min<qsizetype>(b.buffers.size(), 4));
    auto closeAll = [&fds] {
        for (int fd : std::as_const(fds))
            if (fd >= 0)
                vc::closeShared(fd);
    };
    if (b.buffers.isEmpty() || g.alloc.isEmpty()) {
        closeAll();
        *error = QStringLiteral("empty SURFACE_BUFFERS");
        return false;
    }
    if (fds.size() == 1 && b.buffers.size() > 1) {
        // shm: one memfd for every buffer (SV§4.3).
        g.transport = vc::Shm;
        g.mapSize = b.buffers.first().allocationSize;
        // Read-write: the host-pointer import (VK_EXT_external_memory_host) refuses read-only pages; the editor never writes.
        void *p = ::mmap(nullptr, size_t(g.mapSize), PROT_READ | PROT_WRITE, MAP_SHARED, fds.first(), 0);
        closeAll();
        if (p == MAP_FAILED) {
            *error = QStringLiteral("mmap of the view memfd failed");
            return false;
        }
        g.map = p;
        g.stride = b.buffers.first().planes.value(0).rowPitch;
        for (int i = 0; i < g.count; ++i)
            g.bufs[size_t(i)].offset = b.buffers[i].planes.value(0).offset;
#if OBC_VULKAN
        if (m_haveVk) {
            QString why;
            g.hostImported = vc::importHostPointer(m_vk, g.map, g.mapSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &g.host, &why);
            if (!g.hostImported)
                qCInfo(lcSurfaceView).noquote() << "shm view without host-memory import:" << why << "(one upload copy per frame)";
        }
#endif
        g.shmTexture = m_rhi->newTexture(QRhiTexture::RGBA8, g.alloc, 1, QRhiTexture::UsedAsTransferSource);
        if (!g.shmTexture->create()) {
            *error = QStringLiteral("texture for the shm view failed");
            destroyGen(g);
            return false;
        }
        g.valid = true;
        return true;
    }
#if OBC_VULKAN
    if (!m_haveVk || fds.size() != b.buffers.size()) {
        closeAll();
        *error = QStringLiteral("GPU buffers without Vulkan on the editor side");
        return false;
    }
    const vc::Handle handle = b.tiling == quint32(VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT) ? vc::Handle::DmaBuf : vc::Handle::OpaqueFd;
    g.transport = handle == vc::Handle::DmaBuf ? vc::DmaBuf : vc::VkOpaqueFd;
    for (int i = 0; i < g.count; ++i) {
        const auto &d = b.buffers[i];
        auto &buf = g.bufs[size_t(i)];
        const int fd = fds[i];
        fds[i] = -1;
        if (!vc::importImage(m_vk, b.allocWidth, b.allocHeight, handle, fd, d.allocationSize, d.drmModifier, d.planes.value(0).offset,
                             d.planes.value(0).rowPitch, &buf.image, error)) {
            vc::closeShared(fd);
            closeAll();
            destroyGen(g);
            return false;
        }
        buf.texture = m_rhi->newTexture(QRhiTexture::RGBA8, g.alloc, 1);
        if (!buf.texture->createFrom({quint64(buf.image.image), int(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)})) {
            *error = QStringLiteral("QRhiTexture::createFrom failed");
            closeAll();
            destroyGen(g);
            return false;
        }
    }
    g.valid = true;
    return true;
#else
    closeAll();
    *error = QStringLiteral("GPU buffers need Vulkan");
    return false;
#endif
}

void PresentLoop::sendRelease(quint32 generation, quint32 buffer)
{
    if (m_state->encoded)
        return; // no shared buffers (SV§9)
    vc::FrameRelease r;
    r.generation = generation;
    r.buffer = buffer;
    m_state->client->send(vc::Type::FrameRelease, m_state->id, r.encode());
}

void PresentLoop::topUpRequests(quint64 presentNs)
{
    QMutexLocker lock(&m_state->mutex);
    while (m_state->outstanding < framesAhead(m_state->encoded)) {
        vc::FrameRequest r;
        r.seq = ++m_state->requestSeq;
        r.refreshNs = m_state->refreshNs;
        // The k-th outstanding request is for the k-th vblank from now (SV§3.5, §7).
        r.targetPresentNs = presentNs + quint64(m_state->outstanding + 1) * r.refreshNs;
        r.latchDeadlineNs = r.targetPresentNs - std::min<quint64>(r.targetPresentNs, 2'500'000);
        if (!m_state->client->send(vc::Type::FrameRequest, m_state->id, r.encode()))
            return;
        ++m_state->outstanding;
    }
}

void PresentLoop::run()
{
    if (!createRhi()) {
        qCWarning(lcSurfaceView) << "no QRhi for the surface view";
        return;
    }
    QRhiSwapChain *sc = m_rhi->newSwapChain();
    QRhiRenderBuffer *ds = m_rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, QSize(), 1, QRhiRenderBuffer::UsedWithSwapChainOnly);
    sc->setWindow(m_window);
    sc->setDepthStencil(ds);
    sc->setFlags(m_vsync ? QRhiSwapChain::UsedAsTransferSource : (QRhiSwapChain::UsedAsTransferSource | QRhiSwapChain::NoVSync));
    QRhiRenderPassDescriptor *rp = sc->newCompatibleRenderPassDescriptor();
    sc->setRenderPassDescriptor(rp);
    bool scReady = false;
    vc::Blitter blitter(m_rhi.get());
    // grabPresented (tests): the presented blit again into an RGBA8 texture, read back from there —
    // the swapchain's own format may be one QRhi cannot read back (KWin offers A2R10G10B10 first
    // on some surfaces: "VkFormat 58 cannot be read back").
    struct Capture {
        std::unique_ptr<vc::Blitter> blitter;
        std::unique_ptr<QRhiTexture> tex;
        std::unique_ptr<QRhiTextureRenderTarget> rt;
        std::unique_ptr<QRhiRenderPassDescriptor> rp;
    } cap;
    Gen gens[2]; // [0] shown, [1] newer, waiting for its first frame
    int shown = -1;          // buffer index in gens[0]
    vc::FrameReady shownFrame;
    QList<Release> releases;
    quint64 frameCounter = 0;
    bool redraw = true;
    bool wasDrawable = true; // the requests below are for a window that can show them
    bool backoff = false;    // a swapchain could not be made: wait a little before the next try
    topUpRequests(vc::monotonicNs());
    while (true) {
        bool exposed;
        QSize size;
        bool haveBuffers;
        vc::SurfaceBuffers buffers;
        QList<int> fds;
        QList<vc::FrameReady> ready;
        QImage decoded; // S6 `encoded`: the newest decoded picture
        {
            QMutexLocker lock(&m_state->mutex);
            if (m_state->stop)
                break;
            // A hidden or empty window draws nothing: `redraw` waits for the next expose,
            // or the loop spun a core while the editor's views were hidden (On Air).
            const bool drawable = m_state->exposed && !m_state->surfaceSize.isEmpty();
            const bool pending = m_state->newBuffers || !m_state->ready.isEmpty();
            if (!m_state->wake && !pending && (!redraw || !drawable || backoff))
                m_state->cond.wait(&m_state->mutex, QDeadlineTimer(backoff ? 20 : 100));
            backoff = false;
            if (m_state->stop)
                break;
            m_state->wake = false;
            if (m_state->dropSwapChain) {
                m_state->dropSwapChain = false;
                lock.unlock();
                m_rhi->finish();
                sc->destroy();
                scReady = false;
                redraw = true;
                lock.relock();
                m_state->cond.wakeAll();
            }
            if (m_state->redrawRequested) {
                m_state->redrawRequested = false;
                redraw = true;
            }
            exposed = m_state->exposed;
            size = m_state->surfaceSize;
            haveBuffers = m_state->newBuffers;
            if (haveBuffers) {
                buffers = m_state->buffers;
                fds = m_state->bufferFds;
                m_state->bufferFds.clear();
                m_state->newBuffers = false;
            }
            // Taken also while hidden: released below at once, so the renderer
            // gets its buffers back (left here they kept `pending` set: a spin).
            ready = m_state->ready;
            m_state->ready.clear();
            if (exposed && m_state->encoded && !ready.isEmpty())
                decoded = std::move(m_state->decoded);
        }
        const qint64 cpu0 = threadCpuNs(); // CPU time of this thread (blocking in the driver is not work)
        if (haveBuffers) {
            // A new generation (SV§2.5): imported now, shown with its first frame.
            m_rhi->finish();
            destroyGen(gens[1]);
            QString error;
            const bool ok = importGen(gens[1], buffers, fds, &error);
            if (!ok)
                qCWarning(lcSurfaceView).noquote() << "cannot import the view buffers:" << error;
            vc::BuffersAck a;
            a.generation = buffers.generation;
            a.status = ok ? 0 : 1;
            m_state->client->send(vc::Type::BuffersAck, m_state->id, a.encode());
        }
        // Newest-wins (SV§3.5): every older ready frame is released unseen.
        int pick = -1;
        const bool encoded = m_state->encoded;
        if (encoded && !ready.isEmpty() && !decoded.isNull())
            pick = int(ready.size() - 1); // decoded already; the newest picture is `decoded`
        for (qsizetype i = encoded ? -1 : ready.size() - 1; i >= 0; --i) {
            const quint32 g = ready[i].generation;
            if ((gens[1].valid && g == gens[1].generation) || (gens[0].valid && g == gens[0].generation)) {
                pick = int(i);
                break;
            }
        }
        for (qsizetype i = 0; i < ready.size(); ++i)
            if (i != pick)
                sendRelease(ready[i].generation, ready[i].buffer);
        bool newFrame = pick >= 0;
        // A frame that arrived but is not presented (an older generation, an unexposed or
        // out-of-date window) still used up its request: ask again, or the view stalls.
        // Hidden: no new requests (the renderer renders nothing for it); asked again on the next expose.
        const bool drawable = exposed && !size.isEmpty();
        auto dropped = [&] {
            if (newFrame)
                sendRelease(ready[pick].generation, ready[pick].buffer);
            if (!ready.isEmpty() && drawable)
                topUpRequests(vc::monotonicNs());
        };
        if (!drawable) {
            dropped();
            wasDrawable = false;
            continue;
        }
        if (!wasDrawable) {
            wasDrawable = true;
            redraw = true;
            topUpRequests(vc::monotonicNs());
        }
        if (!newFrame && !ready.isEmpty())
            topUpRequests(vc::monotonicNs());
        if (!scReady || sc->currentPixelSize() != size) {
            scReady = sc->createOrResize();
            redraw = true;
            if (!scReady) {
                dropped();
                backoff = true;
                continue;
            }
        }
        if (!newFrame && !redraw)
            continue;
        const qint64 beforeBegin = threadCpuNs() - cpu0;
        const QRhi::FrameOpResult r = m_rhi->beginFrame(sc);
        const qint64 recording0 = threadCpuNs(); // the frame's own work, without the wait for a swapchain image
        if (r == QRhi::FrameOpSwapChainOutOfDate) {
            scReady = false;
            dropped();
            continue;
        }
        if (r != QRhi::FrameOpSuccess) {
            dropped();
            continue;
        }
        ++frameCounter;
        // Buffers last sampled two frames ago are free again (QRhi::FramesInFlight).
        for (qsizetype i = 0; i < releases.size();)
            if (releases[i].afterFrame <= frameCounter) {
                sendRelease(releases[i].generation, releases[i].buffer);
                releases.removeAt(i);
            } else {
                ++i;
            }
        QRhiCommandBuffer *cb = sc->currentFrameCommandBuffer();
        QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
        if (newFrame) {
            const vc::FrameReady f = ready[pick];
            if (gens[1].valid && f.generation == gens[1].generation) {
                // The first frame of the new generation: the old one goes.
                if (shown >= 0)
                    releases.append({gens[0].generation, quint32(shown), frameCounter + 2});
                m_rhi->finish();
                for (qsizetype i = 0; i < releases.size();)
                    if (releases[i].generation == gens[0].generation)
                        releases.removeAt(i);
                    else
                        ++i;
                for (auto &b : gens[0].bufs)
                    blitter.forget(b.texture);
                blitter.forget(gens[0].shmTexture);
                if (cap.blitter) {
                    for (auto &b : gens[0].bufs)
                        cap.blitter->forget(b.texture);
                    cap.blitter->forget(gens[0].shmTexture);
                }
                destroyGen(gens[0]);
                gens[0] = gens[1];
                gens[1] = Gen{};
                shown = -1;
            }
            Gen &g = gens[0];
            if (shown >= 0 && quint32(shown) != f.buffer)
                releases.append({g.generation, quint32(shown), frameCounter + 2});
            shown = int(f.buffer);
            shownFrame = f;
            if (encoded) {
                // S6 (SV§9): upload the decoded picture (grow-only texture, 64-px steps).
                const QSize need(int(vc::roundAlloc(quint32(decoded.width()))), int(vc::roundAlloc(quint32(decoded.height()))));
                if (!g.valid || !g.shmTexture || need.width() > g.alloc.width() || need.height() > g.alloc.height()) {
                    blitter.forget(g.shmTexture);
                    if (cap.blitter)
                        cap.blitter->forget(g.shmTexture);
                    delete g.shmTexture;
                    g = Gen{};
                    g.transport = vc::Encoded;
                    g.alloc = g.alloc.expandedTo(need);
                    g.shmTexture = m_rhi->newTexture(QRhiTexture::RGBA8, g.alloc);
                    g.valid = g.shmTexture->create();
                }
                QRhiTextureSubresourceUploadDescription sub(decoded);
                u->uploadTexture(g.shmTexture, QRhiTextureUploadDescription({0, 0, sub}));
            } else if (g.transport == vc::Shm) {
                const QSize content(int(f.contentWidth), int(f.contentHeight));
#if OBC_VULKAN
                if (m_haveVk && g.hostImported) {
                    cb->resourceUpdate(u);
                    u = m_rhi->nextResourceUpdateBatch();
                    cb->beginExternal();
                    VkCommandBuffer vcb = static_cast<const QRhiVulkanCommandBufferNativeHandles *>(cb->nativeHandles())->commandBuffer;
                    const auto nt = g.shmTexture->nativeTexture();
                    vc::imageBarrier(m_vk, vcb, VkImage(nt.object), VkImageLayout(nt.layout), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                     VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
                    VkBufferImageCopy region{};
                    region.bufferOffset = g.bufs[size_t(shown)].offset;
                    region.bufferRowLength = g.stride / 4;
                    region.bufferImageHeight = quint32(g.alloc.height());
                    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                    region.imageExtent = {quint32(content.width()), quint32(content.height()), 1};
                    m_vk.df->vkCmdCopyBufferToImage(vcb, g.host.buffer, VkImage(nt.object), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                    vc::imageBarrier(m_vk, vcb, VkImage(nt.object), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                     VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
                    cb->endExternal();
                    g.shmTexture->setNativeLayout(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                } else
#endif
                {
                    // One driver copy from the mapped memfd.
                    const QImage view(static_cast<const uchar *>(g.map) + g.bufs[size_t(shown)].offset, content.width(), content.height(),
                                      qsizetype(g.stride), QImage::Format_RGBA8888);
                    QRhiTextureSubresourceUploadDescription sub(view);
                    u->uploadTexture(g.shmTexture, QRhiTextureUploadDescription({0, 0, sub}));
                }
            } else {
#if OBC_VULKAN
                // Acquire from the renderer's queue (SV§4.1).
                cb->resourceUpdate(u);
                u = m_rhi->nextResourceUpdateBatch();
                cb->beginExternal();
                VkCommandBuffer vcb = static_cast<const QRhiVulkanCommandBufferNativeHandles *>(cb->nativeHandles())->commandBuffer;
                vc::imageBarrier(m_vk, vcb, g.bufs[size_t(shown)].image.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_QUEUE_FAMILY_EXTERNAL, m_vk.gfxFamily, 0, VK_ACCESS_SHADER_READ_BIT,
                                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
                cb->endExternal();
                g.bufs[size_t(shown)].texture->setNativeLayout(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
#endif
            }
        }
        // The last frame, scaled when its size is not the window's (SV§2.5: never black).
        Gen &g = gens[0];
        QRhiTexture *tex = nullptr;
        QSize content;
        if (g.valid && shown >= 0) {
            tex = g.transport == vc::Shm || g.transport == vc::Encoded ? g.shmTexture : g.bufs[size_t(shown)].texture;
            content = QSize(int(shownFrame.contentWidth), int(shownFrame.contentHeight));
        }
        const QSize target = sc->currentPixelSize();
        const bool scaled = content != target;
        bool draw = false;
        if (tex && !content.isEmpty())
            draw = blitter.prepare(u, rp, tex,
                                   QRectF(0, 0, double(content.width()) / g.alloc.width(), double(content.height()) / g.alloc.height()), scaled);
        bool capture = false;
        {
            QMutexLocker lock(&m_state->mutex);
            capture = m_state->capture && draw;
            if (capture)
                m_state->capture = false;
        }
        QRhiResourceUpdateBatch *capUpdates = nullptr;
        if (capture) {
            if (!cap.tex || cap.tex->pixelSize() != target) {
                if (cap.blitter)
                    cap.blitter.reset(); // its pipeline belongs to the old render pass descriptor
                cap.rt.reset();
                cap.rp.reset();
                cap.tex.reset(m_rhi->newTexture(QRhiTexture::RGBA8, target, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
                cap.tex->create();
                cap.rt.reset(m_rhi->newTextureRenderTarget({cap.tex.get()}));
                cap.rp.reset(cap.rt->newCompatibleRenderPassDescriptor());
                cap.rt->setRenderPassDescriptor(cap.rp.get());
                cap.rt->create();
            }
            if (!cap.blitter)
                cap.blitter = std::make_unique<vc::Blitter>(m_rhi.get());
            capUpdates = m_rhi->nextResourceUpdateBatch();
            capture = cap.blitter->prepare(capUpdates, cap.rp.get(), tex,
                                           QRectF(0, 0, double(content.width()) / g.alloc.width(), double(content.height()) / g.alloc.height()), scaled);
            if (!capture) {
                capUpdates->release();
                capUpdates = nullptr;
            }
        }
        QRhiResourceUpdateBatch *after = nullptr;
        if (capture) {
            // The presented image (tests): read back once the frame completed.
            auto *rb = new QRhiReadbackResult;
            const bool yUp = m_rhi->isYUpInFramebuffer();
            std::weak_ptr<SurfaceView::State> weak = m_state;
            rb->completed = [rb, weak, yUp] {
                QImage img(reinterpret_cast<const uchar *>(rb->data.constData()), rb->pixelSize.width(), rb->pixelSize.height(),
                           QImage::Format_RGBA8888);
                if (rb->format == QRhiTexture::BGRA8)
                    img = img.rgbSwapped();
                img = yUp ? img.flipped(Qt::Vertical) : img.copy();
                if (auto st = weak.lock()) {
                    QMutexLocker lock(&st->mutex);
                    st->captured = img;
                    st->capturedDone = true;
                    st->tokenCond.wakeAll();
                }
                delete rb;
            };
            after = m_rhi->nextResourceUpdateBatch();
            after->readBackTexture(QRhiReadbackDescription(cap.tex.get()), rb);
        }
        cb->beginPass(sc->currentFrameRenderTarget(), QColor(30, 34, 38), {1.0f, 0}, u);
        if (draw)
            blitter.draw(cb, target);
        cb->endPass();
        if (capture) {
            cb->beginPass(cap.rt.get(), QColor(30, 34, 38), {1.0f, 0}, capUpdates);
            cap.blitter->draw(cb, target);
            cb->endPass(after);
        }
        m_rhi->endFrame(sc);
        const qint64 recordingNs = threadCpuNs() - recording0;
        const quint64 presentNs = vc::monotonicNs();
        if (newFrame && g.transport == vc::Shm && !g.hostImported) {
            // Copied into the staging buffer while recording: free at once.
            sendRelease(g.generation, quint32(shown));
            releases.erase(std::remove_if(releases.begin(), releases.end(),
                                          [&](const Release &x) { return x.generation == g.generation && x.buffer == quint32(shown); }),
                           releases.end());
        }
        redraw = false;
        std::function<void(const SurfaceView::Presented &)> observer;
        {
            QMutexLocker lock(&m_state->mutex);
            observer = m_state->observer;
            if (newFrame)
                ++m_state->presented;
        }
        if (observer) {
            SurfaceView::Presented p;
            p.presentNs = presentNs;
            p.frameNumber = newFrame ? shownFrame.frameNumber : 0;
            p.lastInputSeq = shownFrame.lastInputSeq;
            p.cpuMs = (beforeBegin + recordingNs) / 1e6;
            p.gpuMs = cb->lastCompletedGpuTime() * 1000.0;
            p.renderCpuUs = shownFrame.renderCpuUs;
            p.renderGpuUs = shownFrame.gpuUs;
            p.scaled = scaled;
            p.content = content;
            p.target = target;
            p.codec = shownFrame.codec;
            p.still = shownFrame.flags & vc::FrameReady::Still;
            p.decodeUs = encoded ? shownFrame.encodeUs : 0; // the decode thread put its time there
            observer(p);
        }
        topUpRequests(presentNs);
    }
    m_rhi->finish();
    for (Gen &g : gens)
        destroyGen(g);
    cap = Capture{};
    delete rp;
    delete ds;
    delete sc;
    m_rhi.reset();
}

// --- the embedded window -----------------------------------------------------------------------------

class SurfaceWindow : public QWindow
{
public:
    explicit SurfaceWindow(SurfaceView *view) : m_view(view)
    {
#ifdef Q_OS_MACOS
        // Metal, the native API (Qt has no Vulkan on macOS); OBC_RHI=gl keeps OpenGL.
        const QString rhi = qEnvironmentVariable("OBC_RHI").toLower();
        if (rhi != QLatin1String("gl") && rhi != QLatin1String("opengl")) {
            setSurfaceType(QSurface::MetalSurface);
        } else
#endif
#if OBC_VULKAN
        if (QVulkanInstance *inst = editorVulkanInstance()) {
            setSurfaceType(QSurface::VulkanSurface);
            setVulkanInstance(inst);
        } else
#endif
        {
            setSurfaceType(QSurface::OpenGLSurface);
            QSurfaceFormat core = QSurfaceFormat::defaultFormat();
            core.setVersion(4, 1);
            core.setProfile(QSurfaceFormat::CoreProfile);
            setFormat(core);
        }
        // Keyboard focus stays with the widgets: the editor's shortcuts first (NV§4.5).
        setFlag(Qt::WindowDoesNotAcceptFocus);
    }

protected:
    void exposeEvent(QExposeEvent *) override
    {
        {
            QMutexLocker lock(&m_view->m_state->mutex);
            m_view->m_state->exposed = isExposed();
            m_view->m_state->surfaceSize = size() * devicePixelRatio();
            if (screen())
                m_view->m_state->refreshNs = quint64(1e9 / std::max(1.0, screen()->refreshRate()));
            m_view->m_state->notify();
        }
        if (isExposed())
            m_view->startLoop();
        m_view->sendVisible();
    }
    void resizeEvent(QResizeEvent *) override
    {
        {
            QMutexLocker lock(&m_view->m_state->mutex);
            m_view->m_state->surfaceSize = size() * devicePixelRatio();
            m_view->m_state->notify();
        }
        m_view->sendResize();
    }
    bool event(QEvent *e) override
    {
        switch (e->type()) {
        case QEvent::PlatformSurface:
            if (static_cast<QPlatformSurfaceEvent *>(e)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
                m_view->m_loop.reset(); // the swapchain goes before its surface
            break;
        case QEvent::Hide:
            // Wayland destroys a hidden window's wl_surface while the platform window
            // stays: a swapchain kept across the hide presents to a dead surface (a
            // fatal protocol error). The next expose makes a new swapchain.
            // The loop keeps its buffers and the last picture for the next show.
            if (m_view->m_loop) {
                QMutexLocker lock(&m_view->m_state->mutex);
                m_view->m_state->dropSwapChain = true;
                m_view->m_state->exposed = false; // no new swapchain before the next expose
                m_view->m_state->notify();
                QDeadlineTimer until(500);
                while (m_view->m_state->dropSwapChain && !until.hasExpired())
                    m_view->m_state->cond.wait(&m_view->m_state->mutex, until);
            }
            // macOS sends no expose event for a window hidden with its widget: the renderer
            // learns it here (it stops rendering for a view nobody sees).
            m_view->sendVisible();
            break;
        case QEvent::Enter: {
            vc::Input in;
            in.kind = vc::Input::Enter;
            m_view->sendInput(in);
            break;
        }
        case QEvent::Leave: {
            vc::Input in;
            in.kind = vc::Input::Leave;
            m_view->sendInput(in);
            break;
        }
        default:
            break;
        }
        return QWindow::event(e);
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        m_view->setFocus(Qt::MouseFocusReason);
        m_view->forwardMouse(vc::Input::Press, e, devicePixelRatio());
    }
    void mouseReleaseEvent(QMouseEvent *e) override { m_view->forwardMouse(vc::Input::Release, e, devicePixelRatio()); }
    void mouseDoubleClickEvent(QMouseEvent *e) override { m_view->forwardMouse(vc::Input::DoubleClick, e, devicePixelRatio()); }
    void mouseMoveEvent(QMouseEvent *e) override { m_view->forwardMouse(vc::Input::Move, e, devicePixelRatio()); }
    void wheelEvent(QWheelEvent *e) override { m_view->forwardWheel(e, devicePixelRatio()); }

private:
    SurfaceView *m_view;
};

// --- SurfaceView ------------------------------------------------------------------------------------

SurfaceView::SurfaceView(ViewChannelClient *client, QWidget *parent) : SurfaceView(client, parent, Options{}) {}

SurfaceView::SurfaceView(ViewChannelClient *client, QWidget *parent, const Options &options)
    : QWidget(parent), m_client(client), m_options(options), m_state(std::make_shared<State>())
{
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(64, 36);
    setAttribute(Qt::WA_OpaquePaintEvent);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_offscreen = options.forceOffscreen || QGuiApplication::platformName() == QLatin1String("offscreen")
               || QGuiApplication::platformName() == QLatin1String("minimal");
    if (options.initialSize.isValid())
        m_offscreenSize = options.initialSize;
    m_state->client = client;
    m_state->offscreen = m_offscreen;
    if (client && client->transport() == vc::Encoded) {
        // S6 (SV§9): the frames arrive encoded; a decode thread turns them into pictures.
        m_state->encoded = true;
        m_state->transport = vc::transportName(vc::Encoded);
        m_state->decoder = std::make_shared<DecodeLoop>(std::weak_ptr<State>(m_state));
    }
    if (!m_offscreen) {
        m_window = new SurfaceWindow(this);
        m_container = QWidget::createWindowContainer(m_window, this);
        m_container->setFocusPolicy(Qt::NoFocus);
        layout->addWidget(m_container);
    } else {
        setMouseTracking(true);
    }
    if (!client)
        return;
    std::weak_ptr<State> weak = m_state;
    QPointer<SurfaceView> self(this);
    m_id = client->addSurface([weak, self](const vc::Message &m) {
        auto st = weak.lock();
        if (!st) {
            vc::Message c = m;
            c.closeFds();
            return;
        }
        // Runs on the client's I/O thread; GUI work is posted.
        vc::Message msg = m;
        switch (msg.type) {
        case vc::Type::SurfaceCreated: {
            vc::SurfaceCreated c;
            c.decode(msg.payload);
            {
                QMutexLocker lock(&st->mutex);
                st->token = c.token;
                st->tokenCond.wakeAll();
                if (st->offscreen) {
                    for (int i = 0; i < (st->encoded ? framesAhead(true) : 1); ++i) {
                        vc::FrameRequest q;
                        q.seq = ++st->requestSeq;
                        st->client->send(vc::Type::FrameRequest, st->id, q.encode());
                        ++st->outstanding;
                    }
                    if (!st->encoded)
                        st->outstanding = 0; // the shared-buffer offscreen path counts nothing
                }
            }
            QMetaObject::invokeMethod(qApp, [self, token = c.token] {
                if (self)
                    emit self->tokenReady(token);
            }, Qt::QueuedConnection);
            return;
        }
        case vc::Type::SurfaceBuffers: {
            vc::SurfaceBuffers b;
            if (!b.decode(msg.payload)) {
                msg.closeFds();
                return;
            }
            QMutexLocker lock(&st->mutex);
            for (int fd : std::as_const(st->bufferFds))
                vc::closeShared(fd);
            st->transport = vc::transportName(msg.fds.size() == 1 && b.buffers.size() > 1 ? quint32(vc::Shm)
                                                   : b.tiling == 1000158000u ? quint32(vc::DmaBuf) : quint32(vc::VkOpaqueFd));
            QMetaObject::invokeMethod(qApp, [self] {
                if (self)
                    emit self->transportChanged();
            }, Qt::QueuedConnection);
            if (st->offscreen) {
                // Nothing to present: accepted, nothing imported.
                msg.closeFds();
                vc::BuffersAck a;
                a.generation = b.generation;
                st->client->send(vc::Type::BuffersAck, st->id, a.encode());
                return;
            }
            st->buffers = b;
            st->bufferFds = msg.fds;
            st->newBuffers = true;
            st->notify();
            return;
        }
        case vc::Type::FrameReady: {
            vc::FrameReady f;
            if (!f.decode(msg.payload))
                return;
            if (st->encoded) {
                // S6 (SV§9): decoded in order on the decode thread (never dropped: P-frames).
                std::shared_ptr<DecodeLoop> dec;
                {
                    QMutexLocker lock(&st->mutex);
                    dec = st->decoder;
                }
                if (dec)
                    dec->push(std::move(f));
                return;
            }
            QMutexLocker lock(&st->mutex);
            st->outstanding = std::max(0, st->outstanding - 1);
            if (st->offscreen) {
                // Nothing to present: released at once and the next frame requested, so
                // the renderer keeps the view current as it would on screen (tests).
                vc::FrameRelease r;
                r.generation = f.generation;
                r.buffer = f.buffer;
                st->client->send(vc::Type::FrameRelease, st->id, r.encode());
                vc::FrameRequest q;
                q.seq = ++st->requestSeq;
                st->client->send(vc::Type::FrameRequest, st->id, q.encode());
                ++st->presented;
                // The observer sees the arrival (offscreen: nothing is presented; S6 measurements).
                if (auto observer = st->observer) {
                    lock.unlock();
                    SurfaceView::Presented p;
                    p.presentNs = vc::monotonicNs();
                    p.frameNumber = f.frameNumber;
                    p.lastInputSeq = f.lastInputSeq;
                    p.renderCpuUs = f.renderCpuUs;
                    p.renderGpuUs = f.gpuUs;
                    p.content = QSize(int(f.contentWidth), int(f.contentHeight));
                    observer(p);
                }
                return;
            }
            st->ready.append(f);
            st->notify();
            return;
        }
        case vc::Type::GrabResult: {
            vc::GrabResult g;
            g.decode(msg.payload);
            QImage img;
            if (g.status == 0 && g.inlineCodec == quint32(videocodec::StreamCodec::Qoi)) {
                img = videocodec::qoiDecode(g.inlineData); // S6: inline over TCP
            } else if (g.status == 0 && msg.fds.size() == 1 && g.width && g.height) {
                const quint64 size = quint64(g.stride) * g.height;
                void *p = ::mmap(nullptr, size_t(size), PROT_READ, MAP_SHARED, msg.fds.first(), 0);
                if (p != MAP_FAILED) {
                    img = QImage(static_cast<const uchar *>(p), int(g.width), int(g.height), qsizetype(g.stride), QImage::Format_RGBA8888).copy();
                    ::munmap(p, size_t(size));
                }
            }
            if (img.isNull())
                qCWarning(lcSurfaceView) << "GRAB" << g.requestId << "failed: status" << g.status << g.width << "x" << g.height << "fds" << msg.fds.size();
            msg.closeFds();
            QMutexLocker lock(&st->mutex);
            st->grabResults.insert(g.requestId, img);
            st->grabCond.wakeAll();
            return;
        }
        case vc::Type::Status: {
            vc::StatusMsg s;
            s.decode(msg.payload);
            {
                QMutexLocker lock(&st->mutex);
                st->status = s.text;
            }
            QMetaObject::invokeMethod(qApp, [self, text = s.text] {
                if (self)
                    emit self->statusChanged(text);
            }, Qt::QueuedConnection);
            return;
        }
        case vc::Type::Cursor: {
            vc::CursorMsg c;
            c.decode(msg.payload);
            QMetaObject::invokeMethod(qApp, [self, shape = c.shape] {
                if (self && self->m_window)
                    self->m_window->setCursor(Qt::CursorShape(shape));
            }, Qt::QueuedConnection);
            return;
        }
        case vc::Type::PointerGrab: {
            vc::Reader r(msg.payload);
            const bool on = r.u8();
            QMetaObject::invokeMethod(qApp, [self, on] {
                if (self && self->m_window)
                    self->m_window->setMouseGrabEnabled(on);
            }, Qt::QueuedConnection);
            return;
        }
        default:
            msg.closeFds();
            return;
        }
    });
    m_state->id = m_id;
    vc::SurfaceCreate c;
    c.surface = m_id;
    const QSize px = devicePixels().isEmpty() ? QSize(64, 36) : devicePixels();
    c.width = quint32(px.width());
    c.height = quint32(px.height());
    c.devicePixelRatio = float(m_window ? m_window->devicePixelRatio() : devicePixelRatioF());
    c.flags = options.flags;
    m_sentSize = px;
    client->send(vc::Type::SurfaceCreate, m_id, c.encode());
}

SurfaceView::~SurfaceView()
{
    {
        // The decode thread first (it may wait for the state's mutex: released before the join).
        std::shared_ptr<DecodeLoop> dec;
        {
            QMutexLocker lock(&m_state->mutex);
            dec = std::move(m_state->decoder);
        }
        dec.reset();
    }
    m_loop.reset();
    // The window goes while this object is whole (its last events still reach us).
    delete m_container;
    m_container = nullptr;
    m_window = nullptr;
    if (m_client) {
        m_client->send(vc::Type::SurfaceDestroy, m_id, {});
        m_client->removeSurface(m_id);
    }
    QMutexLocker lock(&m_state->mutex);
    for (int fd : std::as_const(m_state->bufferFds))
        vc::closeShared(fd);
    m_state->bufferFds.clear();
}

void SurfaceView::startLoop()
{
    if (m_loop || !m_window || !m_client)
        return;
    m_loop = std::make_unique<PresentLoop>(m_window, m_state, m_options.vsync);
    m_loop->start();
}

QString SurfaceView::token() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->token;
}

bool SurfaceView::waitForToken(int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (token().isEmpty()) {
        if (t.elapsed() > timeoutMs)
            return false;
        QMutexLocker lock(&m_state->mutex);
        if (m_state->token.isEmpty())
            m_state->tokenCond.wait(&m_state->mutex, QDeadlineTimer(20));
    }
    return true;
}

QSize SurfaceView::devicePixels() const
{
    if (m_offscreen)
        return m_offscreenSize;
    if (m_window)
        return m_window->size() * m_window->devicePixelRatio();
    return size() * devicePixelRatioF();
}

void SurfaceView::setOffscreenSize(QSize s)
{
    m_offscreenSize = s;
    sendResize();
}

void SurfaceView::setPresentObserver(std::function<void(const Presented &)> observer)
{
    QMutexLocker lock(&m_state->mutex);
    m_state->observer = std::move(observer);
}

QString SurfaceView::statusText() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->status;
}

QString SurfaceView::transportName() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->transport;
}

QImage SurfaceView::lastDecoded() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->lastDecoded;
}

bool SurfaceView::isEncoded() const
{
    return m_state->encoded;
}

quint64 SurfaceView::presentedFrames() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->presented;
}

void SurfaceView::sendResize()
{
    // At most once per editor frame during a drag, with the latest size (SV§2.5):
    // the first change goes at once, the following ones within 8 ms are coalesced.
    auto send = [this] {
        const QSize px = devicePixels();
        if (px.isEmpty() || px == m_sentSize || !m_client)
            return false;
        m_sentSize = px;
        vc::SurfaceResize r;
        r.width = quint32(px.width());
        r.height = quint32(px.height());
        r.devicePixelRatio = float(m_window ? m_window->devicePixelRatio() : devicePixelRatioF());
        m_client->send(vc::Type::SurfaceResize, m_id, r.encode());
        emit surfaceResized(px);
        return true;
    };
    if (m_resizeQueued)
        return;
    const bool sent = send();
    m_resizeQueued = true;
    QTimer::singleShot(8, this, [this, send, sent] {
        m_resizeQueued = false;
        if (send() || sent)
            sendResize(); // keep the window open while the drag goes on
    });
}

void SurfaceView::setMonitorMode(int signal, bool unshaped)
{
    if (!m_client)
        return;
    vc::Writer w;
    w.u8(quint8(signal));
    w.u8(unshaped ? 1 : 0);
    m_client->send(vc::Type::SurfaceMode, m_id, w.data);
}

void SurfaceView::sendVisible()
{
    const bool visible = isVisible() && (m_offscreen || (m_window && m_window->isVisible() && m_window->isExposed()));
    if (visible == m_sentVisible || !m_client)
        return;
    m_sentVisible = visible;
    vc::Writer w;
    w.u8(visible ? 1 : 0);
    m_client->send(vc::Type::SurfaceVisible, m_id, w.data);
}

void SurfaceView::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    if (!m_offscreen)
        sendResize();
}

void SurfaceView::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    sendVisible();
}

void SurfaceView::hideEvent(QHideEvent *e)
{
    QWidget::hideEvent(e);
    sendVisible();
}

quint64 SurfaceView::sendInput(vc::Input in)
{
    {
        QMutexLocker lock(&m_state->mutex);
        in.seq = ++m_state->inputSeq;
    }
    in.timestampNs = vc::monotonicNs();
    if (m_client)
        m_client->send(vc::Type::Input, m_id, in.encode());
    return in.seq;
}

static quint32 modBits(Qt::KeyboardModifiers m)
{
    quint32 b = 0;
    if (m & Qt::ShiftModifier)
        b |= 1;
    if (m & Qt::ControlModifier)
        b |= 2;
    if (m & Qt::AltModifier)
        b |= 4;
    if (m & Qt::MetaModifier)
        b |= 8;
    if (m & Qt::KeypadModifier)
        b |= 16;
    return b;
}

void SurfaceView::forwardMouse(quint16 kind, QMouseEvent *e, qreal dpr)
{
    vc::Input in;
    in.kind = kind;
    in.x = float(e->position().x() * dpr);
    in.y = float(e->position().y() * dpr);
    in.buttons = quint32(e->buttons().toInt()) & 7;
    in.button = quint32(e->button()) & 7;
    in.modifiers = modBits(e->modifiers());
    sendInput(in);
    if (kind == vc::Input::Release && !e->buttons() && m_window)
        m_window->setMouseGrabEnabled(false); // SV§5.3: released on the button release
}

void SurfaceView::forwardWheel(QWheelEvent *e, qreal dpr)
{
    vc::Input in;
    in.kind = vc::Input::Wheel;
    in.x = float(e->position().x() * dpr);
    in.y = float(e->position().y() * dpr);
    in.buttons = quint32(e->buttons().toInt()) & 7;
    in.modifiers = modBits(e->modifiers());
    in.angleDeltaX = e->angleDelta().x();
    in.angleDeltaY = e->angleDelta().y();
    in.pixelDeltaX = float(e->pixelDelta().x());
    in.pixelDeltaY = float(e->pixelDelta().y());
    sendInput(in);
}

void SurfaceView::forwardKey(quint16 kind, QKeyEvent *e)
{
    vc::Input in;
    in.kind = kind;
    in.modifiers = modBits(e->modifiers());
    in.qtKey = quint32(e->key());
    in.nativeScanCode = e->nativeScanCode();
    in.nativeVirtualKey = e->nativeVirtualKey();
    in.autoRepeat = e->isAutoRepeat() ? 1 : 0;
    in.text = e->text();
    sendInput(in);
}

void SurfaceView::keyPressEvent(QKeyEvent *e)
{
    // The editor's application shortcuts saw the key first (NV§4.5); this one is the view's.
    forwardKey(vc::Input::KeyPress, e);
    e->accept();
}

void SurfaceView::keyReleaseEvent(QKeyEvent *e)
{
    forwardKey(vc::Input::KeyRelease, e);
    e->accept();
}

void SurfaceView::focusInEvent(QFocusEvent *e)
{
    QWidget::focusInEvent(e);
    vc::Input in;
    in.kind = vc::Input::FocusIn;
    sendInput(in);
    emit focusChanged(true);
}

void SurfaceView::focusOutEvent(QFocusEvent *e)
{
    QWidget::focusOutEvent(e);
    vc::Input in;
    in.kind = vc::Input::FocusOut;
    sendInput(in);
    emit focusChanged(false);
}

void SurfaceView::mousePressEvent(QMouseEvent *e)
{
    if (m_offscreen) {
        setFocus(Qt::MouseFocusReason);
        forwardMouse(vc::Input::Press, e, 1);
    }
}
void SurfaceView::mouseMoveEvent(QMouseEvent *e)
{
    if (m_offscreen)
        forwardMouse(vc::Input::Move, e, 1);
}
void SurfaceView::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_offscreen)
        forwardMouse(vc::Input::Release, e, 1);
}
void SurfaceView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (m_offscreen)
        forwardMouse(vc::Input::DoubleClick, e, 1);
}
void SurfaceView::wheelEvent(QWheelEvent *e)
{
    if (m_offscreen)
        forwardWheel(e, 1);
}

QImage SurfaceView::grabPresented(int timeoutMs)
{
    if (m_offscreen)
        return {};
    {
        QMutexLocker lock(&m_state->mutex);
        m_state->capture = true;
        m_state->capturedDone = false;
        m_state->notify();
    }
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        {
            QMutexLocker lock(&m_state->mutex);
            if (m_state->capturedDone) {
                m_state->capturedDone = false;
                return m_state->captured;
            }
            m_state->redrawRequested = true;
            m_state->notify();
            m_state->tokenCond.wait(&m_state->mutex, QDeadlineTimer(5));
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return {};
}

QImage SurfaceView::grabFrame(bool withOverlays, int timeoutMs, QSize sceneSize)
{
    if (!m_client)
        return {};
    if (!waitForToken(timeoutMs))
        return {};
    quint32 id;
    {
        QMutexLocker lock(&m_state->mutex);
        id = m_state->nextGrab++;
    }
    vc::GrabRequest g;
    g.requestId = id;
    g.flags = withOverlays ? 1 : 0;
    if (!withOverlays && !sceneSize.isEmpty()) {
        g.width = quint32(sceneSize.width());
        g.height = quint32(sceneSize.height());
    }
    if (!m_client->send(vc::Type::Grab, m_id, g.encode()))
        return {};
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        {
            QMutexLocker lock(&m_state->mutex);
            if (m_state->grabResults.contains(id))
                return m_state->grabResults.take(id);
            m_state->grabCond.wait(&m_state->mutex, QDeadlineTimer(5));
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return {};
}

} // namespace obc::viewclient
