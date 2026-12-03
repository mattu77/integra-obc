#include "DisplayOutput.h"

#include "DisplayWin.h"
#include "DrmLease.h"
#include "program/ProgramClock.h"
#include "render/DmabufImage.h"

#include <QFile>
#include <rhi/qrhi.h>

#include <QMutex>
#include <QMutexLocker>
#include <QStringList>
#include <QWaitCondition>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <thread>
#include <vector>

#if OBC_HAVE_DRM_LEASE
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#endif
#if OBC_HAVE_DRM_LEASE && OBC_HAVE_GBM
#include <drm_fourcc.h>
#include <gbm.h>
#endif

#ifndef OBC_HAVE_WIN_DISPLAY
#define OBC_HAVE_WIN_DISPLAY 0
#endif
// A system side that shows pictures on displays of the renderer's own: DRM lease or Windows.
#define OBC_HAVE_DISPLAYS (OBC_HAVE_DRM_LEASE || OBC_HAVE_WIN_DISPLAY)

namespace obc::output {

Q_LOGGING_CATEGORY(lcDisplay, "obc.output.display")

using program::OutputRequest;
using program::OutputStatus;
using State = program::OutputStatus::State;

void convertDisplayRow(const uchar *rgba, quint32 *xrgb, int width, OutputRequest::Signal signal)
{
    switch (signal) {
    case OutputRequest::Signal::Key:
        for (int x = 0; x < width; ++x) {
            const quint32 a = rgba[4 * x + 3];
            xrgb[x] = 0xff000000u | (a << 16) | (a << 8) | a;
        }
        break;
    case OutputRequest::Signal::FillUnshaped:
        for (int x = 0; x < width; ++x) {
            const quint32 a = rgba[4 * x + 3];
            // A pixel whose colour exceeds its key was drawn outside the key (Key DRAW_KEY
            // off, OVERLAY, a key-only mask): not shaped by it, so it stays as it is (OO§2.3).
            if (a == 0 || std::max({rgba[4 * x], rgba[4 * x + 1], rgba[4 * x + 2]}) > a) {
                xrgb[x] = 0xff000000u | (quint32(rgba[4 * x]) << 16) | (quint32(rgba[4 * x + 1]) << 8) | rgba[4 * x + 2];
                continue;
            }
            const quint32 r = std::min(255u, (rgba[4 * x] * 255u + a / 2) / a), g = std::min(255u, (rgba[4 * x + 1] * 255u + a / 2) / a),
                          b = std::min(255u, (rgba[4 * x + 2] * 255u + a / 2) / a);
            xrgb[x] = 0xff000000u | (r << 16) | (g << 8) | b;
        }
        break;
    case OutputRequest::Signal::Fill:
        for (int x = 0; x < width; ++x)
            xrgb[x] = 0xff000000u | (quint32(rgba[4 * x]) << 16) | (quint32(rgba[4 * x + 1]) << 8) | rgba[4 * x + 2];
        break;
    }
}

class DisplayGroup;

namespace {

constexpr int ScanBuffers = 3; // per display, drawn on the card: on screen, waiting for its blank, being drawn

// One scan-out buffer as the session made it (OO§7.7): its dma-buf and layout.
struct ScanBuffer {
    int fd = -1;
    quint64 modifier = 0;
    quint32 stride = 0, offset = 0;
};

struct DisplayUniforms {
    qint32 mode[4];
};

QShader loadDisplayShader(const QString &name)
{
    QFile f(QStringLiteral(":/obcoutput/shaders/") + name + QStringLiteral(".qsb"));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

// The render thread's side of a display drawn on the card; touched on that thread only.
struct CardSide {
    QRhi *rhi = nullptr;
    quint64 serial = 0;   // of the session whose buffers are imported (or could not be)
    bool usable = false;
    std::array<render::DmabufImage, ScanBuffers> images;
    std::array<QRhiTexture *, ScanBuffers> textures{};
    std::array<QRhiTextureRenderTarget *, ScanBuffers> targets{};
    QRhiRenderPassDescriptor *rp = nullptr;
    QRhiGraphicsPipeline *pipeline = nullptr;
    QRhiBuffer *ubuf = nullptr;
    QRhiSampler *sampler = nullptr;
    struct Bound {
        QRhiTexture *program = nullptr;
        QRhiShaderResourceBindings *srb = nullptr;
    };
    std::array<Bound, 4> bound; // by program texture (the channel alternates between a few)
    int uniformMode = -1, uniformFlip = -1;
    quint64 ackSerial = 0;      // imported and cleared in the frame being recorded
    qint64 drawnFrame = -1, drawnTick = 0;
    int drawnIndex = -1;
    quint64 drawnSerial = 0;
    // Images of an earlier session: destroyed a few frames after their QRhi objects.
    struct Old {
        render::DmabufImage image;
        int frames = 0;
    };
    std::vector<Old> old;
};

} // namespace

// One display output's share of the group; everything here is guarded by the group's mutex
// (but `card`, which is the render thread's).
struct DisplayOutput::Impl {
    DisplayOutput *q = nullptr;
    std::shared_ptr<DisplayGroup> group;
    std::map<qint64, std::shared_ptr<const program::OutputFrame>> pending; // by program frame, the newest few
    // OO§7.7: drawing on the card. The renderer says which buffer layouts it can draw into;
    // the session publishes its buffers under a new serial; the renderer imports and clears
    // them and says so (scanReady) or that it cannot (scanFailed); then it draws each program
    // frame into a buffer that is neither on screen nor waiting, and names it in `drawn`.
    bool rendererKnown = false;      // attach() ran: `modifiers` says what the renderer can do
    QList<quint64> modifiers;
    quint64 scanSerial = 0, scanReady = 0, scanFailed = 0;
    QSize scanSize;
    std::array<ScanBuffer, ScanBuffers> scan;
    int front = -1;                  // the buffer on screen
    int flight = -1;                 // the buffer a flip was asked for, until its blank
    int released = -1;               // the buffer that left the screen at the last flip
    std::map<qint64, int> drawn;     // program frame → buffer, complete on the card, not shown yet
    std::map<qint64, qint64> ticks;  // their ticks
    CardSide card;
    OutputStatus st;
    QString mode;
    std::vector<double> latencies; // ms, the last 1024
    size_t latencyAt = 0;
};

// OO§7.6: every display output of the process in one lease — one file descriptor that owns
// all their connectors, one thread, one commit that flips them all with the pictures of one
// program frame (fill and key of the same frame at the same vertical blank).
class DisplayGroup
{
public:
    static std::shared_ptr<DisplayGroup> instance()
    {
        static QMutex guard;
        static std::weak_ptr<DisplayGroup> weak;
        QMutexLocker lock(&guard);
        std::shared_ptr<DisplayGroup> g = weak.lock();
        if (!g) {
            g = std::make_shared<DisplayGroup>();
            weak = g;
        }
        return g;
    }
    ~DisplayGroup()
    {
        {
            QMutexLocker lock(&mutex);
            stop = true;
            wake.wakeAll();
        }
        if (thread.joinable())
            thread.join();
    }

    void add(DisplayOutput::Impl *m, const program::VideoFormat &f)
    {
        std::thread old;
        {
            QMutexLocker lock(&mutex);
            if (members.isEmpty() && thread.joinable())
                old = std::move(thread); // a thread that ended with the last member
        }
        if (old.joinable())
            old.join();
        QMutexLocker lock(&mutex);
        format = f;
        members << m;
        ++generation;
        stop = false;
        if (!thread.joinable())
            thread = std::thread([this] { run(); });
        wake.wakeAll();
    }
    void remove(DisplayOutput::Impl *m)
    {
        std::thread ended;
        {
            QMutexLocker lock(&mutex);
            if (!members.removeOne(m))
                return;
            m->pending.clear();
            ++generation;
            if (members.isEmpty()) {
                stop = true;
                ended = std::move(thread);
            }
            wake.wakeAll();
        }
        if (ended.joinable())
            ended.join(); // the displays are black and returned before close() returns
    }

