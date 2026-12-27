#include "PostPass.h"

#include "RtReflections.h"

#include <QFile>
#include <QVarLengthArray>
#include <QtMath>
#include <rhi/qrhi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <numbers>

namespace obc::render {

namespace {

QShader loadShader(const QString &name)
{
    QFile f(QStringLiteral(":/obcrender/shaders/") + name + QStringLiteral(".qsb"));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a), dst[1] = float(b), dst[2] = float(c), dst[3] = float(d);
}

// std140 layouts of shaders/ssao.frag `Ssao` and shaders/ssaoblur.frag `Blur`.
struct SsaoUniforms {
    float proj[16], size[4], params[4], params2[4];
};
struct BlurUniforms {
    float dir[4], params[4];
};

// The occlusion strength, the depth / height bias (× RANGE) and the distance
// scale of CULLING (world units) of ssao.frag, fitted to the ratio maps of
// ssaossr_ao* (QUESTIONS.md, implementation notes R2e) [I].
constexpr double OcclusionStrength = 2.0, DepthBias = 0.02, CullingDistance = 80.0;

class SsaoPass final : public PostPass
{
public:
    const char *name() const override { return "ssao"; }
    Stage stage() const override { return Stage::BeforeLighting; }
    bool enabled(const EvaluatedScene &scene) const override { return scene.engine == RenderEngine::V4 && scene.v4.ssao; }
    bool needsNormals() const override { return true; }
    QRhiTexture *lightingTexture() const override { return m_ao; }

    bool prepare(QRhi *rhi, const EvaluatedScene &, QSize size, QString *error) override
    {
        const QSize half((size.width() + 1) / 2, (size.height() + 1) / 2);
        if (m_ao && half == m_size)
            return true;
        releaseTargets();
        if (!m_fs.isValid()) {
            m_vs = loadShader(QStringLiteral("output.vert"));
            m_fs = loadShader(QStringLiteral("ssao.frag"));
            m_blurFs = loadShader(QStringLiteral("ssaoblur.frag"));
        }
        if (!m_vs.isValid() || !m_fs.isValid() || !m_blurFs.isValid())
            return fail(error, QStringLiteral("SSAO shaders missing"));
        m_size = half;
        auto own = [this](auto *r) {
            m_owned.append(r);
            return r;
        };
        for (QRhiTexture **t : {&m_ao, &m_tmp}) {
            *t = own(rhi->newTexture(QRhiTexture::RGBA8, half, 1, QRhiTexture::RenderTarget));
            if (!(*t)->create())
                return fail(error, QStringLiteral("cannot create the SSAO targets"));
        }
        m_aoRt = own(rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(m_ao))));
        m_rp = own(m_aoRt->newCompatibleRenderPassDescriptor());
        m_aoRt->setRenderPassDescriptor(m_rp);
        m_tmpRt = own(rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(m_tmp))));
        m_tmpRt->setRenderPassDescriptor(m_rp);
        if (!m_aoRt->create() || !m_tmpRt->create())
            return fail(error, QStringLiteral("cannot create the SSAO render targets"));
        m_ubuf = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(SsaoUniforms)));
        m_blurUbuf[0] = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(BlurUniforms)));
        m_blurUbuf[1] = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(BlurUniforms)));
        for (QRhiBuffer *b : {m_ubuf, m_blurUbuf[0], m_blurUbuf[1]})
            b->create();
        m_nearest = own(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                        QRhiSampler::ClampToEdge));
        m_nearest->create();
        return true;
    }

    bool record(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in, QRhiTexture **colour,
                QString *error) override
    {
        *colour = in.colour;
        if (!m_ao || !in.normalDepth)
            return fail(error, QStringLiteral("SSAO without its inputs"));
        // The bindings and pipelines reference the pre-pass textures. Without a
        // semi-transparent layer this frame (R4P§1.1) the opaque one stands in for it (unused).
        QRhiTexture *layerT = in.normalDepthT ? in.normalDepthT : in.normalDepth;
        QRhiTexture *alphaT = in.alphaT ? in.alphaT : in.normalDepth;
        if (in.normalDepth != m_input || layerT != m_inputT || alphaT != m_inputA || !m_pipeline) {
            releaseBindings();
            m_input = in.normalDepth;
            m_inputT = layerT;
            m_inputA = alphaT;
            const auto fragment = QRhiShaderResourceBinding::FragmentStage;
            m_srb = rhi->newShaderResourceBindings();
            m_srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fragment, m_ubuf),
                                QRhiShaderResourceBinding::sampledTexture(1, fragment, in.normalDepth, m_nearest),
                                QRhiShaderResourceBinding::sampledTexture(2, fragment, layerT, m_nearest),
                                QRhiShaderResourceBinding::sampledTexture(3, fragment, alphaT, m_nearest)});
            m_srb->create();
            for (int i = 0; i < 2; ++i) { // 0: horizontal m_ao → m_tmp, 1: vertical m_tmp → m_ao
                m_blurSrb[i] = rhi->newShaderResourceBindings();
                m_blurSrb[i]->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fragment, m_blurUbuf[i]),
                                           QRhiShaderResourceBinding::sampledTexture(1, fragment, i == 0 ? m_ao : m_tmp, m_nearest),
                                           QRhiShaderResourceBinding::sampledTexture(2, fragment, in.normalDepth, m_nearest),
                                           QRhiShaderResourceBinding::sampledTexture(3, fragment, layerT, m_nearest)});
                m_blurSrb[i]->create();
            }
            auto pipeline = [&](const QShader &fs, QRhiShaderResourceBindings *srb) {
                QRhiGraphicsPipeline *p = rhi->newGraphicsPipeline();
                p->setShaderStages({{QRhiShaderStage::Vertex, m_vs}, {QRhiShaderStage::Fragment, fs}});
                p->setVertexInputLayout({});
                p->setShaderResourceBindings(srb);
                p->setRenderPassDescriptor(m_rp);
                if (!p->create()) {
                    delete p;
                    return static_cast<QRhiGraphicsPipeline *>(nullptr);
                }
                return p;
            };
            m_pipeline = pipeline(m_fs, m_srb);
            m_blurPipeline = pipeline(m_blurFs, m_blurSrb[0]);
            if (!m_pipeline || !m_blurPipeline)
                return fail(error, QStringLiteral("cannot create the SSAO pipelines"));
        }

        const V4Settings &v = scene.v4;
        QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
        SsaoUniforms su{};
        std::memcpy(su.proj, in.projection.constData(), sizeof su.proj);
        put4(su.size, in.size.width(), in.size.height(), m_size.width(), m_size.height());
        put4(su.params, std::max(v.ssaoRange, 1e-3), std::max(v.ssaoCulling, 0.0), std::max(v.ssaoFactor, 0.0),
             std::clamp(v.ssaoSamples, 1, 256));
        put4(su.params2, OcclusionStrength, DepthBias, CullingDistance, in.normalDepthT ? 1 : 0);
        updates->updateDynamicBuffer(m_ubuf, 0, sizeof su, &su);
        const SsaoBlur blur = ssaoBlur(v);
        for (int i = 0; i < 2; ++i) {
            BlurUniforms bu{};
            put4(bu.dir, i == 0 ? 1.0 / m_size.width() : 0, i == 1 ? 1.0 / m_size.height() : 0, blur.radius, blur.sigma);
            put4(bu.params, blur.depthTolerance, m_size.width(), m_size.height(), in.normalDepthT ? 1 : 0);
            updates->updateDynamicBuffer(m_blurUbuf[i], 0, sizeof bu, &bu);
        }
        auto fullScreen = [&](QRhiTextureRenderTarget *rt, QRhiGraphicsPipeline *p, QRhiShaderResourceBindings *srb,
                              QRhiResourceUpdateBatch *u) {
            cb->beginPass(rt, QColor(255, 255, 255, 255), {1.0f, 0}, u);
            cb->setGraphicsPipeline(p);
            cb->setViewport({0, 0, float(m_size.width()), float(m_size.height())});
            cb->setShaderResources(srb);
            cb->draw(3);
            cb->endPass();
        };
        fullScreen(m_aoRt, m_pipeline, m_srb, updates);
        for (int k = 0; k < blur.iterations && blur.radius > 0; ++k) {
            fullScreen(m_tmpRt, m_blurPipeline, m_blurSrb[0], nullptr);
            fullScreen(m_aoRt, m_blurPipeline, m_blurSrb[1], nullptr);
        }
        return true;
    }

    void release() override { releaseTargets(); }

    ~SsaoPass() override { releaseTargets(); }

