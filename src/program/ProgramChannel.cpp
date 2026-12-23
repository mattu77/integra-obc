#include "ProgramChannel.h"

#include "render/LiveInputs.h"
#include "render/DmabufImage.h"
#include "render/RtDevice.h"
#include "render/RhiMetal.h"

#include "Realtime.h"

#include "native/ViewFeed.h"

#include <algorithm>
#include <QElapsedTimer>

#include <optional>
#include <QFile>
#include <QFloat16>
#include <QMutexLocker>
#include <QOffscreenSurface>
#include <QThread>
#if OBC_VULKAN
#include <QVulkanInstance>
#endif
#include <rhi/qrhi.h>

#include <cmath>
#include <cstring>
#include <ctime>
#include <deque>
#include <list>

namespace obc::program {

Q_LOGGING_CATEGORY(lcProgram, "obc.program")
Q_LOGGING_CATEGORY(lcClock, "obc.clock")

namespace {

QShader loadShader(const QString &name)
{
    QFile f(QStringLiteral(":/obcprogram/shaders/") + name + QStringLiteral(".qsb"));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

qint64 threadCpuNs()
{
    timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return qint64(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
    return 0;
}

struct ComposeUniforms {
    qint32 present[4];
    qint32 v4[4];
};

struct Nv12Uniforms {
    qint32 info[4]; // width, height, program rows bottom-up, signal (OutputRequest::Signal)
};

// The bytes of one NV12 frame (Y' plane + interleaved CbCr plane).
qsizetype nv12Bytes(QSize s)
{
    return qsizetype(s.width()) * s.height() * 3 / 2;
}

} // namespace

QString OutputStatus::stateName(State s)
{
    switch (s) {
    case State::Off:
        return QStringLiteral("Off");
    case State::Opening:
        return QStringLiteral("Opening");
    case State::Running:
        return QStringLiteral("Running");
    case State::Degraded:
        return QStringLiteral("Degraded");
    case State::Failed:
        return QStringLiteral("Failed");
    case State::Retrying:
        return QStringLiteral("Retrying");
    }
    return {};
}

// --- the render thread ---------------------------------------------------------------------

class ProgramChannel::RenderThread : public QThread
{
public:
    explicit RenderThread(ProgramChannel *ch) : m_ch(ch) {}

    bool waitReady(QString *error)
    {
        QMutexLocker lock(&m_mutex);
        while (!m_ready)
            m_readyCond.wait(&m_mutex);
        if (!m_ok && error)
            *error = m_error;
        return m_ok;
    }
    void requestStop()
    {
        QMutexLocker lock(&m_mutex);
        m_stop = true;
    }
    void post(std::function<void()> f)
    {
        QMutexLocker lock(&m_mutex);
        m_posted.push_back(std::move(f));
    }
    // Runs a function on the render thread and waits for it (output removal).
    bool postAndWait(std::function<void()> f, int timeoutMs = 2000)
    {
        if (QThread::currentThread() == this) {
            f();
            return true;
        }
        auto done = std::make_shared<std::atomic<bool>>(false);
        post([f = std::move(f), done] {
            f();
            *done = true;
        });
        QElapsedTimer t;
        t.start();
        while (!*done && isRunning() && t.elapsed() < timeoutMs)
            QThread::usleep(200);
        return *done;
    }

protected:
    void run() override;

public: // the channel's own state, touched by posted functions on this thread
    struct Slot {
        QRhiReadbackResult result;
        std::atomic<bool> busy{false};
        qint64 frame = 0, tickNs = 0;
    };
    struct OutputState {
        std::shared_ptr<Output> out;
        OutputRequest request;
        std::vector<std::shared_ptr<Slot>> ring;
        bool master = false;
        bool vetoed = false; // lost the clock (stall, refresh mismatch): not chosen again (OT§3.2)
        int hostBlocks = 0;  // consecutive hosted frames whose acquire / present blocked (> 1/4 period)
    };

    bool createRhi();
    bool createCompose();
    void releaseCompose();
    void runPosted();
    OutputState *chooseMaster();
    void demoteMaster(const QString &why, qint64 lastTick);
    void compose(QRhiCommandBuffer *cb, int slot);
    bool ensureNv12(int signal = 0);
    void releaseNv12();
    void convertNv12(QRhiCommandBuffer *cb, int slot, int signal);
    void requestReadbacks(QRhiCommandBuffer *cb, const ProgramFrameGpu &pf, int slot);
    void recordFrameTag(qint64 frame, quint64 transaction);

    ProgramChannel *m_ch;
    QMutex m_mutex;
    QWaitCondition m_readyCond;
    bool m_ready = false, m_ok = false, m_stop = false;
    QString m_error;
    std::deque<std::function<void()>> m_posted;

    std::shared_ptr<void> m_rtDevice; // the device of ray-traced reflections (render/RtDevice.h); released after the QRhi
    std::unique_ptr<QRhi> m_rhi;
    std::array<std::unique_ptr<LayerRenderer>, kLayers> m_layers;
    std::list<OutputState> m_outputs;
    // Read-back slots of removed outputs, kept until no frame in flight can still write them.
    std::list<std::pair<qint64, std::vector<std::shared_ptr<Slot>>>> m_graveyard;
    std::optional<VideoFormat> m_reformat; // set by ProgramChannel::setFormat, taken at the loop's top
    qint64 m_frame = 0;
    OutputState *m_master = nullptr;
    // OO§7.5: the output whose time base the ticks follow (never dereferenced: compared only).
    const Output *m_reference = nullptr;
    qint64 m_referenceTickNs = 0;
    int m_masterStalls = 0;

    // Compose resources.
    std::array<QRhiTexture *, 2> m_program{};
    std::array<QRhiTextureRenderTarget *, 2> m_programRt{};
    QRhiRenderPassDescriptor *m_programRp = nullptr;
    QRhiTexture *m_dummy = nullptr;
    QRhiSampler *m_sampler = nullptr;
    QRhiBuffer *m_ubuf = nullptr;
    QRhiShaderResourceBindings *m_srb = nullptr;
    QRhiGraphicsPipeline *m_pipeline = nullptr;
    std::array<QRhiTexture *, kLayers> m_bound{};
    int m_lastSlot = 0;
    bool m_composedOnce = false;

    // The NV12 conversion (OO§5.3), shared by every NV12 output: one pass per
    // frame into an RGBA8 texture of (W/4) × (3H/2) whose bytes are the NV12
    // frame; created when the first NV12 output is added.
    // … and one such target set per signal (fill, key, unshaped fill: OO§5.6), each created
    // when its first output is added.
    struct Nv12Set {
        std::array<QRhiTexture *, 2> tex{};
        std::array<QRhiTextureRenderTarget *, 2> rt{};
        std::array<QRhiShaderResourceBindings *, 2> srb{};
        QRhiBuffer *ubuf = nullptr;
        bool ready = false, failed = false;
    };
    std::array<Nv12Set, 3> m_nv12Sets;
    QRhiRenderPassDescriptor *m_nv12Rp = nullptr;
    QRhiGraphicsPipeline *m_nv12Pipeline = nullptr;
};

bool ProgramChannel::RenderThread::createRhi()
{
    const QString want = (m_ch->m_settings.backend.isEmpty() ? qEnvironmentVariable("OBC_RHI") : m_ch->m_settings.backend).toLower();
    const bool gl = want == QLatin1String("gl") || want == QLatin1String("opengl");
#if OBC_VULKAN
    if (!gl && m_ch->m_vulkan) {
        QRhiVulkanInitParams params;
        params.inst = m_ch->m_vulkan;
        params.deviceExtensions = render::dmabufImportDeviceExtensions(); // display outputs draw into scan-out buffers (OO§7.6)
        m_rhi.reset(render::createVulkanRhi(&params, QRhi::EnableTimestamps, &m_rtDevice));
        if (m_rhi) {
            QMutexLocker lock(&m_ch->m_infoMutex);
            m_ch->m_backendName = QStringLiteral("Vulkan");
            m_ch->m_deviceName = QString::fromUtf8(m_rhi->driverInfo().deviceName);
            m_ch->m_rayTracing = render::rtReflectionsEnabled(m_rhi.get());
            return true;
        }
        // A Vulkan loader without a usable device (a driver whose Vulkan part is missing or
        // broken, a filtered device list): OpenGL instead of no picture at all.
        qCWarning(lcProgram, "Vulkan has no usable device here: the program is drawn with OpenGL");
    }
#endif
    if (m_ch->m_metal) {
        m_rhi.reset(render::createMetalRhi(QRhi::EnableTimestamps));
        if (m_rhi) {
            QMutexLocker lock(&m_ch->m_infoMutex);
            m_ch->m_backendName = QStringLiteral("Metal");
            m_ch->m_deviceName = QString::fromUtf8(m_rhi->driverInfo().deviceName);
        }
        return bool(m_rhi);
    }
    if (!m_ch->m_fallbackSurface)
        return false;
    QRhiGles2InitParams params;
    QSurfaceFormat core = QSurfaceFormat::defaultFormat();
    core.setVersion(4, 3);
    core.setProfile(QSurfaceFormat::CoreProfile);
    params.format = core;
    params.fallbackSurface = m_ch->m_fallbackSurface.get();
    m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params, QRhi::EnableTimestamps));
    if (m_rhi) {
        QMutexLocker lock(&m_ch->m_infoMutex);
        m_ch->m_backendName = QStringLiteral("OpenGL");
        m_ch->m_deviceName = QString::fromUtf8(m_rhi->driverInfo().deviceName);
    }
    return bool(m_rhi);
}

bool ProgramChannel::RenderThread::createCompose()
{
    QRhi *rhi = m_rhi.get();
    const QSize size = m_ch->m_settings.format.size;
    for (int i = 0; i < 2; ++i) {
        m_program[size_t(i)] = rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
        if (!m_program[size_t(i)]->create())
            return false;
        m_programRt[size_t(i)] = rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(m_program[size_t(i)])));
        if (!m_programRp)
            m_programRp = m_programRt[size_t(i)]->newCompatibleRenderPassDescriptor();
        m_programRt[size_t(i)]->setRenderPassDescriptor(m_programRp);
        if (!m_programRt[size_t(i)]->create())
            return false;
    }
    m_dummy = rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1));
    if (!m_dummy->create())
        return false;
    m_sampler = rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                QRhiSampler::ClampToEdge);
    m_sampler->create();
    m_ubuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(ComposeUniforms));
    m_ubuf->create();
    m_bound = {m_dummy, m_dummy, m_dummy};
    m_srb = rhi->newShaderResourceBindings();
    const auto fs = QRhiShaderResourceBinding::FragmentStage;
    m_srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fs, m_ubuf),
                        QRhiShaderResourceBinding::sampledTexture(1, fs, m_dummy, m_sampler),
                        QRhiShaderResourceBinding::sampledTexture(2, fs, m_dummy, m_sampler),
                        QRhiShaderResourceBinding::sampledTexture(3, fs, m_dummy, m_sampler)});
    if (!m_srb->create())
        return false;
    const QShader vs = loadShader(QStringLiteral("compose.vert")), ps = loadShader(QStringLiteral("compose.frag"));
    if (!vs.isValid() || !ps.isValid()) {
        m_error = QStringLiteral("compose shaders missing from the resources");
        return false;
    }
    m_pipeline = rhi->newGraphicsPipeline();
    m_pipeline->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, ps}});
    m_pipeline->setVertexInputLayout({});
    m_pipeline->setShaderResourceBindings(m_srb);
    m_pipeline->setRenderPassDescriptor(m_programRp);
    return m_pipeline->create();
}