    QMutex mutex;
    QWaitCondition wake;
    QList<DisplayOutput::Impl *> members;
    quint64 generation = 0;
    bool stop = false;
    std::thread thread;
    program::VideoFormat format;
    // OO§7.5: the program clock follows the first display. `vblankNs`: the last vertical
    // blank a frame was shown at; `phaseNs`: where in the period a tick should happen so that
    // its frame is ready about half a period before its blank.
    qint64 vblankNs = 0, phaseNs = 0, modePeriodNs = 0;
    int vblanks = 0;
    double marginMs = 0; // handing over → vertical blank, the last frame
    double skewMs = 0;   // between the first display's blank and the last one's, the last frame
    bool atomic = false;

private:
#if OBC_HAVE_DISPLAYS
    void run();
    // One lease: mode set, flips until the lease is lost, the members change or the last one
    // closes. Returns why it ended (empty: no failure).
    QString session();
#else
    void run() {}
#endif
    void setState(DisplayOutput::Impl *m, State s, const QString &reason = {})
    {
        if (m->st.state != s || m->st.reason != reason)
            qCInfo(lcDisplay).noquote() << m->q->id() << OutputStatus::stateName(s) << reason;
        m->st.state = s;
        m->st.reason = reason;
    }
};

DisplayOutput::DisplayOutput(const DisplayConfig &config) : m_config(config), m_impl(std::make_unique<Impl>())
{
    m_impl->q = this;
}

DisplayOutput::~DisplayOutput()
{
    close();
}

QString DisplayOutput::modeText() const
{
    if (!m_impl->group)
        return {};
    QMutexLocker lock(&m_impl->group->mutex);
    return m_impl->mode;
}

bool DisplayOutput::clockReference(qint64 *anchorNs, double *periodNs) const
{
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!g || !m_active.load())
        return false;
    QMutexLocker lock(&g->mutex);
    // A time base after some shown frames, and only while frames are being shown.
    if (g->vblanks < 10 || g->modePeriodNs <= 0 || program::monotonicNs() - g->vblankNs > 25 * g->modePeriodNs)
        return false;
    *anchorNs = g->vblankNs + g->phaseNs;
    *periodNs = double(g->modePeriodNs);
    return true;
}

double DisplayOutput::marginMs() const
{
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!g)
        return 0;
    QMutexLocker lock(&g->mutex);
    return g->marginMs;
}

double DisplayOutput::skewMs() const
{
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!g)
        return 0;
    QMutexLocker lock(&g->mutex);
    return g->skewMs;
}

QString DisplayOutput::commitText() const
{
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!g || !m_active.load())
        return {};
    QMutexLocker lock(&g->mutex);
    return g->atomic ? QStringLiteral("atomic") : QStringLiteral("separate");
}

program::OutputRequest DisplayOutput::request(const program::VideoFormat &) const
{
    OutputRequest r;
    if (m_onCard.load())
        return r; // drawn on the card in record(): nothing is read back
    r.pixel = OutputRequest::Pixel::RGBA8;
    r.readback = true;
    r.ringSize = 4;
    return r;
}

QString DisplayOutput::pathText() const
{
    if (!m_active.load())
        return {};
    return m_onCard.load() ? QStringLiteral("card") : QStringLiteral("copy");
}

// ---- OO§7.7: the render thread's side ---------------------------------------------------------

namespace {

void releaseCard(CardSide &c, bool now)
{
    for (CardSide::Bound &b : c.bound) {
        delete b.srb;
        b = {};
    }
    delete c.pipeline;
    c.pipeline = nullptr;
    for (int i = 0; i < ScanBuffers; ++i) {
        delete c.targets[size_t(i)];
        delete c.textures[size_t(i)];
        c.targets[size_t(i)] = nullptr;
        c.textures[size_t(i)] = nullptr;
    }
    delete c.rp;
    c.rp = nullptr;
    delete c.ubuf;
    c.ubuf = nullptr;
    delete c.sampler;
    c.sampler = nullptr;
    c.uniformMode = c.uniformFlip = -1;
    c.usable = false;
    c.drawnIndex = -1;
    c.ackSerial = 0;
    // The images outlive the QRhi objects made over them (those are released a little later).
    for (render::DmabufImage &img : c.images)
        if (img.valid()) {
            c.old.push_back({img, 0});
            img = {};
        }
    if (now && c.rhi) {
        c.rhi->finish();
        for (CardSide::Old &o : c.old)
            render::destroyDmabufImage(c.rhi, &o.image);
        c.old.clear();
    }
}

bool importCard(CardSide &c, const std::array<ScanBuffer, ScanBuffers> &scan, QSize size, QString *why)
{
    const QShader vs = loadDisplayShader(QStringLiteral("window.vert")), fs = loadDisplayShader(QStringLiteral("display.frag"));
    if (!vs.isValid() || !fs.isValid()) {
        *why = QStringLiteral("the display shaders are missing");
        return false;
    }
    for (int i = 0; i < ScanBuffers; ++i) {
        const ScanBuffer &b = scan[size_t(i)];
        if (!render::importDmabufImage(c.rhi, b.fd, size, b.modifier, b.stride, b.offset, &c.images[size_t(i)], why))
            return false;
        QRhiTexture *t = c.rhi->newTexture(QRhiTexture::BGRA8, size, 1, QRhiTexture::RenderTarget);
        c.textures[size_t(i)] = t;
        if (!t->createFrom({c.images[size_t(i)].image, 0 /* VK_IMAGE_LAYOUT_UNDEFINED */})) {
            *why = QStringLiteral("the scan-out image cannot be used as a render target");
            return false;
        }
        QRhiTextureRenderTarget *rt = c.rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(t)));
        c.targets[size_t(i)] = rt;
        if (!c.rp)
            c.rp = rt->newCompatibleRenderPassDescriptor();
        rt->setRenderPassDescriptor(c.rp);
        if (!rt->create()) {
            *why = QStringLiteral("no render target over the scan-out image");
            return false;
        }
    }
    c.ubuf = c.rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(DisplayUniforms));
    c.sampler = c.rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None, QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
    if (!c.ubuf->create() || !c.sampler->create()) {
        *why = QStringLiteral("no uniform buffer for the display pass");
        return false;
    }
    return true;
}

} // namespace

void DisplayOutput::attach(QRhi *rhi)
{
    CardSide &c = m_impl->card;
    c.rhi = rhi;
    const QList<quint64> modifiers = render::dmabufRenderModifiers(rhi);
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (g) {
        QMutexLocker lock(&g->mutex);
        m_impl->modifiers = modifiers;
        m_impl->rendererKnown = true;
        g->wake.wakeAll();
    } else {
        m_impl->modifiers = modifiers;
        m_impl->rendererKnown = true;
    }
}

void DisplayOutput::detach()
{
    CardSide &c = m_impl->card;
    releaseCard(c, true);
    c.serial = 0;
    c.rhi = nullptr;
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (g) {
        QMutexLocker lock(&g->mutex);
        m_impl->rendererKnown = false;
        m_impl->modifiers.clear();
        if (m_impl->scanSerial && m_impl->scanReady == m_impl->scanSerial) {
            // The session shows this renderer's buffers: it has to start again without them.
            m_impl->scanFailed = m_impl->scanSerial;
            g->wake.wakeAll();
        }
    } else {
        m_impl->rendererKnown = false;
        m_impl->modifiers.clear();
    }
}

bool DisplayOutput::wantsFrameCompleted() const
{
    const CardSide &c = m_impl->card;
    return c.rhi && (c.serial != 0 || !c.old.empty());
}