private:
    static bool fail(QString *error, const QString &e)
    {
        if (error)
            *error = e;
        return false;
    }
    void releaseBindings()
    {
        delete m_pipeline;
        delete m_blurPipeline;
        delete m_srb;
        delete m_blurSrb[0];
        delete m_blurSrb[1];
        m_pipeline = m_blurPipeline = nullptr;
        m_srb = m_blurSrb[0] = m_blurSrb[1] = nullptr;
        m_input = nullptr;
    }
    void releaseTargets()
    {
        releaseBindings();
        for (auto it = m_owned.rbegin(); it != m_owned.rend(); ++it)
            delete *it;
        m_owned.clear();
        m_ao = m_tmp = nullptr;
        m_aoRt = m_tmpRt = nullptr;
        m_rp = nullptr;
        m_ubuf = m_blurUbuf[0] = m_blurUbuf[1] = nullptr;
        m_nearest = nullptr;
        m_size = {};
    }

    QShader m_vs, m_fs, m_blurFs;
    QList<QRhiResource *> m_owned;
    QSize m_size;
    QRhiTexture *m_ao = nullptr, *m_tmp = nullptr;
    QRhiTextureRenderTarget *m_aoRt = nullptr, *m_tmpRt = nullptr;
    QRhiRenderPassDescriptor *m_rp = nullptr;
    QRhiBuffer *m_ubuf = nullptr, *m_blurUbuf[2] = {nullptr, nullptr};
    QRhiSampler *m_nearest = nullptr;
    QRhiTexture *m_input = nullptr, *m_inputT = nullptr, *m_inputA = nullptr;
    QRhiShaderResourceBindings *m_srb = nullptr, *m_blurSrb[2] = {nullptr, nullptr};
    QRhiGraphicsPipeline *m_pipeline = nullptr, *m_blurPipeline = nullptr;
};

// std140 layout of shaders/ssr.frag `Ssr` and shaders/ssrblur.frag `Blur`.
struct SsrUniforms {
    float proj[16], reproj[16], size[4], params[4], params2[4], params3[4], params4[4];
};
struct SsrBlurUniforms {
    float dir[4], size[4];
};
struct SsrTemporalUniforms { // shaders/ssrtemporal.frag `Temporal`
    float proj[16], reproj[16], size[4], params[4];
};

// The cone scale of the reflection blur of ssr.frag (pixels of blur radius
// per pixel of hit distance at α = 1), fitted to ssaossr_ssr_r03 / r05 / r07
// (QUESTIONS.md, implementation notes R2f) [I].
constexpr double SsrBlurScale = 1.0;

class SsrPass final : public PostPass
{
public:
    const char *name() const override { return "ssr"; }
    Stage stage() const override { return Stage::BeforeLighting; }
    bool enabled(const EvaluatedScene &scene) const override { return ssrActive(scene); }
    bool needsNormals() const override { return true; }
    bool needsMaterial() const override { return true; }
    bool usesHistory() const override { return true; }
    QRhiTexture *reflectionTexture() const override { return m_out; }

