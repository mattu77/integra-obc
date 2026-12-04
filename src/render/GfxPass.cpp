#include "GfxPass.h"

#include "LiveInputs.h"
#include "Renderer.h"

#include <QElapsedTimer>
#include <QFile>
#include <QLoggingCategory>
#include <QMutex>

#include <rhi/qrhi.h>

#include <atomic>

Q_LOGGING_CATEGORY(lcGfxPass, "obc.gfx.render")

namespace obc::render {

namespace gfx {

namespace {

QMutex &sourceMutex()
{
    static QMutex m;
    return m;
}

Source &source()
{
    static Source s;
    return s;
}

Ahead &aheadFunction()
{
    static Ahead a;
    return a;
}

std::array<std::atomic<quint64>, Channels + 1> &rendered()
{
    static std::array<std::atomic<quint64>, Channels + 1> r{};
    return r;
}

} // namespace

void setSource(Source s, Ahead a)
{
    QMutexLocker lock(&sourceMutex());
    source() = std::move(s);
    aheadFunction() = std::move(a);
}

bool hasSource()
{
    QMutexLocker lock(&sourceMutex());
    return bool(source());
}

Frame frame(int channel, qint64 timeNs)
{
    Source s;
    {
        QMutexLocker lock(&sourceMutex());
        s = source();
    }
    return s && channel >= 1 && channel <= Channels ? s(channel, timeNs) : Frame{};
}

void ahead(int channel, qint64 nextNs)
{
    Ahead a;
    {
        QMutexLocker lock(&sourceMutex());
        a = aheadFunction();
    }
    if (a && channel >= 1 && channel <= Channels)
        a(channel, nextNs);
}

quint64 framesRendered(int channel)
{
    return channel >= 1 && channel <= Channels ? rendered()[size_t(channel)].load() : 0;
}

} // namespace gfx

namespace {

QShader loadShader(const QString &name)
{
    QFile f(QStringLiteral(":/obcrender/shaders/") + name + QStringLiteral(".qsb"));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

} // namespace

struct GfxPass::Channel {
    std::unique_ptr<SceneRenderer> renderer; // the channel's scene pass (shares this GfxPass)
    quint64 preparedFrame = 0; // the root frame the channel was last looked at
    quint64 version = 0;       // the evaluation drawn
    bool drawing = false;      // being drawn (a cycle draws nothing)
    bool hasPicture = false;   // `picture` holds the channel's scene of this frame
    int settle = 0;            // further draws of a still scene that reads its history (SSR, TAA)
    // The picture: straight RGBA8, top row first (as an uploaded Live picture).
    QRhiTexture *picture = nullptr;
    QRhiTextureRenderTarget *rt = nullptr;
    QRhiRenderPassDescriptor *rp = nullptr;
    QRhiGraphicsPipeline *pipeline = nullptr;
    QRhiShaderResourceBindings *srb = nullptr;
    QRhiTexture *srbFrame = nullptr; // the nested frame `srb` samples
    quint64 pictureSerial = 0;       // grows with every draw into `picture`
    // A mipmapped copy for slots that filter with mip levels.
    QRhiTexture *mipmapped = nullptr;
    quint64 mipSerial = 0;