void DisplayOutput::record(QRhiCommandBuffer *cb, const program::ProgramFrameGpu &frame)
{
    CardSide &c = m_impl->card;
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!c.rhi || !g)
        return;
    c.drawnIndex = -1;
    quint64 serial = 0, ready = 0;
    std::array<ScanBuffer, ScanBuffers> scan;
    QSize size;
    int front = -1, released = -1;
    std::array<bool, ScanBuffers> waiting{};
    {
        QMutexLocker lock(&g->mutex);
        released = m_impl->released;
        serial = m_impl->scanFailed == m_impl->scanSerial ? 0 : m_impl->scanSerial;
        ready = m_impl->scanReady;
        scan = m_impl->scan;
        size = m_impl->scanSize;
        front = m_impl->front;
        if (m_impl->flight >= 0 && m_impl->flight < ScanBuffers)
            waiting[size_t(m_impl->flight)] = true; // its flip is pending: not to be drawn into
        for (const auto &d : m_impl->drawn)
            if (d.second >= 0 && d.second < ScanBuffers)
                waiting[size_t(d.second)] = true;
    }
    if (serial != c.serial) {
        // Another session (or none): its buffers instead of the ones held.
        releaseCard(c, false);
        c.serial = serial;
        if (!serial)
            return;
        QString why;
        if (!importCard(c, scan, size, &why)) {
            releaseCard(c, false);
            qCWarning(lcDisplay).noquote() << id() << "cannot be drawn on the card (" << why << "): the picture is copied through the CPU";
            QMutexLocker lock(&g->mutex);
            if (m_impl->scanSerial == serial)
                m_impl->scanFailed = serial;
            g->wake.wakeAll();
            return;
        }
        c.usable = true;
        // Black in every buffer before the session shows one.
        for (int i = 0; i < ScanBuffers; ++i) {
            cb->beginPass(c.targets[size_t(i)], Qt::black, {1.0f, 0});
            cb->endPass();
        }
        c.ackSerial = serial;
        return;
    }
    if (!serial || !c.usable || ready != serial || !m_active.load())
        return;
    // A buffer that is neither on screen nor waiting for its blank; the one that has just left
    // the screen only when there is no other (drawing into it right after its flip is slow:
    // the driver seems to hold it for a while).
    int index = -1;
    for (int i = 0; i < ScanBuffers && index < 0; ++i)
        if (i != front && i != released && !waiting[size_t(i)])
            index = i;
    for (int i = 0; i < ScanBuffers && index < 0; ++i)
        if (i != front && !waiting[size_t(i)])
            index = i;
    if (index < 0) {
        QMutexLocker lock(&g->mutex);
        ++m_impl->st.framesDropped; // every buffer is on screen or waiting for its blank
        return;
    }
    // The program texture's bindings (the channel alternates between a few textures).
    CardSide::Bound *bound = nullptr;
    for (CardSide::Bound &b : c.bound)
        if (b.program == frame.program && b.srb)
            bound = &b;
    if (!bound) {
        bound = &c.bound[0];
        for (CardSide::Bound &b : c.bound)
            if (!b.srb)
                bound = &b;
        delete bound->srb;
        const auto fs = QRhiShaderResourceBinding::FragmentStage;
        bound->srb = c.rhi->newShaderResourceBindings();
        bound->srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fs, c.ubuf),
                                 QRhiShaderResourceBinding::sampledTexture(1, fs, frame.program, c.sampler)});
        bound->program = frame.program;
        if (!bound->srb->create()) {
            delete bound->srb;
            *bound = {};
            return;
        }
    }
    if (!c.pipeline) {
        c.pipeline = c.rhi->newGraphicsPipeline();
        c.pipeline->setShaderStages({{QRhiShaderStage::Vertex, loadDisplayShader(QStringLiteral("window.vert"))},
                                     {QRhiShaderStage::Fragment, loadDisplayShader(QStringLiteral("display.frag"))}});
        c.pipeline->setVertexInputLayout({});
        c.pipeline->setShaderResourceBindings(bound->srb);
        c.pipeline->setRenderPassDescriptor(c.rp);
        if (!c.pipeline->create()) {
            delete c.pipeline;
            c.pipeline = nullptr;
            QMutexLocker lock(&g->mutex);
            if (m_impl->scanSerial == serial)
                m_impl->scanFailed = serial;
            g->wake.wakeAll();
            return;
        }
    }
    const int mode = m_config.signal == OutputRequest::Signal::Key ? 1 : m_config.signal == OutputRequest::Signal::FillUnshaped ? 2 : 0;
    const int flip = frame.yUp ? 1 : 0;
    QRhiResourceUpdateBatch *u = nullptr;
    if (mode != c.uniformMode || flip != c.uniformFlip) {
        const DisplayUniforms du{{mode, flip, 0, 0}};
        u = c.rhi->nextResourceUpdateBatch();
        u->updateDynamicBuffer(c.ubuf, 0, sizeof du, &du);
        c.uniformMode = mode;
        c.uniformFlip = flip;
    }
    cb->beginPass(c.targets[size_t(index)], Qt::black, {1.0f, 0}, u);
    cb->setGraphicsPipeline(c.pipeline);
    cb->setViewport(QRhiViewport(0, 0, float(size.width()), float(size.height())));
    cb->setShaderResources(bound->srb);
    cb->draw(3);
    cb->endPass();
    c.drawnFrame = frame.programFrame;
    c.drawnTick = frame.tickNs;
    c.drawnIndex = index;
    c.drawnSerial = serial;
}

void DisplayOutput::frameCompleted(qint64 programFrame)
{
    CardSide &c = m_impl->card;
    // Images of earlier sessions, once the QRhi objects over them are surely gone.
    for (auto it = c.old.begin(); it != c.old.end();)
        if (++it->frames > 4) {
            render::destroyDmabufImage(c.rhi, &it->image);
            it = c.old.erase(it);
        } else {
            ++it;
        }
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!g)
        return;
    QMutexLocker lock(&g->mutex);
    bool wake = false;
    if (c.ackSerial) {
        if (m_impl->scanSerial == c.ackSerial)
            m_impl->scanReady = c.ackSerial;
        c.ackSerial = 0;
        wake = true;
    }
    if (c.drawnIndex >= 0 && c.drawnFrame == programFrame && c.drawnSerial == m_impl->scanSerial) {
        m_impl->drawn[programFrame] = c.drawnIndex;
        m_impl->ticks[programFrame] = c.drawnTick;
        wake = true;
    }
    c.drawnIndex = -1;
    if (wake)
        g->wake.wakeAll();
}

void DisplayOutput::deliver(std::shared_ptr<const program::OutputFrame> frame)
{
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!g)
        return;
    QMutexLocker lock(&g->mutex);
    m_impl->pending[frame->programFrame] = std::move(frame);
    while (m_impl->pending.size() > 3) { // never more than three read-back slots held
        m_impl->pending.erase(m_impl->pending.begin());
        ++m_impl->st.framesDroppedInternal;
    }
    g->wake.wakeAll();
}

void DisplayOutput::skipped(qint64)
{
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!g)
        return;
    QMutexLocker lock(&g->mutex);
    ++m_impl->st.framesDropped;
}

program::OutputStatus DisplayOutput::status() const
{
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!g) {
        OutputStatus s;
        s.state = State::Off;
        return s;
    }
    QMutexLocker lock(&g->mutex);
    OutputStatus s = m_impl->st;
    if (!m_impl->latencies.empty()) {
        std::vector<double> v = m_impl->latencies;
        std::sort(v.begin(), v.end());
        s.latencyMsP50 = v[v.size() / 2];
        s.latencyMsP99 = v[std::min(v.size() - 1, v.size() * 99 / 100)];
    }
    s.encoder = m_impl->mode;
    return s;
}

#if !OBC_HAVE_DISPLAYS

bool DisplayOutput::open(const program::VideoFormat &, QString *error)
{
    if (error)
        *error = QStringLiteral("display outputs are not available in this build (Linux with libwayland-client and libdrm, or Windows with C++/WinRT)");
    return false;
}

void DisplayOutput::close() {}

#else

bool DisplayOutput::open(const program::VideoFormat &format, QString *error)
{
    close();
    if (m_config.connector.isEmpty()) {
        if (error)
            *error = QStringLiteral("no connector set");
        return false;
    }
    m_impl->st = {};
    m_impl->st.state = State::Opening;
    m_impl->latencies.clear();
    m_impl->group = DisplayGroup::instance();
    m_impl->group->add(m_impl.get(), format);
    return true;
}

void DisplayOutput::close()
{
    const std::shared_ptr<DisplayGroup> g = m_impl->group;
    if (!g)
        return;
    g->remove(m_impl.get());
    m_active = false;
    m_impl->group.reset();
    m_impl->pending.clear();
    m_impl->mode.clear();
    m_impl->st.state = State::Off;
    m_impl->st.reason.clear();
}