void ProgramChannel::RenderThread::releaseCompose()
{
    delete m_pipeline;
    delete m_srb;
    delete m_ubuf;
    delete m_sampler;
    delete m_dummy;
    for (int i = 0; i < 2; ++i) {
        delete m_programRt[size_t(i)];
        delete m_program[size_t(i)];
    }
    delete m_programRp;
    m_pipeline = nullptr;
    m_srb = nullptr;
    m_ubuf = nullptr;
    m_sampler = nullptr;
    m_dummy = nullptr;
    m_programRt = {};
    m_program = {};
    m_programRp = nullptr;
}

bool ProgramChannel::RenderThread::ensureNv12(int signal)
{
    Nv12Set &n = m_nv12Sets[size_t(std::clamp(signal, 0, 2))];
    if (n.ready)
        return true;
    if (n.failed)
        return false;
    n.failed = true;
    QRhi *rhi = m_rhi.get();
    const QSize size = m_ch->m_settings.format.size;
    if (size.width() % 4 || size.height() % 2) {
        qCWarning(lcProgram).noquote() << "NV12 conversion needs a width divisible by 4 and an even height; format" << size;
        return false;
    }
    const QSize tex(size.width() / 4, size.height() * 3 / 2);
    n.ubuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Nv12Uniforms));
    if (!n.ubuf->create())
        return false;
    for (int i = 0; i < 2; ++i) {
        n.tex[size_t(i)] = rhi->newTexture(QRhiTexture::RGBA8, tex, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
        if (!n.tex[size_t(i)]->create())
            return false;
        n.rt[size_t(i)] = rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(n.tex[size_t(i)])));
        if (!m_nv12Rp)
            m_nv12Rp = n.rt[size_t(i)]->newCompatibleRenderPassDescriptor();
        n.rt[size_t(i)]->setRenderPassDescriptor(m_nv12Rp);
        if (!n.rt[size_t(i)]->create())
            return false;
        // One SRB per program slot (the program textures alternate).
        n.srb[size_t(i)] = rhi->newShaderResourceBindings();
        const auto fs = QRhiShaderResourceBinding::FragmentStage;
        n.srb[size_t(i)]->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fs, n.ubuf),
                                       QRhiShaderResourceBinding::sampledTexture(1, fs, m_program[size_t(i)], m_sampler)});
        if (!n.srb[size_t(i)]->create())
            return false;
    }
    if (!m_nv12Pipeline) {
        const QShader vs = loadShader(QStringLiteral("compose.vert")), ps = loadShader(QStringLiteral("nv12.frag"));
        if (!vs.isValid() || !ps.isValid())
            return false;
        auto *pipeline = rhi->newGraphicsPipeline();
        pipeline->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, ps}});
        pipeline->setVertexInputLayout({});
        pipeline->setShaderResourceBindings(n.srb[0]);
        pipeline->setRenderPassDescriptor(m_nv12Rp);
        if (!pipeline->create()) {
            delete pipeline;
            return false;
        }
        m_nv12Pipeline = pipeline;
    }
    n.ready = true;
    n.failed = false;
    return true;
}