    bool prepare(QRhi *rhi, const EvaluatedScene &scene, QSize size, QString *error) override
    {
        const QSize out = scene.v4.ssrHalfResolution ? QSize((size.width() + 1) / 2, (size.height() + 1) / 2) : size;
        const QRhiTexture::Format format = rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) ? QRhiTexture::RGBA16F : QRhiTexture::RGBA32F;
        // Ray-traced reflections (RtReflections.h): the tracer, made on first use. Without
        // one (no such device, a failure) the screen-space trace below stays, for good.
        // A tracer that failed is released once no frame in flight can use what it recorded.
        if (m_traceFailed && m_tracer && ++m_failedFrames > 16)
            m_tracer.reset();
        if (rayTracing() && !m_tracer) {
            QString why;
            if (format == QRhiTexture::RGBA16F)
                m_tracer = RtReflections::create(rhi, &why);
            else
                why = QStringLiteral("no RGBA16F targets");
            if (!m_tracer)
                rayTracingFailed(why);
        }
        if (m_out && out == m_outSize && size == m_size && m_targetsTraced == rayTracing())
            return true;
        releaseTargets();
        m_targetsTraced = rayTracing();
        if (!m_fs.isValid()) {
            m_vs = loadShader(QStringLiteral("output.vert"));
            m_fs = loadShader(QStringLiteral("ssr.frag"));
            m_blurFs = loadShader(QStringLiteral("ssrblur.frag"));
            m_tempFs = loadShader(QStringLiteral("ssrtemporal.frag"));
        }
        if (!m_vs.isValid() || !m_fs.isValid() || !m_blurFs.isValid() || !m_tempFs.isValid())
            return fail(error, QStringLiteral("SSR shaders missing"));
        m_size = size;
        m_outSize = out;
        auto own = [this](auto *r) {
            m_owned.append(r);
            return r;
        };
        // m_out / m_tmp: the radiance × weight and the denoise radius (the
        // weight after the denoise); m_weight / m_tmpWeight: the weight alone.
        // m_acc / m_accWeight: the reflection accumulated over the frames (ping-pong; the weight's g
        // keeps the view depth for the history test of ssrtemporal.frag).
        for (QRhiTexture **t : {&m_out, &m_tmp, &m_weight, &m_tmpWeight, &m_acc[0], &m_acc[1], &m_accWeight[0], &m_accWeight[1]}) {
            // The ray tracer's compute pass stores into m_out / m_weight.
            const bool stored = m_targetsTraced && (t == &m_out || t == &m_weight);
            *t = own(rhi->newTexture(format, out, 1, stored ? QRhiTexture::RenderTarget | QRhiTexture::UsedWithLoadStore : QRhiTexture::RenderTarget));
            if (!(*t)->create())
                return fail(error, QStringLiteral("cannot create the SSR targets"));
        }
        QRhiTextureRenderTargetDescription outDesc, tmpDesc;
        outDesc.setColorAttachments({QRhiColorAttachment(m_out), QRhiColorAttachment(m_weight)});
        tmpDesc.setColorAttachments({QRhiColorAttachment(m_tmp), QRhiColorAttachment(m_tmpWeight)});
        m_rt = own(rhi->newTextureRenderTarget(outDesc));
        m_rp = own(m_rt->newCompatibleRenderPassDescriptor());
        m_rt->setRenderPassDescriptor(m_rp);
        m_tmpRt = own(rhi->newTextureRenderTarget(tmpDesc));
        m_tmpRt->setRenderPassDescriptor(m_rp);
        if (!m_rt->create() || !m_tmpRt->create())
            return fail(error, QStringLiteral("cannot create the SSR render targets"));
        for (int i = 0; i < 2; ++i) {
            QRhiTextureRenderTargetDescription accDesc;
            accDesc.setColorAttachments({QRhiColorAttachment(m_acc[i]), QRhiColorAttachment(m_accWeight[i])});
            m_accRt[i] = own(rhi->newTextureRenderTarget(accDesc));
            m_accRt[i]->setRenderPassDescriptor(m_rp);
            if (!m_accRt[i]->create())
                return fail(error, QStringLiteral("cannot create the SSR render targets"));
        }
        m_accValid = false;
        m_accIndex = 0;
        m_tempUbuf = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(SsrTemporalUniforms)));
        m_tempUbuf->create();
        m_bilinear = own(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                         QRhiSampler::ClampToEdge));
        m_bilinear->create();
        m_ubuf = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(SsrUniforms)));
        m_blurUbuf[0] = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(SsrBlurUniforms)));
        m_blurUbuf[1] = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(SsrBlurUniforms)));
        for (QRhiBuffer *b : {m_ubuf, m_blurUbuf[0], m_blurUbuf[1]})
            b->create();
        m_nearest = own(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                        QRhiSampler::ClampToEdge));
        m_nearest->create();
        m_linear = own(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::ClampToEdge,
                                       QRhiSampler::ClampToEdge));
        m_linear->create();
        return true;
    }

    bool record(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in, QRhiTexture **colour,
                QString *error) override
    {
        *colour = in.colour;
        if (!m_out || !in.normalDepth || !in.material || !in.depth)
            return fail(error, QStringLiteral("SSR without its inputs"));
        const bool history = m_history && m_historyValid;
        const QMatrix4x4 reproj = history ? m_prevViewProj * in.view.inverted() : QMatrix4x4();
        const V4Settings &v = scene.v4;
        // DENOISE_STRENGTH scales the denoise radius (3: as fitted) [I].
        const double denoise = v.ssrDenoise ? std::clamp(v.ssrDenoiseStrength, 0.0, 10.0) / 3.0 : 0.0;
        // Ray-traced reflections (v4/rt-reflections.md): the trace by ray queries into m_out /
        // m_weight, also without a previous frame (a hit is then shaded from its material).
        m_traced = false;
        if (rayTracing() && m_tracer && m_targetsTraced) {
            RtFrame f;
            f.scene = &scene;
            f.normalDepth = in.normalDepth;
            f.material = in.material;
            f.history = m_history;
            f.historyValid = history;
            f.environment = in.environment;
            f.dfg = in.dfg;
            f.out = m_out;
            f.outWeight = m_weight;
            f.itemTextures = in.itemTextures;
            f.itemSkinBuffers = in.itemSkinBuffers;
            f.size = in.size;
            f.outSize = m_outSize;
            f.projection = in.projection;
            f.view = in.view;
            f.reproj = reproj;
            f.noiseSeed = m_noiseFrame;
            f.denoise = denoise > 0;
            QString why;
            m_traced = m_tracer->trace(cb, f, &why);
            if (!m_traced)
                rayTracingFailed(why); // this frame and the following ones: the screen-space trace
            else
                ++m_noiseFrame;
        }
        if (!m_traced && !history) {
            // No previous frame yet: no reflection (the environment specular stays).
            cb->beginPass(m_rt, QColor(0, 0, 0, 0), {1.0f, 0});
            cb->endPass();
            m_accValid = false;
            return true;
        }
        if (in.normalDepth != m_inputs[0] || in.material != m_inputs[1] || m_history != m_inputs[2] || in.depth != m_inputs[3]
            || !m_tempPipeline || (!m_traced && !m_pipeline)) {
            releaseBindings();
            m_inputs[0] = in.normalDepth;
            m_inputs[1] = in.material;
            m_inputs[2] = m_history;
            m_inputs[3] = in.depth;
            const auto fragment = QRhiShaderResourceBinding::FragmentStage;
            if (m_history) { // the screen-space trace (none before the first history of a ray-traced frame)
                m_srb = rhi->newShaderResourceBindings();
                m_srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fragment, m_ubuf),
                                    QRhiShaderResourceBinding::sampledTexture(1, fragment, in.normalDepth, m_nearest),
                                    QRhiShaderResourceBinding::sampledTexture(2, fragment, in.material, m_nearest),
                                    QRhiShaderResourceBinding::sampledTexture(3, fragment, m_history, m_linear),
                                    QRhiShaderResourceBinding::sampledTexture(4, fragment, in.depth, m_nearest)});
                m_srb->create();
            }
            // The denoise: horizontal m_acc[k] → m_tmp (one binding set per accumulation target), vertical m_tmp → m_out.
            auto blurBindings = [&](QRhiBuffer *ubuf, QRhiTexture *src, QRhiTexture *weight) {
                QRhiShaderResourceBindings *b = rhi->newShaderResourceBindings();
                b->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fragment, ubuf),
                                QRhiShaderResourceBinding::sampledTexture(1, fragment, src, m_nearest),
                                QRhiShaderResourceBinding::sampledTexture(2, fragment, in.material, m_nearest),
                                QRhiShaderResourceBinding::sampledTexture(3, fragment, in.normalDepth, m_nearest),
                                QRhiShaderResourceBinding::sampledTexture(4, fragment, weight, m_nearest)});
                b->create();
                return b;
            };
            m_blurSrb[0] = blurBindings(m_blurUbuf[0], m_acc[0], m_accWeight[0]);
            m_blurSrb[1] = blurBindings(m_blurUbuf[1], m_tmp, m_tmpWeight);
            m_blurSrb[2] = blurBindings(m_blurUbuf[0], m_acc[1], m_accWeight[1]);
            for (int i = 0; i < 2; ++i) { // the accumulation into m_acc[i] from m_acc[1 − i]
                m_tempSrb[i] = rhi->newShaderResourceBindings();
                m_tempSrb[i]->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fragment, m_tempUbuf),
                                           QRhiShaderResourceBinding::sampledTexture(1, fragment, m_out, m_nearest),
                                           QRhiShaderResourceBinding::sampledTexture(2, fragment, m_weight, m_nearest),
                                           QRhiShaderResourceBinding::sampledTexture(3, fragment, m_acc[1 - i], m_bilinear),
                                           QRhiShaderResourceBinding::sampledTexture(4, fragment, m_accWeight[1 - i], m_bilinear),
                                           QRhiShaderResourceBinding::sampledTexture(5, fragment, in.normalDepth, m_nearest)});
                m_tempSrb[i]->create();
            }
            auto pipeline = [&](const QShader &fs, QRhiShaderResourceBindings *srb) {
                QRhiGraphicsPipeline *p = rhi->newGraphicsPipeline();
                p->setShaderStages({{QRhiShaderStage::Vertex, m_vs}, {QRhiShaderStage::Fragment, fs}});
                p->setVertexInputLayout({});
                p->setShaderResourceBindings(srb);
                p->setRenderPassDescriptor(m_rp);
                p->setTargetBlends({QRhiGraphicsPipeline::TargetBlend(), QRhiGraphicsPipeline::TargetBlend()});
                if (!p->create()) {
                    delete p;
                    return static_cast<QRhiGraphicsPipeline *>(nullptr);
                }
                return p;
            };
            m_pipeline = m_srb ? pipeline(m_fs, m_srb) : nullptr;
            m_blurPipeline = pipeline(m_blurFs, m_blurSrb[0]);
            m_tempPipeline = pipeline(m_tempFs, m_tempSrb[0]);
            if ((m_srb && !m_pipeline) || !m_blurPipeline || !m_tempPipeline)
                return fail(error, QStringLiteral("cannot create the SSR pipelines"));
        }
        SsrUniforms su{};
        std::memcpy(su.proj, in.projection.constData(), sizeof su.proj);
        std::memcpy(su.reproj, reproj.constData(), sizeof su.reproj);
        put4(su.size, in.size.width(), in.size.height(), m_outSize.width(), m_outSize.height());
        put4(su.params, std::max(v.ssrVignette, 0.0), std::max(v.ssrFadeDistance, 1.0), std::max(v.ssrMaxThickness, 0.0),
             std::clamp(v.ssrMaxIterations, 1, 256));
        put4(su.params2, std::max(v.ssrRoughnessScale, 0.0), std::max(v.ssrMaxRoughness, 1e-3), SsrBlurScale,
             m_history ? rhi->mipLevelsForSize(m_history->pixelSize()) : 1);
        put4(su.params3, 1, std::clamp(v.ssrBrdfBias, 0.0, 1.0), denoise > 0 ? 0 : 1, float((m_traced ? m_noiseFrame : m_noiseFrame++) % 4096u));
        put4(su.params4, std::clamp(v.ssrMinRays, 1, 64), std::clamp(std::max(v.ssrMaxRays, v.ssrMinRays), 1, 64), 0, 0);
        QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
        updates->updateDynamicBuffer(m_ubuf, 0, sizeof su, &su);
        for (int i = 0; i < 2; ++i) {
            SsrBlurUniforms bu{};
            put4(bu.dir, i == 0 ? 1 : 0, i == 1 ? 1 : 0, denoise, i == 1 ? 1 : 0);
            put4(bu.size, in.size.width(), in.size.height(), m_outSize.width(), m_outSize.height());
            updates->updateDynamicBuffer(m_blurUbuf[i], 0, sizeof bu, &bu);
        }
        auto fullScreen = [&](QRhiTextureRenderTarget *rt, QRhiGraphicsPipeline *p, QRhiShaderResourceBindings *srb,
                              QRhiResourceUpdateBatch *u) {
            cb->beginPass(rt, QColor(0, 0, 0, 0), {1.0f, 0}, u);
            cb->setGraphicsPipeline(p);
            cb->setViewport({0, 0, float(m_outSize.width()), float(m_outSize.height())});
            cb->setShaderResources(srb);
            cb->draw(3);
            cb->endPass();
        };
        // The accumulation over the frames [I]: this frame's share 1 / (MAX_HISTORY + 1).
        SsrTemporalUniforms tu{};
        std::memcpy(tu.proj, in.projection.constData(), sizeof tu.proj);
        std::memcpy(tu.reproj, reproj.constData(), sizeof tu.reproj);
        put4(tu.size, in.size.width(), in.size.height(), m_outSize.width(), m_outSize.height());
        put4(tu.params, 1.0 / (1.0 + std::clamp(v.ssrMaxHistory, 0, 64)), m_accValid ? 1 : 0, 0, 0);
        updates->updateDynamicBuffer(m_tempUbuf, 0, sizeof tu, &tu);
        if (!m_traced)
            fullScreen(m_rt, m_pipeline, m_srb, updates);
        const int k = m_accIndex;
        fullScreen(m_accRt[k], m_tempPipeline, m_tempSrb[k], m_traced ? updates : nullptr);
        if (denoise > 0) {
            fullScreen(m_tmpRt, m_blurPipeline, m_blurSrb[k == 0 ? 0 : 2], nullptr);
            fullScreen(m_rt, m_blurPipeline, m_blurSrb[1], nullptr);
        } else {
            QRhiResourceUpdateBatch *copy = rhi->nextResourceUpdateBatch();
            copy->copyTexture(m_out, m_acc[k]); // its alpha is the weight already
            cb->resourceUpdate(copy);
        }
        m_accValid = true;
        m_accIndex = 1 - k;
        return true;
    }

    void endFrame(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &, const PostInputs &in) override
    {
        if (!in.colour)
            return;
        if (m_history && (m_history->pixelSize() != in.colour->pixelSize() || m_history->format() != in.colour->format())) {
            releaseBindings();
            delete m_history;
            m_history = nullptr;
        }
        if (!m_history) {
            m_history = rhi->newTexture(in.colour->format(), in.colour->pixelSize(), 1,
                                        QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips);
            if (!m_history->create()) {
                delete m_history;
                m_history = nullptr;
                return;
            }
            m_historyValid = false;
        }
        QRhiResourceUpdateBatch *u = rhi->nextResourceUpdateBatch();
        u->copyTexture(m_history, in.colour);
        u->generateMips(m_history);
        cb->resourceUpdate(u);
        m_prevViewProj = in.projection * in.view;
        m_historyValid = true;
    }

    void release() override
    {
        releaseTargets();
        delete m_history;
        m_history = nullptr;
        m_historyValid = false;
        m_tracer.reset();
    }

    void setRayTraced(bool on) override { m_traceWanted = on; }
    bool rayTraced() const override { return m_traced; }
    bool rayTracedStats(int *instances, int *meshes, quint64 *bytes) const override
    {
        if (!m_tracer)
            return false;
        const RtReflections::Stats s = m_tracer->stats();
        if (instances)
            *instances = s.instances;
        if (meshes)
            *meshes = s.meshes;
        if (bytes)
            *bytes = s.bytes;
        return true;
    }

    ~SsrPass() override { release(); }