#if OBC_HAVE_DRM_LEASE
namespace {

struct DumbBuffer {
    uint32_t handle = 0, fb = 0, pitch = 0;
    uint64_t size = 0;
    quint32 *pixels = nullptr;
};

bool createBuffer(int fd, int w, int h, DumbBuffer *b, QString *why)
{
    drm_mode_create_dumb create{};
    create.width = uint32_t(w);
    create.height = uint32_t(h);
    create.bpp = 32;
    if (drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &create)) {
        *why = QStringLiteral("no scan-out buffer: %1").arg(QString::fromLocal8Bit(strerror(errno)));
        return false;
    }
    b->handle = create.handle;
    b->pitch = create.pitch;
    b->size = create.size;
    if (drmModeAddFB(fd, uint32_t(w), uint32_t(h), 24, 32, b->pitch, b->handle, &b->fb)) {
        *why = QStringLiteral("no framebuffer: %1").arg(QString::fromLocal8Bit(strerror(errno)));
        return false;
    }
    drm_mode_map_dumb map{};
    map.handle = b->handle;
    if (drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &map)) {
        *why = QStringLiteral("the scan-out buffer cannot be mapped: %1").arg(QString::fromLocal8Bit(strerror(errno)));
        return false;
    }
    void *p = mmap(nullptr, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off_t(map.offset));
    if (p == MAP_FAILED) {
        *why = QStringLiteral("the scan-out buffer cannot be mapped: %1").arg(QString::fromLocal8Bit(strerror(errno)));
        return false;
    }
    b->pixels = static_cast<quint32 *>(p);
    std::memset(p, 0, b->size);
    return true;
}

void destroyBuffer(int fd, DumbBuffer *b)
{
    if (b->pixels)
        munmap(b->pixels, b->size);
    if (b->fb)
        drmModeRmFB(fd, b->fb);
    if (b->handle) {
        drm_mode_destroy_dumb destroy{};
        destroy.handle = b->handle;
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
    }
    *b = {};
}

double modeHz(const drmModeModeInfo &m)
{
    return m.htotal && m.vtotal ? m.clock * 1000.0 / (double(m.htotal) * m.vtotal) : 0;
}

// The id of an object's property, and optionally its value.
uint32_t property(int fd, uint32_t object, uint32_t type, const char *name, uint64_t *value = nullptr)
{
    uint32_t id = 0;
    drmModeObjectProperties *props = drmModeObjectGetProperties(fd, object, type);
    for (uint32_t i = 0; props && i < props->count_props && !id; ++i) {
        drmModePropertyRes *p = drmModeGetProperty(fd, props->props[i]);
        if (p && std::strcmp(p->name, name) == 0) {
            id = p->prop_id;
            if (value)
                *value = props->prop_values[i];
        }
        drmModeFreeProperty(p);
    }
    drmModeFreeObjectProperties(props);
    return id;
}

// One leased display.
struct Head {
    DisplayOutput::Impl *member = nullptr; // touched only under the group's mutex, same generation
    QString id, connector;
    OutputRequest::Signal signal = OutputRequest::Signal::Fill;
    uint32_t connectorId = 0, crtcId = 0, planeId = 0, modeBlob = 0;
    drmModeModeInfo mode{};
    std::array<DumbBuffer, 2> buffers; // the CPU path
    // The card path (OO§7.7): buffers from GBM, their framebuffers, the one a flip asks for.
    std::array<void *, ScanBuffers> bos{};
    std::array<uint32_t, ScanBuffers> cardFb{};
    std::array<int, ScanBuffers> cardFd{-1, -1, -1};
    int flipping = -1;
    // Atomic property ids.
    uint32_t pConnCrtc = 0, pCrtcMode = 0, pCrtcActive = 0, pFb = 0, pPlaneCrtc = 0, pSrcX = 0, pSrcY = 0, pSrcW = 0, pSrcH = 0, pCrtcX = 0, pCrtcY = 0,
             pCrtcW = 0, pCrtcH = 0;
    bool flipped = false;
    qint64 flipNs = 0;
    std::shared_ptr<const program::OutputFrame> frame;
};

struct FlipWait {
    std::vector<Head> *heads = nullptr;
};

void onFlip(int, unsigned, unsigned sec, unsigned usec, unsigned crtc, void *data)
{
    auto *w = static_cast<FlipWait *>(data);
    for (Head &h : *w->heads)
        if (h.crtcId == crtc) {
            h.flipped = true;
            h.flipNs = qint64(sec) * 1'000'000'000 + qint64(usec) * 1000;
        }
}

} // namespace
#endif // OBC_HAVE_DRM_LEASE

void DisplayGroup::run()
{
    bool first = true;
    while (true) {
        {
            // Several outputs open one after another: wait until the list is quiet, so one lease
            // takes them all.
            QMutexLocker lock(&mutex);
            quint64 seen = generation;
            while (!stop) {
                wake.wait(&mutex, 300);
                if (seen == generation)
                    break;
                seen = generation;
            }
            if (stop)
                break;
        }
        const QString why = session();
        bool wait = false;
        {
            QMutexLocker lock(&mutex);
            vblanks = 0; // no time base any more
            for (DisplayOutput::Impl *m : std::as_const(members)) {
                m->q->m_active = false;
                m->pending.clear();
                m->mode.clear();
                if (!why.isEmpty())
                    setState(m, State::Retrying, m->st.state == State::Retrying && !m->st.reason.isEmpty() ? m->st.reason : why);
            }
            if (stop)
                break;
            wait = !why.isEmpty();
        }
        if (wait) {
            if (first)
                qCWarning(lcDisplay).noquote() << "display outputs:" << why;
            first = false;
            QMutexLocker lock(&mutex);
            if (!stop)
                wake.wait(&mutex, 2000);
            if (stop)
                break;
        }
    }
}