void ProgramChannel::RenderThread::releaseNv12()
{
    delete m_nv12Pipeline;
    m_nv12Pipeline = nullptr;
    for (Nv12Set &n : m_nv12Sets) {
        for (int i = 0; i < 2; ++i) {
            delete n.srb[size_t(i)];
            delete n.rt[size_t(i)];
            delete n.tex[size_t(i)];
        }
        delete n.ubuf;
        n = {};
    }
    delete m_nv12Rp;
    m_nv12Rp = nullptr;
}

void ProgramChannel::RenderThread::convertNv12(QRhiCommandBuffer *cb, int slot, int signal)
{
    Nv12Set &n = m_nv12Sets[size_t(signal)];
    const QSize size = m_ch->m_settings.format.size;
    QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
    Nv12Uniforms nu{{size.width(), size.height(), m_rhi->isYUpInFramebuffer() ? 1 : 0, signal}};
    u->updateDynamicBuffer(n.ubuf, 0, sizeof nu, &nu);
    const QSize tex = n.tex[size_t(slot)]->pixelSize();
    cb->beginPass(n.rt[size_t(slot)], Qt::black, {1.0f, 0}, u);
    cb->setGraphicsPipeline(m_nv12Pipeline);
    cb->setViewport(QRhiViewport(0, 0, float(tex.width()), float(tex.height())));
    cb->setShaderResources(n.srb[size_t(slot)]);
    cb->draw(3);
    cb->endPass();
}

void ProgramChannel::RenderThread::runPosted()
{
    std::deque<std::function<void()>> todo;
    {
        QMutexLocker lock(&m_mutex);
        todo.swap(m_posted);
    }
    for (auto &f : todo)
        f();
}

void ProgramChannel::RenderThread::compose(QRhiCommandBuffer *cb, int slot)
{
    QRhi *rhi = m_rhi.get();
    QRhiResourceUpdateBatch *u = rhi->nextResourceUpdateBatch();
    ComposeUniforms cu{};
    std::array<QRhiTexture *, kLayers> tex{};
    for (int i = 0; i < kLayers; ++i) {
        LayerRenderer *l = m_layers[size_t(i)].get();
        QRhiTexture *t = l && m_ch->m_layerActive[size_t(i)] ? l->texture() : nullptr;
        tex[size_t(i)] = t ? t : m_dummy;
        cu.present[i] = t ? 1 : 0;
        cu.v4[i] = t && l->isV4() ? 1 : 0;
    }
    if (tex != m_bound) {
        // A new set of layer targets: a new SRB (the old one is released once
        // no frame in flight uses it).
        m_bound = tex;
        auto *srb = rhi->newShaderResourceBindings();
        const auto fs = QRhiShaderResourceBinding::FragmentStage;
        srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fs, m_ubuf),
                          QRhiShaderResourceBinding::sampledTexture(1, fs, tex[0], m_sampler),
                          QRhiShaderResourceBinding::sampledTexture(2, fs, tex[1], m_sampler),
                          QRhiShaderResourceBinding::sampledTexture(3, fs, tex[2], m_sampler)});
        srb->create();
        delete m_srb;
        m_srb = srb;
    }
    u->updateDynamicBuffer(m_ubuf, 0, sizeof cu, &cu);
    const QSize size = m_ch->m_settings.format.size;
    cb->beginPass(m_programRt[size_t(slot)], Qt::black, {1.0f, 0}, u);
    cb->setGraphicsPipeline(m_pipeline);
    cb->setViewport(QRhiViewport(0, 0, float(size.width()), float(size.height())));
    cb->setShaderResources(m_srb);
    cb->draw(3);
    cb->endPass();
}

void ProgramChannel::RenderThread::requestReadbacks(QRhiCommandBuffer *cb, const ProgramFrameGpu &pf, int slot)
{
    using Pixel = OutputRequest::Pixel;
    auto freeSlot = [](OutputState &st) -> std::shared_ptr<Slot> {
        const int ringSize = std::max(2, st.request.ringSize);
        while (int(st.ring.size()) < ringSize)
            st.ring.push_back(std::make_shared<Slot>());
        for (const auto &s : st.ring)
            if (!s->busy)
                return s;
        return {};
    };
    QRhiResourceUpdateBatch *u = nullptr;
    std::array<bool, 3> nv12Done{};
    // Every RGBA8 output of a frame gets the same read-back (two display outputs, fill and
    // key, would otherwise each copy the whole picture off the card): the first one's slot
    // holds it, the others are added to its list of receivers.
    std::shared_ptr<std::vector<std::weak_ptr<Output>>> rgbaReceivers;
    for (OutputState &st : m_outputs) {
        st.request = st.out->request(pf.format);
        if (!st.request.readback || (st.request.pixel != Pixel::RGBA8 && st.request.pixel != Pixel::NV12))
            continue; // RGBA8 (capture) and NV12 (streams); other layouts come with their outputs (O3, O6)
        if (!st.out->active())
            continue;
        const bool nv12 = st.request.pixel == Pixel::NV12;
        const int signal = nv12 ? std::clamp(int(st.request.signal), 0, 2) : 0;
        if (nv12 && !ensureNv12(signal))
            continue;
        if (!nv12 && rgbaReceivers) {
            rgbaReceivers->push_back(st.out);
            continue;
        }
        std::shared_ptr<Slot> free = freeSlot(st);
        if (!free) {
            st.out->skipped(pf.programFrame); // the output skips this frame (its framesDropped, OO§1.3)
            continue;
        }
        auto receivers = std::make_shared<std::vector<std::weak_ptr<Output>>>();
        receivers->push_back(st.out);
        if (!nv12)
            rgbaReceivers = receivers;
        if (nv12 && !nv12Done[size_t(signal)]) {
            // One conversion pass per frame and signal for every NV12 output (OO§1.2).
            if (u) {
                cb->resourceUpdate(u);
                u = nullptr;
            }
            convertNv12(cb, slot, signal);
            nv12Done[size_t(signal)] = true;
        }
        free->busy = true;
        free->frame = pf.programFrame;
        free->tickNs = pf.tickNs;
        const VideoFormat fmt = pf.format;
        const bool yUp = pf.yUp;
        Slot *raw = free.get();
        std::weak_ptr<Slot> weakSlot = free;
        free->result.completed = [receivers, weakSlot, raw, fmt, yUp, nv12] {
            const std::shared_ptr<Slot> s = weakSlot.lock();
            if (!s)
                return;
            std::vector<std::shared_ptr<Output>> outs;
            for (const std::weak_ptr<Output> &w : *receivers)
                if (std::shared_ptr<Output> o = w.lock())
                    outs.push_back(std::move(o));
            if (outs.empty() || raw->result.data.isEmpty()) {
                s->busy = false;
                return;
            }
            auto f = std::make_shared<OutputFrame>();
            f->programFrame = s->frame;
            f->tickNs = s->tickNs;
            f->rate = fmt.clockRate;
            f->interlaced = false;
            const uchar *data = reinterpret_cast<const uchar *>(s->result.data.constData());
            if (nv12) {
                // Top-down NV12 (nv12.frag): Y' plane, then the CbCr plane.
                f->size = fmt.size;
                f->pixel = OutputRequest::Pixel::NV12;
                if (s->result.data.size() < nv12Bytes(fmt.size)) {
                    s->busy = false;
                    return;
                }
                f->planes[0] = data;
                f->planes[1] = data + qsizetype(fmt.size.width()) * fmt.size.height();
                f->strides[0] = f->strides[1] = fmt.size.width();
                f->bottomUp = false;
            } else {
                f->size = s->result.pixelSize;
                f->pixel = OutputRequest::Pixel::RGBA8;
                f->planes[0] = data;
                f->strides[0] = f->size.width() * 4;
                f->bottomUp = yUp;
            }
            f->hold = std::shared_ptr<void>(s.get(), [s](void *) { s->busy = false; });
            const std::shared_ptr<const OutputFrame> shared = std::move(f);
            for (const std::shared_ptr<Output> &o : outs)
                o->deliver(shared);
        };
        if (!u)
            u = m_rhi->nextResourceUpdateBatch();
        u->readBackTexture(QRhiReadbackDescription(nv12 ? m_nv12Sets[size_t(signal)].tex[size_t(slot)] : pf.program), &free->result);
    }
    if (u)
        cb->resourceUpdate(u);
}