private:
    // Ray-traced reflections are asked for and have not failed on this renderer.
    bool rayTracing() const { return m_traceWanted && !m_traceFailed; }
    void rayTracingFailed(const QString &why)
    {
        if (!m_traceFailed) // once per renderer
            qWarning("obcrender: ray-traced reflections are not available (%s); screen-space reflections are used", qPrintable(why));
        m_traceFailed = true;
        m_traced = false;
    }
    std::unique_ptr<RtReflections> m_tracer;
    bool m_traceWanted = false, m_traceFailed = false, m_targetsTraced = false, m_traced = false;
    int m_failedFrames = 0;

    static bool fail(QString *error, const QString &e)
    {
        if (error)
            *error = e;
        return false;
    }
    void releaseBindings()
    {
        delete m_pipeline;
        delete m_blurPipeline;
        delete m_srb;
        delete m_tempPipeline;
        for (QRhiShaderResourceBindings *b : {m_blurSrb[0], m_blurSrb[1], m_blurSrb[2], m_tempSrb[0], m_tempSrb[1]})
            delete b;
        m_pipeline = m_blurPipeline = m_tempPipeline = nullptr;
        m_srb = m_blurSrb[0] = m_blurSrb[1] = m_blurSrb[2] = m_tempSrb[0] = m_tempSrb[1] = nullptr;
        m_inputs[0] = m_inputs[1] = m_inputs[2] = m_inputs[3] = nullptr;
    }
    void releaseTargets()
    {
        releaseBindings();
        for (auto it = m_owned.rbegin(); it != m_owned.rend(); ++it)
            delete *it;
        m_owned.clear();
        m_out = m_tmp = m_weight = m_tmpWeight = nullptr;
        m_acc[0] = m_acc[1] = m_accWeight[0] = m_accWeight[1] = nullptr;
        m_accRt[0] = m_accRt[1] = nullptr;
        m_tempUbuf = nullptr;
        m_bilinear = nullptr;
        m_accValid = false;
        m_rt = m_tmpRt = nullptr;
        m_rp = nullptr;
        m_ubuf = m_blurUbuf[0] = m_blurUbuf[1] = nullptr;
        m_nearest = m_linear = nullptr;
        m_size = m_outSize = {};
    }

    QShader m_vs, m_fs, m_blurFs, m_tempFs;
    QList<QRhiResource *> m_owned;
    QRhiTexture *m_acc[2] = {nullptr, nullptr}, *m_accWeight[2] = {nullptr, nullptr};
    QRhiTextureRenderTarget *m_accRt[2] = {nullptr, nullptr};
    QRhiBuffer *m_tempUbuf = nullptr;
    QRhiSampler *m_bilinear = nullptr;
    QRhiShaderResourceBindings *m_tempSrb[2] = {nullptr, nullptr};
    QRhiGraphicsPipeline *m_tempPipeline = nullptr;
    bool m_accValid = false;
    int m_accIndex = 0; // the accumulation target this frame writes
    QSize m_size, m_outSize;
    QRhiTexture *m_out = nullptr, *m_tmp = nullptr, *m_weight = nullptr, *m_tmpWeight = nullptr;
    QRhiTextureRenderTarget *m_rt = nullptr, *m_tmpRt = nullptr;
    QRhiRenderPassDescriptor *m_rp = nullptr;
    QRhiBuffer *m_ubuf = nullptr, *m_blurUbuf[2] = {nullptr, nullptr};
    QRhiSampler *m_nearest = nullptr, *m_linear = nullptr;
    QRhiTexture *m_inputs[4] = {nullptr, nullptr, nullptr, nullptr};
    QRhiShaderResourceBindings *m_srb = nullptr, *m_blurSrb[3] = {nullptr, nullptr, nullptr}; // 0 / 2: horizontal from m_acc[0] / [1], 1: vertical
    QRhiGraphicsPipeline *m_pipeline = nullptr, *m_blurPipeline = nullptr;
    // The previous frame's colour (with mips for the rough reflections) and its view → clip.
    QRhiTexture *m_history = nullptr;
    bool m_historyValid = false;
    QMatrix4x4 m_prevViewProj;
    quint32 m_noiseFrame = 0; // reseeds the ray noise every recorded frame
};


// ---- bloom, light glares, chromatic aberration (R4P§3–5): after the resolve ----

std::atomic<quint64> s_targetGeneration{0};

// A small owner of the full-screen passes of one PostPass: float targets of
// one format (one compatible render pass descriptor), Dynamic uniform
// buffers, the pipelines and bindings.
class Passes
{
public:
    ~Passes() { release(); }

    struct Target {
        QRhiTexture *tex = nullptr;
        QRhiTextureRenderTarget *rt = nullptr;
    };

    bool begin(QRhi *rhi)
    {
        m_rhi = rhi;
        m_format = rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) ? QRhiTexture::RGBA16F : QRhiTexture::RGBA32F;
        if (!m_linear) {
            m_linear = own(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                           QRhiSampler::ClampToEdge));
            m_nearest = own(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                            QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
            if (!m_linear->create() || !m_nearest->create())
                return false;
        }
        return true;
    }
    Target target(QSize size)
    {
        ++s_targetGeneration;
        Target t;
        t.tex = own(m_rhi->newTexture(m_format, size, 1, QRhiTexture::RenderTarget));
        if (!t.tex->create())
            return {};
        t.rt = own(m_rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(t.tex))));
        if (!m_rp)
            m_rp = own(t.rt->newCompatibleRenderPassDescriptor());
        t.rt->setRenderPassDescriptor(m_rp);
        if (!t.rt->create())
            return {};
        return t;
    }
    QRhiBuffer *ubuf(quint32 size)
    {
        QRhiBuffer *b = own(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, size));
        return b->create() ? b : nullptr;
    }
    // Bindings: 0 the uniform buffer, then the textures (nearest for texelFetch, else linear).
    QRhiShaderResourceBindings *srb(QRhiBuffer *ub, std::initializer_list<QRhiTexture *> linear, QRhiTexture *nearestFirst = nullptr)
    {
        const auto fragment = QRhiShaderResourceBinding::FragmentStage;
        QVarLengthArray<QRhiShaderResourceBinding, 4> b;
        b.append(QRhiShaderResourceBinding::uniformBuffer(0, fragment, ub));
        int binding = 1;
        if (nearestFirst)
            b.append(QRhiShaderResourceBinding::sampledTexture(binding++, fragment, nearestFirst, m_nearest));
        for (QRhiTexture *t : linear)
            b.append(QRhiShaderResourceBinding::sampledTexture(binding++, fragment, t, m_linear));
        QRhiShaderResourceBindings *s = m_rhi->newShaderResourceBindings();
        s->setBindings(b.cbegin(), b.cend());
        if (!s->create()) {
            delete s;
            return nullptr;
        }
        m_bindings.append(s);
        return s;
    }
    QRhiGraphicsPipeline *pipeline(const QShader &vs, const QShader &fs, QRhiShaderResourceBindings *layout)
    {
        QRhiGraphicsPipeline *p = m_rhi->newGraphicsPipeline();
        p->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, fs}});
        p->setVertexInputLayout({});
        p->setShaderResourceBindings(layout);
        p->setRenderPassDescriptor(m_rp);
        if (!p->create()) {
            delete p;
            return nullptr;
        }
        m_bindings.append(p);
        return p;
    }
    static void draw(QRhiCommandBuffer *cb, const Target &t, QRhiGraphicsPipeline *p, QRhiShaderResourceBindings *srb,
                     QRhiResourceUpdateBatch *u = nullptr)
    {
        cb->beginPass(t.rt, QColor(0, 0, 0, 0), {1.0f, 0}, u);
        cb->setGraphicsPipeline(p);
        const QSize s = t.tex->pixelSize();
        cb->setViewport({0, 0, float(s.width()), float(s.height())});
        cb->setShaderResources(srb);
        cb->draw(3);
        cb->endPass();
    }
    // Pipelines and bindings only (they reference input textures).
    void releaseBindings()
    {
        for (auto it = m_bindings.rbegin(); it != m_bindings.rend(); ++it)
            delete *it;
        m_bindings.clear();
    }
    void release()
    {
        releaseBindings();
        for (auto it = m_owned.rbegin(); it != m_owned.rend(); ++it)
            delete *it;
        m_owned.clear();
        m_rp = nullptr;
        m_linear = m_nearest = nullptr;
    }
    QRhi *rhi() const { return m_rhi; }