#if OBC_HAVE_DRM_LEASE
QString DisplayGroup::session()
{
    // The members now; the lease lives until they change.
    std::vector<Head> heads;
    quint64 mine = 0;
    program::VideoFormat fmt;
    QStringList wanted;
    {
        QMutexLocker lock(&mutex);
        mine = generation;
        fmt = format;
        for (DisplayOutput::Impl *m : std::as_const(members)) {
            Head h;
            h.member = m;
            h.id = m->q->id();
            h.connector = m->q->config().connector;
            h.signal = m->q->config().signal;
            if (wanted.contains(h.connector)) {
                setState(m, State::Failed, QStringLiteral("%1 is used by another display output").arg(h.connector));
                continue;
            }
            wanted << h.connector;
            heads.push_back(h);
        }
    }
    if (heads.empty())
        return QStringLiteral("no display output with a connector of its own");
    // Those the compositor offers; the others wait (and are taken in when they are offered).
    const QStringList offeredNow = DrmLease::offered(wanted);
    std::vector<Head> missing;
    for (auto it = heads.begin(); it != heads.end();)
        if (!offeredNow.contains(it->connector)) {
            missing.push_back(*it);
            it = heads.erase(it);
        } else {
            ++it;
        }
    auto current = [&] { return !stop && generation == mine; }; // under the mutex
    {
        QMutexLocker lock(&mutex);
        if (!current())
            return {};
        for (const Head &h : missing)
            setState(h.member, State::Retrying, QStringLiteral("%1 is not offered for lease (it is part of the desktop or not connected)").arg(h.connector));
    }
    if (heads.empty())
        return QStringLiteral("no connector is offered for lease");
    QStringList names;
    for (const Head &h : heads)
        names << h.connector;
    QString why;
    std::unique_ptr<DrmLease> lease = DrmLease::acquire(names, &why);
    if (!lease)
        return why;
    const int fd = lease->fd();
    const int w = fmt.size.width(), ht = fmt.size.height();
    auto cleanup = [&] {
        for (Head &h : heads) {
            for (DumbBuffer &b : h.buffers)
                destroyBuffer(fd, &b);
            if (h.modeBlob)
                drmModeDestroyPropertyBlob(fd, h.modeBlob);
        }
    };
    // Atomic commits when the lease has them (one commit for every display), else one call per display.
    const bool caps = drmSetClientCap(fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) == 0 && drmSetClientCap(fd, DRM_CLIENT_CAP_ATOMIC, 1) == 0;
    drmModeRes *res = drmModeGetResources(fd);
    if (!res || res->count_crtcs < int(heads.size())) {
        if (res)
            drmModeFreeResources(res);
        return QStringLiteral("the lease of %1 has too few display controllers").arg(names.join(QStringLiteral(", ")));
    }
    const double want = fmt.clockRate.toDouble();
    quint32 usedCrtcs = 0;
    for (Head &h : heads) {
        h.connectorId = lease->connectorId(h.connector);
        drmModeConnector *conn = h.connectorId ? drmModeGetConnector(fd, h.connectorId) : nullptr;
        if (!conn) {
            drmModeFreeResources(res);
            return QStringLiteral("%1 cannot be read").arg(h.connector);
        }
        // The program format's size, progressive, at its clock rate (a field rate for interlaced
        // formats, OD6): the mode whose refresh is nearest, within 0.1 %.
        double best = 1e9;
        for (int i = 0; i < conn->count_modes; ++i) {
            const drmModeModeInfo &m = conn->modes[i];
            if (m.hdisplay != w || m.vdisplay != ht || (m.flags & DRM_MODE_FLAG_INTERLACE))
                continue;
            const double diff = std::abs(modeHz(m) - want);
            if (diff < best) {
                best = diff;
                h.mode = m;
            }
        }
        // A display controller this connector can use and no other head has.
        quint32 possible = 0;
        for (int e = 0; e < conn->count_encoders; ++e)
            if (drmModeEncoder *enc = drmModeGetEncoder(fd, conn->encoders[e])) {
                possible |= enc->possible_crtcs;
                drmModeFreeEncoder(enc);
            }
        drmModeFreeConnector(conn);
        if (best > want * 0.001) {
            drmModeFreeResources(res);
            return QStringLiteral("the display on %1 has no %2 x %3 mode at %4 Hz").arg(h.connector).arg(w).arg(ht).arg(want, 0, 'f', 2);
        }
        int crtcIndex = -1;
        for (int c = 0; c < res->count_crtcs && crtcIndex < 0; ++c)
            if ((possible & (1u << c)) && !(usedCrtcs & (1u << c)))
                crtcIndex = c;
        if (crtcIndex < 0) {
            drmModeFreeResources(res);
            return QStringLiteral("no display controller for %1 in the lease").arg(h.connector);
        }
        usedCrtcs |= 1u << crtcIndex;
        h.crtcId = res->crtcs[crtcIndex];
        // Its primary plane and the property ids of an atomic commit.
        if (caps)
            if (drmModePlaneRes *planes = drmModeGetPlaneResources(fd)) {
                for (uint32_t p = 0; p < planes->count_planes && !h.planeId; ++p) {
                    drmModePlane *plane = drmModeGetPlane(fd, planes->planes[p]);
                    uint64_t type = 0;
                    if (plane && (plane->possible_crtcs & (1u << crtcIndex)) && property(fd, plane->plane_id, DRM_MODE_OBJECT_PLANE, "type", &type)
                        && type == DRM_PLANE_TYPE_PRIMARY)
                        h.planeId = plane->plane_id;
                    drmModeFreePlane(plane);
                }
                drmModeFreePlaneResources(planes);
            }
        if (h.planeId) {
            h.pConnCrtc = property(fd, h.connectorId, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID");
            h.pCrtcMode = property(fd, h.crtcId, DRM_MODE_OBJECT_CRTC, "MODE_ID");
            h.pCrtcActive = property(fd, h.crtcId, DRM_MODE_OBJECT_CRTC, "ACTIVE");
            const auto pp = [&](const char *n) { return property(fd, h.planeId, DRM_MODE_OBJECT_PLANE, n); };
            h.pFb = pp("FB_ID");
            h.pPlaneCrtc = pp("CRTC_ID");
            h.pSrcX = pp("SRC_X");
            h.pSrcY = pp("SRC_Y");
            h.pSrcW = pp("SRC_W");
            h.pSrcH = pp("SRC_H");
            h.pCrtcX = pp("CRTC_X");
            h.pCrtcY = pp("CRTC_Y");
            h.pCrtcW = pp("CRTC_W");
            h.pCrtcH = pp("CRTC_H");
        }
    }
    drmModeFreeResources(res);
    // The pictures: drawn on the card into buffers from GBM when the renderer can (OO§7.7),
    // else copied through the CPU into dumb buffers.
    bool onCard = false;
    quint64 serial = 0;
#if OBC_HAVE_GBM
    gbm_device *gbm = nullptr;
    auto dropCard = [&] {
        {
            QMutexLocker lock(&mutex);
            for (Head &h : heads)
                if (members.contains(h.member)) {
                    if (h.member->scanSerial == serial) {
                        h.member->scanSerial = 0;
                        h.member->drawn.clear();
                        h.member->ticks.clear();
                        h.member->front = -1;
                    }
                    h.member->q->m_onCard = false;
                }
        }
        for (Head &h : heads)
            for (int i = 0; i < ScanBuffers; ++i) {
                if (h.cardFb[size_t(i)])
                    drmModeRmFB(fd, h.cardFb[size_t(i)]);
                if (h.cardFd[size_t(i)] >= 0)
                    ::close(h.cardFd[size_t(i)]);
                if (h.bos[size_t(i)])
                    gbm_bo_destroy(static_cast<gbm_bo *>(h.bos[size_t(i)]));
                h.cardFb[size_t(i)] = 0;
                h.cardFd[size_t(i)] = -1;
                h.bos[size_t(i)] = nullptr;
            }
        if (gbm)
            gbm_device_destroy(gbm);
        gbm = nullptr;
        onCard = false;
    };
    {
        // What the renderer can draw into (it says so when the output is attached to it).
        QList<quint64> modifiers;
        {
            QMutexLocker lock(&mutex);
            const qint64 until = program::monotonicNs() + 1'500'000'000;
            auto known = [&] { return std::all_of(heads.begin(), heads.end(), [](const Head &h) { return h.member->rendererKnown; }); };
            while (current() && !known() && program::monotonicNs() < until)
                wake.wait(&mutex, 100);
            if (!current())
                return {};
            if (known()) {
                modifiers = heads[0].member->modifiers;
                for (const Head &h : heads)
                    for (auto it = modifiers.begin(); it != modifiers.end();)
                        it = h.member->modifiers.contains(*it) ? std::next(it) : modifiers.erase(it);
            }
        }
        QString cardWhy;
        if (modifiers.isEmpty())
            cardWhy = QStringLiteral("the renderer cannot draw into scan-out buffers");
        else if (qEnvironmentVariable("OBC_DISPLAY_PATH") == QLatin1String("copy"))
            cardWhy = QStringLiteral("OBC_DISPLAY_PATH=copy");
        else if (!(gbm = gbm_create_device(fd)))
            cardWhy = QStringLiteral("no GBM device on the lease");
        if (cardWhy.isEmpty()) {
            QList<uint64_t> mods;
            for (quint64 m : std::as_const(modifiers))
                mods.append(m);
            for (Head &h : heads) {
                for (int i = 0; i < ScanBuffers && cardWhy.isEmpty(); ++i) {
                    gbm_bo *bo = gbm_bo_create_with_modifiers2(gbm, uint32_t(w), uint32_t(ht), GBM_FORMAT_XRGB8888, mods.constData(), unsigned(mods.size()),
                                                               GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
                    if (!bo) {
                        cardWhy = QStringLiteral("no scan-out buffer from GBM: %1").arg(QString::fromLocal8Bit(strerror(errno)));
                        break;
                    }
                    h.bos[size_t(i)] = bo;
                    if (gbm_bo_get_plane_count(bo) != 1) {
                        cardWhy = QStringLiteral("the scan-out buffer has several planes");
                        break;
                    }
                    uint32_t handles[4] = {gbm_bo_get_handle(bo).u32}, strides[4] = {gbm_bo_get_stride_for_plane(bo, 0)}, offsets[4] = {gbm_bo_get_offset(bo, 0)};
                    uint64_t mod[4] = {gbm_bo_get_modifier(bo)};
                    if (drmModeAddFB2WithModifiers(fd, uint32_t(w), uint32_t(ht), DRM_FORMAT_XRGB8888, handles, strides, offsets, mod, &h.cardFb[size_t(i)],
                                                   DRM_MODE_FB_MODIFIERS)) {
                        cardWhy = QStringLiteral("no framebuffer over the GBM buffer: %1").arg(QString::fromLocal8Bit(strerror(errno)));
                        break;
                    }
                    h.cardFd[size_t(i)] = gbm_bo_get_fd(bo);
                    if (h.cardFd[size_t(i)] < 0)
                        cardWhy = QStringLiteral("the GBM buffer has no dma-buf");
                }
                if (!cardWhy.isEmpty())
                    break;
            }
        }
        if (cardWhy.isEmpty()) {
            // The renderer imports the buffers and clears them; then they can be shown.
            QMutexLocker lock(&mutex);
            if (!current()) {
                lock.unlock();
                dropCard();
                return {};
            }
            static quint64 serials = 0;
            serial = ++serials;
            for (Head &h : heads) {
                DisplayOutput::Impl *m = h.member;
                for (int i = 0; i < ScanBuffers; ++i) {
                    gbm_bo *bo = static_cast<gbm_bo *>(h.bos[size_t(i)]);
                    m->scan[size_t(i)] = {h.cardFd[size_t(i)], gbm_bo_get_modifier(bo), gbm_bo_get_stride_for_plane(bo, 0), gbm_bo_get_offset(bo, 0)};
                }
                m->scanSize = QSize(w, ht);
                m->drawn.clear();
                m->ticks.clear();
                m->front = 0;
                m->flight = m->released = -1;
                m->scanReady = m->scanFailed = 0;
                m->scanSerial = serial;
            }
            const qint64 until = program::monotonicNs() + 3'000'000'000;
            auto ready = [&] { return std::all_of(heads.begin(), heads.end(), [&](const Head &h) { return h.member->scanReady == serial; }); };
            auto failed = [&] { return std::any_of(heads.begin(), heads.end(), [&](const Head &h) { return h.member->scanFailed == serial; }); };
            while (current() && !ready() && !failed() && program::monotonicNs() < until)
                wake.wait(&mutex, 100);
            if (!current()) {
                lock.unlock();
                dropCard();
                return {};
            }
            if (failed())
                cardWhy = QStringLiteral("the renderer could not import the scan-out buffers");
            else if (!ready())
                cardWhy = QStringLiteral("the renderer did not take the scan-out buffers (is the program running?)");
            else
                onCard = true;
        }
        if (!onCard) {
            dropCard();
            qCInfo(lcDisplay).noquote() << "displays" << names.join(QStringLiteral(", ")) << "are not drawn on the card (" << cardWhy
                                        << "): the picture is copied through the CPU";
        }
    }
    auto cleanupAll = [&] {
        dropCard();
        cleanup();
    };
#else
    auto cleanupAll = [&] { cleanup(); };
#endif
    if (!onCard)
        for (Head &h : heads)
            for (DumbBuffer &b : h.buffers)
                if (!createBuffer(fd, w, ht, &b, &why)) {
                    cleanupAll();
                    return why;
                }
    auto firstFb = [&](const Head &h) { return onCard ? h.cardFb[0] : h.buffers[0].fb; };
    bool useAtomic = caps;
    for (const Head &h : heads)
        useAtomic = useAtomic && h.planeId && h.pConnCrtc && h.pCrtcMode && h.pCrtcActive && h.pFb && h.pPlaneCrtc && h.pSrcW && h.pSrcH && h.pCrtcW && h.pCrtcH;
    // The modes: every display in one commit, so that their timings start together.
    auto addPlane = [&](drmModeAtomicReq *req, const Head &h, uint32_t fb) {
        drmModeAtomicAddProperty(req, h.planeId, h.pFb, fb);
        drmModeAtomicAddProperty(req, h.planeId, h.pPlaneCrtc, fb ? h.crtcId : 0);
        drmModeAtomicAddProperty(req, h.planeId, h.pSrcX, 0);
        drmModeAtomicAddProperty(req, h.planeId, h.pSrcY, 0);
        drmModeAtomicAddProperty(req, h.planeId, h.pSrcW, fb ? uint64_t(w) << 16 : 0);
        drmModeAtomicAddProperty(req, h.planeId, h.pSrcH, fb ? uint64_t(ht) << 16 : 0);
        drmModeAtomicAddProperty(req, h.planeId, h.pCrtcX, 0);
        drmModeAtomicAddProperty(req, h.planeId, h.pCrtcY, 0);
        drmModeAtomicAddProperty(req, h.planeId, h.pCrtcW, fb ? uint64_t(w) : 0);
        drmModeAtomicAddProperty(req, h.planeId, h.pCrtcH, fb ? uint64_t(ht) : 0);
    };
    if (useAtomic) {
        drmModeAtomicReq *req = drmModeAtomicAlloc();
        for (Head &h : heads) {
            drmModeCreatePropertyBlob(fd, &h.mode, sizeof h.mode, &h.modeBlob);
            drmModeAtomicAddProperty(req, h.connectorId, h.pConnCrtc, h.crtcId);
            drmModeAtomicAddProperty(req, h.crtcId, h.pCrtcMode, h.modeBlob);
            drmModeAtomicAddProperty(req, h.crtcId, h.pCrtcActive, 1);
            addPlane(req, h, firstFb(h));
        }
        if (drmModeAtomicCommit(fd, req, DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr)) {
            qCInfo(lcDisplay).noquote() << "atomic mode set refused (" << strerror(errno) << "): one call per display";
            useAtomic = false;
        }
        drmModeAtomicFree(req);
    }
    if (!useAtomic)
        for (Head &h : heads) {
            uint32_t connectors[1] = {h.connectorId};
            if (drmModeSetCrtc(fd, h.crtcId, firstFb(h), 0, 0, connectors, 1, &h.mode)) {
                why = QStringLiteral("the mode cannot be set on %1: %2").arg(h.connector, QString::fromLocal8Bit(strerror(errno)));
                cleanupAll();
                return why;
            }
        }
    const qint64 periodNs = qint64(1e9 / modeHz(heads[0].mode));
    {
        QMutexLocker lock(&mutex);
        if (!current()) {
            lock.unlock();
            cleanupAll();
            return {};
        }
        atomic = useAtomic;
        modePeriodNs = periodNs;
        vblanks = 0;
        phaseNs = 0;
        skewMs = 0;
        for (Head &h : heads) {
            h.member->mode = QStringLiteral("%1x%2 %3 Hz").arg(w).arg(ht).arg(modeHz(h.mode), 0, 'f', 3);
            ++h.member->st.connections;
            setState(h.member, State::Running);
            h.member->q->m_onCard = onCard;
            h.member->q->m_active = true;
        }
    }
    qCInfo(lcDisplay).noquote() << "displays" << names.join(QStringLiteral(", ")) << "leased together,"
                                << (useAtomic ? "one commit per frame," : "one flip call per display,")
                                << (onCard ? "drawn on the card" : "copied through the CPU");
    drmEventContext events{};
    events.version = 3;
    events.page_flip_handler2 = onFlip;
    FlipWait flipWait{&heads};
    int front = 0;
    qint64 cardTickNs = 0;
    qint64 lastFlipNs = 0, lastOfferCheck = program::monotonicNs();
    QString ended;
    bool changed = false;
    while (true) {
        // The newest program frame every display has a picture of (fill and key of one frame).
        bool have = false;
        {
            QMutexLocker lock(&mutex);
            auto common = [&]() -> qint64 {
                qint64 found = -1;
                if (onCard) {
                    for (auto it = heads[0].member->drawn.rbegin(); it != heads[0].member->drawn.rend() && found < 0; ++it) {
                        bool all = true;
                        for (size_t i = 1; i < heads.size() && all; ++i)
                            all = heads[i].member->drawn.count(it->first) > 0;
                        if (all)
                            found = it->first;
                    }
                    return found;
                }
                for (auto it = heads[0].member->pending.rbegin(); it != heads[0].member->pending.rend() && found < 0; ++it) {
                    bool all = true;
                    for (size_t i = 1; i < heads.size() && all; ++i)
                        all = heads[i].member->pending.count(it->first) > 0;
                    if (all)
                        found = it->first;
                }
                return found;
            };
            // The renderer went away, or lost the buffers: start again (then through the CPU).
            if (onCard && current())
                for (const Head &h : heads)
                    if (h.member->scanFailed == serial) {
                        changed = true;
                        ended = QStringLiteral("the renderer no longer draws into the scan-out buffers");
                    }
            if (!ended.isEmpty())
                break;
            if (current() && common() < 0)
                wake.wait(&mutex, 200);
            if (!current()) {
                changed = !stop;
                break;
            }
            const qint64 n = common();
            if (n >= 0 && onCard) {
                for (Head &h : heads) {
                    DisplayOutput::Impl *m = h.member;
                    h.flipping = m->drawn[n];
                    m->flight = h.flipping;
                    cardTickNs = m->ticks.count(n) ? m->ticks[n] : 0;
                    for (auto it = m->drawn.begin(); it != m->drawn.end() && it->first <= n;) {
                        if (it->first < n)
                            ++m->st.framesDroppedInternal; // an older picture never shown
                        it = m->drawn.erase(it);
                    }
                    for (auto it = m->ticks.begin(); it != m->ticks.end() && it->first <= n;)
                        it = m->ticks.erase(it);
                }
                have = true;
            } else if (n >= 0) {
                for (Head &h : heads) {
                    auto &p = h.member->pending;
                    h.frame = p[n];
                    for (auto it = p.begin(); it != p.end() && it->first <= n;) {
                        if (it->first < n)
                            ++h.member->st.framesDroppedInternal; // an older picture never shown
                        it = p.erase(it);
                    }
                }
                have = true;
            }
        }
        if (!have) {
            if (lease->revoked()) {
                ended = QStringLiteral("%1 taken back by the desktop").arg(names.join(QStringLiteral(", ")));
                break;
            }
            // A display that was not offered before: take it into the lease.
            if (!missing.empty() && program::monotonicNs() - lastOfferCheck > 2'000'000'000) {
                lastOfferCheck = program::monotonicNs();
                QStringList waiting;
                for (const Head &h : missing)
                    waiting << h.connector;
                if (!DrmLease::offered(waiting).isEmpty()) {
                    changed = true;
                    break;
                }
            }
            continue;
        }
        const int back = front ^ 1;
        qint64 tickNs = cardTickNs;
        bool usable = true;
        for (Head &h : heads) {
            if (onCard)
                break; // the pictures are in the buffers already
            const program::OutputFrame &f = *h.frame;
            if (f.size != fmt.size || f.pixel != OutputRequest::Pixel::RGBA8 || !f.planes[0]) {
                usable = false;
                break;
            }
            DumbBuffer &b = h.buffers[size_t(back)];
            for (int y = 0; y < ht; ++y) {
                const int sy = f.bottomUp ? ht - 1 - y : y;
                convertDisplayRow(f.planes[0] + qsizetype(sy) * f.strides[0], reinterpret_cast<quint32 *>(reinterpret_cast<uchar *>(b.pixels) + size_t(y) * b.pitch),
                                  w, h.signal);
            }
            tickNs = f.tickNs;
        }
        for (Head &h : heads) {
            h.frame.reset(); // the read-back slots return to their rings
            h.flipped = false;
        }
        if (!usable)
            continue;
        const qint64 submitNs = program::monotonicNs();
        int failed = 0;
        if (useAtomic) {
            drmModeAtomicReq *req = drmModeAtomicAlloc();
            for (Head &h : heads)
                drmModeAtomicAddProperty(req, h.planeId, h.pFb, onCard ? h.cardFb[size_t(h.flipping)] : h.buffers[size_t(back)].fb);
            if (drmModeAtomicCommit(fd, req, DRM_MODE_PAGE_FLIP_EVENT | DRM_MODE_ATOMIC_NONBLOCK, &flipWait))
                failed = errno;
            drmModeAtomicFree(req);
        } else {
            for (Head &h : heads)
                if (drmModePageFlip(fd, h.crtcId, onCard ? h.cardFb[size_t(h.flipping)] : h.buffers[size_t(back)].fb, DRM_MODE_PAGE_FLIP_EVENT, &flipWait))
                    failed = errno;
        }
        if (failed && onCard) {
            QMutexLocker lock(&mutex);
            if (current())
                for (Head &h : heads)
                    h.member->flight = -1; // not shown: free again
        }
        if (failed == EBUSY)
            continue; // a flip is still pending: this frame is skipped
        if (failed) {
            ended = QStringLiteral("%1: the frame cannot be shown (%2)").arg(names.join(QStringLiteral(", ")), QString::fromLocal8Bit(strerror(failed)));
            break;
        }
        // The flips happen at the next vertical blank of each display.
        const qint64 deadline = program::monotonicNs() + 1'000'000'000;
        auto allFlipped = [&] { return std::all_of(heads.begin(), heads.end(), [](const Head &h) { return h.flipped; }); };
        bool quit = false;
        while (!allFlipped() && program::monotonicNs() < deadline && !quit) {
            pollfd p{fd, POLLIN, 0};
            if (::poll(&p, 1, 100) > 0)
                drmHandleEvent(fd, &events);
            QMutexLocker lock(&mutex);
            quit = stop;
        }
        if (!allFlipped()) {
            if (quit)
                break;
            ended = QStringLiteral("%1 stopped showing frames").arg(names.join(QStringLiteral(", ")));
            break;
        }
        front = back;
        const qint64 flipNs = heads[0].flipNs;
        {
            QMutexLocker lock(&mutex);
            if (!current()) {
                changed = !stop;
                break;
            }
            for (Head &h : heads) {
                DisplayOutput::Impl *m = h.member;
                if (onCard) {
                    m->released = m->front;
                    m->front = h.flipping; // the buffer shown before is free for the renderer again
                    m->flight = -1;
                }
                ++m->st.framesDelivered;
                const double ms = double(h.flipNs - tickNs) / 1e6;
                if (m->latencies.size() < 1024)
                    m->latencies.push_back(ms);
                else
                    m->latencies[m->latencyAt++ % 1024] = ms;
                // A longer gap than one and a half periods: the display repeated a frame.
                if (lastFlipNs && flipNs - lastFlipNs > periodNs * 3 / 2)
                    m->st.framesRepeated += quint64((flipNs - lastFlipNs + periodNs / 2) / periodNs - 1);
            }
            // The time base of the program clock (OO§7.5), and its phase: a frame handed over
            // less than 35 % of a period before its blank moves the ticks earlier, more than
            // 65 % later, by 50 µs per frame.
            vblankNs = flipNs;
            ++vblanks;
            const qint64 margin = flipNs - submitNs;
            marginMs = double(margin) / 1e6;
            if (margin < periodNs * 35 / 100)
                phaseNs -= 50'000;
            else if (margin > periodNs * 65 / 100)
                phaseNs += 50'000;
            phaseNs %= periodNs;
            // How far apart the displays' blanks are (0 when their timings run together).
            skewMs = double(heads.back().flipNs - flipNs) / 1e6;
        }
        lastFlipNs = flipNs;
    }
    {
        QMutexLocker lock(&mutex);
        if (generation == mine)
            for (Head &h : heads)
                h.member->q->m_active = false;
    }
    // Black, then off, before the displays go back (best effort); then the buffers and the lease.
    // (Drawn on the card there is no black picture to show first: the displays are switched off.)
    const int last = front ^ 1;
    if (!onCard)
        for (Head &h : heads)
            std::memset(h.buffers[size_t(last)].pixels, 0, h.buffers[size_t(last)].size);
    if (useAtomic) {
        drmModeAtomicReq *req = drmModeAtomicAlloc();
        if (!onCard) {
            for (Head &h : heads)
                drmModeAtomicAddProperty(req, h.planeId, h.pFb, h.buffers[size_t(last)].fb);
            drmModeAtomicCommit(fd, req, 0, nullptr);
        }
        drmModeAtomicFree(req);
        req = drmModeAtomicAlloc();
        for (Head &h : heads) {
            addPlane(req, h, 0);
            drmModeAtomicAddProperty(req, h.connectorId, h.pConnCrtc, 0);
            drmModeAtomicAddProperty(req, h.crtcId, h.pCrtcActive, 0);
            drmModeAtomicAddProperty(req, h.crtcId, h.pCrtcMode, 0);
        }
        drmModeAtomicCommit(fd, req, DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr);
        drmModeAtomicFree(req);
    } else {
        for (Head &h : heads) {
            uint32_t connectors[1] = {h.connectorId};
            if (!onCard)
                drmModeSetCrtc(fd, h.crtcId, h.buffers[size_t(last)].fb, 0, 0, connectors, 1, &h.mode);
            drmModeSetCrtc(fd, h.crtcId, 0, 0, 0, nullptr, 0, nullptr);
        }
    }
    cleanupAll();
    Q_UNUSED(changed);
    return ended;
}

#else // OBC_HAVE_WIN_DISPLAY

// OO§7.8: the Windows session. The displays are acquired together, their modes set in one
// change; each program frame is read back, converted and copied into the back picture of every
// display, and all are shown at the next vertical blank. Written from the system's
// documentation and not run on a display Windows hands over.
QString DisplayGroup::session()
{
    struct Head {
        DisplayOutput::Impl *member = nullptr; // touched only under the group's mutex, same generation
        QString id, connector;
        OutputRequest::Signal signal = OutputRequest::Signal::Fill;
        std::shared_ptr<const program::OutputFrame> frame;
    };
    std::vector<Head> heads;
    quint64 mine = 0;
    program::VideoFormat fmt;
    QStringList wanted;
    {
        QMutexLocker lock(&mutex);
        mine = generation;
        fmt = format;
        for (DisplayOutput::Impl *m : std::as_const(members)) {
            Head h;
            h.member = m;
            h.id = m->q->id();
            h.connector = m->q->config().connector;
            h.signal = m->q->config().signal;
            if (wanted.contains(h.connector)) {
                setState(m, State::Failed, QStringLiteral("%1 is used by another display output").arg(h.connector));
                continue;
            }
            wanted << h.connector;
            heads.push_back(h);
        }
    }
    if (heads.empty())
        return QStringLiteral("no display output with a connector of its own");
    // Those Windows keeps off the desktop; the others wait (and are taken in when they are).
    auto offered = [](const QStringList &of) {
        QStringList out;
        for (const DisplayConnector &c : winDisplayConnectors(nullptr))
            if (c.state == QLatin1String("leasable") && of.contains(c.name))
                out << c.name;
        return out;
    };
    const QStringList offeredNow = offered(wanted);
    std::vector<Head> missing;
    for (auto it = heads.begin(); it != heads.end();)
        if (!offeredNow.contains(it->connector)) {
            missing.push_back(*it);
            it = heads.erase(it);
        } else {
            ++it;
        }
    auto current = [&] { return !stop && generation == mine; }; // under the mutex
    {
        QMutexLocker lock(&mutex);
        if (!current())
            return {};
        for (const Head &h : missing)
            setState(h.member, State::Retrying, QStringLiteral("%1 is not offered (it is part of the desktop or not connected)").arg(h.connector));
    }
    if (heads.empty())
        return QStringLiteral("no display is offered: Windows keeps none off the desktop");
    QStringList names;
    for (const Head &h : heads)
        names << h.connector;
    QString why;
    const int w = fmt.size.width(), ht = fmt.size.height();
    std::unique_ptr<WinDisplays> displays = WinDisplays::acquire(names, fmt.size, fmt.clockRate.toDouble(), &why);
    if (!displays)
        return why;
    const double hz = displays->refreshHz(0);
    const qint64 periodNs = qint64(1e9 / (hz > 0 ? hz : fmt.clockRate.toDouble()));
    {
        QMutexLocker lock(&mutex);
        if (!current())
            return {};
        atomic = false;
        modePeriodNs = periodNs;
        vblanks = 0;
        phaseNs = 0;
        skewMs = 0;
        for (size_t i = 0; i < heads.size(); ++i) {
            Head &h = heads[i];
            h.member->mode = QStringLiteral("%1x%2 %3 Hz").arg(w).arg(ht).arg(displays->refreshHz(int(i)), 0, 'f', 3);
            ++h.member->st.connections;
            setState(h.member, State::Running);
            h.member->q->m_onCard = false;
            h.member->q->m_active = true;
        }
    }
    qCInfo(lcDisplay).noquote() << "displays" << names.join(QStringLiteral(", ")) << "acquired together, copied through the CPU";
    std::vector<quint32> picture(size_t(w) * size_t(ht));
    qint64 lastFlipNs = 0, lastOfferCheck = program::monotonicNs();
    QString ended;
    while (true) {
        // The newest program frame every display has a picture of (fill and key of one frame).
        bool have = false;
        {
            QMutexLocker lock(&mutex);
            auto common = [&]() -> qint64 {
                qint64 found = -1;
                for (auto it = heads[0].member->pending.rbegin(); it != heads[0].member->pending.rend() && found < 0; ++it) {
                    bool all = true;
                    for (size_t i = 1; i < heads.size() && all; ++i)
                        all = heads[i].member->pending.count(it->first) > 0;
                    if (all)
                        found = it->first;
                }
                return found;
            };
            if (current() && common() < 0)
                wake.wait(&mutex, 200);
            if (!current())
                break;
            const qint64 n = common();
            if (n >= 0) {
                for (Head &h : heads) {
                    auto &p = h.member->pending;
                    h.frame = p[n];
                    for (auto it = p.begin(); it != p.end() && it->first <= n;) {
                        if (it->first < n)
                            ++h.member->st.framesDroppedInternal; // an older picture never shown
                        it = p.erase(it);
                    }
                }
                have = true;
            }
        }
        if (!have) {
            // A display that was not offered before: take it in.
            if (!missing.empty() && program::monotonicNs() - lastOfferCheck > 2'000'000'000) {
                lastOfferCheck = program::monotonicNs();
                QStringList waiting;
                for (const Head &h : missing)
                    waiting << h.connector;
                if (!offered(waiting).isEmpty())
                    break;
            }
            continue;
        }
        qint64 tickNs = 0;
        bool usable = true;
        for (size_t i = 0; i < heads.size() && usable && ended.isEmpty(); ++i) {
            Head &h = heads[i];
            const program::OutputFrame &f = *h.frame;
            if (f.size != fmt.size || f.pixel != OutputRequest::Pixel::RGBA8 || !f.planes[0]) {
                usable = false;
                break;
            }
            for (int y = 0; y < ht; ++y) {
                const int sy = f.bottomUp ? ht - 1 - y : y;
                convertDisplayRow(f.planes[0] + qsizetype(sy) * f.strides[0], picture.data() + size_t(y) * size_t(w), w, h.signal);
            }
            tickNs = f.tickNs;
            if (!displays->upload(int(i), picture.data(), &why))
                ended = QStringLiteral("%1: the picture cannot be filled (%2)").arg(h.connector, why);
        }
        for (Head &h : heads)
            h.frame.reset(); // the read-back slots return to their rings
        if (!ended.isEmpty())
            break;
        if (!usable)
            continue;
        const qint64 submitNs = program::monotonicNs();
        if (!displays->present(&why)) {
            ended = QStringLiteral("%1: the frame cannot be shown (%2)").arg(names.join(QStringLiteral(", ")), why);
            break;
        }
        const qint64 flipNs = program::monotonicNs(); // just after the first display's blank
        {
            QMutexLocker lock(&mutex);
            if (!current())
                break;
            for (Head &h : heads) {
                DisplayOutput::Impl *m = h.member;
                ++m->st.framesDelivered;
                const double ms = double(flipNs - tickNs) / 1e6;
                if (m->latencies.size() < 1024)
                    m->latencies.push_back(ms);
                else
                    m->latencies[m->latencyAt++ % 1024] = ms;
                // A longer gap than one and a half periods: the display repeated a frame.
                if (lastFlipNs && flipNs - lastFlipNs > periodNs * 3 / 2)
                    m->st.framesRepeated += quint64((flipNs - lastFlipNs + periodNs / 2) / periodNs - 1);
            }
            // The time base of the program clock (OO§7.5) and its phase, as on Linux.
            vblankNs = flipNs;
            ++vblanks;
            const qint64 margin = flipNs - submitNs;
            marginMs = double(margin) / 1e6;
            if (margin < periodNs * 35 / 100)
                phaseNs -= 50'000;
            else if (margin > periodNs * 65 / 100)
                phaseNs += 50'000;
            phaseNs %= periodNs;
        }
        lastFlipNs = flipNs;
    }
    {
        QMutexLocker lock(&mutex);
        if (generation == mine)
            for (Head &h : heads)
                h.member->q->m_active = false;
    }
    // Black before the displays go back (best effort).
    std::fill(picture.begin(), picture.end(), 0u);
    bool black = true;
    for (size_t i = 0; i < heads.size() && black; ++i)
        black = displays->upload(int(i), picture.data(), &why);
    if (black)
        displays->present(&why);
    displays.reset();
    return ended;
}

#endif // OBC_HAVE_DRM_LEASE / OBC_HAVE_WIN_DISPLAY

#endif // OBC_HAVE_DISPLAYS

} // namespace obc::output