void ProgramChannel::RenderThread::recordFrameTag(qint64 frame, quint64 transaction)
{
    QMutexLocker lock(&m_ch->m_tagMutex);
    m_ch->m_tags[size_t(m_ch->m_tagCount % m_ch->m_tags.size())] = {frame, transaction};
    ++m_ch->m_tagCount;
}

ProgramChannel::RenderThread::OutputState *ProgramChannel::RenderThread::chooseMaster()
{
    const ProgramSettings &s = m_ch->m_settings;
    if (s.clock == ProgramSettings::Clock::Internal)
        return nullptr;
    const double rate = s.format.clockRate.toDouble();
    OutputState *pick = nullptr;
    int candidates = 0;
    for (OutputState &st : m_outputs) {
        if (st.out->clocking() != Clocking::ProvidesClock || !st.out->canBeClockMaster() || st.vetoed)
            continue;
        if (s.clock == ProgramSettings::Clock::Window) {
            if (st.out->id() == s.clockWindow)
                return &st;
            continue;
        }
        // auto (OT§3.2): exactly one candidate whose refresh is within 0.05 % of the program rate.
        const double f = st.out->refreshHz();
        if (f <= 0 || std::fabs(f - rate) / rate > 0.0005)
            continue;
        ++candidates;
        pick = &st;
    }
    return candidates == 1 ? pick : nullptr;
}

void ProgramChannel::RenderThread::demoteMaster(const QString &why, qint64 lastTick)
{
    Q_UNUSED(lastTick);
    if (!m_master)
        return;
    qCWarning(lcClock).noquote() << "window" << m_master->out->id() << "is no longer the clock master:" << why
                                 << "- internal clock from tick" << lastTick + 1;
    m_master->out->setClockMaster(false);
    m_master->master = false;
    if (why != QLatin1String("configuration"))
        m_master->vetoed = true;
    m_master = nullptr;
}