private:
    template<typename T>
    T *own(T *r)
    {
        m_owned.append(r);
        return r;
    }
    QRhi *m_rhi = nullptr;
    QRhiTexture::Format m_format = QRhiTexture::RGBA16F;
    QList<QRhiResource *> m_owned, m_bindings;
    QRhiRenderPassDescriptor *m_rp = nullptr;
    QRhiSampler *m_linear = nullptr, *m_nearest = nullptr;
};

// std140 layouts of bloomdown.frag `Down`, bloomup.frag `Up`, glare.frag `Glare`, ca.frag `Ca`.
struct DownUniforms {
    float size[4], params[4];
};
struct UpUniforms {
    float size[4], params[4], knee[4];
};
struct GlareUniforms {
    float size[4], params[4], params2[4], axes[4], angles[16], colours[12];
};
struct CaUniforms {
    float size[4], offR[4], offG[4], offB[4];
};

QSize halfSize(QSize s)
{
    return QSize(std::max(1, (s.width() + 1) / 2), std::max(1, (s.height() + 1) / 2));
}

// Fitted to the radial profiles of pfx2d_bl* (QUESTIONS.md, implementation
// notes R2g) [I]: the tent radius of the bloom upsample (lower-level texels);
// the frame is scaled by BloomInputScale before the threshold and the bloom
// by BloomGain after (the halo of radiance 8 over the thresholds 0.5 / 1 / 2
// follows 8 · ⅔ − THRESHOLD, not 8 − THRESHOLD). The sum includes level 0, the
// thresholded frame itself: invisible on clipped highlights, it is what the
// light glares of pfx2d_gl_bloom need (their glare of the bloom is 1.6 × the
// halo's energy alone).
constexpr double BloomTent = 1.95, BloomInputScale = 2.0 / 3.0, BloomGain = 1.65;

class BloomPass final : public PostPass
{
public:
    const char *name() const override { return "bloom"; }
    Stage stage() const override { return Stage::AfterResolve; }
    bool enabled(const EvaluatedScene &scene) const override { return bloomActive(scene); }

    bool prepare(QRhi *rhi, const EvaluatedScene &scene, QSize size, QString *error) override
    {
        const int levels = bloomLevels(scene.v4);
        if (m_out.tex && size == m_size && levels == m_levels)
            return true;
        release();
        if (!m_downFs.isValid()) {
            m_vs = loadShader(QStringLiteral("output.vert"));
            m_downFs = loadShader(QStringLiteral("bloomdown.frag"));
            m_upFs = loadShader(QStringLiteral("bloomup.frag"));
        }
        if (!m_vs.isValid() || !m_downFs.isValid() || !m_upFs.isValid())
            return fail(error, QStringLiteral("bloom shaders missing"));
        if (!m_p.begin(rhi))
            return fail(error, QStringLiteral("cannot create the bloom samplers"));
        m_size = size;
        m_levels = levels;
        QSize s = size;
        for (int k = 1; k <= levels; ++k) {
            s = halfSize(s);
            m_mip[k] = m_p.target(s);
            if (k < levels)
                m_up[k] = m_p.target(s);
            if (!m_mip[k].tex || (k < levels && !m_up[k].tex))
                return fail(error, QStringLiteral("cannot create the bloom targets"));
        }
        m_out = m_p.target(size);
        for (int k = 0; k < 2 * MaxLevels + 1; ++k)
            m_ubuf[k] = m_p.ubuf(sizeof(UpUniforms));
        if (!m_out.tex || !m_ubuf[2 * MaxLevels])
            return fail(error, QStringLiteral("cannot create the bloom targets"));
        return true;
    }

    bool record(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in, QRhiTexture **colour,
                QString *error) override
    {
        *colour = in.colour;
        if (!m_out.tex || !in.colour)
            return fail(error, QStringLiteral("bloom without its inputs"));
        const int L = m_levels;
        if (in.colour != m_input || !m_downPipe) {
            m_p.releaseBindings();
            m_input = in.colour;
            for (int k = 1; k <= L; ++k)
                m_downSrb[k] = m_p.srb(m_ubuf[k], {k == 1 ? in.colour : m_mip[k - 1].tex});
            // Up level k: base = mip k, low = up k+1 (the deepest: its mip); the composite: base = the colour, low = up 1.
            for (int k = 1; k < L; ++k)
                m_upSrb[k] = m_p.srb(m_ubuf[MaxLevels + k], {k + 1 < L ? m_up[k + 1].tex : m_mip[L].tex}, m_mip[k].tex);
            m_compSrb = m_p.srb(m_ubuf[2 * MaxLevels], {L > 1 ? m_up[1].tex : m_mip[1].tex}, in.colour);
            m_downPipe = m_p.pipeline(m_vs, m_downFs, m_downSrb[1]);
            m_upPipe = m_p.pipeline(m_vs, m_upFs, m_compSrb);
            if (!m_downPipe || !m_upPipe)
                return fail(error, QStringLiteral("cannot create the bloom pipelines"));
        }
        const V4Settings &v = scene.v4;
        QRhiResourceUpdateBatch *u = rhi->nextResourceUpdateBatch();
        const double threshold = std::max(v.bloomThreshold, 0.0);
        QSize src = m_size;
        for (int k = 1; k <= L; ++k) {
            const QSize dst = m_mip[k].tex->pixelSize();
            DownUniforms d{};
            put4(d.size, src.width(), src.height(), dst.width(), dst.height());
            put4(d.params, k == 1 ? 1 : 0, threshold, threshold * std::clamp(v.bloomSoftThreshold, 0.0, 1.0), BloomInputScale);
            u->updateDynamicBuffer(m_ubuf[k], 0, sizeof d, &d);
            src = dst;
        }
        for (int k = 1; k < L; ++k) {
            const QSize low = m_mip[k + 1].tex->pixelSize(), dst = m_mip[k].tex->pixelSize();
            UpUniforms up{};
            put4(up.size, low.width(), low.height(), dst.width(), dst.height());
            put4(up.params, 1, BloomTent, 0, 0);
            u->updateDynamicBuffer(m_ubuf[MaxLevels + k], 0, sizeof up, &up);
        }
        const QSize low = m_mip[1].tex->pixelSize();
        UpUniforms comp{};
        put4(comp.size, low.width(), low.height(), m_size.width(), m_size.height());
        put4(comp.params, BloomGain * std::max(v.bloomIntensity, 0.0), BloomTent, 1.0 /* level 0 */, BloomInputScale);
        put4(comp.knee, threshold, threshold * std::clamp(v.bloomSoftThreshold, 0.0, 1.0), 0, 0);
        u->updateDynamicBuffer(m_ubuf[2 * MaxLevels], 0, sizeof comp, &comp);
        for (int k = 1; k <= L; ++k) {
            Passes::draw(cb, m_mip[k], m_downPipe, m_downSrb[k], u);
            u = nullptr;
        }
        for (int k = L - 1; k >= 1; --k)
            Passes::draw(cb, m_up[k], m_upPipe, m_upSrb[k]);
        Passes::draw(cb, m_out, m_upPipe, m_compSrb);
        *colour = m_out.tex;
        return true;
    }

    void release() override
    {
        m_p.release();
        m_downPipe = m_upPipe = nullptr;
        m_input = nullptr;
        m_out = {};
        m_size = {};
        m_levels = 0;
    }

private:
    static constexpr int MaxLevels = 5;
    static bool fail(QString *error, const QString &e)
    {
        if (error)
            *error = e;
        return false;
    }
    QShader m_vs, m_downFs, m_upFs;
    Passes m_p;
    QSize m_size;
    int m_levels = 0;
    Passes::Target m_mip[MaxLevels + 1], m_up[MaxLevels + 1], m_out;
    QRhiBuffer *m_ubuf[2 * MaxLevels + 1] = {};
    QRhiShaderResourceBindings *m_downSrb[MaxLevels + 1] = {}, *m_upSrb[MaxLevels + 1] = {}, *m_compSrb = nullptr;
    QRhiGraphicsPipeline *m_downPipe = nullptr, *m_upPipe = nullptr;
    QRhiTexture *m_input = nullptr;
};

class GlarePass final : public PostPass
{
public:
    const char *name() const override { return "glares"; }
    Stage stage() const override { return Stage::AfterResolve; }
    bool enabled(const EvaluatedScene &scene) const override { return glaresActive(scene); }