    void releaseTarget()
    {
        delete srb;
        delete pipeline;
        delete rt;
        delete rp;
        srb = nullptr;
        pipeline = nullptr;
        rt = nullptr;
        rp = nullptr;
        srbFrame = nullptr;
    }
    ~Channel()
    {
        releaseTarget();
        delete picture;
        delete mipmapped;
    }
};

GfxPass::GfxPass(QRhi *rhi) : m_rhi(rhi) {}

GfxPass::~GfxPass()
{
    for (auto &c : m_channels)
        c.reset();
    delete m_layout;
    delete m_sampler;
    delete m_ubuf;
}

bool GfxPass::prepare(QRhiCommandBuffer *cb, const EvaluatedScene &scene, const RenderOptions &options, QString *error)
{
    // The channels the frame shows: textures and V4 slots, DVEs, image zones.
    quint64 used = scene.gfxTextures;
    for (const auto *l : {&scene.dves, &scene.dvesOver})
        for (const codec::LiveChannelSettings &d : *l)
            if (d.picture() > live::GfxBase && d.picture() <= live::Channels)
                used |= 1ull << (d.picture() - live::GfxBase - 1);
    for (const EvaluatedScene::ScreenPicture *p : {&scene.backgroundPicture, &scene.foregroundPicture})
        if (p->picture > live::GfxBase && p->picture <= live::Channels)
            used |= 1ull << (p->picture - live::GfxBase - 1);
    for (const EvaluatedScene::ScreenPicture &p : scene.channelPictures) // an Image channel showing a GFX picture (IC§4.2)
        if (p.picture > live::GfxBase && p.picture <= live::Channels)
            used |= 1ull << (p.picture - live::GfxBase - 1);
    if (!used || !gfx::hasSource())
        return true;
    for (int n = 1; n <= gfx::Channels; ++n)
        if (used & (1ull << (n - 1)))
            if (!draw(n, cb, options, error))
                return false;
    return true;
}

bool GfxPass::draw(int n, QRhiCommandBuffer *cb, const RenderOptions &options, QString *error)
{
    std::unique_ptr<Channel> &slot = m_channels[size_t(n)];
    if (!slot)
        slot = std::make_unique<Channel>();
    Channel &c = *slot;
    if (c.drawing) {
        // Channel n's scene uses n (through other channels): not drawn (GFX§8.2.3).
        qCDebug(lcGfxPass) << "GFX" << n << "cycle";
        return true;
    }
    if (c.preparedFrame == m_frame)
        return true; // once per frame (GFX§8.2.5)
    c.preparedFrame = m_frame;
    QElapsedTimer timer;
    timer.start();
    const gfx::Frame f = gfx::frame(n, options.timeNs);
    const qint64 frameNs = timer.nsecsElapsed();
    if (!f.scene) {
        c.hasPicture = false;
        return true;
    }
    if (!c.renderer) {
        c.renderer = std::make_unique<SceneRenderer>(m_rhi);
        c.renderer->setGfxPass(this);
    }
    // The GPU's limit (GFX§8.2.8).
    const int maxSize = m_rhi->resourceLimit(QRhi::TextureSizeMax);
    QSize size = f.size.isValid() && !f.size.isEmpty() ? f.size : QSize(1920, 1080);
    if (size.width() > maxSize || size.height() > maxSize) {
        qCWarning(lcGfxPass) << "GFX" << n << "size" << size << "reduced to the GPU's maximum" << maxSize;
        size = size.boundedTo(QSize(maxSize, maxSize));
    }
    const bool changed = f.version != c.version || !c.hasPicture || !c.picture || c.picture->pixelSize() != size;
    // A scene with channel pictures of its own (Live, Clip, GFX) may change every frame.
    const bool again = c.renderer->pendingUploads() > 0 || f.scene->liveChannels() != 0 || f.scene->environmentPending;
    if (!changed && !again && c.settle <= 0)
        return true;
    RenderOptions o;
    o.size = size;
    o.samples = options.samples;
    o.classicSamples = options.classicSamples;
    o.readback = false;
    o.keepAlpha = true;
    o.uploadBudget = options.uploadBudget; // an editor view warms the channel's textures as its own
    o.timeNs = options.timeNs;
    c.drawing = true;
    QString e;
    const bool ok = c.renderer->record(cb, *f.scene, o, nullptr, nullptr, &e);
    c.drawing = false;
    if (!ok) {
        // The channel shows nothing; the host frame is still drawn.
        qCWarning(lcGfxPass).noquote() << "GFX" << n << "not drawn:" << e;
        c.hasPicture = false;
        return true;
    }
    const qint64 recordNs = timer.nsecsElapsed() - frameNs;
    if (!convert(c, cb, c.renderer->outputTexture(), error))
        return false;
    qCDebug(lcGfxPass, "GFX %d: scene %.2f ms, record %.2f ms, version %llu, items %d, pending %d", n, frameNs / 1e6, recordNs / 1e6,
            static_cast<unsigned long long>(f.version), int(f.scene->items.size()), c.renderer->pendingUploads());
    c.version = f.version;
    c.hasPicture = true;
    c.settle = !c.renderer->usesHistory() ? 0 : std::max(changed ? c.renderer->settleFrames() - 1 : c.settle - 1, 0);
    ++gfx::rendered()[size_t(n)];
    return true;
}

bool GfxPass::convert(Channel &c, QRhiCommandBuffer *cb, QRhiTexture *frame, QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    if (!frame)
        return fail(QStringLiteral("GFX: no frame"));
    if (!m_shadersLoaded) {
        m_ubuf = m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16);
        m_sampler = m_rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                      QRhiSampler::ClampToEdge);
        if (!m_ubuf->create() || !m_sampler->create())
            return fail(QStringLiteral("cannot create the GFX resources"));
        m_layout = m_rhi->newShaderResourceBindings();
        m_layout->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, m_ubuf),
                               QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, frame, m_sampler)});
        m_layout->create();
        m_shadersLoaded = true;
    }
    const QSize size = frame->pixelSize();
    if (!c.picture || c.picture->pixelSize() != size) {
        // The picture object stays (bindings of the users keep it); only its storage changes.
        c.releaseTarget();
        if (!c.picture)
            c.picture = m_rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
        else
            c.picture->setPixelSize(size);
        if (!c.picture->create())
            return fail(QStringLiteral("cannot create the GFX picture"));
    }
    if (!c.rt) {
        c.rt = m_rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(c.picture)));
        c.rp = c.rt->newCompatibleRenderPassDescriptor();
        c.rt->setRenderPassDescriptor(c.rp);
        if (!c.rt->create())
            return fail(QStringLiteral("cannot create the GFX picture target"));
        const QShader vs = loadShader(QStringLiteral("gfxconvert.vert")), fs = loadShader(QStringLiteral("gfxconvert.frag"));
        if (!vs.isValid() || !fs.isValid())
            return fail(QStringLiteral("GFX shaders missing"));
        c.pipeline = m_rhi->newGraphicsPipeline();
        c.pipeline->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, fs}});
        c.pipeline->setVertexInputLayout({});
        c.pipeline->setShaderResourceBindings(m_layout);
        c.pipeline->setRenderPassDescriptor(c.rp);
        if (!c.pipeline->create())
            return fail(QStringLiteral("cannot create the GFX pipeline"));
    }
    if (c.srbFrame != frame || !c.srb) {
        delete c.srb;
        c.srb = m_rhi->newShaderResourceBindings();
        c.srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, m_ubuf),
                            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, frame, m_sampler)});
        if (!c.srb->create())
            return fail(QStringLiteral("cannot create the GFX bindings"));
        c.srbFrame = frame;
    }
    QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
    const float params[4] = {m_rhi->isYUpInFramebuffer() ? 1.0f : 0.0f, m_rhi->isYUpInNDC() != m_rhi->isYUpInFramebuffer() ? 1.0f : 0.0f, 0, 0};
    u->updateDynamicBuffer(m_ubuf, 0, sizeof params, params);
    cb->beginPass(c.rt, QColor(0, 0, 0, 0), {1.0f, 0}, u);
    cb->setGraphicsPipeline(c.pipeline);
    cb->setViewport({0, 0, float(size.width()), float(size.height())});
    cb->setShaderResources(c.srb);
    cb->draw(3);
    cb->endPass();
    ++c.pictureSerial;
    return true;
}