void ProgramChannel::RenderThread::run()
{
    ProgramChannel *ch = m_ch;
    const ProgramSettings &settings = ch->m_settings;
    QString role;
    if (settings.realtime) {
        role = applyThreadRole(ThreadRole::Render);
        const QString pin = pinToGpuNode();
        if (!pin.isEmpty())
            role += QStringLiteral(", ") + pin;
    }
    bool ok = createRhi();
    if (!ok)
        m_error = QStringLiteral("no usable GPU: cannot create a QRhi (Vulkan or OpenGL)");
    if (ok) {
        ok = createCompose();
        if (!ok && m_error.isEmpty())
            m_error = QStringLiteral("cannot create the compose pass");
    }
    if (ok && settings.format.size.width() > m_rhi->resourceLimit(QRhi::TextureSizeMax)) {
        ok = false;
        m_error = QStringLiteral("the format exceeds the GPU's texture size");
    }
    {
        QMutexLocker lock(&m_mutex);
        m_ok = ok;
        m_ready = true;
        m_readyCond.wakeAll();
    }
    if (!ok) {
        releaseCompose();
        m_rhi.reset();
        m_rtDevice.reset();
        return;
    }
    if (!role.isEmpty())
        qCInfo(lcProgram).noquote() << "render thread:" << role;
    {
        QMutexLocker lock(&ch->m_infoMutex);
        ch->m_clockSource = QStringLiteral("internal");
    }

    LayerRenderer::Options lo;
    lo.samples = settings.samples;
    lo.warmupBudget = settings.warmupBudget;
    lo.readyTimeoutNs = qint64(settings.readyTimeoutMs) * 1'000'000;
    lo.periodNs = settings.format.periodNs();
    lo.evaluateAhead = settings.evaluateAhead;

    const VideoFormat &fmt = settings.format;
    InternalClock clock(fmt.clockRate);
    PllClock pll(fmt.clockRate);
    qint64 period = fmt.periodNs();
    clock.start(0);
    qint64 lastTick = -1;
    qint64 lastComplete = 0;
    qint64 tailNs = 0; // the last frame's time from the layers' end to completion (LayerRenderer::setTailEstimate)
    QRhi *rhi = m_rhi.get();

    while (true) {
        {
            QMutexLocker lock(&m_mutex);
            if (m_stop)
                break;
        }
        runPosted();
        if (m_reformat) {
            // A new program format (OO§2.2): the device, the layers' scenes and
            // the tick count stay; the program targets, the NV12 pass and the
            // clock follow the new size and rate. Outputs were removed first.
            rhi->finish();
            m_graveyard.clear();
            if (m_master)
                demoteMaster(QStringLiteral("format change"), lastTick);
            {
                QMutexLocker lock(&ch->m_infoMutex);
                ch->m_settings.format = *m_reformat;
            }
            m_reformat.reset();
            releaseNv12();
            releaseCompose();
            if (!createCompose())
                qCCritical(lcProgram).noquote() << "format change: cannot create the compose pass" << m_error;
            period = fmt.periodNs();
            lo.periodNs = period;
            for (auto &layer : m_layers)
                if (layer)
                    layer->reformat(period);
            clock = InternalClock(fmt.clockRate);
            pll = PllClock(fmt.clockRate);
            clock.continueFrom(lastTick, monotonicNs());
            {
                QMutexLocker lock(&ch->m_infoMutex);
                ch->m_clockSource = QStringLiteral("internal");
            }
            qCInfo(lcProgram).noquote() << "program format" << fmt.id << fmt.size.width() << "x" << fmt.size.height() << "at"
                                        << fmt.clockRate.toString() << "ticks/s";
        }
        const qint64 cpu0 = threadCpuNs();

        // The master clock (OT§3.2).
        OutputState *want = chooseMaster();
        if (want != m_master) {
            if (m_master)
                demoteMaster(QStringLiteral("configuration"), lastTick);
            if (want) {
                m_master = want;
                m_master->master = true;
                m_master->out->setClockMaster(true);
                pll.reset(lastTick, monotonicNs());
                m_masterStalls = 0;
                qCInfo(lcClock).noquote() << "clock master: window" << want->out->id();
            } else {
                clock.continueFrom(lastTick, monotonicNs());
            }
            QMutexLocker lock(&ch->m_infoMutex);
            ch->m_clockSource = m_master ? QStringLiteral("window:") + m_master->out->id() : QStringLiteral("internal");
        }

        TickRecord rec;
        QRhiCommandBuffer *cb = nullptr;
        QRhiSwapChain *masterSc = nullptr;
        OutputState *host = nullptr; // the window whose frame carries the program frame
        QRhiSwapChain *hostSc = nullptr;
        if (m_master) {
            masterSc = m_master->out->swapChain();
            if (!masterSc) {
                demoteMaster(QStringLiteral("window not presentable"), lastTick);
                clock.continueFrom(lastTick, monotonicNs());
                continue;
            }
            const qint64 b0 = monotonicNs();
            const QRhi::FrameOpResult r = rhi->beginFrame(masterSc);
            const qint64 now = monotonicNs();
            m_master->out->frameOpResult(int(r));
            if (r != QRhi::FrameOpSuccess) {
                if (r != QRhi::FrameOpSwapChainOutOfDate)
                    demoteMaster(QStringLiteral("swapchain error"), lastTick);
                clock.continueFrom(lastTick, monotonicNs());
                continue;
            }
            qint64 k = 0, skipped = 0;
            rec.tickNs = pll.onFrame(now, &k, &skipped);
            rec.tick = k;
            rec.skipped = int(skipped);
            rec.wakeNs = now;
            cb = masterSc->currentFrameCommandBuffer();
            host = m_master;
            hostSc = masterSc;
            // A master whose vblank wait stalls (an occluded Wayland window
            // withholds frame callbacks) loses the clock (OO§3).
            m_masterStalls = now - b0 > 3 * period ? m_masterStalls + 1 : 0;
            if (pll.samples() == 180 && settings.clock == ProgramSettings::Clock::Auto) {
                const double hz = pll.measuredHz();
                qCInfo(lcClock).noquote() << "window" << m_master->out->id() << "measured refresh" << QString::number(hz, 'f', 4) << "Hz";
                if (std::fabs(hz - fmt.clockRate.toDouble()) / fmt.clockRate.toDouble() > 0.001)
                    m_masterStalls = 1000; // the measured refresh disagrees: re-evaluate (OT§3.2)
            }
        } else {
            // OO§7.5: an output with its own time base (a leased display) paces the ticks:
            // the next point of its grid, at least half a period after the last tick.
            qint64 anchor = 0;
            double refPeriod = 0;
            OutputState *ref = nullptr;
            if (settings.clock != ProgramSettings::Clock::Internal)
                for (OutputState &st : m_outputs)
                    if (!ref && st.out->clocking() == Clocking::Paced && (settings.clock == ProgramSettings::Clock::Auto || st.out->id() == settings.clockWindow)
                        && st.out->clockReference(&anchor, &refPeriod) && refPeriod > 0 && std::fabs(refPeriod - double(period)) / double(period) < 0.002)
                        ref = &st;
            if (ref) {
                qint64 now = monotonicNs();
                if (m_reference != ref->out.get()) {
                    m_reference = ref->out.get();
                    m_referenceTickNs = now - qint64(refPeriod / 2);
                    qCInfo(lcClock).noquote() << "clock reference: output" << ref->out->id();
                    QMutexLocker lock(&ch->m_infoMutex);
                    ch->m_clockSource = QStringLiteral("display:") + ref->out->id();
                }
                const qint64 earliest = std::max(now, m_referenceTickNs + qint64(refPeriod / 2));
                const qint64 tk = anchor + qint64(std::ceil(double(earliest - anchor) / refPeriod) * refPeriod);
                const qint64 steps = std::max<qint64>(1, std::llround(double(tk - m_referenceTickNs) / refPeriod));
                if (tk - now > 300'000)
                    sleepUntilNs(tk - 300'000);
                while ((now = monotonicNs()) < tk) {
                    // spin (OT§2.2)
                }
                rec.tick = lastTick + steps;
                rec.tickNs = tk;
                rec.wakeNs = now;
                rec.skipped = int(steps - 1);
                m_referenceTickNs = tk;
            } else {
                if (m_reference) {
                    // The reference went away (the display returned to the desktop): the internal
                    // clock continues the count without a jump.
                    m_reference = nullptr;
                    clock.continueFrom(lastTick, monotonicNs());
                    qCInfo(lcClock).noquote() << "clock reference lost: internal clock";
                    QMutexLocker lock(&ch->m_infoMutex);
                    ch->m_clockSource = QStringLiteral("internal");
                }
                const InternalClock::Tick t = clock.next();
                rec.tick = t.tick;
                rec.tickNs = t.tickNs;
                rec.wakeNs = t.wakeNs;
                rec.skipped = int(t.skipped);
            }
            // With hostInWindow the frame is recorded in the first presentable
            // window's swapchain frame, so that the GPU work overlaps the next
            // frame's recording. A window whose "no vsync" swapchain blocks in
            // acquire / present (NVIDIA under a virtual KWin) stops hosting.
            // Otherwise an offscreen frame (QRhi completes those synchronously)
            // and the windows present after it.
            for (OutputState &st : m_outputs) {
                if (!settings.hostInWindow || !st.out->presents() || st.hostBlocks >= 30)
                    continue;
                QRhiSwapChain *sc = st.out->swapChain();
                if (!sc)
                    continue;
                const qint64 b0 = monotonicNs();
                const QRhi::FrameOpResult r = rhi->beginFrame(sc);
                rec.presentWaitNs = monotonicNs() - b0;
                st.out->frameOpResult(int(r));
                if (r == QRhi::FrameOpSuccess && rec.presentWaitNs > period / 4)
                    ++st.hostBlocks; // counted again after endFrame
                if (r != QRhi::FrameOpSuccess)
                    continue;
                host = &st;
                hostSc = sc;
                cb = sc->currentFrameCommandBuffer();
                break;
            }
            if (!host && rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
                continue;
        }
        const qint64 k = rec.tick;
        ch->m_dropped += quint64(rec.skipped);

        // The logic of this tick (OT§3.3): at most until T_k + 2 ms.
        if (ch->m_logicActive && ch->m_logicDone.load() < k) {
            const qint64 deadline = rec.tickNs + qint64(settings.logicWaitUs) * 1000;
            while (ch->m_logicDone.load() < k && monotonicNs() < deadline)
                QThread::usleep(50);
            rec.logicLate = ch->m_logicDone.load() < k;
        }

        // The journal take (OT§3.3, §5): every committed transaction, all three
        // layers at once; never blocks (a publish in progress lands next frame).
        std::array<QList<native::ViewDelta>, kLayers> deltas;
        if (ch->m_journal.tryLock()) {
            for (int i = 0; i < kLayers; ++i)
                deltas[size_t(i)] = ch->m_feeds[size_t(i)]->take();
            rec.transaction = ch->m_transaction.load();
            ch->m_journal.unlock();
        } else {
            rec.journalBusy = true;
            QMutexLocker lock(&ch->m_tagMutex);
            rec.transaction = ch->m_tagCount ? ch->m_tags[size_t((ch->m_tagCount - 1) % ch->m_tags.size())].transaction : 0;
        }
        rec.takeNs = monotonicNs();
        if (ch->m_tickHandler)
            ch->m_tickHandler(k + 1, rec.tickNs + period);
        // The clip players step their transport once per program tick (clip-channels.md CL§5.1).
        render::live::programTick(k, rec.tickNs, fmt.clockRate.toDouble());

        // Layers. On demand, only while an output takes the frames (setRenderOnDemand).
        const bool watched = !ch->m_onDemand || std::any_of(m_outputs.cbegin(), m_outputs.cend(), [](const OutputState &st) { return st.out->active(); });
        const bool update = ch->m_update && watched;
        for (int i = 0; i < kLayers; ++i) {
            auto &layer = m_layers[size_t(i)];
            if (!layer && !deltas[size_t(i)].isEmpty()) {
                LayerRenderer::Options layerOptions = lo;
                layerOptions.imageChannels = i == 1; // the main layer (IC§4.8: none in front / back layer scenes)
                layer = std::make_unique<LayerRenderer>(rhi, &ch->m_cache, layerOptions);
                if (!layer->isValid())
                    qCCritical(lcProgram).noquote() << "layer renderer:" << layer->error();
            }
            if (!layer)
                continue;
            layer->apply(std::move(deltas[size_t(i)]));
            layer->setTailEstimate(tailNs);
            if (!update)
                continue;
            LayerFrameStats ls;
            if (!layer->frame(cb, fmt.size, rec.tickNs, &ls))
                qCCritical(lcProgram).noquote() << "layer" << i << ":" << layer->error();
            rec.layersRendered += ls.scenePass ? 1 : 0;
            rec.adopted += ls.adopted ? 1 : 0;
            static const bool trace = qEnvironmentVariableIntValue("OBC_PROGRAM_TRACE") != 0;
            if (trace && (ls.applyMs + ls.evalMs + ls.recordMs > 8 || (rec.tick % 120) == 0))
                qCInfo(lcProgram, "frame %lld layer %d: apply %.2f eval %.2f record %.2f ms%s ahead %d/%d", static_cast<long long>(rec.tick), i,
                       ls.applyMs, ls.evalMs, ls.recordMs, ls.warming ? " (warming)" : "", int(ls.hadAhead), int(ls.early));
        }
        rec.evalEndNs = monotonicNs();

        // The program frame.
        int slot = m_lastSlot;
        if (update || !m_composedOnce) {
            slot = int(k & 1);
            compose(cb, slot);
            m_lastSlot = slot;
            m_composedOnce = true;
        }
        ProgramFrameGpu pf;
        pf.program = m_program[size_t(slot)];
        pf.programFrame = k;
        pf.tickNs = rec.tickNs;
        pf.fieldOdd = fmt.interlaced && (k & 1);
        pf.format = fmt;
        pf.yUp = rhi->isYUpInFramebuffer();
        for (OutputState &st : m_outputs)
            if (!st.out->presents())
                st.out->record(cb, pf); // conversion passes (O3/O4)
        requestReadbacks(cb, pf, slot);
        if (host)
            host->out->record(cb, pf);
        rec.recordEndNs = monotonicNs();
        if (host && host != m_master && settings.presentPhase > 0) {
            // Fixed-phase presentation: the frame leaves at T_k + phase · P
            // whatever this frame's work took, so outputs get frames at the
            // program cadence (a clock wait, OT§2.2).
            const qint64 at = rec.tickNs + qint64(settings.presentPhase * double(period));
            if (monotonicNs() < at) {
                if (at - monotonicNs() > 300'000)
                    sleepUntilNs(at - 300'000);
                while (monotonicNs() < at) {
                }
            }
        }
        qint64 presentCallNs = 0;
        if (host) {
            const qint64 e0 = monotonicNs();
            presentCallNs = e0; // the frame is handed to the output: the present call (OT§6)
            const QRhi::FrameOpResult r = rhi->endFrame(hostSc);
            rec.presentWaitNs += monotonicNs() - e0;
            host->out->frameOpResult(int(r));
            if (host != m_master) {
                // A "no vsync" swapchain that still blocks (seen on NVIDIA under a
                // virtual KWin) would pace the program: stop hosting frames in it.
                host->hostBlocks = rec.presentWaitNs > period / 4 ? host->hostBlocks + 1 : 0;
                if (host->hostBlocks == 30)
                    qCWarning(lcProgram).noquote() << "window" << host->out->id()
                                                   << "blocks in acquire / present without vsync: program frames are drawn offscreen";
            }
        } else {
            rhi->endOffscreenFrame(); // completes the frame and its read-backs
        }
        // Outputs that drew into memory of their own (OO§7.6) are told when the card is done
        // with it: an offscreen frame is complete here, a frame hosted in a window is waited for.
        {
            bool waited = !host;
            for (OutputState &st : m_outputs) {
                if (st.out->presents() || !st.out->wantsFrameCompleted())
                    continue;
                if (!waited) {
                    rhi->finish();
                    waited = true;
                }
                st.out->frameCompleted(k);
            }
        }
        rec.completeNs = presentCallNs ? presentCallNs : monotonicNs();
        rec.gpuMs = cb ? cb->lastCompletedGpuTime() * 1000.0 : 0;

        // Windows that are not the master: their own frames, never blocking (OO§3).
        for (OutputState &st : m_outputs) {
            if (&st == host || !st.out->presents())
                continue;
            QRhiSwapChain *sc = st.out->swapChain();
            if (!sc)
                continue;
            QRhiCommandBuffer *wcb = nullptr;
            const qint64 b0 = monotonicNs();
            const QRhi::FrameOpResult r = rhi->beginFrame(sc);
            rec.presentWaitNs += monotonicNs() - b0;
            st.out->frameOpResult(int(r));
            if (r != QRhi::FrameOpSuccess)
                continue;
            wcb = sc->currentFrameCommandBuffer();
            st.out->record(wcb, pf);
            st.out->frameOpResult(int(rhi->endFrame(sc)));
        }
        for (auto &layer : m_layers)
            if (layer)
                layer->frameSubmitted();

        rec.late = lastComplete && rec.completeNs > rec.tickNs + 2 * period;
        rec.cpuNs = threadCpuNs() - cpu0;
        static const bool traceFrames = qEnvironmentVariableIntValue("OBC_PROGRAM_TRACE") != 0;
        if (traceFrames && (rec.late || rec.logicLate || rec.cpuNs > period / 2))
            qCInfo(lcProgram, "frame %lld: logic wait %.2f take→eval %.2f record %.2f complete %.2f ms, cpu %.2f gpu %.2f ms%s%s",
                   static_cast<long long>(k), (rec.takeNs - rec.wakeNs) / 1e6, (rec.evalEndNs - rec.takeNs) / 1e6,
                   (rec.recordEndNs - rec.evalEndNs) / 1e6, (rec.completeNs - rec.recordEndNs) / 1e6, rec.cpuNs / 1e6, rec.gpuMs,
                   rec.late ? " late" : "", rec.logicLate ? " logic-late" : "");
        lastComplete = rec.completeNs;
        tailNs = std::max<qint64>(0, rec.completeNs - rec.evalEndNs);
        lastTick = k;
        recordFrameTag(k, rec.transaction);
        m_frame = k;
        while (!m_graveyard.empty() && m_graveyard.front().first + 4 < k)
            m_graveyard.pop_front();
        ch->m_lastFrame = k;
        ch->m_stats.push(rec);
        if (m_master && m_masterStalls >= 2) {
            demoteMaster(m_masterStalls >= 1000 ? QStringLiteral("measured refresh differs from the program rate")
                                                 : QStringLiteral("presentation stalled"),
                         lastTick);
            clock.continueFrom(lastTick, monotonicNs());
            QMutexLocker lock(&ch->m_infoMutex);
            ch->m_clockSource = QStringLiteral("internal");
        }
        if ((k & 255) == 0)
            ch->m_cache.expire(monotonicNs(), 60'000'000'000);
    }

    rhi->finish();
    for (OutputState &st : m_outputs)
        st.out->detach();
    m_outputs.clear();
    for (auto &l : m_layers)
        l.reset();
    releaseNv12();
    releaseCompose();
    m_rhi.reset();
    m_rtDevice.reset();
}

// --- the channel ------------------------------------------------------------------------------

ProgramChannel::ProgramChannel(const ProgramSettings &settings, QObject *parent)
    : QObject(parent), m_settings(settings), m_capture(std::make_shared<CaptureOutput>())
{
    for (auto &f : m_feeds)
        f = std::make_shared<native::ViewFeed>();
}

ProgramChannel::~ProgramChannel()
{
    stop();
}

bool ProgramChannel::start(QString *error)
{
    if (m_thread)
        return true;
#if OBC_VULKAN
    const QString want = (m_settings.backend.isEmpty() ? qEnvironmentVariable("OBC_RHI") : m_settings.backend).toLower();
    if (want != QLatin1String("gl") && want != QLatin1String("opengl")) {
        if (!m_settings.device.isEmpty())
            qputenv("QT_VK_PHYSICAL_DEVICE_INDEX", m_settings.device.toLatin1());
        m_vulkan = new QVulkanInstance;
        m_vulkan->setApiVersion(QVersionNumber(1, 1)); // the view service shares it (SV§3.3: UUIDs, DRM modifiers)
        if (!m_vulkan->create()) {
            delete m_vulkan;
            m_vulkan = nullptr;
        }
    }
#endif
    if (render::metalNative()) {
        const QString want = (m_settings.backend.isEmpty() ? qEnvironmentVariable("OBC_RHI") : m_settings.backend).toLower();
        m_metal = want != QLatin1String("gl") && want != QLatin1String("opengl");
    }
    // Also with Vulkan: the OpenGL fallback when the Vulkan instance has no usable device.
    if (!m_metal)
        m_fallbackSurface.reset(QRhiGles2InitParams::newFallbackSurface());
    m_thread = std::make_unique<RenderThread>(this);
    m_thread->setObjectName(QStringLiteral("obc-program-render"));
    m_thread->start();
    QString e;
    if (!m_thread->waitReady(&e)) {
        m_thread->wait();
        m_thread.reset();
        if (error)
            *error = e;
        qCCritical(lcProgram).noquote() << e;
        return false;
    }
#if OBC_VULKAN
    if (m_vulkan && backendName() != QLatin1String("Vulkan")) {
        // Drawn with OpenGL after all: windows, views and the preview must not take Vulkan.
        delete m_vulkan;
        m_vulkan = nullptr;
    }
#endif
    addOutput(m_capture);
    qCInfo(lcProgram).noquote() << "program channel" << m_settings.format.id << m_settings.format.size.width() << "x"
                                << m_settings.format.size.height() << "at" << m_settings.format.clockRate.toString() << "ticks/s on"
                                << backendName() << deviceName();
    return true;
}

void ProgramChannel::stop()
{
    if (!m_thread)
        return;
    m_thread->requestStop();
    m_thread->wait();
    m_thread.reset();
    {
        QMutexLocker lock(&m_outputsMutex);
        m_outputs.clear();
    }
    m_fallbackSurface.reset();
#if OBC_VULKAN
    delete m_vulkan;
#endif
    m_vulkan = nullptr;
}

VideoFormat ProgramChannel::format() const
{
    QMutexLocker lock(&m_infoMutex);
    return m_settings.format;
}

bool ProgramChannel::setFormat(const VideoFormat &f, QString *error)
{
    if (!f.isValid()) {
        if (error)
            *error = QStringLiteral("invalid format");
        return false;
    }
    if (!m_thread) {
        QMutexLocker lock(&m_infoMutex);
        m_settings.format = f;
        return true;
    }
    RenderThread *t = m_thread.get();
    bool fits = true;
    t->postAndWait([t, f, &fits] { fits = f.size.width() <= t->m_rhi->resourceLimit(QRhi::TextureSizeMax)
                                          && f.size.height() <= t->m_rhi->resourceLimit(QRhi::TextureSizeMax); });
    if (!fits) {
        if (error)
            *error = QStringLiteral("the format exceeds the GPU's texture size");
        return false;
    }
    // The capture's read-back ring is sized by the format: re-added after.
    removeOutput(m_capture->id());
    const bool ok = t->postAndWait([t, f] { t->m_reformat = f; }, 4000);
    QElapsedTimer w;
    w.start();
    while (ok && isRunning() && w.elapsed() < 4000) {
        {
            QMutexLocker lock(&m_infoMutex);
            if (m_settings.format.id == f.id && m_settings.format.size == f.size && m_settings.format.clockRate == f.clockRate
                && m_settings.format.aspect == f.aspect)
                break;
        }
        QThread::usleep(500);
    }
    addOutput(m_capture);
    if (!ok && error)
        *error = QStringLiteral("the render thread did not take the new format");
    return ok;
}

bool ProgramChannel::isRunning() const
{
    return m_thread && m_thread->isRunning();
}

QString ProgramChannel::backendName() const
{
    QMutexLocker lock(&m_infoMutex);
    return m_backendName;
}

bool ProgramChannel::rayTracingAvailable() const
{
    QMutexLocker lock(&m_infoMutex);
    return m_rayTracing;
}

QString ProgramChannel::deviceName() const
{
    QMutexLocker lock(&m_infoMutex);
    return m_deviceName;
}

QString ProgramChannel::clockSource() const
{
    QMutexLocker lock(&m_infoMutex);
    return m_clockSource;
}

QVulkanInstance *ProgramChannel::vulkanInstance() const
{
    return m_vulkan;
}

bool ProgramChannel::isOpenGL() const
{
    return !m_vulkan && !m_metal;
}

bool ProgramChannel::isMetal() const
{
    return m_metal;
}

void ProgramChannel::post(std::function<void()> f)
{
    if (m_thread)
        m_thread->post(std::move(f));
}

void ProgramChannel::addOutput(std::shared_ptr<Output> output)
{
    {
        QMutexLocker lock(&m_outputsMutex);
        m_outputs.append(output);
    }
    if (!m_thread)
        return;
    RenderThread *t = m_thread.get();
    // O5§8 (SA22): the read-back slots of an RGBA8 consumer (33 MB each at
    // 2160p) are allocated here, on the control thread, not on the render
    // thread at the first enable.
    std::vector<std::shared_ptr<RenderThread::Slot>> ring;
    const VideoFormat fmt = format();
    const OutputRequest req = output->request(fmt);
    // O4: the same for the NV12 slots of a stream output (≥ 4, OT§4.2).
    if (req.readback && (req.pixel == OutputRequest::Pixel::RGBA8 || req.pixel == OutputRequest::Pixel::NV12)) {
        const qsizetype bytes = req.pixel == OutputRequest::Pixel::NV12
                                  ? nv12Bytes(fmt.size)
                                  : qsizetype(fmt.size.width()) * fmt.size.height() * 4;
        for (int i = 0; i < std::max(2, req.ringSize); ++i) {
            auto slot = std::make_shared<RenderThread::Slot>();
            slot->result.data.reserve(bytes);
            ring.push_back(std::move(slot));
        }
    }
    const bool nv12 = req.readback && req.pixel == OutputRequest::Pixel::NV12;
    const int signal = int(req.signal);
    t->post([t, output, nv12, signal, ring = std::move(ring)]() mutable {
        if (nv12 && !t->ensureNv12(signal))
            qCWarning(lcProgram).noquote() << "output" << output->id() << ": the NV12 conversion pass cannot be created";
        output->attach(t->m_rhi.get());
        RenderThread::OutputState st;
        st.out = output;
        st.ring = std::move(ring);
        t->m_outputs.push_back(std::move(st));
    });
}

void ProgramChannel::removeOutput(const QString &id)
{
    std::shared_ptr<Output> out;
    {
        QMutexLocker lock(&m_outputsMutex);
        for (qsizetype i = 0; i < m_outputs.size(); ++i)
            if (m_outputs[i]->id() == id) {
                out = m_outputs.takeAt(i);
                break;
            }
    }
    if (!out || !m_thread)
        return;
    RenderThread *t = m_thread.get();
    t->postAndWait([t, out] {
        for (auto it = t->m_outputs.begin(); it != t->m_outputs.end(); ++it)
            if (it->out == out) {
                if (t->m_master == &*it) {
                    t->m_master = nullptr;
                    out->setClockMaster(false);
                }
                out->detach();
                t->m_graveyard.emplace_back(t->m_frame, std::move(it->ring));
                t->m_outputs.erase(it);
                break;
            }
    });
}

bool ProgramChannel::runOnRenderThread(std::function<void()> f, int timeoutMs)
{
    if (!m_thread || !m_thread->isRunning()) {
        f();
        return true;
    }
    return m_thread->postAndWait(std::move(f), timeoutMs);
}

QList<std::shared_ptr<Output>> ProgramChannel::outputs() const
{
    QMutexLocker lock(&m_outputsMutex);
    return m_outputs;
}

quint64 ProgramChannel::publish(const std::function<void()> &publish)
{
    QMutexLocker lock(&m_journal);
    publish();
    return ++m_transaction;
}

std::optional<qint64> ProgramChannel::frameContaining(quint64 transaction) const
{
    QMutexLocker lock(&m_tagMutex);
    const quint64 n = std::min<quint64>(m_tagCount, m_tags.size());
    std::optional<qint64> best;
    for (quint64 i = 0; i < n; ++i) {
        const FrameTag &t = m_tags[size_t((m_tagCount - 1 - i) % m_tags.size())];
        if (t.transaction >= transaction)
            best = t.frame; // walking back: the earliest frame that contains it
        else
            break;
    }
    return best;
}

void ProgramChannel::setTickHandler(std::function<void(qint64, qint64)> handler)
{
    m_tickHandler = std::move(handler);
}

std::shared_ptr<MirrorBuild> ProgramChannel::cue(std::shared_ptr<const native::SceneSource> source, int camera)
{
    return m_cache.build(std::move(source), camera);
}

// --- capture ------------------------------------------------------------------------------------

OutputRequest CaptureOutput::request(const VideoFormat &) const
{
    OutputRequest r;
    r.pixel = OutputRequest::Pixel::RGBA8;
    r.readback = true;
    QMutexLocker lock(&m_mutex);
    r.ringSize = m_keep + 3;
    return r;
}

void CaptureOutput::setEnabled(bool on, int keep)
{
    QMutexLocker lock(&m_mutex);
    m_keep = std::max(1, keep);
    m_enabled = on;
    if (!isEnabled())
        m_frames.clear();
    while (m_frames.size() > m_keep)
        m_frames.removeFirst();
}

void CaptureOutput::setMonitorWanted(bool on)
{
    QMutexLocker lock(&m_mutex);
    m_monitor = on;
    if (!isEnabled())
        m_frames.clear();
}

void CaptureOutput::deliver(std::shared_ptr<const OutputFrame> frame)
{
    std::function<void()> listener;
    {
        QMutexLocker lock(&m_mutex);
        if (!isEnabled())
            return;
        m_frames.append(std::move(frame));
        while (m_frames.size() > m_keep)
            m_frames.removeFirst();
        ++m_delivered;
        m_cond.wakeAll();
        listener = m_listener;
    }
    if (listener)
        listener();
}

void CaptureOutput::setFrameListener(std::function<void()> listener)
{
    QMutexLocker lock(&m_mutex);
    m_listener = std::move(listener);
}

OutputStatus CaptureOutput::status() const
{
    OutputStatus s;
    QMutexLocker lock(&m_mutex);
    s.state = isEnabled() ? OutputStatus::State::Running : OutputStatus::State::Off;
    s.framesDelivered = m_delivered;
    return s;
}

QImage CaptureOutput::toImage(const OutputFrame &f)
{
    if (!f.planes[0] || f.size.isEmpty())
        return {};
    QImage img(f.planes[0], f.size.width(), f.size.height(), f.strides[0], QImage::Format_RGBA8888);
    QImage copy = img.copy();
    return f.bottomUp ? copy.flipped(Qt::Vertical) : copy;
}

QImage CaptureOutput::latest(qint64 *frame) const
{
    std::shared_ptr<const OutputFrame> f;
    {
        QMutexLocker lock(&m_mutex);
        if (m_frames.isEmpty())
            return {};
        f = m_frames.last();
    }
    if (frame)
        *frame = f->programFrame;
    return toImage(*f);
}

QImage CaptureOutput::frame(qint64 number) const
{
    std::shared_ptr<const OutputFrame> f;
    {
        QMutexLocker lock(&m_mutex);
        for (const auto &x : m_frames)
            if (x->programFrame == number)
                f = x;
    }
    return f ? toImage(*f) : QImage();
}

bool CaptureOutput::waitFor(qint64 number, int timeoutMs) const
{
    QDeadlineTimer d(timeoutMs);
    QMutexLocker lock(&m_mutex);
    while (m_frames.isEmpty() || m_frames.last()->programFrame < number)
        if (!m_cond.wait(&m_mutex, d))
            return false;
    return true;
}

QList<qint64> CaptureOutput::keptFrames() const
{
    QMutexLocker lock(&m_mutex);
    QList<qint64> out;
    for (const auto &x : m_frames)
        out << x->programFrame;
    return out;
}

} // namespace obc::program