    bool prepare(QRhi *rhi, const EvaluatedScene &, QSize size, QString *error) override
    {
        if (m_out.tex && size == m_size)
            return true;
        release();
        if (!m_glareFs.isValid()) {
            m_vs = loadShader(QStringLiteral("output.vert"));
            m_downFs = loadShader(QStringLiteral("bloomdown.frag"));
            m_upFs = loadShader(QStringLiteral("bloomup.frag"));
            m_glareFs = loadShader(QStringLiteral("glare.frag"));
        }
        if (!m_vs.isValid() || !m_downFs.isValid() || !m_upFs.isValid() || !m_glareFs.isValid())
            return fail(error, QStringLiteral("light glare shaders missing"));
        if (!m_p.begin(rhi))
            return fail(error, QStringLiteral("cannot create the light glare samplers"));
        m_size = size;
        m_src = m_p.target(halfSize(size));
        m_glare = m_p.target(halfSize(size));
        m_out = m_p.target(size);
        m_downUbuf = m_p.ubuf(sizeof(DownUniforms));
        m_glareUbuf = m_p.ubuf(sizeof(GlareUniforms));
        m_compUbuf = m_p.ubuf(sizeof(UpUniforms));
        if (!m_src.tex || !m_glare.tex || !m_out.tex || !m_downUbuf || !m_glareUbuf || !m_compUbuf)
            return fail(error, QStringLiteral("cannot create the light glare targets"));
        return true;
    }

    bool record(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in, QRhiTexture **colour,
                QString *error) override
    {
        *colour = in.colour;
        if (!m_out.tex || !in.colour)
            return fail(error, QStringLiteral("light glares without their inputs"));
        if (in.colour != m_input || !m_downPipe) {
            m_p.releaseBindings();
            m_input = in.colour;
            m_downSrb = m_p.srb(m_downUbuf, {in.colour});
            m_glareSrb = m_p.srb(m_glareUbuf, {m_src.tex});
            m_compSrb = m_p.srb(m_compUbuf, {m_glare.tex}, in.colour);
            m_downPipe = m_p.pipeline(m_vs, m_downFs, m_downSrb);
            m_glarePipe = m_p.pipeline(m_vs, m_glareFs, m_glareSrb);
            m_upPipe = m_p.pipeline(m_vs, m_upFs, m_compSrb);
            if (!m_downPipe || !m_glarePipe || !m_upPipe)
                return fail(error, QStringLiteral("cannot create the light glare pipelines"));
        }
        const V4Settings &v = scene.v4;
        const QSize half = m_src.tex->pixelSize();
        QRhiResourceUpdateBatch *u = rhi->nextResourceUpdateBatch();
        DownUniforms d{};
        const double threshold = std::max(v.glareThreshold, 0.0);
        put4(d.size, m_size.width(), m_size.height(), half.width(), half.height());
        put4(d.params, 1, threshold, threshold * std::clamp(v.glareSoftThreshold, 0.0, 1.0), 1.0);
        u->updateDynamicBuffer(m_downUbuf, 0, sizeof d, &d);
        const GlareGeometry g = glareGeometry(v, m_size, rhi->isYUpInFramebuffer());
        GlareUniforms gu{};
        put4(gu.size, half.width(), half.height(), GlareFill, 0);
        put4(gu.params, g.taps, int(g.angles.size()), 0, std::max(v.glareIntensity, 0.0));
        put4(gu.params2, GlareStart, g.length, qDegreesToRadians(v.glareSwirl), std::clamp((v.glareSpread - 1.0) / 0.2, 0.0, 1.0));
        put4(gu.axes, g.axes[0], g.axes[1], 0, 0);
        for (size_t i = 0; i < g.angles.size(); ++i)
            gu.angles[i] = float(g.angles[i]);
        for (size_t k = 0; k < 3; ++k)
            put4(gu.colours + 4 * k, v.glareColours[k][0], v.glareColours[k][1], v.glareColours[k][2], GlareWeights[k]);
        u->updateDynamicBuffer(m_glareUbuf, 0, sizeof gu, &gu);
        UpUniforms comp{};
        put4(comp.size, half.width(), half.height(), m_size.width(), m_size.height());
        put4(comp.params, 1, GlareTent, 0, 0);
        u->updateDynamicBuffer(m_compUbuf, 0, sizeof comp, &comp);
        Passes::draw(cb, m_src, m_downPipe, m_downSrb, u);
        Passes::draw(cb, m_glare, m_glarePipe, m_glareSrb);
        Passes::draw(cb, m_out, m_upPipe, m_compSrb);
        *colour = m_out.tex;
        return true;
    }

    void release() override
    {
        m_p.release();
        m_downPipe = m_glarePipe = m_upPipe = nullptr;
        m_input = nullptr;
        m_src = m_glare = m_out = {};
        m_size = {};
    }

private:
    static bool fail(QString *error, const QString &e)
    {
        if (error)
            *error = e;
        return false;
    }
    QShader m_vs, m_downFs, m_upFs, m_glareFs;
    Passes m_p;
    QSize m_size;
    Passes::Target m_src, m_glare, m_out;
    QRhiBuffer *m_downUbuf = nullptr, *m_glareUbuf = nullptr, *m_compUbuf = nullptr;
    QRhiShaderResourceBindings *m_downSrb = nullptr, *m_glareSrb = nullptr, *m_compSrb = nullptr;
    QRhiGraphicsPipeline *m_downPipe = nullptr, *m_glarePipe = nullptr, *m_upPipe = nullptr;
    QRhiTexture *m_input = nullptr;
};

class CaPass final : public PostPass
{
public:
    const char *name() const override { return "chromatic aberration"; }
    Stage stage() const override { return Stage::AfterResolve; }
    bool enabled(const EvaluatedScene &scene) const override { return chromaticAberrationActive(scene); }

    bool prepare(QRhi *rhi, const EvaluatedScene &, QSize size, QString *error) override
    {
        if (m_out.tex && size == m_size)
            return true;
        release();
        if (!m_fs.isValid()) {
            m_vs = loadShader(QStringLiteral("output.vert"));
            m_fs = loadShader(QStringLiteral("ca.frag"));
        }
        if (!m_vs.isValid() || !m_fs.isValid())
            return fail(error, QStringLiteral("chromatic aberration shaders missing"));
        if (!m_p.begin(rhi))
            return fail(error, QStringLiteral("cannot create the chromatic aberration samplers"));
        m_size = size;
        m_out = m_p.target(size);
        m_ubuf = m_p.ubuf(sizeof(CaUniforms));
        if (!m_out.tex || !m_ubuf)
            return fail(error, QStringLiteral("cannot create the chromatic aberration target"));
        return true;
    }

    bool record(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in, QRhiTexture **colour,
                QString *error) override
    {
        *colour = in.colour;
        if (!m_out.tex || !in.colour)
            return fail(error, QStringLiteral("chromatic aberration without its input"));
        if (in.colour != m_input || !m_pipe) {
            m_p.releaseBindings();
            m_input = in.colour;
            m_srb = m_p.srb(m_ubuf, {in.colour});
            m_pipe = m_p.pipeline(m_vs, m_fs, m_srb);
            if (!m_pipe)
                return fail(error, QStringLiteral("cannot create the chromatic aberration pipeline"));
        }
        const double ySign = rhi->isYUpInFramebuffer() ? 1.0 : -1.0;
        const auto &o = scene.v4.caOffsets;
        CaUniforms cu{};
        put4(cu.size, m_size.width(), m_size.height(), 0, 0);
        const double k = scene.v4.referenceHeight > 0 ? double(m_size.height()) / scene.v4.referenceHeight : 1.0;
        put4(cu.offR, k * o[0][0], k * ySign * o[0][1], 0, 0);
        put4(cu.offG, k * o[1][0], k * ySign * o[1][1], 0, 0);
        put4(cu.offB, k * o[2][0], k * ySign * o[2][1], 0, 0);
        QRhiResourceUpdateBatch *u = rhi->nextResourceUpdateBatch();
        u->updateDynamicBuffer(m_ubuf, 0, sizeof cu, &cu);
        Passes::draw(cb, m_out, m_pipe, m_srb, u);
        *colour = m_out.tex;
        return true;
    }

    void release() override
    {
        m_p.release();
        m_pipe = nullptr;
        m_srb = nullptr;
        m_input = nullptr;
        m_out = {};
        m_size = {};
    }

private:
    static bool fail(QString *error, const QString &e)
    {
        if (error)
            *error = e;
        return false;
    }
    QShader m_vs, m_fs;
    Passes m_p;
    QSize m_size;
    Passes::Target m_out;
    QRhiBuffer *m_ubuf = nullptr;
    QRhiShaderResourceBindings *m_srb = nullptr;
    QRhiGraphicsPipeline *m_pipe = nullptr;
    QRhiTexture *m_input = nullptr;
};

// ---- TAA and depth of field (render/v4/r2h.md R4H§6, §7): after the resolve, before bloom ----

struct TaaUniforms {
    float size[4], params[4];
};
struct DofUniforms {
    float size[4], params[4], params2[4];
};

bool sameMatrix(const QMatrix4x4 &a, const QMatrix4x4 &b)
{
    for (int i = 0; i < 16; ++i)
        if (std::abs(a.constData()[i] - b.constData()[i]) > 1e-6f * std::max(1.0f, std::abs(a.constData()[i])))
            return false;
    return true;
}

class TaaPass final : public PostPass
{
public:
    const char *name() const override { return "taa"; }
    Stage stage() const override { return Stage::AfterResolve; }
    bool enabled(const EvaluatedScene &scene) const override { return taaActive(scene); }
    bool usesHistory() const override { return true; }

