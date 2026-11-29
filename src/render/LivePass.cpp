#include "LivePass.h"

#include "GfxPass.h"
#include "LiveDve.h"
#include "LiveInputs.h"

#include <QFile>
#include <QMatrix4x4>

#include <rhi/qrhi.h>

#include <algorithm>
#include <cstring>

namespace obc::render {

QList<codec::LiveChannelSettings> dveOrder(const QList<codec::LiveChannelSettings> &channels)
{
    QList<codec::LiveChannelSettings> out;
    for (const codec::LiveChannelSettings &c : channels)
        if (c.isDve() && c.active && c.alpha > 0 && c.picture() >= 1 && c.picture() <= live::Pictures)
            out.append(c);
    std::stable_sort(out.begin(), out.end(), [](const codec::LiveChannelSettings &a, const codec::LiveChannelSettings &b) {
        return a.priority < b.priority;
    });
    return out;
}

DveGeometry dveGeometry(const codec::LiveChannelSettings &c, QSize output, QSize source)
{
    DveGeometry g;
    const double W = std::max(1, output.width()), H = std::max(1, output.height());
    const double w = c.sizeX / 100.0, h = c.sizeY / 100.0;
    g.box = {c.posX / 100.0, c.posY / 100.0, w, h};
    g.alpha = std::clamp(c.alpha / 100.0, 0.0, 1.0);
    if (w <= 0 || h <= 0)
        return g;
    // CROP_* in % of the box; negative values (kept by the engine) draw as 0.
    auto pc = [](float v) { return std::clamp(double(v), 0.0, 100.0) / 100.0; };
    const double x0 = g.box[0] + pc(c.crop[0]) * w, x1 = g.box[0] + w - pc(c.crop[1]) * w;
    const double y0 = g.box[1] + pc(c.crop[2]) * h, y1 = g.box[1] + h - pc(c.crop[3]) * h;
    g.clip = {x0, y0, x1, y1};
    g.visible = x1 > x0 && y1 > y0 && g.alpha > 0 && x1 > 0 && y1 > 0 && x0 < 1 && y0 < 1;
    // The picture's base size in output pixels (CONTENT*ZOOM_MODE).
    const double bw = w * W, bh = h * H;
    const double sw = source.width() > 0 ? source.width() : 1920, sh = source.height() > 0 ? source.height() : 1080;
    double pw = bw, ph = bh;
    switch (c.zoomMode) {
    case 0: // ORIGINAL: the source's pixels
        pw = sw;
        ph = sh;
        break;
    case 2: { // SCALE_TO_FIT_MAX: the whole picture inside the box
        const double s = std::min(bw / sw, bh / sh);
        pw = sw * s;
        ph = sh * s;
        break;
    }
    case 3: { // SCALE_TO_FIT_MIN: the box covered
        const double s = std::max(bw / sw, bh / sh);
        pw = sw * s;
        ph = sh * s;
        break;
    }
    default: // SCALE_TO_FILL: stretched to the box
        break;
    }
    pw *= c.contentSize[0] / 100.0;
    ph *= c.contentSize[1] / 100.0;
    // In box fractions: the picture's CONTENT*CENTER point sits at CONTENT*POS of the box.
    const double cw = pw / bw, ch = ph / bh;
    g.content = {c.contentPos[0] / 100.0 - c.contentCenter[0] / 100.0 * cw, c.contentPos[1] / 100.0 - c.contentCenter[1] / 100.0 * ch, cw, ch};
    g.shown = {pc(c.contentCrop[0]), pc(c.contentCrop[2]), 1 - pc(c.contentCrop[1]), 1 - pc(c.contentCrop[3])};
    return g;
}

codec::LiveChannelSettings gfxDveSettings(const codec::LiveChannelSettings &in)
{
    codec::LiveChannelSettings c = in;
    if (c.kind == codec::MediaKind::Gfx && c.keepAspect && c.zoomMode == 1)
        c.zoomMode = 2;
    return c;
}

namespace {

QShader loadShader(const QString &name)
{
    QFile f(QStringLiteral(":/obcrender/shaders/") + name + QStringLiteral(".qsb"));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

struct DveUniforms {
    float corr[16];
    float clip[4], box[4], content[4], shown[4], border[4], params[4], pixels[4];
};

void put4(float *d, double a, double b, double c, double e)
{
    d[0] = float(a), d[1] = float(b), d[2] = float(c), d[3] = float(e);
}

} // namespace

LivePass::LivePass(QRhi *rhi) : m_rhi(rhi) {}

LivePass::~LivePass()
{
    release();
}

void LivePass::releaseTarget()
{
    for (QRhiShaderResourceBindings *b : std::as_const(m_srbs))
        delete b;
    m_srbs.clear();
    delete m_pipeline;
    delete m_overPipeline;
    delete m_rt;
    delete m_rp;
    m_pipeline = nullptr;
    m_overPipeline = nullptr;
    m_rt = nullptr;
    m_rp = nullptr;
    m_target = nullptr;
    m_targetSize = {};
}

void LivePass::release()
{
    releaseTarget();
    for (Tex &t : m_textures)
        delete t.tex;
    m_textures.clear();
    for (Tex &t : m_cards)
        delete t.tex;
    m_cards.clear();
    for (ImageTex &t : m_images)
        delete t.tex;
    m_images.clear();
    delete m_layout;
    delete m_ubuf;
    delete m_sampler;
    delete m_white;
    m_layout = nullptr;
    m_ubuf = nullptr;
    m_sampler = nullptr;
    m_white = nullptr;
    m_whiteUploaded = false;
}

QRhiTexture *LivePass::texture(int channel, bool mipmaps, QRhiResourceUpdateBatch *updates, quint64 frame)
{
    if (channel > live::GfxBase) {
        // A GFX channel: its scene drawn in this frame, on the GPU (GFX§8.2.5).
        QRhiTexture *t = m_gfx ? m_gfx->texture(channel - live::GfxBase, mipmaps, updates) : nullptr;
        if (t)
            m_lastLiveFrame = frame;
        return t ? t : placeholder(channel, mipmaps, updates);
    }
    const live::Frame f = live::frame(channel);
    if (f.image.isNull())
        return placeholder(channel, mipmaps, updates);
    m_lastLiveFrame = frame;
    Tex &t = m_textures[channel * 2 + (mipmaps ? 1 : 0)];
    if (t.tex && t.size != f.image.size()) {
        // A new picture size: the same QRhiTexture object again (its bindings stay valid).
        t.tex->setPixelSize(f.image.size());
        if (!t.tex->create())
            return nullptr;
        t.size = f.image.size();
        t.serial = 0;
    }
    if (!t.tex) {
        QRhiTexture::Flags flags;
        if (mipmaps)
            flags |= QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips;
        t.tex = m_rhi->newTexture(QRhiTexture::RGBA8, f.image.size(), 1, flags);
        if (!t.tex->create()) {
            delete t.tex;
            t.tex = nullptr;
            return nullptr;
        }
        t.size = f.image.size();
        t.serial = 0;
    }
    if (t.serial != f.serial && t.uploadedFrame != frame) {
        // The newest frame, once per recorded frame (a later one waits for the next).
        updates->uploadTexture(t.tex, f.image);
        if (mipmaps)
            updates->generateMips(t.tex);
        t.serial = f.serial;
        t.uploadedFrame = frame;
    }
    return t.tex;
}

// A channel without a picture: its test card (live::placeholderImage), uploaded once; null
// unless the inactive mode is TestCard.
QRhiTexture *LivePass::placeholder(int channel, bool mipmaps, QRhiResourceUpdateBatch *updates)
{
    if (live::inactiveMode() != live::InactiveMode::TestCard || !updates)
        return nullptr; // black / transparent: the texture's 1 × 1 picture, no DVE or zone picture
    Tex &t = m_cards[channel * 2 + (mipmaps ? 1 : 0)];
    if (!t.tex) {
        const QImage card = live::placeholderImage(channel);
        QRhiTexture::Flags flags;
        if (mipmaps)
            flags |= QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips;
        t.tex = m_rhi->newTexture(QRhiTexture::RGBA8, card.size(), 1, flags);
        if (!t.tex->create()) {
            delete t.tex;
            t.tex = nullptr;
            return nullptr;
        }
        updates->uploadTexture(t.tex, card);
        if (mipmaps)
            updates->generateMips(t.tex);
        t.size = card.size();
    }
    return t.tex;
}

QRhiTexture *LivePass::imageTexture(const QImage &image, QRhiResourceUpdateBatch *updates, quint64 frame)
{
    if (image.isNull())
        return nullptr;
    ImageTex &t = m_images[image.cacheKey()];
    t.used = frame;
    if (!t.tex) {
        const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888); // straight; the shader premultiplies
        t.tex = m_rhi->newTexture(QRhiTexture::RGBA8, rgba.size());
        if (!t.tex->create()) {
            delete t.tex;
            m_images.remove(image.cacheKey());
            return nullptr;
        }
        updates->uploadTexture(t.tex, rgba);
    }
    // Zone images no frame used for a while go (a replaced image).
    for (auto it = m_images.begin(); it != m_images.end();) {
        if (frame > it->used + 120) {
            for (auto s = m_srbs.begin(); s != m_srbs.end();)
                if (s.key() == it->tex) {
                    delete *s;
                    s = m_srbs.erase(s);
                } else {
                    ++s;
                }
            delete it->tex;
            it = m_images.erase(it);
        } else {
            ++it;
        }
    }
    return m_images.value(image.cacheKey()).tex;
}

bool LivePass::record(QRhiCommandBuffer *cb, QRhiTexture *target, const QList<codec::LiveChannelSettings> &dves, bool placeholders,
                      quint64 frame, QRhiResourceUpdateBatch *readback, QString *error)
{
    Composite c;
    c.under = dves;
    c.placeholders = placeholders;
    return record(cb, target, c, frame, readback, error);
}

bool LivePass::record(QRhiCommandBuffer *cb, QRhiTexture *target, const Composite &composite, quint64 frame,
                      QRhiResourceUpdateBatch *readback, QString *error)
{
    auto fail = [&](const QString &e) {
        if (error)
            *error = e;
        if (readback)
            readback->release();
        return false;
    };
    const QSize size = target->pixelSize();
    if (target != m_target || size != m_targetSize) {
        releaseTarget();
        QRhiColorAttachment att(target);
        m_rt = m_rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(att), QRhiTextureRenderTarget::PreserveColorContents);
        m_rp = m_rt->newCompatibleRenderPassDescriptor();
        m_rt->setRenderPassDescriptor(m_rp);
        if (!m_rt->create())
            return fail(QStringLiteral("cannot create the DVE render target"));
        m_target = target;
        m_targetSize = size;
    }
    const quint32 stride = quint32(m_rhi->ubufAligned(sizeof(DveUniforms)));
    const int capacity = live::Pictures + 2; // the channels and the two zone pictures
    if (!m_ubuf) {
        m_ubuf = m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, stride * quint32(capacity));
        m_sampler = m_rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                      QRhiSampler::ClampToEdge);
        m_white = m_rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1));
        if (!m_ubuf->create() || !m_sampler->create() || !m_white->create())
            return fail(QStringLiteral("cannot create the DVE resources"));
        m_layout = m_rhi->newShaderResourceBindings();
        const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
        m_layout->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, m_ubuf, sizeof(DveUniforms)),
                               QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_white, m_sampler)});
        m_layout->create();
    }
    if (!m_pipeline) {
        const QShader vs = loadShader(QStringLiteral("dve.vert")), fs = loadShader(QStringLiteral("dve.frag"));
        if (!vs.isValid() || !fs.isValid())
            return fail(QStringLiteral("DVE shaders missing"));
        for (bool over : {false, true}) {
            QRhiGraphicsPipeline *p = m_rhi->newGraphicsPipeline();
            p->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, fs}});
            p->setVertexInputLayout({});
            p->setTopology(QRhiGraphicsPipeline::TriangleStrip);
            p->setShaderResourceBindings(m_layout);
            p->setRenderPassDescriptor(m_rp);
            QRhiGraphicsPipeline::TargetBlend b;
            b.enable = true;
            if (over) {
                // Over the frame (src over): out = src + dst·(1 − src.a).
                b.srcColor = b.srcAlpha = QRhiGraphicsPipeline::One;
                b.dstColor = b.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            } else {
                // Under the frame (dst over): out = dst + src·(1 − dst.a), the frame premultiplied.
                b.srcColor = b.srcAlpha = QRhiGraphicsPipeline::OneMinusDstAlpha;
                b.dstColor = b.dstAlpha = QRhiGraphicsPipeline::One;
            }
            p->setTargetBlends({b});
            (over ? m_overPipeline : m_pipeline) = p;
            if (!p->create())
                return fail(QStringLiteral("cannot create the DVE pipeline"));
        }
    }
    QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
    if (!m_whiteUploaded) {
        QImage w(1, 1, QImage::Format_RGBA8888);
        w.fill(Qt::white);
        u->uploadTexture(m_white, w);
        m_whiteUploaded = true;
    }
    struct Draw {
        quint32 offset;
        QRhiShaderResourceBindings *srb;
        bool over;
    };
    QList<Draw> draws;
    QByteArray data(int(stride) * capacity, '\0');
    const QMatrix4x4 corr = m_rhi->clipSpaceCorrMatrix();
    auto bindingsFor = [&](QRhiTexture *bound) {
        QRhiShaderResourceBindings *&srb = m_srbs[bound];
        if (!srb) {
            srb = m_rhi->newShaderResourceBindings();
            const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
            srb->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, m_ubuf, sizeof(DveUniforms)),
                              QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, bound, m_sampler)});
            srb->create();
        }
        return srb;
    };
    auto add = [&](const codec::LiveChannelSettings &c, QRhiTexture *tex, QSize source, bool over, bool premultiplied = false) {
        const bool signal = tex != nullptr;
        if ((!signal && !composite.placeholders) || draws.size() >= capacity)
            return; // no signal: nothing composited (LI§4.4)
        const DveGeometry g = dveGeometry(c, size, source);
        if (!g.visible)
            return;
        DveUniforms du{};
        std::memcpy(du.corr, corr.constData(), sizeof du.corr);
        put4(du.clip, g.clip[0], g.clip[1], g.clip[2], g.clip[3]);
        put4(du.box, g.box[0], g.box[1], g.box[2], g.box[3]);
        put4(du.content, g.content[0], g.content[1], g.content[2], g.content[3]);
        put4(du.shown, g.shown[0], g.shown[1], g.shown[2], g.shown[3]);
        put4(du.border, c.border[0], c.border[1], c.border[2], c.border[3]);
        // A test card (no picture) keeps the editor's outline (Show DVE Channels) on top.
        bool card = false;
        for (const Tex &t : std::as_const(m_cards))
            card = card || (tex && t.tex == tex);
        const bool outline = !signal || (card && composite.placeholders);
        put4(du.params, signal ? g.alpha : 1.0, signal ? 1 : 0, outline ? 1 : 0, premultiplied && !card ? 1 : 0);
        put4(du.pixels, size.width(), size.height(), 0, 0);
        const quint32 offset = quint32(draws.size()) * stride;
        std::memcpy(data.data() + offset, &du, sizeof du);
        draws.append({offset, bindingsFor(signal ? tex : m_white), over});
    };
    auto channel = [&](const codec::LiveChannelSettings &in, bool over) {
        if (in.kind == codec::MediaKind::Image) {
            // An Image channel (IC§4.4–§4.6): the scene's image for it, or the picture of the
            // channel its IMAGE names; without one its test card (inactive mode TestCard).
            const ScreenPicture p = composite.images.value(in.channel);
            QRhiTexture *tex = p.picture > 0 ? texture(p.picture, false, u, frame) : imageTexture(p.image, u, frame);
            const bool picture = tex != nullptr;
            if (!tex)
                tex = placeholder(in.picture(), false, u);
            // COLOR_BLEND_MODE PREMULTIPLIED_ALPHA: the colour as already multiplied (IC§4.5).
            add(in, tex, picture ? tex->pixelSize() : QSize(1920, 1080), over, in.colorBlend == 2);
            return;
        }
        const codec::LiveChannelSettings c = gfxDveSettings(in);
        QRhiTexture *tex = texture(c.picture(), false, u, frame);
        add(c, tex, tex ? tex->pixelSize() : live::resolution(c.picture()), over);
    };
    auto screen = [&](const ScreenPicture &p, bool over) {
        // A zone's picture stretched to the output (GMA§2.6 [D]); a channel without a
        // signal draws nothing [I].
        if (!p.isSet())
            return;
        codec::LiveChannelSettings full; // POS 0 0, SIZE 100 100, SCALE_TO_FILL, ALPHA 100
        full.border = {0, 0, 0, 0};
        QRhiTexture *tex = p.picture > 0 ? texture(p.picture, false, u, frame) : imageTexture(p.image, u, frame);
        if (!tex)
            return;
        const QSize source = tex->pixelSize();
        add(full, tex, source, over);
    };
    // Under the frame the top-most is drawn first: the channels from the top, then the
    // Background zone's picture at the bottom.
    for (qsizetype i = composite.under.size() - 1; i >= 0; --i)
        channel(composite.under[i], false);
    screen(composite.background, false);
    // Over the frame bottom first, the Foreground zone's picture on top.
    for (const codec::LiveChannelSettings &c : composite.over)
        channel(c, true);
    screen(composite.foreground, true);
    if (!draws.isEmpty())
        u->updateDynamicBuffer(m_ubuf, 0, quint32(draws.size()) * stride, data.constData());
    cb->beginPass(m_rt, QColor(0, 0, 0, 0), {1.0f, 0}, u);
    if (!draws.isEmpty()) {
        QRhiGraphicsPipeline *current = nullptr;
        for (const Draw &d : std::as_const(draws)) {
            QRhiGraphicsPipeline *p = d.over ? m_overPipeline : m_pipeline;
            if (p != current) {
                cb->setGraphicsPipeline(p);
                cb->setViewport({0, 0, float(size.width()), float(size.height())});
                current = p;
            }
            const QRhiCommandBuffer::DynamicOffset off{0, d.offset};
            cb->setShaderResources(d.srb, 1, &off);
            cb->draw(4);
        }
    }
    cb->endPass(readback);
    return true;
}

} // namespace obc::render