QRhiTexture *GfxPass::texture(int n, bool mipmaps, QRhiResourceUpdateBatch *updates)
{
    if (n < 1 || n > gfx::Channels || !m_channels[size_t(n)])
        return nullptr;
    Channel &c = *m_channels[size_t(n)];
    if (!c.hasPicture || !c.picture)
        return nullptr;
    if (!mipmaps)
        return c.picture;
    const QSize size = c.picture->pixelSize();
    if (!c.mipmapped || c.mipmapped->pixelSize() != size) {
        if (!c.mipmapped)
            c.mipmapped = m_rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips);
        else
            c.mipmapped->setPixelSize(size);
        if (!c.mipmapped->create())
            return c.picture;
        c.mipSerial = 0;
    }
    if (c.mipSerial != c.pictureSerial && updates) {
        updates->copyTexture(c.mipmapped, c.picture);
        updates->generateMips(c.mipmapped);
        c.mipSerial = c.pictureSerial;
    }
    return c.mipmapped;
}

void GfxPass::ahead(qint64 nextNs)
{
    for (int n = 1; n <= gfx::Channels; ++n)
        if (m_channels[size_t(n)] && m_channels[size_t(n)]->preparedFrame == m_frame && m_channels[size_t(n)]->hasPicture)
            gfx::ahead(n, nextNs);
}

void GfxPass::endFrame()
{
    for (auto &c : m_channels)
        if (c && c->renderer && c->preparedFrame == m_frame)
            c->renderer->endFrame();
}

} // namespace obc::render