    bool prepare(QRhi *rhi, const EvaluatedScene &, QSize size, QString *error) override
    {
        if (m_out.tex && size == m_size)
            return true;
        release();
        if (!m_fs.isValid()) {
            m_vs = loadShader(QStringLiteral("output.vert"));
            m_fs = loadShader(QStringLiteral("taa.frag"));
        }
        if (!m_vs.isValid() || !m_fs.isValid())
            return fail(error, QStringLiteral("TAA shaders missing"));
        if (!m_p.begin(rhi))
            return fail(error, QStringLiteral("cannot create the TAA samplers"));
        m_size = size;
        m_out = m_p.target(size);
        m_history = m_p.target(size);
        m_ubuf = m_p.ubuf(sizeof(TaaUniforms));
        if (!m_out.tex || !m_history.tex || !m_ubuf)
            return fail(error, QStringLiteral("cannot create the TAA targets"));
        m_valid = false;
        return true;
    }

    bool record(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in, QRhiTexture **colour,
                QString *error) override
    {
        *colour = in.colour;
        if (!m_out.tex || !in.colour)
            return fail(error, QStringLiteral("TAA without its input"));
        if (in.colour != m_input || !m_pipe) {
            m_p.releaseBindings();
            m_input = in.colour;
            m_srb = m_p.srb(m_ubuf, {in.colour, m_history.tex});
            m_pipe = m_srb ? m_p.pipeline(m_vs, m_fs, m_srb) : nullptr;
            if (!m_pipe)
                return fail(error, QStringLiteral("cannot create the TAA pipeline"));
        }
        // The history is reused while the camera keeps its view and projection
        // (no reprojection: a moving camera restarts the accumulation) [I].
        const QMatrix4x4 viewProj = in.projection * in.view;
        const bool valid = m_valid && sameMatrix(viewProj, m_prevViewProj);
        const V4Settings &v = scene.v4;
        TaaUniforms tu{};
        put4(tu.size, m_size.width(), m_size.height(), 0, 0);
        put4(tu.params, std::clamp(v.taaContribution, 1.0, 75.0) / 100.0, std::clamp(v.taaClipBoxScale, 50.0, 150.0) / 100.0,
             valid ? 1 : 0, 0);
        QRhiResourceUpdateBatch *u = rhi->nextResourceUpdateBatch();
        u->updateDynamicBuffer(m_ubuf, 0, sizeof tu, &tu);
        Passes::draw(cb, m_out, m_pipe, m_srb, u);
        QRhiResourceUpdateBatch *copy = rhi->nextResourceUpdateBatch();
        copy->copyTexture(m_history.tex, m_out.tex);
        cb->resourceUpdate(copy);
        m_valid = true;
        m_prevViewProj = viewProj;
        *colour = m_out.tex;
        return true;
    }

    void release() override
    {
        m_p.release();
        m_pipe = nullptr;
        m_srb = nullptr;
        m_input = nullptr;
        m_out = m_history = {};
        m_ubuf = nullptr;
        m_size = {};
        m_valid = false;
    }

private:
    static bool fail(QString *error, const QString &e)
    {
        if (error)
            *error = e;
        return false;
    }
    QShader m_vs, m_fs;
    Passes m_p;
    QSize m_size;
    Passes::Target m_out, m_history;
    QRhiBuffer *m_ubuf = nullptr;
    QRhiShaderResourceBindings *m_srb = nullptr;
    QRhiGraphicsPipeline *m_pipe = nullptr;
    QRhiTexture *m_input = nullptr;
    bool m_valid = false;
    QMatrix4x4 m_prevViewProj;
};

class DofPass final : public PostPass
{
public:
    const char *name() const override { return "depth of field"; }
    Stage stage() const override { return Stage::AfterResolve; }
    bool enabled(const EvaluatedScene &scene) const override { return defocusActive(scene); }
    bool needsNormals() const override { return true; }

    bool prepare(QRhi *rhi, const EvaluatedScene &, QSize size, QString *error) override
    {
        if (m_out.tex && size == m_size)
            return true;
        release();
        if (!m_fs.isValid()) {
            m_vs = loadShader(QStringLiteral("output.vert"));
            m_fs = loadShader(QStringLiteral("dof.frag"));
        }
        if (!m_vs.isValid() || !m_fs.isValid())
            return fail(error, QStringLiteral("depth of field shaders missing"));
        if (!m_p.begin(rhi))
            return fail(error, QStringLiteral("cannot create the depth of field samplers"));
        m_size = size;
        m_out = m_p.target(size);
        m_ubuf = m_p.ubuf(sizeof(DofUniforms));
        if (!m_out.tex || !m_ubuf)
            return fail(error, QStringLiteral("cannot create the depth of field target"));
        return true;
    }

    bool record(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in, QRhiTexture **colour,
                QString *error) override
    {
        *colour = in.colour;
        if (!m_out.tex || !in.colour || !in.normalDepth)
            return fail(error, QStringLiteral("depth of field without its inputs"));
        if (in.colour != m_inputs[0] || in.normalDepth != m_inputs[1] || !m_pipe) {
            m_p.releaseBindings();
            m_inputs[0] = in.colour;
            m_inputs[1] = in.normalDepth;
            m_srb = m_p.srb(m_ubuf, {in.colour, in.normalDepth});
            m_pipe = m_srb ? m_p.pipeline(m_vs, m_fs, m_srb) : nullptr;
            if (!m_pipe)
                return fail(error, QStringLiteral("cannot create the depth of field pipeline"));
        }
        const DofLens lens = dofLens(scene.camera, m_size.height());
        DofUniforms du{};
        put4(du.size, m_size.width(), m_size.height(), lens.taps, DofMaxRadius);
        put4(du.params, lens.focus, lens.halfRange, lens.k, lens.scaleNear);
        put4(du.params2, lens.scaleFar, 0, 0, 0);
        QRhiResourceUpdateBatch *u = rhi->nextResourceUpdateBatch();
        u->updateDynamicBuffer(m_ubuf, 0, sizeof du, &du);
        Passes::draw(cb, m_out, m_pipe, m_srb, u);
        *colour = m_out.tex;
        return true;
    }

    void release() override
    {
        m_p.release();
        m_pipe = nullptr;
        m_srb = nullptr;
        m_inputs[0] = m_inputs[1] = nullptr;
        m_out = {};
        m_ubuf = nullptr;
        m_size = {};
    }

private:
    static bool fail(QString *error, const QString &e)
    {
        if (error)
            *error = e;
        return false;
    }
    QShader m_vs, m_fs;
    Passes m_p;
    QSize m_size;
    Passes::Target m_out;
    QRhiBuffer *m_ubuf = nullptr;
    QRhiShaderResourceBindings *m_srb = nullptr;
    QRhiGraphicsPipeline *m_pipe = nullptr;
    QRhiTexture *m_inputs[2] = {nullptr, nullptr};
};

} // namespace

SsaoBlur ssaoBlur(const V4Settings &v)
{
    SsaoBlur b;
    if (v.ssaoBlurEdge) {
        // K1E / K2E: an edge-aware bilateral of that radius, BLUR_ITERATIONS times.
        b.radius = std::clamp(v.ssaoBlurKernel, 1, 2);
        b.iterations = std::clamp(v.ssaoBlurIterations, 0, 8);
        b.sigma = b.radius;
        b.depthTolerance = 0.02;
    } else {
        // K<n>: n taps of the full-resolution frame (n / 4 half-resolution
        // texels either side), σ scaled by BLUR_FACTOR / 3, once.
        b.radius = std::max(1, (std::clamp(v.ssaoBlurKernel, 2, 32) + 3) / 4);
        b.iterations = 1;
        b.sigma = std::max(0.5, b.radius / 2.0 * std::max(v.ssaoBlurFactor, 0.0) / 3.0);
        b.depthTolerance = 0.1;
    }
    return b;
}

PostChain::PostChain()
{
    m_passes.push_back(makeSsaoPass());
    m_passes.push_back(makeSsrPass());
    // After the resolve: TAA and depth of field (R4H§6–7) [I], then R4P§0's
    // bloom → light glares → chromatic aberration.
    m_passes.push_back(std::make_unique<TaaPass>());
    m_passes.push_back(std::make_unique<DofPass>());
    m_passes.push_back(std::make_unique<BloomPass>());
    m_passes.push_back(std::make_unique<GlarePass>());
    m_passes.push_back(std::make_unique<CaPass>());
}

PostChain::~PostChain() = default;

void PostChain::append(std::unique_ptr<PostPass> pass) { m_passes.push_back(std::move(pass)); }

bool PostChain::anyEnabled(const EvaluatedScene &scene) const
{
    return std::any_of(m_passes.begin(), m_passes.end(), [&](const auto &p) { return p->enabled(scene); });
}

bool PostChain::needsNormals(const EvaluatedScene &scene) const
{
    return std::any_of(m_passes.begin(), m_passes.end(), [&](const auto &p) { return p->enabled(scene) && p->needsNormals(); });
}

bool PostChain::needsMaterial(const EvaluatedScene &scene) const
{
    return std::any_of(m_passes.begin(), m_passes.end(), [&](const auto &p) { return p->enabled(scene) && p->needsMaterial(); });
}

bool PostChain::usesHistory(const EvaluatedScene &scene) const
{
    return std::any_of(m_passes.begin(), m_passes.end(), [&](const auto &p) { return p->enabled(scene) && p->usesHistory(); });
}

bool PostChain::prepare(QRhi *rhi, const EvaluatedScene &scene, QSize size, QString *error)
{
    for (const auto &p : m_passes)
        if (p->enabled(scene) && !p->prepare(rhi, scene, size, error))
            return false;
    return true;
}

bool PostChain::record(PostPass::Stage stage, QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, PostInputs in,
                       QRhiTexture **colour, QString *error)
{
    for (const auto &p : m_passes) {
        if (p->stage() != stage || !p->enabled(scene))
            continue;
        QRhiTexture *out = in.colour;
        if (!p->record(rhi, cb, scene, in, &out, error))
            return false;
        in.colour = out;
    }
    if (colour)
        *colour = in.colour;
    return true;
}

QRhiTexture *PostChain::lightingTexture(const EvaluatedScene &scene) const
{
    for (const auto &p : m_passes)
        if (p->enabled(scene))
            if (QRhiTexture *t = p->lightingTexture())
                return t;
    return nullptr;
}

QRhiTexture *PostChain::reflectionTexture(const EvaluatedScene &scene) const
{
    for (const auto &p : m_passes)
        if (p->enabled(scene))
            if (QRhiTexture *t = p->reflectionTexture())
                return t;
    return nullptr;
}

void PostChain::endFrame(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in)
{
    for (const auto &p : m_passes)
        if (p->enabled(scene))
            p->endFrame(rhi, cb, scene, in);
}

void PostChain::setRayTracedReflections(bool on)
{
    for (const auto &p : m_passes)
        p->setRayTraced(on);
}

bool PostChain::rayTracedReflections() const
{
    return std::any_of(m_passes.begin(), m_passes.end(), [](const auto &p) { return p->rayTraced(); });
}

bool PostChain::rayTracedStats(int *instances, int *meshes, quint64 *bytes) const
{
    return std::any_of(m_passes.begin(), m_passes.end(), [&](const auto &p) { return p->rayTracedStats(instances, meshes, bytes); });
}

void PostChain::release()
{
    for (const auto &p : m_passes)
        p->release();
}

std::unique_ptr<PostPass> makeSsaoPass() { return std::make_unique<SsaoPass>(); }

std::unique_ptr<PostPass> makeSsrPass() { return std::make_unique<SsrPass>(); }

bool ssrActive(const EvaluatedScene &scene)
{
    if (scene.engine != RenderEngine::V4 || !scene.v4.ssr)
        return false;
    return std::any_of(scene.items.begin(), scene.items.end(), [](const DrawItem &i) { return ssrReflects(i); });
}

quint64 postTargetGeneration() { return s_targetGeneration.load(); }

bool bloomActive(const EvaluatedScene &scene) { return scene.engine == RenderEngine::V4 && scene.v4.bloom; }

bool glaresActive(const EvaluatedScene &scene)
{
    return scene.engine == RenderEngine::V4 && scene.v4.glares && scene.v4.glareIntensity > 0 && scene.v4.glareStreaks > 0;
}

bool chromaticAberrationActive(const EvaluatedScene &scene)
{
    if (scene.engine != RenderEngine::V4 || !scene.v4.chromaticAberration)
        return false;
    for (const auto &o : scene.v4.caOffsets)
        if (o[0] != 0 || o[1] != 0)
            return true;
    return false; // every offset 0: the frame stays as it is
}

int bloomLevels(const V4Settings &settings) { return std::clamp(settings.bloomIterations, 2, 5); }

bool taaActive(const EvaluatedScene &scene) { return scene.engine == RenderEngine::V4 && scene.v4.aaMode == V4Settings::AaTaa; }

bool fxaaActive(const EvaluatedScene &scene) { return scene.engine == RenderEngine::V4 && scene.v4.aaMode == V4Settings::AaFxaa; }

bool defocusActive(const EvaluatedScene &scene)
{
    return scene.engine == RenderEngine::V4 && scene.v4.defocus && scene.camera.view == CameraParams::Perspective;
}

std::array<double, 2> taaJitter(quint64 index)
{
    auto halton = [](quint64 i, quint64 base) {
        double f = 1, r = 0;
        for (; i > 0; i /= base) {
            f /= double(base);
            r += f * double(i % base);
        }
        return r;
    };
    const quint64 i = index % TaaJitterPeriod + 1;
    return {halton(i, 2) - 0.5, halton(i, 3) - 0.5};
}

DofLens dofLens(const CameraParams &camera, int frameHeight)
{
    const CameraParams::Defocus &d = camera.defocus;
    DofLens l;
    static const int kTaps[] = {6, 8, 12, 16, 24, 32};
    l.taps = std::min(4 * (std::find(std::begin(kTaps), std::end(kTaps), d.kernel) != std::end(kTaps) ? d.kernel : 6), 128);
    const double fstop = std::max(d.fstopOverride ? d.fstop : d.focalFStop, DofMinFStop);
    const double focalMm = d.focalLengthOverride ? d.focalLength
                                                 : DofSensorHeightMm / 2 / std::tan(std::clamp(camera.fovy, 0.0001, 179.999) * std::numbers::pi / 360.0);
    const double f = focalMm / DofMillimetresPerUnit; // world units
    l.focus = d.focalPlane + d.focusOffset;
    l.halfRange = std::max(d.focusRange, 0.0) / 2;
    l.scaleNear = std::max(d.cocScaleNear, 0.0);
    l.scaleFar = std::max(d.cocScaleFar, 0.0);
    if (f <= 0 || l.focus <= f)
        return l; // k = 0: no blur
    const double aperture = f / fstop;
    const double kWorld = aperture * f / (l.focus - f); // CoC on the sensor per unit of |z − P| / z
    l.k = kWorld * DofMillimetresPerUnit / DofSensorHeightMm * frameHeight;
    return l;
}

double dofCoc(const DofLens &l, double z)
{
    if (z <= 0)
        return std::min(l.k * l.scaleFar, DofMaxRadius);
    const double d = std::abs(z - l.focus) - l.halfRange;
    if (d <= 0)
        return 0;
    return std::min(l.k * d / z * (z < l.focus ? l.scaleNear : l.scaleFar), DofMaxRadius);
}

GlareGeometry glareGeometry(const V4Settings &v, QSize frame, bool yUp)
{
    GlareGeometry g;
    g.taps = std::clamp(v.glareSamples, 1, 128);
    g.length = GlareLengthScale * std::max(v.glareLength, 0.0);
    const int n = std::clamp(v.glareStreaks, 0, 16);
    const double off = qDegreesToRadians(v.glareAngleOffset);
    const double ySign = yUp ? 1.0 : -1.0;
    const double w = std::max(1, frame.width()), h = std::max(1, frame.height());
    if (n == 4) {
        // Two axes ANGLE_STEP apart, both ways, in uv units (pfx2d_glare) [V].
        const double step = qDegreesToRadians(v.glareAngleStep);
        g.angles = {off, off + step, off + std::numbers::pi, off + std::numbers::pi + step};
        g.axes = {1.0, ySign};
    } else {
        // N streaks 360°/N apart, isotropic in pixels, the frame height as the unit (pfx2d_gl_sc6) [V].
        for (int i = 0; i < n; ++i)
            g.angles.push_back(off + 2 * std::numbers::pi * i / n);
        g.axes = {h / w, ySign};
    }
    return g;
}

bool ssrSurface(const DrawItem &i)
{
    // An item without colour (Key DRAW_RGB off) is not in the picture: it hides no surface from SSR.
    if (i.maskSource || !i.drawColour || !i.depthWrite || !i.gbufferWrite || i.wireframe || i.glowSplat || i.material.kind == MaterialInfo::Invisible)
        return false;
    if (!i.transparent || i.sharpOpaque) // a Sharp text is blended at its edges only
        return true;
    // Blended by alpha or alpha Fresnel, but with a whole surface: not cut out by a texture or
    // by vertices (the pre-pass has no coverage), and not faded out altogether.
    return i.alpha > 1.0 / 255 && !(i.texture && i.texture->hasAlpha) && i.mesh && !i.particles && !i.mesh->vertexAlpha;
}

bool ssrReflects(const DrawItem &i)
{
    if (!i.material.reflective || !i.drawColour || !i.depthWrite || !i.gbufferWrite || i.wireframe || i.maskSource)
        return false;
    // An Invisible catcher is drawn in the transparent pass but reflects like
    // an opaque PBR surface (plugins/im.md PIM§6.3).
    if (i.material.kind == MaterialInfo::Invisible)
        return true;
    return i.material.kind == MaterialInfo::Pbr && i.material.lit && ssrSurface(i);
}

double ssrRoughness(const DrawItem &item)
{
    const MaterialInfo &m = item.material;
    const bool map = item.v4Maps.slot[1].has_value() && !item.v4Maps.slot[1]->image.isNull();
    return std::clamp(m.roughness + (map ? 0.5 * m.roughnessScale : 0.0), 0.0, 1.0);
}

} // namespace obc::render
