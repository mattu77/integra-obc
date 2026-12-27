#include "Renderer.h"

#include "TextTexture.h"

#include "GfxPass.h"
#include "LivePass.h"

#include "Environment.h"
#include "Ltc.h"
#include "PostPass.h"
#include "RtDevice.h"
#include "RhiMetal.h"
#include "Shading.h"
#include "Shadows.h"
#include "SharpText.h"

#include "pluginhost/StageComposer.h"

#include <QFile>
#include <QHash>
#include <QSet>
#include <QOffscreenSurface>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QThreadPool>
#if OBC_VULKAN
#include <QVulkanInstance>
#endif
#include <QFloat16>
#include <QVarLengthArray>
#include <rhi/qrhi.h>

#include <algorithm>
#include <array>
#include <limits>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>

namespace obc::render {

namespace {

// std140 layout of the `Draw` block in shaders/scene.vert and scene.frag.
struct DrawUniforms {
    float mvp[16], model[16], normalMatrix[16];
    float toViewer[4], cameraPos[4], extra[4], ambient[4], diffuse[4], specular[4], emission[4], base[4], v4diffuse[4];
    float params[4], flags[4], texRow0[4], texRow1[4], constColor[4], counts[4], idColor[4];
    float lightPos[8][4], lightDir[8][4], lightColor[8][4];
    float v4LightDir[4][4], v4LightColor[4][4]; // R1 leftovers (unused; the layout of the Draw block is kept)
    // The stage template v1 names stageA / stageB / stageC (SKA§10.2; packs of
    // shader plugins link against them on GL); since R2 they carry the lit V4
    // material parameters (R4M), see scene.frag.
    float v4A[4], v4B[4], v4Emissive[4];
    float stageInfo[4];                          // the frame for shader-plugin stages (SKA§10.2)
    // B4f (specs/plugins/b4f.md PB4F), after the 1024-byte prefix of stage packs.
    float clipPlanes[6][4], b4f[4], screenRect[4], glowColor[4], glowOffset[4], projector[16];
    // Classic multitexturing (render/multitexture.md MTX§4, §5; scene.vert / scene.frag): the
    // further units' count and the chain's start, which texel holds units 1 … 4, per further
    // unit its coordinate rows, environment / mapping / factor / operand, and the formats.
    float mtx[4], mtxUnit[4], mtxRow0[3][4], mtxRow1[3][4], mtxParams[3][4], mtxFormat[4];
};
static_assert(sizeof(DrawUniforms) == 1440, "std140 layout of the Draw block");
constexpr quint32 StageBlockSize = 256; // ObcStageBlock (vec4 v[16]) of the stage template, binding 3

// std140 layout of the `V4Lights` block (binding 4): the frame's V4 lights (R4L).
constexpr int MaxV4Lights = 32, MaxV4LightsPerType = 8; // eight per type (R4L§1)
// Since R2c it also carries the frame's environment (R4E): x levels (0: no
// image-based lighting), y K_d; per prefilter level its atlas band (y, width,
// height, atlas width) and the SH9 irradiance coefficients.
struct V4LightUniforms {
    float pos[MaxV4Lights][4], dir[MaxV4Lights][4], color[MaxV4Lights][4], cone[MaxV4Lights][4], axis[MaxV4Lights][4];
    float envParams[4];
    float envBand[PrefilteredEnvironment::Levels][4];
    float envSh[9][4];
    float ssao[4]; // R4P§1: x 1 with an AO texture (binding 12), yz 1 / frame size
    float ssr[4];  // R4P§2: x 1 with a reflection texture (binding 13), y STRENGTH, zw 1 / frame size
    float fog[4], fogColor[4]; // R4H§5: mode + 1 (0 off), INTENSITY, START, LENGTH; COLOR, DENSITY
};
static_assert(sizeof(V4LightUniforms) == 5 * 16 * MaxV4Lights + 16 * (1 + PrefilteredEnvironment::Levels + 9 + 4), "std140 layout of the V4Lights block");
// std140 layout of the `Shadows` block (binding 17) of the extended scene.frag (R4H§4.3).
struct ShadowUniforms {
    float light[MaxV4Lights][4];
    float slot[MaxShadowLights][4];
    float params[4], params2[4];
    float matrix[MaxShadowMaps][16];
    float tile[MaxShadowMaps][4];
    float range[MaxShadowMaps][4];
};
static_assert(sizeof(ShadowUniforms) == 16 * (MaxV4Lights + MaxShadowLights + 2) + MaxShadowMaps * (64 + 32), "std140 layout of the Shadows block");
// std140 layout of the `Output` block of shaders/output.frag.
struct OutputUniforms {
    float params[4], extra[4], cc[4], lift[4], gamma[4], gain[4], hableP[4], hableQ[4];
};
// std140 layout of the `EnvBackground` block of shaders/envbg.frag (R4E§1, ENVIRONMENT_MAP*RENDER).
struct EnvBackgroundUniforms {
    float clipToWorld[16], rotation[4], band[4], atlas[4];
};
constexpr int V4SlotCount = 5; // scene.frag slot0 … slot4 (bindings 5 … 9)
constexpr int EnvBinding = 10, DfgBinding = 11; // scene.frag envAtlas, dfgTable (R4E§3)
constexpr int SsaoBinding = 12;                  // scene.frag ssaoTex (R4P§1)
constexpr int SsrBinding = 13;                   // scene.frag ssrTex (R4P§2)
constexpr int LayerBinding = 14;                 // scene.frag layerAtlas / layerParams (PTS§5)
constexpr int LayerBindings = 2;
constexpr int ShadowBinding = 16;                // scene.frag shadowAtlas (R4H§4.3)
constexpr int ShadowBlockBinding = 17;           // scene.frag Shadows block (R4H§4.3)
constexpr quint32 ShadowBlockSize = 96;          // shadow.vert ShadowMap block
constexpr int ShadowTransBinding = 18;           // scene.frag shadowTrans: translucent casters (R4H§4.3a)
constexpr int SharpBinding = 19;                 // scene.frag sharpCurves: the curve store of Sharp text (TV§7.1)

constexpr int MaxLights = 8;
constexpr double DepthStep = 1.0 / (1 << 21); // NDC depth per draw item
constexpr quint32 VertexStride = 15 * sizeof(float); // position, normal, uv, colour, tangent (R2i)

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}
void put4(float *dst, const Color4 &c) { put4(dst, c[0], c[1], c[2], c[3]); }

// An environment's part of the lights block (R4E§3): its levels, bands and SH9 irradiance.
void putEnvironment(V4LightUniforms &lu, const PrefilteredEnvironment &env)
{
    for (int i = 0; i < PrefilteredEnvironment::Levels; ++i) {
        const PrefilteredEnvironment::Band &b = env.bands[size_t(i)];
        put4(lu.envBand[i], b.y, b.width, b.height, env.atlasSize.height());
    }
    put4(lu.envParams, PrefilteredEnvironment::Levels, DiffuseIblScale, env.atlasSize.width(), env.atlasSize.height());
    for (int j = 0; j < 9; ++j)
        put4(lu.envSh[j], env.irradianceSh[size_t(j)][0], env.irradianceSh[size_t(j)][1], env.irradianceSh[size_t(j)][2], 0);
}
void putMatrix(float *dst, const QMatrix4x4 &m) { std::memcpy(dst, m.constData(), 16 * sizeof(float)); }

QShader loadShader(const QString &name)
{
    QFile f(QStringLiteral(":/obcrender/shaders/") + name + QStringLiteral(".qsb"));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

// One colour per draw item for the edge-mask pass (index + 1, 24 bits).
// The colour state of an Expert render mode other than BLEND (render/expert-blending.md
// XB§4.1) on a colour pass's blend (which holds the BLEND state). The source is the shader's
// output: V3 the straight colour s with alpha α; V4 the premultiplied α·s, except for the modes
// rendermode::straightColour() (s) and the advanced equations (the blended result, colour only).
void applyRenderMode(QRhiGraphicsPipeline::TargetBlend &b, int mode, bool v4)
{
    using G = QRhiGraphicsPipeline;
    const auto rgb = G::R | G::G | G::B;
    auto set = [&b](G::BlendFactor src, G::BlendFactor dst, G::BlendOp op = G::Add) {
        b.enable = true;
        b.srcColor = src;
        b.dstColor = dst;
        b.opColor = op;
    };
    const G::BlendFactor alphaScaled = v4 ? G::One : G::SrcAlpha; // α·s
    if (!v4 && (mode == rendermode::Invalid || mode >= rendermode::BlendPma)) {
        set(G::Zero, G::Zero); // V3: BLEND_PMA, ADV_* and invalid write black, the key as usual (XB-Q1)
        return;
    }
    switch (mode) {
    case rendermode::Add: set(alphaScaled, G::One); break;                       // d + α·s
    case rendermode::RevSubtract: set(alphaScaled, G::One, G::ReverseSubtract); break; // d − α·s
    case rendermode::Subtract: set(alphaScaled, G::One, G::Subtract); break;     // α·s − d
    case rendermode::Multiply: set(G::DstColor, G::Zero); break;                 // s·d
    case rendermode::RevMultiply: set(G::Zero, G::OneMinusSrcColor); break;      // d·(1 − s)
    case rendermode::Min: set(G::One, G::One, G::Min); break;
    case rendermode::Max: set(G::One, G::One, G::Max); break;
    case rendermode::BlendPma: set(G::One, G::OneMinusSrcAlpha); break;          // s + (1 − α)·d
    case rendermode::Invalid:                                                    // s, and the key α
        set(G::One, G::Zero);
        b.srcAlpha = G::One;
        b.dstAlpha = G::Zero;
        break;
    case rendermode::AdvSubtract: // d − s, no key
        set(G::One, G::One, G::ReverseSubtract);
        b.colorWrite &= rgb;
        break;
    default: // the advanced equations: the shader's result replaces the colour, no key
        set(G::One, G::Zero);
        b.colorWrite &= rgb;
        break;
    }
}

QColor idColour(int index)
{
    const int v = index + 1;
    return QColor(v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, 255);
}

} // namespace

// GPU resources kept across frames (a real-time renderer must not rebuild
// them per frame): the render target and its pipelines, vertex / index buffers
// per mesh, textures per image, samplers, and per draw slot the uniform
// buffers and resource bindings. Unused meshes and textures are released
// after EvictAfter frames.
namespace {

// The GPU form of an item's Texture Slot layers (specs/plugins/ts.md PTS§5,
// scene.frag): the slot images stacked in one straight-alpha RGBA8 atlas
// (sampled by texelFetch, so every slot keeps its own wrap and filters), and
// per layer five RGBA32F texels: atlas rectangle; UV affine a00 a01 b0 a10;
// a11 b1 wrap U / V; flags (target + 2 sRGB + 4 premultiply + 8 mag linear +
// 16 min linear + 32 texgen), colour mode, alpha mode, factor; swizzle.
struct TextureSlotImages {
    QImage atlas, params;
};
TextureSlotImages buildTextureSlotImages(const QList<TextureLayer> &all)
{
    TextureSlotImages out;
    const QList<TextureLayer> layers = all.mid(0, MaxTextureLayers);
    QHash<qint64, QRect> placed;
    QList<QImage> images;
    int width = 1, height = 0;
    for (const TextureLayer &l : layers) {
        if (placed.contains(l.image.cacheKey()))
            continue;
        QImage im = l.image.convertToFormat(QImage::Format_RGBA8888);
        placed.insert(l.image.cacheKey(), QRect(0, height, im.width(), im.height()));
        width = std::max(width, im.width());
        height += im.height();
        images << im;
    }
    if (height <= 0 || height > 16384 || width > 16384)
        return out; // too large for one atlas: not drawn (Implementation status)
    out.atlas = QImage(width, height, QImage::Format_RGBA8888);
    out.atlas.fill(Qt::transparent);
    {
        int y = 0;
        for (const QImage &im : std::as_const(images)) {
            for (int r = 0; r < im.height(); ++r)
                std::memcpy(out.atlas.scanLine(y + r), im.constScanLine(r), size_t(im.width()) * 4);
            y += im.height();
        }
    }
    out.params = QImage(int(layers.size()) * 5, 1, QImage::Format_RGBA32FPx4);
    float *p = reinterpret_cast<float *>(out.params.bits());
    for (const TextureLayer &l : layers) {
        const QRect r = placed.value(l.image.cacheKey());
        const auto &a = l.affine;
        const int flags = l.target + (l.srgb ? 2 : 0) + (l.premultiply ? 4 : 0) + (l.magLinear ? 8 : 0) + (l.minLinear ? 16 : 0) + 32 * l.texGen;
        const float v[20] = {float(r.x()), float(r.y()), float(r.width()), float(r.height()),
                             float(a[0]), float(a[1]), float(a[2]), float(a[3]),
                             float(a[4]), float(a[5]), float(l.wrapU), float(l.wrapV),
                             float(flags), float(l.blendColor), float(l.blendAlpha), float(l.factor),
                             float(l.swizzle[0]), float(l.swizzle[1]), float(l.swizzle[2]), float(l.swizzle[3])};
        std::memcpy(p, v, sizeof v);
        p += 20;
    }
    return out;
}

} // namespace

struct SceneRenderer::Private {
    QRhi *rhi = nullptr;
    QShader vs, fs, outVs, outFs, preFs, preSsrFs, preAoFs;
    QShader resolveFs, fxaaFs; // loaded on first use (R4H§7)
    quint64 taaFrame = 0;      // the TAA jitter sequence (R4H§7)
    int settleFrames = 0;      // of the last record()

    static constexpr quint64 EvictAfter = 120;      // meshes unused for this many frames are released
    static constexpr quint64 EvictTexturesAfter = 8; // textures (a changing text makes a new one per frame)
    static constexpr quint64 EvictStreamsAfter = 600; // glyph atlas pages: kept across cuts between scenes
    quint64 frame = 0;
    quint64 generation = 0; // bumped when cached textures or samplers are released

    struct Target {
        QSize size;
        QRhiTexture::Format format = QRhiTexture::RGBA8;
        int samples = 1;
        bool v4 = false, ids = false;
        // RESOLVE*FILTER TRIANGLE (R4H§7): the multisample colour is a
        // texture resolved by resolve.frag into `colour`, not by the hardware.
        bool triangle = false;
        QRhiTextureRenderTarget *resolveRt = nullptr;
        QRhiRenderPassDescriptor *resolveRp = nullptr;
        QRhiGraphicsPipeline *resolvePipeline = nullptr;
        QRhiShaderResourceBindings *resolveSrb = nullptr;
        QRhiBuffer *resolveUbuf = nullptr;
        // FXAA (R4H§7): the output pass renders into `ldr`, fxaa.frag from it into `output`.
        QRhiTexture *ldr = nullptr;
        QRhiTextureRenderTarget *ldrRt = nullptr;
        QRhiGraphicsPipeline *fxaaPipeline = nullptr;
        QRhiShaderResourceBindings *fxaaSrb = nullptr;
        QRhiBuffer *fxaaUbuf = nullptr;
        QList<QRhiResource *> owned;
        QRhiTexture *colour = nullptr, *idTex = nullptr;
        QRhiTextureRenderTarget *rt = nullptr, *idRt = nullptr;
        QRhiRenderPassDescriptor *rp = nullptr, *idRp = nullptr;
        // The V4 output pass (R4T§7): the encoded RGBA8 frame, its pipeline and bindings.
        QRhiTexture *output = nullptr;
        QRhiTextureRenderTarget *outRt = nullptr;
        QRhiRenderPassDescriptor *outRp = nullptr;
        QRhiGraphicsPipeline *outPipeline = nullptr;
        QRhiShaderResourceBindings *outSrb = nullptr;
        // The output pass's bindings over the post chain's result (R4P§3–5), made
        // when an effect after the resolve first runs; outPostTex is what they read.
        // By (source, Masking weights) texture; dropped when the post targets change.
        QHash<QPair<QRhiTexture *, QRhiTexture *>, QRhiShaderResourceBindings *> outSrbs;
        quint64 outPostGeneration = 0;
        QHash<quint64, QRhiGraphicsPipeline *> pipelines;
        // The environment as the background (R4E§1, ENVIRONMENT_MAP*RENDER), made when a scene first draws it.
        QRhiGraphicsPipeline *envBgPipeline = nullptr;
        // Advanced render modes (render/expert-blending.md XB§4.2): a V4 frame with an item whose
        // Expert mode is an ADV_* equation is drawn in segments. The colour target is a texture
        // (multisampled: resolved into `colour` at each pass end) with a depth-stencil texture,
        // so that a pass can resume it (`rtKeep`). A second target of the same layout, the fill
        // target, draws the same colours with the hidden fill alpha F in its alpha (XB§4.3: the
        // BLEND factors on alpha, every mode) instead of the key; before each such item its
        // resolved image is copied to `advDest`, the item's destination (Cd, Ad = F).
        bool adv = false;
        QRhiTextureRenderTarget *rtKeep = nullptr, *fillRt = nullptr, *fillRtKeep = nullptr;
        QRhiRenderPassDescriptor *rpKeep = nullptr, *fillRp = nullptr, *fillRpKeep = nullptr;
        QRhiTexture *fillRes = nullptr, *advDest = nullptr;
        void release()
        {
            adv = false;
            rtKeep = fillRt = fillRtKeep = nullptr;
            rpKeep = fillRp = fillRpKeep = nullptr;
            fillRes = advDest = nullptr;
            delete envBgPipeline;
            envBgPipeline = nullptr;
            for (QRhiShaderResourceBindings *b : outSrbs)
                delete b;
            outSrbs.clear();
            for (QRhiGraphicsPipeline *p : pipelines)
                delete p;
            pipelines.clear();
            for (auto it = owned.rbegin(); it != owned.rend(); ++it)
                delete *it;
            owned.clear();
            colour = idTex = output = nullptr;
            rt = idRt = outRt = nullptr;
            rp = idRp = outRp = nullptr;
            outPipeline = nullptr;
            outSrb = nullptr;
            triangle = false;
            resolveRt = nullptr;
            resolveRp = nullptr;
            resolvePipeline = nullptr;
            resolveSrb = nullptr;
            resolveUbuf = nullptr;
            ldr = nullptr;
            ldrRt = nullptr;
            fxaaPipeline = nullptr;
            fxaaSrb = nullptr;
            fxaaUbuf = nullptr;
        }
    } target;
    // Frame-wide V4 resources: the light block, the output pass's uniforms and encode table.
    QRhiBuffer *lightsUbuf = nullptr, *outUbuf = nullptr;
    QRhiTexture *lut = nullptr;
    bool lutUploaded = false;
    // Image-based lighting (R4E): the current environment's atlas (one at a
    // time, replaced when the scene's environment changes) and the DFG table.
    QRhiTexture *envTex = nullptr, *dfgTex = nullptr;
    quint64 envKey = 0;
    // The environments of PBR materials with their own ENVIRONMENT image
    // (R4M§2.1), by PrefilteredEnvironment::key: the atlas and a copy of the
    // frame's lights block carrying this environment's bands and SH, bound by
    // the draws of those materials in place of the scene's. Made with the
    // first draw that needs one, released when unused for MaterialEnvKeep frames.
    struct MaterialEnv {
        QRhiTexture *tex = nullptr;
        QRhiBuffer *lights = nullptr;
        quint64 frame = 0; // the last frame that drew with it
    };
    static constexpr quint64 MaterialEnvKeep = 300;
    QHash<quint64, MaterialEnv> materialEnvs;
    quint64 materialEnvFrame = 0;
    void releaseMaterialEnvs()
    {
        for (const MaterialEnv &e : std::as_const(materialEnvs)) {
            delete e.tex;
            delete e.lights;
        }
        materialEnvs.clear();
    }
    // The environment as the frame's background (R4E§1, ENVIRONMENT_MAP*RENDER;
    // shaders/envbg.*): loaded and created when a scene first draws it. The
    // bindings reference the atlas they were made for.
    QShader envBgVs, envBgFs;
    QRhiBuffer *envBgUbuf = nullptr;
    QRhiShaderResourceBindings *envBgSrb = nullptr;
    QRhiTexture *envBgSrbTex = nullptr;
    // The post effects (PostPass.h) and their geometry pre-pass (README §3
    // step 3), both created when a scene first enables an effect.
    PostChain post;
    struct PrePass {
        QSize size;
        QList<QRhiResource *> owned;
        QRhiTexture *normalDepth = nullptr;
        QRhiTexture *material = nullptr; // with SSR (prepass.frag OBC_SSR): roughness, REFLECTIVE
        QRhiTexture *depth = nullptr;    // with SSR: the view depth alone (R32F, the ray march's input)
        QRhiTextureRenderTarget *rt = nullptr;
        QRhiRenderPassDescriptor *rp = nullptr;
        QRhiBuffer *ubuf = nullptr;
        QRhiGraphicsPipeline *pipeline = nullptr;
        QRhiShaderResourceBindings *srb = nullptr;
        QRhiBuffer *srbRing = nullptr; // the ring the bindings reference
        // The SSAO layer of semi-transparent surfaces (R4P§1.1, prepass_ao.frag).
        QRhiTexture *normalDepthT = nullptr, *alphaT = nullptr;
        QRhiTextureRenderTarget *rtT = nullptr;
        QRhiRenderPassDescriptor *rpT = nullptr;
        QRhiGraphicsPipeline *pipelineT = nullptr;
        QRhiShaderResourceBindings *srbT = nullptr;
        QRhiBuffer *srbTRing = nullptr;
        void release()
        {
            delete srb;
            srb = nullptr;
            srbRing = nullptr;
            delete srbT;
            srbT = nullptr;
            srbTRing = nullptr;
            normalDepthT = alphaT = nullptr;
            rtT = nullptr;
            rpT = nullptr;
            pipelineT = nullptr;
            for (auto it = owned.rbegin(); it != owned.rend(); ++it)
                delete *it;
            owned.clear();
            normalDepth = material = depth = nullptr;
            rt = nullptr;
            rp = nullptr;
            ubuf = nullptr;
            pipeline = nullptr;
            size = {};
        }
    } pre;
    // Shadow maps (R4H§4.3): the depth atlas, its pass and pipelines (by
    // polygon offset), made when a scene first casts a shadow.
    QShader shadowVs, shadowFs, maskFs;
    QShader fsExt; // scene.frag with OBC_EXTENDED: Texture Slot layers, shadow maps (loaded on first use)
    // scene.vert / scene.frag with OBC_MULTITEXTURE: a classic texture-unit chain (MTX§4, §5);
    // the vertex stage also for the shader-plugin stages (their template reads those units).
    QShader vsMt, fsMt;
    // Sharp text (TV§7.1, SharpText.h): the OBC_SHARP variants of scene.vert / scene.frag (loaded
    // with the first Sharp item), the curve store's texture — one RGBA32F texture, SharpGlyphs::Width
    // texels wide, of which only the rows added since the last frame are uploaded — the quads'
    // vertex buffers by content and one index buffer for every text (0 1 2, 2 1 3 per quad).
    QShader vsSharp, fsSharp, fsSharpExt;
    bool sharpTried = false, sharpOk = false;
    QRhiTexture *sharpTex = nullptr;
    int sharpRows = 0;           // the texture's height
    qsizetype sharpTexels = 0;   // texels of the store it holds
    QRhiShaderResourceBindings *layoutSrbSharp = nullptr, *layoutSrbSharpExt = nullptr;
    QRhiBuffer *sharpIbuf = nullptr;
    quint32 sharpIbufQuads = 0;
    struct SharpGpu {
        QRhiBuffer *vbuf = nullptr;
        quint32 quads = 0;
        quint64 used = 0;
    };
    QHash<quint64, SharpGpu> sharpMeshes; // by content
    // Particle sets of plugins (SDK ABI 1.22, SKA§34.1; DrawItem::particles): the scene_particle vertex
    // variants (loaded with the first particle item), the unit quad (4 corners, 6 indices) and per node an
    // instance buffer (64 bytes a particle) that only grows, written once per frame when the set or its
    // sort order changed.
    QShader vsParticle, vsParticleMt;
    bool particleTried = false, particleOk = false;
    QRhiBuffer *particleQuad = nullptr, *particleQuadIndex = nullptr;
    struct ParticleGpu {
        QRhiBuffer *buf = nullptr;
        // What each frame slot of the dynamic buffer holds (a full update writes the current slot only).
        struct Slot {
            const void *set = nullptr;
            quint64 revision = ~0ull;
            std::array<double, 4> depthRow{};
        };
        std::array<Slot, 4> frameSlots{};
        quint64 used = 0;
        std::vector<float> depth;
        std::vector<quint16> keys;
        std::vector<quint32> order, swap;
    };
    QHash<const void *, ParticleGpu> particleBuffers; // by owner node
    quint64 particleUploads = 0;
    quint64 sharpCurveUploads = 0, sharpCurveBytes = 0, sharpMeshUploads = 0;
    QRhiShaderResourceBindings *layoutSrbExt = nullptr; // its layout (bindings 14 … 17 too)
    QRhiBuffer *shadowUbuf = nullptr; // the Shadows block (made with the extended layout)
    bool shadowUbufLive = true;       // it holds a frame's maps (else zeros: no shadows)
    struct ShadowPass {
        QSize size;
        QList<QRhiResource *> owned;
        QRhiTexture *depth = nullptr;
        // Translucent casters (R4H§4.3a): rgb the transmittance (× (1 − α) per caster),
        // a the nearest translucent caster's normalized linear depth.
        QRhiTexture *trans = nullptr;
        QRhiTextureRenderTarget *rt = nullptr;
        QRhiRenderPassDescriptor *rp = nullptr;
        QRhiBuffer *ubuf = nullptr; // one ShadowMap block per map
        QRhiShaderResourceBindings *layout = nullptr;
        QHash<QPair<float, int>, QRhiGraphicsPipeline *> pipelines; // (factor, units · 2 + translucent)
        QHash<QPair<QRhiTexture *, QRhiSampler *>, QRhiShaderResourceBindings *> srbs;
        QRhiBuffer *srbRing = nullptr;
        void dropSrbs()
        {
            for (QRhiShaderResourceBindings *b : srbs)
                delete b;
            srbs.clear();
        }
        void release()
        {
            dropSrbs();
            for (QRhiGraphicsPipeline *p : pipelines)
                delete p;
            pipelines.clear();
            for (auto it = owned.rbegin(); it != owned.rend(); ++it)
                delete *it;
            owned.clear();
            depth = nullptr;
            trans = nullptr;
            rt = nullptr;
            rp = nullptr;
            ubuf = nullptr;
            layout = nullptr;
            srbRing = nullptr;
            size = {};
        }
    } shadow;
    // Masking (R4H§9): the per-pixel weights pass, made when a scene first masks.
    struct MaskPass {
        QSize size;
        QList<QRhiResource *> owned;
        QRhiTexture *tex = nullptr;
        QRhiTextureRenderTarget *rt = nullptr;
        QRhiRenderPassDescriptor *rp = nullptr;
        QRhiGraphicsPipeline *opaque = nullptr, *transparent = nullptr;
        QRhiShaderResourceBindings *srb = nullptr;
        QRhiBuffer *srbRing = nullptr;
        void release()
        {
            delete srb;
            srb = nullptr;
            srbRing = nullptr;
            for (auto it = owned.rbegin(); it != owned.rend(); ++it)
                delete *it;
            owned.clear();
            tex = nullptr;
            rt = nullptr;
            rp = nullptr;
            opaque = transparent = nullptr;
            size = {};
        }
    } maskPass;
    QRhiTexture *boundShadow = nullptr; // the atlas the draw bindings reference (null: white)
    QRhiTexture *boundAo = nullptr; // the AO texture the draw bindings reference (null: white)
    QRhiTexture *boundSsr = nullptr; // the SSR reflection the draw bindings reference (null: white)
    bool usesHistory = false;        // the last frame read the previous one (SSR)
    bool rtCapable = false;          // the device has ray tracing (RtDevice.h): reflections may be ray traced
    void createFrameResources()
    {
        lightsUbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(V4LightUniforms));
        lightsUbuf->create();
        outUbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(OutputUniforms));
        outUbuf->create();
        lut = rhi->newTexture(QRhiTexture::RGBA8, QSize(256, 256));
        lut->create();
        lutUploaded = false;
    }

    struct GpuSkin {
        QRhiBuffer *base = nullptr, *influences = nullptr, *bones = nullptr, *params = nullptr;
        QRhiBuffer *out = nullptr; // the mesh's vbuf (not owned)
        QRhiShaderResourceBindings *srb = nullptr;
        quint32 vertices = 0, boneCapacity = 0;
        std::shared_ptr<const SkinPose> pose; // what `out` holds
        void release()
        {
            delete srb;
            delete base;
            delete influences;
            delete bones;
            delete params;
            srb = nullptr;
            base = influences = bones = params = nullptr;
        }
    };
    struct GpuMesh {
        QRhiBuffer *vbuf = nullptr, *tri = nullptr, *lines = nullptr;
        quint32 triCount = 0, lineCount = 0;
        bool triFilled = false, linesFilled = false; // index data uploaded for the current content
        QList<MeshPrimitive> triFrom; // the primitives the triangle indices were made from (kept: shared data)
        quint64 used = 0;
        const void *owner = nullptr; // the node that made it
        bool shared = false;          // drawn for another node too
        GpuSkin *skin = nullptr; // a skinned mesh deformed on the card: vbuf is the compute pass's output
        void release()
        {
            delete vbuf;
            delete tri;
            delete lines;
            vbuf = tri = lines = nullptr;
            if (skin)
                skin->release();
            delete skin;
            skin = nullptr;
        }
    };
    QHash<quint64, GpuMesh> gpuMeshes; // by content
    // Skinning on the card (specs/render/gpu-skinning.md).
    QShader skinCs;
    QRhiComputePipeline *skinPipeline = nullptr;
    bool skinChecked = false, skinOnGpu = false;
    QList<GpuSkin *> pendingSkins;          // deformed by this frame's compute pass
    QRhiResourceUpdateBatch *skinUpdates = nullptr; // their uploads
    static QByteArray packVertices(const Mesh &mesh)
    {
        QByteArray data(mesh.vertices.size() * qsizetype(VertexStride), Qt::Uninitialized);
        float *f = reinterpret_cast<float *>(data.data());
        const bool tangents = mesh.tangents.size() == mesh.vertices.size();
        for (qsizetype i = 0; i < mesh.vertices.size(); ++i) {
            const MeshVertex &v = mesh.vertices[i];
            const std::array<float, 3> t = tangents ? mesh.tangents[i] : std::array<float, 3>{0, 0, 0};
            const float vals[15] = {v.px, v.py, v.pz, v.nx, v.ny, v.nz, v.u, v.v, v.r, v.g, v.b, v.a, t[0], t[1], t[2]};
            std::memcpy(f, vals, sizeof(vals));
            f += 15;
        }
        return data;
    }
    bool skinsOnGpu()
    {
        if (!skinChecked) {
            skinChecked = true;
            // OBC_SKIN=cpu: deform on the CPU as a renderer without compute shaders does (tests).
            skinOnGpu = rhi->isFeatureSupported(QRhi::Compute) && qgetenv("OBC_SKIN") != "cpu";
            if (skinOnGpu) {
                skinCs = loadShader(QStringLiteral("skin.comp"));
                skinOnGpu = skinCs.isValid();
            }
        }
        return skinOnGpu;
    }
    // The buffers of a skinned item: made once per node and mesh, the bone matrices
    // uploaded and the deformed vertices computed again only when the pose is another one.
    GpuMesh *skinnedGpuMesh(const DrawItem &item)
    {
        const Mesh &mesh = *item.mesh;
        const quint32 vertices = quint32(mesh.vertices.size());
        const quint32 bones = quint32(item.skin->matrices.size() / 16);
        if (vertices == 0 || bones == 0 || mesh.skinBones.size() != mesh.vertices.size() || mesh.skinWeights.size() != mesh.vertices.size())
            return nullptr;
        const quint64 key = ((mesh.contentKey() ^ quint64(quintptr(item.owner))) * 0x9E3779B97F4A7C15ull) | (quint64(1) << 63);
        auto it = gpuMeshes.find(key);
        if (!skinUpdates)
            skinUpdates = rhi->nextResourceUpdateBatch();
        if (it == gpuMeshes.end()) {
            GpuMesh fresh;
            auto skin = std::make_unique<GpuSkin>();
            const quint32 bytes = vertices * VertexStride;
            fresh.vbuf = rhi->newBuffer(QRhiBuffer::Static, QRhiBuffer::VertexBuffer | QRhiBuffer::StorageBuffer, bytes);
            skin->base = rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::StorageBuffer, bytes);
            skin->influences = rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::StorageBuffer, vertices * 32);
            skin->params = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16);
            if (!fresh.vbuf->create() || !skin->base->create() || !skin->influences->create() || !skin->params->create()) {
                skin->release();
                delete fresh.vbuf;
                return nullptr;
            }
            skinUpdates->uploadStaticBuffer(skin->base, packVertices(mesh));
            QByteArray inf(qsizetype(vertices) * 32, Qt::Uninitialized);
            for (quint32 i = 0; i < vertices; ++i) {
                std::memcpy(inf.data() + qsizetype(i) * 32, mesh.skinBones[i].data(), 16);
                std::memcpy(inf.data() + qsizetype(i) * 32 + 16, mesh.skinWeights[i].data(), 16);
            }
            skinUpdates->uploadStaticBuffer(skin->influences, std::move(inf));
            skin->vertices = vertices;
            skin->out = fresh.vbuf;
            fresh.skin = skin.release();
            fresh.owner = item.owner;
            it = gpuMeshes.insert(key, fresh);
        }
        GpuSkin &skin = *it->skin;
        if (skin.pose != item.skin) {
            if (!skin.bones || skin.boneCapacity < bones) {
                delete skin.bones;
                delete skin.srb;
                skin.srb = nullptr;
                skin.boneCapacity = std::max(bones, 16u);
                skin.bones = rhi->newBuffer(QRhiBuffer::Static, QRhiBuffer::StorageBuffer, skin.boneCapacity * 64);
                if (!skin.bones->create())
                    return nullptr;
            }
            if (!skin.srb) {
                const auto stage = QRhiShaderResourceBinding::ComputeStage;
                skin.srb = rhi->newShaderResourceBindings();
                skin.srb->setBindings({QRhiShaderResourceBinding::bufferLoad(0, stage, skin.base),
                                       QRhiShaderResourceBinding::bufferLoad(1, stage, skin.influences),
                                       QRhiShaderResourceBinding::bufferLoad(2, stage, skin.bones),
                                       QRhiShaderResourceBinding::bufferStore(3, stage, skin.out),
                                       QRhiShaderResourceBinding::uniformBuffer(4, stage, skin.params)});
                if (!skin.srb->create())
                    return nullptr;
            }
            if (!skinPipeline) {
                skinPipeline = rhi->newComputePipeline();
                skinPipeline->setShaderStage({QRhiShaderStage::Compute, skinCs});
                skinPipeline->setShaderResourceBindings(skin.srb);
                if (!skinPipeline->create()) {
                    delete skinPipeline;
                    skinPipeline = nullptr;
                    skinOnGpu = false; // every skin on the CPU from now on
                    qWarning("obcrender: the skinning compute pipeline cannot be made: skinned meshes are deformed on the CPU");
                    return nullptr;
                }
                qInfo("obcrender: skinned meshes are deformed on the graphics card");
            }
            skinUpdates->uploadStaticBuffer(skin.bones, 0, bones * 64, item.skin->matrices.constData());
            const quint32 params[4] = {vertices, bones, 0, 0};
            skinUpdates->updateDynamicBuffer(skin.params, 0, 16, params);
            skin.pose = item.skin;
            pendingSkins.append(&skin);
        }
        it->used = frame;
        return &*it;
    }
    // The compute pass of this frame's new poses; before any pass that draws them.
    void recordSkins(QRhiCommandBuffer *cb)
    {
        if (pendingSkins.isEmpty()) {
            if (skinUpdates) {
                cb->resourceUpdate(skinUpdates);
                skinUpdates = nullptr;
            }
            return;
        }
        cb->beginComputePass(skinUpdates);
        skinUpdates = nullptr;
        cb->setComputePipeline(skinPipeline);
        for (GpuSkin *skin : std::as_const(pendingSkins)) {
            cb->setShaderResources(skin->srb);
            cb->dispatch(int((skin->vertices + 63) / 64), 1, 1);
        }
        cb->endComputePass();
        pendingSkins.clear();
    }
    struct MeshKey {
        std::shared_ptr<const Mesh> mesh; // keeps the pointer key alive
        quint64 key = 0;
        quint64 used = 0;
    };
    QHash<const Mesh *, MeshKey> meshKeys;    // mesh object → content
    QHash<const void *, quint64> ownerKeys;   // a node's last content

    GpuMesh &gpuMesh(const DrawItem &item, QRhiResourceUpdateBatch *updates)
    {
        if (item.skin && skinsOnGpu())
            if (GpuMesh *skinned = skinnedGpuMesh(item))
                return *skinned;
        // A skinned mesh that is not deformed on the card: its CPU copy, as any other mesh.
        const std::shared_ptr<const Mesh> drawn = item.skin ? item.skin->deformed() : item.mesh;
        const Mesh &mesh = *drawn;
        MeshKey &mk = meshKeys[&mesh];
        if (!mk.mesh) {
            mk.mesh = drawn;
            mk.key = mesh.contentKey();
        }
        mk.used = frame;
        auto it = gpuMeshes.find(mk.key);
        if (it == gpuMeshes.end()) {
            GpuMesh fresh;
            // The node's previous content, if no one else draws it: its buffers are reused.
            if (item.owner) {
                const quint64 prev = ownerKeys.value(item.owner, 0);
                auto old = prev && prev != mk.key ? gpuMeshes.find(prev) : gpuMeshes.end();
                if (old != gpuMeshes.end() && !old->shared && old->owner == item.owner && old->used != frame) {
                    fresh = *old;
                    gpuMeshes.erase(old);
                    // Triangle indices depend on the primitives only: a skinned or
                    // otherwise vertex-animated mesh shares them with its base, and
                    // keeps its index buffer. (Edge indices also look at positions.)
                    fresh.triFilled = fresh.triFilled && fresh.triFrom.constData() == mesh.primitives.constData()
                                      && fresh.triFrom.size() == mesh.primitives.size();
                    fresh.linesFilled = false;
                }
            }
            QByteArray data = packVertices(mesh);
            const quint32 size = quint32(qMax<qsizetype>(data.size(), 4));
            if (fresh.vbuf && fresh.vbuf->size() != size) {
                delete fresh.vbuf;
                fresh.vbuf = nullptr;
            }
            if (!fresh.vbuf) {
                fresh.vbuf = rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, size);
                fresh.vbuf->create();
            }
            updates->uploadStaticBuffer(fresh.vbuf, std::move(data)); // moved: no second copy of the vertices
            fresh.owner = item.owner;
            fresh.shared = false;
            it = gpuMeshes.insert(mk.key, fresh);
        } else if (item.owner && it->owner != item.owner) {
            it->shared = true;
        }
        if (item.owner)
            ownerKeys.insert(item.owner, mk.key);
        it->used = frame;
        return *it;
    }

    struct TexEntry {
        QRhiTexture *tex = nullptr;
        quint64 used = 0;
    };
    QHash<qint64, TexEntry> textures; // by QImage cache key × 2 + mip flag
    QHash<qint64, TexEntry> placeholders; // 1 × 1 average colour, by QImage cache key
    // Glyph atlas pages of texture text (TE§3.3, TextureStream): one texture per page, kept
    // while the page grows; only the changed cells are uploaded.
    struct StreamEntry {
        QRhiTexture *tex = nullptr;
        quint64 revision = 0;
        quint64 used = 0;
    };
    QHash<quint64, StreamEntry> streams;
    quint64 streamUploads = 0, streamBytes = 0; // uploads of atlas pages so far and their bytes
    // Texture Slot atlases (PTS§5), by layer content; the same QImages every
    // frame, so `textures` keeps their GPU copies.
    QHash<QByteArray, TextureSlotImages> slotImages;
    const TextureSlotImages &textureSlotImages(const QList<TextureLayer> &layers)
    {
        QByteArray key;
        for (const TextureLayer &l : layers) {
            const qint64 ck = l.image.cacheKey();
            key.append(reinterpret_cast<const char *>(&ck), sizeof ck);
            const double v[] = {double(l.target), double(l.blendColor), double(l.blendAlpha), l.factor, double(l.srgb), double(l.premultiply),
                                double(l.texGen), double(l.wrapU), double(l.wrapV), double(l.magLinear), double(l.minLinear),
                                double(l.swizzle[0]), double(l.swizzle[1]), double(l.swizzle[2]), double(l.swizzle[3]),
                                l.affine[0], l.affine[1], l.affine[2], l.affine[3], l.affine[4], l.affine[5]};
            key.append(reinterpret_cast<const char *>(v), sizeof v);
        }
        auto it = slotImages.find(key);
        if (it == slotImages.end()) {
            if (slotImages.size() > 256)
                slotImages.clear();
            it = slotImages.insert(key, buildTextureSlotImages(layers));
        }
        return *it;
    }
    int pendingUploads = 0;
    QHash<int, QRhiSampler *> samplers;
    // Uniforms of every draw item in one dynamic buffer, bound with dynamic
    // offsets; one resource binding set per texture combination (not per item).
    QRhiBuffer *ring = nullptr, *idRing = nullptr;
    quint32 ringCapacity = 0; // items
    QByteArray ringData, idRingData;
    // Shader-plugin stages (SKA§10.2): their uniform rows in a second ring (slot 0
    // stays zero for items without a stage), and one fragment shader per stage class.
    QRhiBuffer *stageRing = nullptr;
    quint32 stageCapacity = 0; // slots
    QByteArray stageData;
    QHash<int, QShader> stageShaders; // stage id → composed fragment shader (invalid: unavailable)
    QByteArray stageTemplate;
    const QShader &stageShader(int id)
    {
        auto it = stageShaders.find(id);
        if (it != stageShaders.end())
            return *it;
        QShader s;
        if (const pluginhost::ClassRecord *c = pluginHost().stageClass(id)) {
            if (stageTemplate.isEmpty()) {
                QFile f(QStringLiteral(":/obcrender/template/shaders/scene.frag"));
                if (f.open(QIODevice::ReadOnly))
                    stageTemplate = f.readAll();
            }
            QString e;
            s = pluginhost::StageComposer::shaderFor(*c, stageTemplate, &e);
            if (!s.isValid())
                qWarning("obcrender: %s", qPrintable(e));
        }
        return *stageShaders.insert(id, s);
    }
    struct SrbKey {
        QRhiBuffer *ubuf;
        QRhiBuffer *lights; // the lights block and the environment atlas: the frame's, or a material's own (R4M§2.1)
        QRhiTexture *env;
        QRhiTexture *tex, *mask;
        QRhiSampler *sampler, *maskSampler;
        std::array<QRhiTexture *, V4SlotCount> mapTex; // the further V4 slots (`slots` is a Qt keyword)
        std::array<QRhiSampler *, V4SlotCount> mapSmp;
        std::array<QRhiTexture *, LayerBindings> layerTex; // Texture Slot layers (R4H§10)
        std::array<QRhiSampler *, LayerBindings> layerSmp;
        bool ext = false; // the OBC_EXTENDED layout (bindings 14 … 16)
        bool sharp = false; // the OBC_SHARP layout (binding 19)
        bool operator==(const SrbKey &o) const = default;
    };
    friend size_t qHash(const SrbKey &k, size_t seed = 0)
    {
        size_t h = qHashMulti(seed, k.ubuf, k.lights, k.env, k.tex, k.mask, k.sampler, k.maskSampler, k.ext, k.sharp);
        for (int i = 0; i < V4SlotCount; ++i)
            h = qHashMulti(h, k.mapTex[size_t(i)], k.mapSmp[size_t(i)]);
        for (int i = 0; i < LayerBindings; ++i)
            h = qHashMulti(h, k.layerTex[size_t(i)], k.layerSmp[size_t(i)]);
        return h;
    }
    QHash<SrbKey, QRhiShaderResourceBindings *> srbs;
    quint64 srbGeneration = 0;
    void dropSrbs()
    {
        for (QRhiShaderResourceBindings *b : srbs)
            delete b;
        srbs.clear();
    }
    QRhiTexture *white = nullptr;
    bool whiteUploaded = false;
    QRhiBuffer *layoutUbuf = nullptr, *layoutStageUbuf = nullptr;
    QRhiShaderResourceBindings *layoutSrb = nullptr;

    QRhiSampler *sampler(QRhiSampler::Filter f, bool mip, bool clampU, bool clampV)
    {
        const int key = int(f) * 8 + (mip ? 4 : 0) + (clampU ? 2 : 0) + (clampV ? 1 : 0);
        if (QRhiSampler *s = samplers.value(key))
            return s;
        QRhiSampler *s = rhi->newSampler(f, f, mip ? QRhiSampler::Linear : QRhiSampler::None,
                                         clampU ? QRhiSampler::ClampToEdge : QRhiSampler::Repeat,
                                         clampV ? QRhiSampler::ClampToEdge : QRhiSampler::Repeat);
        s->create();
        samplers.insert(key, s);
        return s;
    }

    std::unique_ptr<LivePass> live; // Live channel textures and the DVE pass (LivePass.h)
    // The GFX channels' scenes drawn in this renderer's frames (GfxPass.h): its own, or the
    // root's for a renderer nested in another's frame.
    std::unique_ptr<GfxPass> ownGfx;
    GfxPass *rootGfx = nullptr;
    GfxPass *gfx()
    {
        if (rootGfx)
            return rootGfx;
        if (!ownGfx)
            ownGfx = std::make_unique<GfxPass>(rhi);
        return ownGfx.get();
    }
    LivePass &livePass()
    {
        if (!live) {
            live = std::make_unique<LivePass>(rhi);
            live->setGfx(gfx());
        }
        return *live;
    }
    void releaseAll()
    {
        // The DVE pass's bindings reference the live textures (GFX pictures too) and its own buffers.
        live.reset();
        ownGfx.reset();
        target.release();
        dropSrbs();
        delete ring;
        delete idRing;
        ring = idRing = nullptr;
        ringCapacity = 0;
        delete stageRing;
        stageRing = nullptr;
        stageCapacity = 0;
        for (GpuMesh &m : gpuMeshes)
            m.release();
        gpuMeshes.clear();
        pendingSkins.clear();
        if (skinUpdates)
            skinUpdates->release();
        skinUpdates = nullptr;
        delete skinPipeline;
        skinPipeline = nullptr;
        skinChecked = false;
        meshKeys.clear();
        ownerKeys.clear();
        for (TexEntry &t : textures)
            delete t.tex;
        textures.clear();
        for (TexEntry &t : placeholders)
            delete t.tex;
        placeholders.clear();
        for (StreamEntry &t : streams)
            delete t.tex;
        streams.clear();
        for (SharpGpu &m : sharpMeshes)
            delete m.vbuf;
        sharpMeshes.clear();
        for (ParticleGpu &g : particleBuffers)
            delete g.buf;
        particleBuffers.clear();
        delete particleQuad;
        delete particleQuadIndex;
        particleQuad = particleQuadIndex = nullptr;
        delete sharpIbuf;
        sharpIbuf = nullptr;
        sharpIbufQuads = 0;
        delete sharpTex;
        sharpTex = nullptr;
        sharpRows = 0;
        sharpTexels = 0;
        delete layoutSrbSharp;
        delete layoutSrbSharpExt;
        layoutSrbSharp = layoutSrbSharpExt = nullptr;
        slotImages.clear();
        for (QRhiSampler *s : samplers)
            delete s;
        samplers.clear();
        delete layoutSrb;
        delete layoutSrbExt;
        layoutSrbExt = nullptr;
        delete shadowUbuf;
        shadowUbuf = nullptr;
        shadowUbufLive = true;
        delete layoutUbuf;
        delete layoutStageUbuf;
        delete white;
        layoutSrb = nullptr;
        layoutUbuf = nullptr;
        layoutStageUbuf = nullptr;
        white = nullptr;
        delete lightsUbuf;
        delete outUbuf;
        delete lut;
        lightsUbuf = outUbuf = nullptr;
        lut = nullptr;
        lutUploaded = false;
        delete envBgSrb;
        delete envBgUbuf;
        envBgSrb = nullptr;
        envBgUbuf = nullptr;
        envBgSrbTex = nullptr;
        delete envTex;
        delete dfgTex;
        envTex = dfgTex = nullptr;
        envKey = 0;
        releaseMaterialEnvs();
        pre.release();
        post.release();
        shadow.release();
        maskPass.release();
        boundAo = boundSsr = boundShadow = nullptr;
    }
};

SceneRenderer::SceneRenderer(QRhi *rhi) : d(std::make_unique<Private>())
{
    d->rhi = rhi;
    d->rtCapable = rtReflectionsEnabled(rhi);
    d->vs = loadShader(QStringLiteral("scene.vert"));
    d->vsMt = loadShader(QStringLiteral("scene_mt.vert"));
    d->fsMt = loadShader(QStringLiteral("scene_mt.frag"));
    d->fs = loadShader(QStringLiteral("scene.frag"));
    d->outVs = loadShader(QStringLiteral("output.vert"));
    d->outFs = loadShader(QStringLiteral("output.frag"));
    d->preFs = loadShader(QStringLiteral("prepass.frag"));
    d->preSsrFs = loadShader(QStringLiteral("prepass_ssr.frag"));
    d->preAoFs = loadShader(QStringLiteral("prepass_ao.frag"));
    // The built-in environment and the DFG table are prepared once per process
    // (≈ 0.25 s): start them now on workers so that the first V4 frame does
    // not stall the frame loop (R4F; QUESTIONS.md, implementation notes R2c).
    static std::once_flag warmUp;
    std::call_once(warmUp, [] {
        defaultEnvironment(false); // starts its worker
        QThreadPool::globalInstance()->start([] { dfgLtcTable(); });
    });
}

SceneRenderer::~SceneRenderer() { d->releaseAll(); }

void SceneRenderer::setGfxPass(GfxPass *root)
{
    d->rootGfx = root;
    if (d->live)
        d->live->setGfx(d->gfx());
}

bool SceneRenderer::isValid() const { return d->rhi && d->vs.isValid() && d->vsMt.isValid() && d->fs.isValid() && d->outVs.isValid() && d->outFs.isValid(); }
QRhi *SceneRenderer::rhi() const { return d->rhi; }
QRhiTexture *SceneRenderer::colourTexture() const { return d->target.colour; }
QRhiTexture *SceneRenderer::outputTexture() const { return d->target.v4 ? d->target.output : d->target.colour; }
bool SceneRenderer::targetIsV4() const { return d->target.v4; }
int SceneRenderer::pendingUploads() const { return d->pendingUploads; }
void SceneRenderer::sharpUploads(quint64 *curveUploads, quint64 *curveBytes, quint64 *meshUploads) const
{
    if (curveUploads)
        *curveUploads = d->sharpCurveUploads;
    if (curveBytes)
        *curveBytes = d->sharpCurveBytes;
    if (meshUploads)
        *meshUploads = d->sharpMeshUploads;
}

bool SceneRenderer::usesHistory() const { return d->usesHistory; }
bool SceneRenderer::usesLive() const { return d->live && d->live->usedLive(d->frame); }
int SceneRenderer::settleFrames() const { return d->settleFrames; }
bool SceneRenderer::reflectionsRayTraced() const { return d->post.rayTracedReflections(); }
bool SceneRenderer::rayTracingStats(int *instances, int *meshes, quint64 *bytes) const { return d->post.rayTracedStats(instances, meshes, bytes); }
QSize SceneRenderer::shadowAtlasSize() const { return d->shadow.depth ? d->shadow.size : QSize(); }
bool SceneRenderer::hasMaskTarget() const { return d->maskPass.rt != nullptr; }
QSize SceneRenderer::targetSize() const { return d->target.size; }

// The OffscreenRenderer: its own QRhi (no window) and one SceneRenderer.
struct OffscreenRenderer::Private {
#if OBC_VULKAN
    std::unique_ptr<QVulkanInstance> vulkan;
    std::shared_ptr<void> rtDevice; // the device of ray-traced reflections (RtDevice.h); outlives the QRhi
#endif
    std::unique_ptr<QOffscreenSurface> surface;
    std::unique_ptr<QRhi> rhi;
    QString backend;
    std::unique_ptr<SceneRenderer> scene;
};

OffscreenRenderer::OffscreenRenderer() : d(std::make_unique<Private>()) {}
OffscreenRenderer::~OffscreenRenderer()
{
    d->scene.reset();
    d->rhi.reset();
#if OBC_VULKAN
    d->rtDevice.reset();
#endif
}

QRhi *OffscreenRenderer::rhi() const { return d->rhi.get(); }
SceneRenderer &OffscreenRenderer::sceneRenderer() const { return *d->scene; }
QString OffscreenRenderer::backendName() const { return d->backend; }
bool OffscreenRenderer::rayTracingAvailable() const { return rtReflectionsEnabled(d->rhi.get()); }
QString OffscreenRenderer::deviceName() const
{
    return d->rhi ? QString::fromUtf8(d->rhi->driverInfo().deviceName) : QString();
}

std::unique_ptr<OffscreenRenderer> OffscreenRenderer::create(Backend backend, QString *error, const GlSurfaceFactory &glSurface)
{
    std::unique_ptr<OffscreenRenderer> r(new OffscreenRenderer);
    if (backend == Backend::Auto) {
        const QString env = qEnvironmentVariable("OBC_RHI").toLower();
        if (env == QLatin1String("gl") || env == QLatin1String("opengl"))
            backend = Backend::OpenGL;
        else if (env == QLatin1String("vulkan") || env == QLatin1String("vk"))
            backend = Backend::Vulkan;
        else if (env == QLatin1String("metal"))
            backend = Backend::Metal;
    }
    if (backend == Backend::Vulkan && metalNative())
        backend = Backend::Metal; // macOS: Metal is the native API, Qt has no Vulkan there
    QStringList errors;
#if OBC_VULKAN
    if (backend == Backend::Auto || backend == Backend::Vulkan) {
        r->d->vulkan = std::make_unique<QVulkanInstance>();
        prepareRtInstance(r->d->vulkan.get());
        if (r->d->vulkan->create()) {
            QRhiVulkanInitParams params;
            params.inst = r->d->vulkan.get();
            r->d->rhi.reset(createVulkanRhi(&params, QRhi::EnableTimestamps, &r->d->rtDevice));
            if (r->d->rhi)
                r->d->backend = QStringLiteral("Vulkan");
            else
                errors << QStringLiteral("Vulkan: no QRhi");
        } else {
            errors << QStringLiteral("Vulkan: no instance on this platform");
            r->d->vulkan.reset();
        }
    }
#endif
    if (metalNative() && (backend == Backend::Auto || backend == Backend::Metal)) {
        r->d->rhi.reset(createMetalRhi(QRhi::EnableTimestamps));
        if (r->d->rhi)
            r->d->backend = QStringLiteral("Metal");
        else
            errors << QStringLiteral("Metal: no QRhi");
    }
    if (!r->d->rhi && (backend == Backend::Auto || backend == Backend::OpenGL)) {
        // A core profile: the default (compatibility) context has no float render targets in QRhi.
        QSurfaceFormat core = QSurfaceFormat::defaultFormat();
        core.setVersion(4, 1);
        core.setProfile(QSurfaceFormat::CoreProfile);
        for (const QSurfaceFormat &format : {core, QSurfaceFormat::defaultFormat()}) {
            QOffscreenSurface *surface = glSurface ? glSurface(format) : nullptr;
            if (!surface) {
                r->d->surface.reset(QRhiGles2InitParams::newFallbackSurface(format));
                surface = r->d->surface.get();
            }
            QRhiGles2InitParams params;
            params.format = format;
            params.fallbackSurface = surface;
            r->d->rhi.reset(QRhi::create(QRhi::OpenGLES2, &params, QRhi::EnableTimestamps));
            if (r->d->rhi)
                break;
        }
        if (r->d->rhi)
            r->d->backend = QStringLiteral("OpenGL");
        else
            errors << QStringLiteral("OpenGL: no QRhi");
    }
    if (!r->d->rhi) {
        if (error)
            *error = errors.join(QStringLiteral("; "));
        return nullptr;
    }
    r->d->scene = std::make_unique<SceneRenderer>(r->d->rhi.get());
    if (!r->d->scene->isValid()) {
        if (error)
            *error = QStringLiteral("shaders missing from the resources");
        return nullptr;
    }
    return r;
}

bool SceneRenderer::record(QRhiCommandBuffer *cb, const EvaluatedScene &scene, const RenderOptions &options,
                           QRhiReadbackResult *colourRead, QRhiReadbackResult *idRead, QString *error,
                           QRhiResourceUpdateBatch *extraUpdates)
{
    QRhi *rhi = d->rhi;
    auto fail = [&](const QString &e) {
        if (error)
            *error = e;
        if (extraUpdates)
            extraUpdates->release();
        return false;
    };
    const bool v4 = scene.engine == RenderEngine::V4;
    const QSize size = options.size;
    ++d->frame;
    // The GFX channels the frame shows, drawn first into their own targets (GfxPass.h, GFX§8.2.5).
    {
        GfxPass *gfx = d->gfx();
        if (!d->rootGfx)
            gfx->beginFrame();
        RenderOptions at = options;
        if (at.timeNs == 0)
            at.timeNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (!gfx->prepare(cb, scene, at, error))
            return fail(error ? *error : QStringLiteral("GFX channels not drawn"));
    }

    QRhiTexture::Format format = QRhiTexture::RGBA8;
    if (v4) {
        if (rhi->isTextureFormatSupported(QRhiTexture::RGBA16F))
            format = QRhiTexture::RGBA16F;
        else if (rhi->isTextureFormatSupported(QRhiTexture::RGBA32F))
            format = QRhiTexture::RGBA32F;
    }
    int samples = options.samples;
    if (samples < 0) {
        // V4: the configuration's full-scene AA (the largest count ≤ 8, R2-20),
        // or GLOBALS*MSAA_SAMPLES with GLOBALS*MSAA (R4H§7; the largest supported ≤ it).
        samples = 1;
        const int want = !v4 ? options.classicSamples : scene.v4.msaaOverride ? std::max(1, scene.v4.msaaSamples) : 8;
        for (int s : rhi->supportedSampleCounts())
            if (s <= want)
                samples = std::max(samples, s);
    }
    if (samples > 1 && !rhi->isFeatureSupported(QRhi::MultisampleRenderBuffer))
        samples = 1;
    bool triangle = v4 && samples > 1 && scene.v4.resolveTriangle && rhi->isFeatureSupported(QRhi::MultisampleTexture);
    if (triangle && !d->resolveFs.isValid())
        d->resolveFs = loadShader(QStringLiteral("resolve.frag"));
    triangle = triangle && d->resolveFs.isValid();

    // A 1 × 1 white texture for untextured items (the bindings always exist);
    // uploaded with the frame's updates below.
    if (!d->white) {
        d->white = rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1));
        d->white->create();
        d->whiteUploaded = false;
    }

    // Advanced render modes (XB§4.2): a V4 frame drawing an item with an ADV_* equation needs the
    // segmented layout (Target::adv); without textures it can resume, they draw as BLEND.
    bool advFrame = false;
    if (v4 && scene.graphics)
        for (const DrawItem &item : scene.items)
            if (rendermode::shaderBlended(item.renderMode) && !item.maskSource) {
                advFrame = true;
                break;
            }
    if (advFrame && (!rhi->isTextureFormatSupported(QRhiTexture::D24S8) || (samples > 1 && !rhi->isFeatureSupported(QRhi::MultisampleTexture)))) {
        static bool warned = false;
        if (!warned)
            qWarning("obcrender: advanced Expert render modes need depth textures (and multisample textures): drawn as BLEND");
        warned = true;
        advFrame = false;
    }

    // The render target (kept while size, format, sampling, the id pass and the layout stay).
    Private::Target &tg = d->target;
    if (!tg.rt || tg.size != size || tg.format != format || tg.samples != samples || tg.v4 != v4 || (options.idPass && !tg.ids)
        || tg.triangle != triangle || tg.adv != advFrame) {
        tg.release();
        tg.size = size;
        tg.format = format;
        tg.samples = samples;
        tg.v4 = v4;
        tg.ids = options.idPass;
        tg.triangle = triangle;
        tg.adv = advFrame;
        auto own = [&tg](auto *r) {
            tg.owned.append(r);
            return r;
        };
        // Colour target (+ MSAA buffer resolved into it) and depth.
        tg.colour = own(rhi->newTexture(format, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        if (!tg.colour->create()) {
            tg.release();
            return fail(QStringLiteral("cannot create the colour target"));
        }
        QRhiRenderBuffer *msaa = nullptr;
        QRhiTexture *msTex = nullptr;
        if (samples > 1 && (triangle || advFrame)) {
            msTex = own(rhi->newTexture(format, size, samples, QRhiTexture::RenderTarget));
            if (!msTex->create()) {
                tg.release();
                return fail(QStringLiteral("cannot create the multisample texture"));
            }
        } else if (samples > 1) {
            msaa = own(rhi->newRenderBuffer(QRhiRenderBuffer::Color, size, samples, {}, format));
            if (!msaa->create()) {
                tg.release();
                return fail(QStringLiteral("cannot create the multisample buffer"));
            }
        }
        QRhiColorAttachment attachment = msTex ? QRhiColorAttachment(msTex) : msaa ? QRhiColorAttachment(msaa) : QRhiColorAttachment(tg.colour);
        if (msaa || (msTex && advFrame))
            attachment.setResolveTexture(tg.colour); // the TRIANGLE resolve, if any, overwrites it at the end
        QRhiTextureRenderTargetDescription desc(attachment);
        if (advFrame) {
            QRhiTexture *depthTex = own(rhi->newTexture(QRhiTexture::D24S8, size, samples, QRhiTexture::RenderTarget));
            if (!depthTex->create()) {
                tg.release();
                return fail(QStringLiteral("cannot create the depth texture"));
            }
            desc.setDepthTexture(depthTex);
        } else {
            QRhiRenderBuffer *depth = own(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, samples));
            depth->create();
            desc.setDepthStencilBuffer(depth);
        }
        tg.rt = own(rhi->newTextureRenderTarget(desc));
        tg.rp = own(tg.rt->newCompatibleRenderPassDescriptor());
        tg.rt->setRenderPassDescriptor(tg.rp);
        if (!tg.rt->create()) {
            tg.release();
            return fail(QStringLiteral("cannot create the render target"));
        }
        if (advFrame) {
            // The resumed main target, and the fill target of the same layout (Target::adv).
            auto keep = [&](const QRhiTextureRenderTargetDescription &dsc, QRhiTextureRenderTarget **rt, QRhiRenderPassDescriptor **rp, bool preserve) {
                *rt = own(rhi->newTextureRenderTarget(
                    dsc, preserve ? QRhiTextureRenderTarget::PreserveColorContents | QRhiTextureRenderTarget::PreserveDepthStencilContents
                                  : QRhiTextureRenderTarget::Flags()));
                *rp = own((*rt)->newCompatibleRenderPassDescriptor());
                (*rt)->setRenderPassDescriptor(*rp);
                return (*rt)->create();
            };
            tg.fillRes = own(rhi->newTexture(format, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
            tg.advDest = own(rhi->newTexture(format, size, 1));
            QRhiTexture *fillMs = samples > 1 ? own(rhi->newTexture(format, size, samples, QRhiTexture::RenderTarget)) : nullptr;
            QRhiTexture *fillDepth = own(rhi->newTexture(QRhiTexture::D24S8, size, samples, QRhiTexture::RenderTarget));
            bool ok = tg.fillRes->create() && tg.advDest->create() && (!fillMs || fillMs->create()) && fillDepth->create();
            QRhiColorAttachment fillAttachment = fillMs ? QRhiColorAttachment(fillMs) : QRhiColorAttachment(tg.fillRes);
            if (fillMs)
                fillAttachment.setResolveTexture(tg.fillRes);
            QRhiTextureRenderTargetDescription fillDesc(fillAttachment);
            fillDesc.setDepthTexture(fillDepth);
            ok = ok && keep(desc, &tg.rtKeep, &tg.rpKeep, true) && keep(fillDesc, &tg.fillRt, &tg.fillRp, false)
              && keep(fillDesc, &tg.fillRtKeep, &tg.fillRpKeep, true);
            if (!ok) {
                tg.release();
                return fail(QStringLiteral("cannot create the targets of the advanced render modes"));
            }
        }
        if (msTex && triangle) {
            // The TRIANGLE resolve: msTex → colour (resolve.frag).
            tg.resolveRt = own(rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(tg.colour))));
            tg.resolveRp = own(tg.resolveRt->newCompatibleRenderPassDescriptor());
            tg.resolveRt->setRenderPassDescriptor(tg.resolveRp);
            tg.resolveUbuf = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16));
            if (!tg.resolveRt->create() || !tg.resolveUbuf->create()) {
                tg.release();
                return fail(QStringLiteral("cannot create the resolve target"));
            }
            QRhiSampler *nearest = d->sampler(QRhiSampler::Nearest, false, true, true);
            tg.resolveSrb = own(rhi->newShaderResourceBindings());
            tg.resolveSrb->setBindings(
                {QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, tg.resolveUbuf),
                 QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, msTex, nearest)});
            tg.resolveSrb->create();
            tg.resolvePipeline = own(rhi->newGraphicsPipeline());
            tg.resolvePipeline->setShaderStages({{QRhiShaderStage::Vertex, d->outVs}, {QRhiShaderStage::Fragment, d->resolveFs}});
            tg.resolvePipeline->setVertexInputLayout({});
            tg.resolvePipeline->setShaderResourceBindings(tg.resolveSrb);
            tg.resolvePipeline->setRenderPassDescriptor(tg.resolveRp);
            if (!tg.resolvePipeline->create()) {
                tg.release();
                return fail(QStringLiteral("cannot create the resolve pipeline"));
            }
        }
        // The V4 output pass (R4T§7): RGBA8 UNORM (the encoding is the explicit 2.2 power).
        if (v4) {
            tg.output = own(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
            if (!tg.output->create()) {
                tg.release();
                return fail(QStringLiteral("cannot create the output target"));
            }
            tg.outRt = own(rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(tg.output))));
            tg.outRp = own(tg.outRt->newCompatibleRenderPassDescriptor());
            tg.outRt->setRenderPassDescriptor(tg.outRp);
            if (!tg.outRt->create()) {
                tg.release();
                return fail(QStringLiteral("cannot create the output render target"));
            }
            // Its pipeline and bindings (they reference the target's textures).
            if (!d->lightsUbuf)
                d->createFrameResources();
            QRhiSampler *nearest = d->sampler(QRhiSampler::Nearest, false, true, true);
            tg.outSrb = own(rhi->newShaderResourceBindings());
            tg.outSrb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, d->outUbuf),
                                    QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, tg.colour, nearest),
                                    QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, d->lut, nearest),
                                    QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, d->white, nearest)});
            tg.outSrb->create();
            tg.outPipeline = own(rhi->newGraphicsPipeline());
            tg.outPipeline->setShaderStages({{QRhiShaderStage::Vertex, d->outVs}, {QRhiShaderStage::Fragment, d->outFs}});
            tg.outPipeline->setVertexInputLayout({});
            tg.outPipeline->setShaderResourceBindings(tg.outSrb);
            tg.outPipeline->setRenderPassDescriptor(tg.outRp);
            if (!tg.outPipeline->create()) {
                tg.release();
                return fail(QStringLiteral("cannot create the output pipeline"));
            }
        }
        // The id pass: RGBA8, no multisampling.
        if (options.idPass) {
            tg.idTex = own(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
            tg.idTex->create();
            QRhiRenderBuffer *idDepth = own(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1));
            idDepth->create();
            QRhiTextureRenderTargetDescription idDesc{QRhiColorAttachment(tg.idTex)};
            idDesc.setDepthStencilBuffer(idDepth);
            tg.idRt = own(rhi->newTextureRenderTarget(idDesc));
            tg.idRp = own(tg.idRt->newCompatibleRenderPassDescriptor());
            tg.idRt->setRenderPassDescriptor(tg.idRp);
            tg.idRt->create();
        }
    }

    // FXAA (R4H§7): its LDR target and pipeline, made when a scene first uses it.
    const bool fxaa = v4 && fxaaActive(scene);
    if (fxaa && !tg.ldr) {
        if (!d->fxaaFs.isValid())
            d->fxaaFs = loadShader(QStringLiteral("fxaa.frag"));
        if (d->fxaaFs.isValid()) {
            auto own = [&tg](auto *r) {
                tg.owned.append(r);
                return r;
            };
            tg.ldr = own(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget));
            tg.ldrRt = own(rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(tg.ldr))));
            tg.ldrRt->setRenderPassDescriptor(tg.outRp);
            tg.fxaaUbuf = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16));
            if (!tg.ldr->create() || !tg.ldrRt->create() || !tg.fxaaUbuf->create())
                return fail(QStringLiteral("cannot create the FXAA target"));
            tg.fxaaSrb = own(rhi->newShaderResourceBindings());
            tg.fxaaSrb->setBindings(
                {QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, tg.fxaaUbuf),
                 QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, tg.ldr,
                                                           d->sampler(QRhiSampler::Linear, false, true, true))});
            tg.fxaaSrb->create();
            tg.fxaaPipeline = own(rhi->newGraphicsPipeline());
            tg.fxaaPipeline->setShaderStages({{QRhiShaderStage::Vertex, d->outVs}, {QRhiShaderStage::Fragment, d->fxaaFs}});
            tg.fxaaPipeline->setVertexInputLayout({});
            tg.fxaaPipeline->setShaderResourceBindings(tg.fxaaSrb);
            tg.fxaaPipeline->setRenderPassDescriptor(tg.outRp);
            if (!tg.fxaaPipeline->create())
                return fail(QStringLiteral("cannot create the FXAA pipeline"));
        }
    }
    const bool fxaaPass = fxaa && tg.fxaaPipeline;
    // TAA (R4H§7): the sub-pixel jitter of the projection, Halton (2, 3).
    QMatrix4x4 clipJitter;
    const bool taa = v4 && taaActive(scene);
    if (taa && scene.v4.jitter) {
        const std::array<double, 2> j = taaJitter(d->taaFrame);
        clipJitter.translate(float(2 * j[0] / size.width()), float(2 * j[1] / size.height()), 0);
    }
    if (taa)
        ++d->taaFrame;

    QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
    if (extraUpdates) {
        updates->merge(extraUpdates);
        extraUpdates->release();
    }

    // The white texture's texel, and the layout bindings every pipeline is created against.
    if (!d->whiteUploaded) {
        QImage w(1, 1, QImage::Format_RGBA8888);
        w.fill(Qt::white);
        updates->uploadTexture(d->white, w);
        d->whiteUploaded = true;
    }
    QRhiSampler *plainSampler = d->sampler(QRhiSampler::Nearest, false, false, false);
    const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
    const auto fragment = QRhiShaderResourceBinding::FragmentStage;
    if (!d->lightsUbuf)
        d->createFrameResources();
    if (!d->lutUploaded) {
        updates->uploadTexture(d->lut, v4EncodeTable());
        d->lutUploaded = true;
    }
    // Image-based lighting (R4E): the DFG table (with the LTC table of area
    // lights, R4L§5.1) once, the environment atlas
    // when the scene's environment changes (the bindings referencing the old
    // one are dropped). Without an environment the white texture stands in.
    const QRhiTexture::Format envFormat = rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) ? QRhiTexture::RGBA16F : QRhiTexture::RGBA32F;
    auto halfToUpload = [&](const QByteArray &half) {
        if (envFormat == QRhiTexture::RGBA16F)
            return half;
        QByteArray f(half.size() * 2, Qt::Uninitialized);
        const auto *h = reinterpret_cast<const qfloat16 *>(half.constData());
        auto *o = reinterpret_cast<float *>(f.data());
        for (qsizetype i = 0; i < half.size() / 2; ++i)
            o[i] = float(h[i]);
        return f;
    };
    if (!d->dfgTex) {
        d->dfgTex = rhi->newTexture(envFormat, QSize(DfgSize, 2 * DfgSize));
        d->dfgTex->create();
        const QByteArray data = halfToUpload(dfgLtcTable());
        updates->uploadTexture(d->dfgTex, QRhiTextureUploadDescription({0, 0, QRhiTextureSubresourceUploadDescription(data)}));
    }
    const PrefilteredEnvironment *env = v4 ? scene.environment.get() : nullptr;
    if (env && env->key != d->envKey) {
        if (d->envTex)
            d->envTex->deleteLater();
        delete d->envBgSrb; // it references the old atlas
        d->envBgSrb = nullptr;
        d->envBgSrbTex = nullptr;
        d->envTex = rhi->newTexture(envFormat, env->atlasSize);
        d->envTex->create();
        const QByteArray data = halfToUpload(env->atlas);
        updates->uploadTexture(d->envTex, QRhiTextureUploadDescription({0, 0, QRhiTextureSubresourceUploadDescription(data)}));
        d->envKey = env->key;
        d->dropSrbs();
    }
    QRhiSampler *envSampler = d->sampler(QRhiSampler::Linear, false, true, true);
    QRhiTexture *envTex = d->envTex ? d->envTex : d->white;
    // The post effects of the frame (PostPass.h, README §3): their resources
    // and the geometry pre-pass exist only once a scene enables one, so a
    // frame without them costs nothing extra. The AO of SSAO (R4P§1) is
    // sampled by the lighting (binding 12; white without).
    // Ray-traced reflections (v4/rt-reflections.md, an OBC extension): the engine asked for, on a capable device.
    d->post.setRayTracedReflections(d->rtCapable && requestedReflections() == ReflectionsEngine::RayTraced);
    const bool post = v4 && d->post.anyEnabled(scene);
    const bool prePass = post && d->post.needsNormals(scene);
    const bool preMaterial = prePass && d->post.needsMaterial(scene);
    d->usesHistory = post && d->post.usesHistory(scene);
    d->settleFrames = !d->usesHistory ? 0 : taa ? TaaSettleFrames : SceneRenderer::SettleFrames;
    if (post && !d->post.prepare(rhi, scene, size, error)) {
        updates->release();
        return false;
    }
    QRhiTexture *aoTex = post ? d->post.lightingTexture(scene) : nullptr;
    QRhiTexture *ssrTex = post ? d->post.reflectionTexture(scene) : nullptr;
    if (aoTex != d->boundAo || ssrTex != d->boundSsr) {
        d->dropSrbs(); // they reference the previous AO / reflection texture
        d->boundAo = aoTex;
        d->boundSsr = ssrTex;
    }
    if (prePass && (d->pre.size != size || !d->pre.pipeline || (d->pre.material != nullptr) != preMaterial)) {
        Private::PrePass &pp = d->pre;
        pp.release();
        pp.size = size;
        auto own = [&pp](auto *r) {
            pp.owned.append(r);
            return r;
        };
        const QRhiTexture::Format preFormat = rhi->isTextureFormatSupported(QRhiTexture::RGBA32F) ? QRhiTexture::RGBA32F : QRhiTexture::RGBA16F;
        pp.normalDepth = own(rhi->newTexture(preFormat, size, 1, QRhiTexture::RenderTarget));
        if (preMaterial) {
            pp.material = own(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget));
            pp.depth = own(rhi->newTexture(rhi->isTextureFormatSupported(QRhiTexture::R32F) ? QRhiTexture::R32F : preFormat, size, 1,
                                           QRhiTexture::RenderTarget));
        }
        QRhiRenderBuffer *preDepth = own(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1));
        const QShader &preShader = preMaterial ? d->preSsrFs : d->preFs;
        if (!preShader.isValid() || !pp.normalDepth->create() || (pp.material && (!pp.material->create() || !pp.depth->create())) || !preDepth->create()) {
            pp.release();
            updates->release();
            if (error)
                *error = QStringLiteral("cannot create the geometry pre-pass");
            return false;
        }
        QRhiTextureRenderTargetDescription preDesc{QRhiColorAttachment(pp.normalDepth)};
        if (pp.material)
            preDesc.setColorAttachments(
                {QRhiColorAttachment(pp.normalDepth), QRhiColorAttachment(pp.material), QRhiColorAttachment(pp.depth)});
        preDesc.setDepthStencilBuffer(preDepth);
        pp.rt = own(rhi->newTextureRenderTarget(preDesc));
        pp.rp = own(pp.rt->newCompatibleRenderPassDescriptor());
        pp.rt->setRenderPassDescriptor(pp.rp);
        pp.rt->create();
        pp.ubuf = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64));
        pp.ubuf->create();
        // A layout of the bindings the pipeline is created against (the draw ring is bound per frame).
        QRhiShaderResourceBindings *layout = own(rhi->newShaderResourceBindings());
        if (!d->layoutUbuf) {
            d->layoutUbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(DrawUniforms));
            d->layoutUbuf->create();
        }
        layout->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, d->layoutUbuf, sizeof(DrawUniforms)),
                             QRhiShaderResourceBinding::uniformBuffer(1, fragment, pp.ubuf)});
        layout->create();
        pp.pipeline = own(rhi->newGraphicsPipeline());
        pp.pipeline->setShaderStages({{QRhiShaderStage::Vertex, d->vs}, {QRhiShaderStage::Fragment, preShader}});
        if (pp.material)
            pp.pipeline->setTargetBlends(
                {QRhiGraphicsPipeline::TargetBlend(), QRhiGraphicsPipeline::TargetBlend(), QRhiGraphicsPipeline::TargetBlend()});
        QRhiVertexInputLayout vertexLayout;
        vertexLayout.setBindings({{VertexStride}});
        vertexLayout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                                    {0, 1, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)},
                                    {0, 2, QRhiVertexInputAttribute::Float2, 6 * sizeof(float)},
                                    {0, 3, QRhiVertexInputAttribute::Float4, 8 * sizeof(float)},
                                    {0, 4, QRhiVertexInputAttribute::Float3, 12 * sizeof(float)}});
        pp.pipeline->setVertexInputLayout(vertexLayout);
        pp.pipeline->setShaderResourceBindings(layout);
        pp.pipeline->setRenderPassDescriptor(pp.rp);
        pp.pipeline->setCullMode(QRhiGraphicsPipeline::None);
        pp.pipeline->setDepthTest(true);
        pp.pipeline->setDepthOp(QRhiGraphicsPipeline::LessOrEqual);
        pp.pipeline->setDepthWrite(true);
        if (!pp.pipeline->create()) {
            pp.release();
            updates->release();
            if (error)
                *error = QStringLiteral("cannot create the pre-pass pipeline");
            return false;
        }
        // The semi-transparent layer (R4P§1.1): its own depth (the nearest such
        // surface), in front of the opaque layer (the shader compares).
        if (d->preAoFs.isValid()) {
            pp.normalDepthT = own(rhi->newTexture(preFormat, size, 1, QRhiTexture::RenderTarget));
            pp.alphaT = own(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget));
            QRhiRenderBuffer *depthT = own(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1));
            if (pp.normalDepthT->create() && pp.alphaT->create() && depthT->create()) {
                QRhiTextureRenderTargetDescription descT;
                descT.setColorAttachments({QRhiColorAttachment(pp.normalDepthT), QRhiColorAttachment(pp.alphaT)});
                descT.setDepthStencilBuffer(depthT);
                pp.rtT = own(rhi->newTextureRenderTarget(descT));
                pp.rpT = own(pp.rtT->newCompatibleRenderPassDescriptor());
                pp.rtT->setRenderPassDescriptor(pp.rpT);
                pp.rtT->create();
                QRhiShaderResourceBindings *layoutT = own(rhi->newShaderResourceBindings());
                layoutT->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, d->layoutUbuf, sizeof(DrawUniforms)),
                                      QRhiShaderResourceBinding::uniformBuffer(1, fragment, pp.ubuf),
                                      QRhiShaderResourceBinding::sampledTexture(2, fragment, pp.normalDepth,
                                                                                d->sampler(QRhiSampler::Nearest, false, true, true))});
                layoutT->create();
                pp.pipelineT = own(rhi->newGraphicsPipeline());
                pp.pipelineT->setShaderStages({{QRhiShaderStage::Vertex, d->vs}, {QRhiShaderStage::Fragment, d->preAoFs}});
                pp.pipelineT->setTargetBlends({QRhiGraphicsPipeline::TargetBlend(), QRhiGraphicsPipeline::TargetBlend()});
                pp.pipelineT->setVertexInputLayout(vertexLayout);
                pp.pipelineT->setShaderResourceBindings(layoutT);
                pp.pipelineT->setRenderPassDescriptor(pp.rpT);
                pp.pipelineT->setCullMode(QRhiGraphicsPipeline::None);
                pp.pipelineT->setDepthTest(true);
                pp.pipelineT->setDepthOp(QRhiGraphicsPipeline::LessOrEqual);
                pp.pipelineT->setDepthWrite(true);
                if (!pp.pipelineT->create())
                    pp.pipelineT = nullptr; // the layer is optional: no AO on semi-transparent surfaces
            }
        }
    }
    // The bindings of a draw: 0 Draw block, 1 colour texture, 2 stage texture, 3 stage
    // block, 4 V4 lights, 5 … 9 the further V4 slots, 10 the environment atlas,
    // 11 the DFG / LTC table, 12 the SSAO, 13 the SSR reflection, 14 / 15 the
    // Texture Slot layers, 16 the shadow atlas (scene.frag).
    QRhiTexture *shadowTex = nullptr; // set below once the frame's shadow maps are known
    QRhiTexture *shadowTransTex = nullptr; // its translucent layer (R4H§4.3a)
    auto drawBindings = [&](QRhiBuffer *ubuf, QRhiBuffer *stageUbuf, QRhiBuffer *lightsUbuf, QRhiTexture *envAtlas, QRhiTexture *t, QRhiSampler *s,
                            QRhiTexture *m, QRhiSampler *ms,
                            const std::array<QRhiTexture *, V4SlotCount> &mapTex, const std::array<QRhiSampler *, V4SlotCount> &mapSmp,
                            const std::array<QRhiTexture *, LayerBindings> &layerTex,
                            const std::array<QRhiSampler *, LayerBindings> &layerSmp, bool ext, bool sharp, QRhiTexture *sharpCurves) {
        QVarLengthArray<QRhiShaderResourceBinding, 18> b;
        b.append(QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, ubuf, sizeof(DrawUniforms)));
        b.append(QRhiShaderResourceBinding::sampledTexture(1, fragment, t, s));
        b.append(QRhiShaderResourceBinding::sampledTexture(2, fragment, m, ms));
        b.append(QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(3, fragment, stageUbuf, StageBlockSize));
        b.append(QRhiShaderResourceBinding::uniformBuffer(4, fragment, lightsUbuf));
        for (int i = 0; i < V4SlotCount; ++i)
            b.append(QRhiShaderResourceBinding::sampledTexture(5 + i, fragment, mapTex[size_t(i)], mapSmp[size_t(i)]));
        b.append(QRhiShaderResourceBinding::sampledTexture(EnvBinding, fragment, envAtlas, envSampler));
        b.append(QRhiShaderResourceBinding::sampledTexture(DfgBinding, fragment, d->dfgTex, envSampler));
        b.append(QRhiShaderResourceBinding::sampledTexture(SsaoBinding, fragment, aoTex ? aoTex : d->white, envSampler));
        b.append(QRhiShaderResourceBinding::sampledTexture(SsrBinding, fragment, ssrTex ? ssrTex : d->white, envSampler));
        if (ext) {
            for (int i = 0; i < LayerBindings; ++i)
                b.append(QRhiShaderResourceBinding::sampledTexture(LayerBinding + i, fragment, layerTex[size_t(i)], layerSmp[size_t(i)]));
            b.append(QRhiShaderResourceBinding::sampledTexture(ShadowBinding, fragment, shadowTex ? shadowTex : d->white,
                                                               d->sampler(QRhiSampler::Nearest, false, true, true)));
            b.append(QRhiShaderResourceBinding::uniformBuffer(ShadowBlockBinding, fragment, d->shadowUbuf));
            b.append(QRhiShaderResourceBinding::sampledTexture(ShadowTransBinding, fragment, shadowTransTex ? shadowTransTex : d->white,
                                                               d->sampler(QRhiSampler::Nearest, false, true, true)));
        }
        if (sharp) // the curve store of Sharp text (TV§7.1)
            b.append(QRhiShaderResourceBinding::sampledTexture(SharpBinding, fragment, sharpCurves ? sharpCurves : d->white,
                                                               d->sampler(QRhiSampler::Nearest, false, true, true)));
        return b;
    };
    std::array<QRhiTexture *, V4SlotCount> whiteSlots;
    std::array<QRhiSampler *, V4SlotCount> plainSlots;
    whiteSlots.fill(d->white);
    plainSlots.fill(plainSampler);
    std::array<QRhiTexture *, LayerBindings> whiteLayers;
    std::array<QRhiSampler *, LayerBindings> plainLayers;
    whiteLayers.fill(d->white);
    plainLayers.fill(plainSampler);
    if (!d->layoutSrb) {
        if (!d->layoutUbuf) { // the pre-pass above may have made it (a renderer whose first frame has a post effect)
            d->layoutUbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(DrawUniforms));
            d->layoutUbuf->create();
        }
        d->layoutStageUbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, StageBlockSize);
        d->layoutStageUbuf->create();
        d->layoutSrb = rhi->newShaderResourceBindings();
        const auto b = drawBindings(d->layoutUbuf, d->layoutStageUbuf, d->lightsUbuf, envTex, d->white, plainSampler, d->white, plainSampler, whiteSlots, plainSlots,
                                    whiteLayers, plainLayers, false, false, nullptr);
        d->layoutSrb->setBindings(b.begin(), b.end());
        d->layoutSrb->create();
    }
    // The extended layout, made with the first item or frame that needs it.
    auto extLayout = [&]() -> bool {
        if (!d->fsExt.isValid())
            d->fsExt = loadShader(QStringLiteral("scene_ext.frag"));
        if (!d->fsExt.isValid())
            return false;
        if (!d->shadowUbuf) {
            d->shadowUbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(ShadowUniforms));
            d->shadowUbuf->create();
            const ShadowUniforms zero{};
            updates->updateDynamicBuffer(d->shadowUbuf, 0, sizeof zero, &zero);
            d->shadowUbufLive = false;
        }
        if (!d->layoutSrbExt) {
            d->layoutSrbExt = rhi->newShaderResourceBindings();
            const auto b = drawBindings(d->layoutUbuf, d->layoutStageUbuf, d->lightsUbuf, envTex, d->white, plainSampler, d->white, plainSampler, whiteSlots, plainSlots,
                                        whiteLayers, plainLayers, true, false, nullptr);
            d->layoutSrbExt->setBindings(b.begin(), b.end());
            d->layoutSrbExt->create();
        }
        return true;
    };
    // Sharp text (TV§7.1): the shaders, the curve texture and the index buffer, made with the
    // first frame that has such an item; `sharpFrame` false: the frame's Sharp items are drawn
    // from their triangles (no float textures, or a shader that did not load).
    bool sharpFrame = false;
    {
        quint32 maxQuads = 0;
        for (const DrawItem &item : scene.items)
            if (item.sharp)
                maxQuads = std::max(maxQuads, quint32(item.sharp->quadCount()));
        if (maxQuads > 0) {
            if (!d->sharpTried) {
                d->sharpTried = true;
                d->vsSharp = loadShader(QStringLiteral("scene_sharp.vert"));
                d->fsSharp = loadShader(QStringLiteral("scene_sharp.frag"));
                d->fsSharpExt = loadShader(QStringLiteral("scene_sharp_ext.frag"));
                d->sharpOk = d->vsSharp.isValid() && d->fsSharp.isValid() && d->fsSharpExt.isValid() && rhi->isTextureFormatSupported(QRhiTexture::RGBA32F)
                          && qgetenv("OBC_SHARP_TEXT") != "0"; // OBC_SHARP_TEXT=0: every text from its triangles (to compare)
            }
            sharpFrame = d->sharpOk;
        }
        if (sharpFrame) {
            // The curve store: only the rows added since the last frame go to the card.
            const SharpGlyphs &store = SharpGlyphs::instance();
            const qsizetype texels = store.texels();
            const int rows = int((texels + SharpGlyphs::Width - 1) / SharpGlyphs::Width);
            int from = int(d->sharpTexels / SharpGlyphs::Width);
            if (!d->sharpTex || rows > d->sharpRows) {
                int height = std::max(64, d->sharpRows);
                while (height < rows)
                    height *= 2;
                if (d->sharpTex) {
                    d->sharpTex->deleteLater();
                    d->dropSrbs(); // they name the old texture
                }
                d->sharpTex = rhi->newTexture(QRhiTexture::RGBA32F, QSize(SharpGlyphs::Width, height));
                if (!d->sharpTex->create()) {
                    delete d->sharpTex;
                    d->sharpTex = nullptr;
                    d->sharpRows = 0;
                    d->sharpTexels = 0;
                    sharpFrame = false;
                } else {
                    d->sharpRows = height;
                    d->sharpTexels = 0;
                    from = 0;
                }
            }
            if (sharpFrame && texels > d->sharpTexels) {
                const QByteArray data = store.rows(from, rows - from);
                QRhiTextureSubresourceUploadDescription part(data);
                part.setDestinationTopLeft(QPoint(0, from));
                part.setSourceSize(QSize(SharpGlyphs::Width, rows - from));
                updates->uploadTexture(d->sharpTex, QRhiTextureUploadDescription({0, 0, part}));
                d->sharpTexels = texels;
                ++d->sharpCurveUploads;
                d->sharpCurveBytes += quint64(data.size());
            }
        }
        if (sharpFrame && d->sharpIbufQuads < maxQuads) {
            if (d->sharpIbuf)
                d->sharpIbuf->deleteLater();
            d->sharpIbufQuads = std::max<quint32>(256, maxQuads * 2);
            QByteArray indices(qsizetype(d->sharpIbufQuads) * 6 * 4, Qt::Uninitialized);
            quint32 *ix = reinterpret_cast<quint32 *>(indices.data());
            for (quint32 q = 0; q < d->sharpIbufQuads; ++q)
                for (const quint32 k : {0u, 1u, 2u, 2u, 1u, 3u})
                    *ix++ = 4 * q + k;
            d->sharpIbuf = rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::IndexBuffer, quint32(indices.size()));
            d->sharpIbuf->create();
            updates->uploadStaticBuffer(d->sharpIbuf, std::move(indices));
        }
    }
    // Particle sets (SKA§34.1): the vertex variants and the unit quad with the first particle item.
    bool particleFrame = false;
    for (const DrawItem &item : scene.items)
        if (item.particles && item.particles->count > 0) {
            particleFrame = true;
            break;
        }
    if (particleFrame) {
        if (!d->particleTried) {
            d->particleTried = true;
            d->vsParticle = loadShader(QStringLiteral("scene_particle.vert"));
            d->vsParticleMt = loadShader(QStringLiteral("scene_particle_mt.vert"));
            d->particleOk = d->vsParticle.isValid() && d->vsParticleMt.isValid() && rhi->isFeatureSupported(QRhi::Instancing);
            if (!d->particleOk)
                qWarning("obcrender: particle sets are not drawn (no instancing, or the particle shaders did not load)");
        }
        particleFrame = d->particleOk;
        if (particleFrame && !d->particleQuad) {
            static const float corners[8] = {-0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f};
            static const quint32 quadIndices[6] = {0, 1, 2, 2, 1, 3};
            d->particleQuad = rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof corners);
            d->particleQuad->create();
            updates->uploadStaticBuffer(d->particleQuad, corners);
            d->particleQuadIndex = rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::IndexBuffer, sizeof quadIndices);
            d->particleQuadIndex->create();
            updates->uploadStaticBuffer(d->particleQuadIndex, quadIndices);
        }
    }
    // The instance data of a particle item: 16 floats a particle (centre and rotation; width, height, tile,
    // index; colour; random, normalised age, age), written straight into the current frame slot of a dynamic
    // buffer (no staging copy). A sorting set is drawn back to front by the view depth of its centres: one
    // LSD radix sort of 16-bit depth keys over the set's depth range (2 passes of 8 bits, stable), here only
    // (the publishing plugin does not sort: it does not know the views). Rewritten only when the set or, for
    // a sorted set, the item's view changed since that slot was written; the buffer grows, never shrinks.
    const Mat4d particleView = scene.camera.viewMatrix();
    auto particleInstances = [&](const DrawItem &item) -> QRhiBuffer * {
        const ParticleSet &set = *item.particles;
        Private::ParticleGpu &g = d->particleBuffers[item.owner];
        g.used = d->frame;
        const bool sort = set.settings.flags & OBC_PARTICLES_SORT;
        const Mat4d mv = particleView * item.world;
        const std::array<double, 4> row{mv.at(2, 0), mv.at(2, 1), mv.at(2, 2), mv.at(2, 3)};
        const quint32 n = set.count;
        const quint32 bytes = std::max<quint32>(n, 64) * 16 * sizeof(float);
        if (!g.buf || g.buf->size() < bytes) {
            delete g.buf;
            g.frameSlots = {};
            g.buf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, bytes + bytes / 2);
            if (!g.buf->create()) {
                delete g.buf;
                g.buf = nullptr;
                return nullptr;
            }
        }
        Private::ParticleGpu::Slot &slot = g.frameSlots[size_t(rhi->currentFrameSlot()) % g.frameSlots.size()];
        if (slot.set == &set && slot.revision == set.revision && (!sort || slot.depthRow == row))
            return g.buf;
        const OBCParticle *src = set.particles.data();
        const quint32 *order = nullptr;
        if (sort && n > 1) {
            // The view looks along −z: the farthest (smallest z) first, so ascending z.
            g.depth.resize(n);
            float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
            for (quint32 i = 0; i < n; ++i) {
                const float z = float(row[0] * src[i].x + row[1] * src[i].y + row[2] * src[i].z + row[3]);
                g.depth[i] = z;
                lo = std::min(lo, z);
                hi = std::max(hi, z);
            }
            if (lo < hi && std::isfinite(hi - lo)) {
                g.keys.resize(n);
                g.order.resize(n);
                g.swap.resize(n);
                const float scale = 65535.0f / (hi - lo);
                quint32 low[256] = {}, high[256] = {};
                for (quint32 i = 0; i < n; ++i) {
                    const float q = (g.depth[i] - lo) * scale; // NaN (a non-finite centre) sorts first
                    const quint16 k = q >= 0 ? quint16(std::min(q, 65535.0f)) : 0;
                    g.keys[i] = k;
                    ++low[k & 255];
                    ++high[k >> 8];
                }
                quint32 sl = 0, sh = 0;
                for (int b = 0; b < 256; ++b) {
                    const quint32 cl = low[b], ch = high[b];
                    low[b] = sl;
                    high[b] = sh;
                    sl += cl;
                    sh += ch;
                }
                for (quint32 i = 0; i < n; ++i)
                    g.swap[low[g.keys[i] & 255]++] = i;
                for (quint32 j = 0; j < n; ++j) {
                    const quint32 i = g.swap[j];
                    g.order[high[g.keys[i] >> 8]++] = i;
                }
                order = g.order.data();
            }
        }
        if (n) {
            float *out = reinterpret_cast<float *>(g.buf->beginFullDynamicBufferUpdateForCurrentFrame());
            if (!out)
                return nullptr;
            for (quint32 k = 0; k < n; ++k, out += 16) {
                const OBCParticle &q = src[order ? order[k] : k];
                const float rec[16] = {q.x, q.y, q.z, q.rotation, q.width, q.height, float(q.tile % 16777216u), float(q.index % 16777216u),
                                       q.r, q.g, q.b, q.a, q.random, q.life, q.age, 0.0f};
                std::memcpy(out, rec, sizeof rec);
            }
            g.buf->endFullDynamicBufferUpdateForCurrentFrame();
        }
        slot.set = &set;
        slot.revision = set.revision;
        slot.depthRow = row;
        ++d->particleUploads;
        return g.buf;
    };
    auto sharpLayout = [&](bool ext) -> QRhiShaderResourceBindings * {
        if (ext && !extLayout())
            return nullptr;
        QRhiShaderResourceBindings *&layout = ext ? d->layoutSrbSharpExt : d->layoutSrbSharp;
        if (!layout) {
            layout = rhi->newShaderResourceBindings();
            const auto b = drawBindings(d->layoutUbuf, d->layoutStageUbuf, d->lightsUbuf, envTex, d->white, plainSampler, d->white, plainSampler, whiteSlots, plainSlots,
                                        whiteLayers, plainLayers, ext, true, nullptr);
            layout->setBindings(b.begin(), b.end());
            layout->create();
        }
        return layout;
    };
    // The vertex buffer of a text's quads, by content: a text that did not change uploads nothing.
    auto sharpBuffer = [&](const SharpMesh &mesh) -> QRhiBuffer * {
        Private::SharpGpu &g = d->sharpMeshes[mesh.contentKey()];
        if (!g.vbuf) {
            const quint32 bytes = quint32(mesh.vertices.size() * qsizetype(sizeof(SharpVertex)));
            g.vbuf = rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, bytes);
            g.vbuf->create();
            updates->uploadStaticBuffer(g.vbuf, QByteArray(reinterpret_cast<const char *>(mesh.vertices.constData()), qsizetype(bytes)));
            g.quads = quint32(mesh.quadCount());
            ++d->sharpMeshUploads;
        }
        g.used = d->frame;
        return g.vbuf;
    };
    d->pendingUploads = 0;
    qint64 uploaded = 0;
    auto texture = [&](const QImage &image, bool mipmaps) {
        const qint64 key = image.cacheKey() * 2 + (mipmaps ? 1 : 0);
        if (options.uploadBudget > 0 && !d->textures.contains(key)) {
            const qint64 bytes = image.sizeInBytes();
            if (uploaded > 0 && uploaded + bytes > options.uploadBudget) {
                // Not resident yet: the average colour until a later frame uploads it.
                ++d->pendingUploads;
                Private::TexEntry &p = d->placeholders[image.cacheKey()];
                if (!p.tex) {
                    p.tex = rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1));
                    p.tex->create();
                    QImage one = image.convertToFormat(QImage::Format_RGBA8888).scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                    updates->uploadTexture(p.tex, one);
                }
                p.used = d->frame;
                return p.tex;
            }
            uploaded += bytes;
        }
        Private::TexEntry &e = d->textures[key];
        if (!e.tex) {
            QRhiTexture::Flags flags;
            if (mipmaps)
                flags |= QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips;
            // RGBA32F for float images (the Texture Slot parameters), RGBA8 otherwise.
            const bool f32 = image.format() == QImage::Format_RGBA32FPx4;
            e.tex = rhi->newTexture(f32 ? QRhiTexture::RGBA32F : QRhiTexture::RGBA8, image.size(), 1, f32 ? QRhiTexture::Flags() : flags);
            e.tex->create();
            updates->uploadTexture(e.tex, image);
            if (mipmaps && !f32)
                updates->generateMips(e.tex);
        }
        e.used = d->frame;
        return e.tex;
    };
    // A texture of the scene: a Live channel's newest frame (LI§4.1), else the image
    // (a Live channel without a signal: its no-signal picture, LI§4.4).
    LivePass &livePass = d->livePass();
    auto textureOf = [&](const TextureInfo &t) -> QRhiTexture * {
        if (t.live > 0)
            if (QRhiTexture *lt = livePass.texture(t.live, t.mipmaps, updates, d->frame))
                return lt;
        if (t.stream) {
            // A glyph atlas page: its texture stays, the cells added since are uploaded.
            const TextureStream &st = *t.stream;
            Private::StreamEntry &e = d->streams[st.id];
            bool whole = false;
            if (!e.tex) {
                e.tex = rhi->newTexture(QRhiTexture::RGBA8, st.size, 1, QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips);
                e.tex->create();
                whole = true;
            }
            if (whole || (st.revision > e.revision && e.revision < st.base)) {
                // The page as it is now: it may already hold the cells of later revisions.
                quint64 revision = st.revision;
                const QImage image = st.whole ? st.whole(&revision) : QImage();
                if (image.size() == st.size) {
                    updates->uploadTexture(e.tex, image);
                    updates->generateMips(e.tex);
                    ++d->streamUploads;
                    d->streamBytes += quint64(image.sizeInBytes());
                }
                e.revision = std::max(revision, st.revision);
            } else if (st.revision > e.revision) {
                QVarLengthArray<QRhiTextureUploadEntry, 8> entries;
                for (qsizetype i = qsizetype(e.revision - st.base); i < st.changed.size() && i < st.cells.size(); ++i) {
                    const QRect r = st.changed[i];
                    if (r.isEmpty() || !QRect(QPoint(0, 0), st.size).contains(r) || st.cells[i].size() != r.size())
                        continue;
                    QRhiTextureSubresourceUploadDescription cell(st.cells[i]);
                    cell.setDestinationTopLeft(r.topLeft());
                    entries.append({0, 0, cell});
                    d->streamBytes += quint64(r.width()) * quint64(r.height()) * 4;
                }
                if (!entries.isEmpty()) {
                    QRhiTextureUploadDescription cells;
                    cells.setEntries(entries.cbegin(), entries.cend());
                    updates->uploadTexture(e.tex, cells);
                    updates->generateMips(e.tex);
                    ++d->streamUploads;
                }
                e.revision = st.revision;
            }
            e.used = d->frame;
            return e.tex;
        }
        return texture(t.image, t.mipmaps);
    };

    // Shared camera / light uniforms.
    const Mat4d viewProj = scene.camera.viewProjection();
    const QMatrix4x4 corr = rhi->clipSpaceCorrMatrix();
    // The post passes (SSAO, SSR, ray-traced reflections) map texture rows to
    // clip space as uv · 2 − 1, which holds where NDC and the framebuffer agree
    // on Y (Vulkan, OpenGL). Metal has Y up in NDC and row 0 at the top: there
    // their projection also flips Y.
    QMatrix4x4 postCorr = corr;
    if (rhi->isYUpInNDC() != rhi->isYUpInFramebuffer()) {
        QMatrix4x4 flip;
        flip.scale(1, -1, 1);
        postCorr = flip * corr;
    }
    const Vec3d toViewer = scene.camera.cameraToWorld().mapVector({0, 0, 1}).normalized();

    struct Prepared {
        const DrawItem *item = nullptr;
        QRhiBuffer *vbuf = nullptr, *ibuf = nullptr;
        bool skinnedOnCard = false; // vbuf is the skinning pass's output
        QRhiShaderResourceBindings *srb = nullptr, *idSrb = nullptr;
        quint32 offset = 0; // in the uniform ring
        quint32 stageOffset = 0; // in the stage ring (0: no stage)
        int stage = 0;           // the stage class's variant (0: none)
        bool ext = false;        // the OBC_EXTENDED variant (Texture Slot layers, shadow frame)
        bool mt = false;         // the OBC_MULTITEXTURE variant (a classic texture-unit chain, MTX§4, §5)
        quint32 indexCount = 0;
        bool lines = false;
        bool flipped = false;    // the winding of the item's front is mirrored (the faces uniform)
        QRhiTexture *tex = nullptr; // the colour texture and its sampler (the shadow pass's alpha test)
        QRhiSampler *sampler = nullptr;
        int aoLayer = 0; // SSAO (R4P§1.1): 0 none, 1 the opaque layer's, 2 the semi-transparent layer's
        // Sharp text (DrawItem::sharp): the colour pass draws these quads; vbuf / ibuf (the
        // glyph triangles) are null when no pass of the frame needs them.
        QRhiBuffer *sharpVbuf = nullptr;
        quint32 sharpIndexCount = 0;
        int renderMode = rendermode::Blend; // the Expert render mode drawn (DrawItem::renderMode, XB)
        // A particle set (DrawItem::particles): its instance buffer and count; the unit quad is shared.
        QRhiBuffer *instBuf = nullptr;
        quint32 instances = 0;
    };
    QList<Prepared> prepared;
    bool anyAoLayerT = false; // an item is drawn into the semi-transparent SSAO layer
    prepared.reserve(scene.items.size());
    // The uniform ring: grown (never shrunk) to the item count.
    const quint32 stride = quint32(rhi->ubufAligned(sizeof(DrawUniforms)));
    if (d->ringCapacity < quint32(scene.items.size()) || !d->ring) {
        d->dropSrbs();
        delete d->ring;
        delete d->idRing;
        d->ringCapacity = std::max<quint32>(64, quint32(scene.items.size()) * 3 / 2);
        d->ring = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, d->ringCapacity * stride);
        d->ring->create();
        d->idRing = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, d->ringCapacity * stride);
        d->idRing->create();
    }
    // The stage ring: slot 0 zero, one slot per item with a stage.
    const quint32 stageStride = quint32(rhi->ubufAligned(StageBlockSize));
    quint32 stageItems = 1;
    for (const DrawItem &item : scene.items)
        if (item.shader && item.shader->stageClass && item.shader->stageClass->stageId > 0)
            ++stageItems;
    if (d->stageCapacity < stageItems || !d->stageRing) {
        d->dropSrbs();
        delete d->stageRing;
        d->stageCapacity = std::max<quint32>(16, stageItems * 3 / 2);
        d->stageRing = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, d->stageCapacity * stageStride);
        d->stageRing->create();
        d->stageData.fill(0, qsizetype(d->stageCapacity) * stageStride);
    }
    quint32 stageUsed = 1;
    if (d->srbGeneration != d->generation) {
        d->dropSrbs(); // a texture or sampler they referenced was released
        d->srbGeneration = d->generation;
    }
    // Material environments (R4M§2.1) no draw used for a while are released, with the bindings referencing them.
    if (!d->materialEnvs.isEmpty()) {
        ++d->materialEnvFrame;
        const qsizetype before = d->materialEnvs.size();
        d->materialEnvs.removeIf([&](const auto &e) {
            if (e.value().frame + Private::MaterialEnvKeep >= d->materialEnvFrame)
                return false;
            e.value().tex->deleteLater();
            e.value().lights->deleteLater();
            return true;
        });
        if (d->materialEnvs.size() != before)
            d->dropSrbs();
    }
    // The atlas and the lights block of a material's own environment, made and
    // filled with the first draw of the frame that uses it (`lu` is complete by then).
    auto materialEnv = [&](const PrefilteredEnvironment &me, const V4LightUniforms &frameLights) -> const Private::MaterialEnv * {
        Private::MaterialEnv &e = d->materialEnvs[me.key];
        if (!e.tex) {
            e.tex = rhi->newTexture(envFormat, me.atlasSize);
            e.lights = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(V4LightUniforms));
            if (!e.tex->create() || !e.lights->create()) {
                delete e.tex;
                delete e.lights;
                d->materialEnvs.remove(me.key);
                return nullptr;
            }
            const QByteArray data = halfToUpload(me.atlas);
            updates->uploadTexture(e.tex, QRhiTextureUploadDescription({0, 0, QRhiTextureSubresourceUploadDescription(data)}));
            if (d->materialEnvFrame == 0)
                d->materialEnvFrame = 1;
        } else if (e.frame == d->materialEnvFrame) {
            return &e;
        }
        e.frame = d->materialEnvFrame;
        V4LightUniforms ml = frameLights;
        putEnvironment(ml, me);
        updates->updateDynamicBuffer(e.lights, 0, sizeof ml, &ml);
        return &e;
    };
    d->ringData.resize(qsizetype(scene.items.size()) * stride);
    if (options.idPass)
        d->idRingData.resize(qsizetype(scene.items.size()) * stride);
    auto bindings = [&](QRhiBuffer *ubuf, QRhiBuffer *lightsUbuf, QRhiTexture *envAtlas, QRhiTexture *t, QRhiSampler *s, QRhiTexture *m,
                        QRhiSampler *ms,
                        const std::array<QRhiTexture *, V4SlotCount> &mapTex, const std::array<QRhiSampler *, V4SlotCount> &mapSmp,
                        const std::array<QRhiTexture *, LayerBindings> &layerTex,
                        const std::array<QRhiSampler *, LayerBindings> &layerSmp, bool ext, bool sharp = false) {
        const Private::SrbKey key{ubuf, lightsUbuf, envAtlas, t, m, s, ms, mapTex, mapSmp, layerTex, layerSmp, ext, sharp};
        QRhiShaderResourceBindings *&b = d->srbs[key];
        if (!b) {
            b = rhi->newShaderResourceBindings();
            const auto list = drawBindings(ubuf, d->stageRing, lightsUbuf, envAtlas, t, s, m, ms, mapTex, mapSmp, layerTex, layerSmp, ext, sharp, d->sharpTex);
            b->setBindings(list.begin(), list.end());
            b->create();
        }
        return b;
    };

    // The V4 lights of the frame (R4L): up to eight per type, in tree order [I].
    // An area light (R4L§5) carries its half sizes 100 × scale x / y in place
    // of the cone and its local x axis.
    V4LightUniforms lu{};
    int v4LightCount = 0;
    QList<int> lightUniform; // scene.v4Lights[i] → its slot in the block (−1: dropped)
    ShadowPlan shadowPlan;   // the frame's shadow maps (R4H§4.3)
    const bool maskActive = v4 && scene.masking; // Masking weights (R4H§9)
    if (v4) {
        int perType[4] = {0, 0, 0, 0};
        for (const V4LightInfo &l : scene.v4Lights) {
            lightUniform.append(-1);
            if (v4LightCount >= MaxV4Lights || perType[int(l.type)]++ >= MaxV4LightsPerType)
                continue;
            const int i = v4LightCount++;
            lightUniform.last() = i;
            const bool area = l.type == V4LightInfo::Area;
            put4(lu.pos[i], l.position.x, l.position.y, l.position.z,
                 l.type == V4LightInfo::Directional ? 1 : l.type == V4LightInfo::Point ? 2 : area ? 4 : 3);
            put4(lu.dir[i], l.direction.x, l.direction.y, l.direction.z, l.radius);
            put4(lu.color[i], l.color[0], l.color[1], l.color[2], l.diffuseIntensity);
            if (area)
                put4(lu.cone[i], 100 * l.scale.x, 100 * l.scale.y, l.specularIntensity, l.ltc ? 1 : 0);
            else
                put4(lu.cone[i], std::cos(radians(l.innerCone / 2)), std::cos(radians(l.outerCone / 2)), l.specularIntensity, l.ltc ? 1 : 0);
            put4(lu.axis[i], l.axisX.x, l.axisX.y, l.axisX.z, l.layer); // w: LAYER (R4H§8)
        }
        if (env)
            putEnvironment(lu, *env);
        put4(lu.ssao, aoTex ? 1 : 0, 1.0 / size.width(), 1.0 / size.height(), 0);
        put4(lu.ssr, ssrTex ? 1 : 0, std::max(scene.v4.ssrStrength, 0.0), 1.0 / size.width(), 1.0 / size.height());
        if (scene.v4.fog) {
            const V4Settings &f = scene.v4;
            put4(lu.fog, f.fogMode + 1, std::clamp(f.fogIntensity, 0.0, 1.0), f.fogStart, std::max(f.fogLength, 0.0));
            put4(lu.fogColor, f.fogColor[0], f.fogColor[1], f.fogColor[2], std::max(f.fogDensity, 0.0));
        }
        // Shadow maps (R4H§4.3): planned per frame; the atlas, its pass and
        // pipelines are made when a scene first casts a shadow (none otherwise).
        shadowPlan = planShadows(scene, lightUniform, rhi->resourceLimit(QRhi::TextureSizeMax));
        if (shadowPlan.active()) {
            if (!d->shadowVs.isValid()) {
                d->shadowVs = loadShader(QStringLiteral("shadow.vert"));
                d->shadowFs = loadShader(QStringLiteral("shadow.frag"));
            }
            Private::ShadowPass &sp = d->shadow;
            if (d->shadowVs.isValid() && d->shadowFs.isValid() && (sp.size != shadowPlan.atlas || !sp.rt)) {
                sp.release();
                sp.size = shadowPlan.atlas;
                auto own = [&sp](auto *r) {
                    sp.owned.append(r);
                    return r;
                };
                const QRhiTexture::Format df = rhi->isTextureFormatSupported(QRhiTexture::D32F) ? QRhiTexture::D32F : QRhiTexture::D24;
                sp.depth = own(rhi->newTexture(df, sp.size, 1, QRhiTexture::RenderTarget));
                const QRhiTexture::Format tf = rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) ? QRhiTexture::RGBA16F : QRhiTexture::RGBA8;
                sp.trans = own(rhi->newTexture(tf, sp.size, 1, QRhiTexture::RenderTarget));
                QRhiTextureRenderTargetDescription desc{QRhiColorAttachment(sp.trans)};
                desc.setDepthTexture(sp.depth);
                // Two blocks per map: the opaque pass and the translucent pass.
                sp.ubuf = own(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer,
                                             2 * MaxShadowMaps * quint32(rhi->ubufAligned(ShadowBlockSize))));
                if (!sp.depth->create() || !sp.trans->create() || !sp.ubuf->create()) {
                    sp.release();
                    updates->release();
                    if (error)
                        *error = QStringLiteral("cannot create the shadow atlas");
                    return false;
                }
                sp.rt = own(rhi->newTextureRenderTarget(desc));
                sp.rp = own(sp.rt->newCompatibleRenderPassDescriptor());
                sp.rt->setRenderPassDescriptor(sp.rp);
                sp.rt->create();
                sp.layout = own(rhi->newShaderResourceBindings());
                sp.layout->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, d->layoutUbuf, sizeof(DrawUniforms)),
                                        QRhiShaderResourceBinding::sampledTexture(1, fragment, d->white, plainSampler),
                                        QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(2, stages, sp.ubuf, ShadowBlockSize)});
                sp.layout->create();
            }
            if (!d->fsExt.isValid())
                d->fsExt = loadShader(QStringLiteral("scene_ext.frag"));
            if (!sp.rt || !d->fsExt.isValid())
                shadowPlan = {};
            else {
                shadowTex = sp.depth;
                shadowTransTex = sp.trans;
            }
        }
        if (shadowTex != d->boundShadow) {
            d->dropSrbs(); // they reference the previous atlas
            d->boundShadow = shadowTex;
        }
        if (shadowPlan.active() && !extLayout())
            shadowPlan = {};
        if (shadowPlan.active()) {
            ShadowUniforms su{};
            const double W = shadowPlan.atlas.width(), H = shadowPlan.atlas.height();
            const bool yDown = !rhi->isYUpInFramebuffer();
            put4(su.params, shadowPlan.lights.size(), scene.v4.shadowPcf, 1 / W, 1 / H);
            put4(su.params2, yDown ? 1 : 0, 0, 0, 0);
            for (int k = 0; k < shadowPlan.lights.size(); ++k) {
                const ShadowLightPlan &sl = shadowPlan.lights[k];
                const V4LightInfo &l = scene.v4Lights[sl.light];
                put4(su.light[sl.uniform], sl.first + 1, sl.count, k, 0);
                put4(su.slot[k], sl.uniform, l.shadowMask, l.pureShadow ? 1 : 0, 1);
            }
            QByteArray blocks(2 * MaxShadowMaps * qsizetype(rhi->ubufAligned(ShadowBlockSize)), '\0');
            for (int m = 0; m < shadowPlan.maps.size(); ++m) {
                const ShadowMapPlan &mp = shadowPlan.maps[m];
                putMatrix(su.matrix[m], mp.viewProj.toQMatrix());
                const QRect &t = mp.tile;
                put4(su.tile[m], t.x() / W, (yDown ? H - t.y() - t.height() : t.y()) / H, t.width() / W, t.height() / H);
                put4(su.range[m], mp.splitFar, mp.nearPlane, mp.farPlane, mp.perspective ? 1 : 0);
                for (int pass = 0; pass < 2; ++pass) { // block 2m: opaque casters, 2m + 1: translucent ones
                    float *b = reinterpret_cast<float *>(blocks.data() + (2 * m + pass) * qsizetype(rhi->ubufAligned(ShadowBlockSize)));
                    putMatrix(b, corr * mp.viewProj.toQMatrix());
                    put4(b + 16, scene.v4.shadowAlphaDiscard, pass, 0, 0);
                    put4(b + 20, mp.nearPlane, mp.farPlane, mp.perspective ? 1 : 0, 0);
                }
            }
            updates->updateDynamicBuffer(d->shadow.ubuf, 0, quint32(blocks.size()), blocks.constData());
            updates->updateDynamicBuffer(d->shadowUbuf, 0, sizeof su, &su);
            d->shadowUbufLive = true;
        } else if (d->shadowUbuf && d->shadowUbufLive) {
            const ShadowUniforms zero{};
            updates->updateDynamicBuffer(d->shadowUbuf, 0, sizeof zero, &zero); // no shadows for extended items
            d->shadowUbufLive = false;
        }
        updates->updateDynamicBuffer(d->lightsUbuf, 0, sizeof lu, &lu);
        OutputUniforms ou{};
        put4(ou.params, scene.v4.gammaCorrection ? 1 : 0, scene.v4.limitOutput ? 1 : 0, scene.v4.limitMin, scene.v4.limitMax);
        const V4Settings &t = scene.v4;
        const double A = t.shoulderStrength, B = t.linearStrength, C = t.linearAngle, D = t.toeStrength,
                     E = t.toeNumerator, F = t.toeDenominator, W = t.whitePoint;
        const double hw = (W * (A * W + C * B) + D * E) / (W * (A * W + B) + D * F) - E / F;
        put4(ou.extra, format == QRhiTexture::RGBA16F ? 1 : 0, t.colorCorrection ? 1 : 0, t.toneMapping ? 1 : 0,
             std::isfinite(1 / hw) ? 1 / hw : 0);
        put4(ou.cc, std::exp2(t.exposure), t.saturation, t.contrast, 0);
        // Gain and gamma components above 1 had no effect (R4T§4, cc_gain / cc_gamma).
        put4(ou.lift, t.lift[0], t.lift[1], t.lift[2], 0);
        put4(ou.gamma, std::min(t.gamma[0], 1.0), std::min(t.gamma[1], 1.0), std::min(t.gamma[2], 1.0), 0);
        put4(ou.gain, std::min(t.gain[0], 1.0), std::min(t.gain[1], 1.0), std::min(t.gain[2], 1.0), 0);
        put4(ou.hableP, A, B, C, D);
        if (maskActive && !d->maskFs.isValid())
            d->maskFs = loadShader(QStringLiteral("mask.frag"));
        put4(ou.hableQ, E, F, maskActive && d->maskFs.isValid() ? 1 : 0, 0);
        updates->updateDynamicBuffer(d->outUbuf, 0, sizeof ou, &ou);
    }
    // ENVIRONMENT_MAP*RENDER (R4E§1): the scene's environment as the frame's
    // background — its sharpest level along each pixel's view ray, rotated by
    // ENVIRONMENT_MAP*ROTATION and scaled by INTENSITY / 100 as the lighting's
    // lookups, opaque. The ray comes from the frame's own clip transform (with
    // the TAA jitter) of the camera without its position, so the picture lines
    // up with the geometry on every backend. Nothing without an environment.
    bool envBackground = false;
    if (v4 && env && scene.v4.environmentRender && scene.graphics && d->envTex && d->envKey == env->key) {
        if (!d->envBgFs.isValid()) {
            d->envBgVs = loadShader(QStringLiteral("envbg.vert"));
            d->envBgFs = loadShader(QStringLiteral("envbg.frag"));
        }
        if (!d->envBgUbuf) {
            d->envBgUbuf = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(EnvBackgroundUniforms));
            d->envBgUbuf->create();
        }
        if (!d->envBgSrb || d->envBgSrbTex != d->envTex) {
            delete d->envBgSrb;
            d->envBgSrb = rhi->newShaderResourceBindings();
            d->envBgSrb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, fragment, d->envBgUbuf),
                                      QRhiShaderResourceBinding::sampledTexture(1, fragment, d->envTex, envSampler)});
            d->envBgSrb->create();
            d->envBgSrbTex = d->envTex;
        }
        if (!tg.envBgPipeline && d->envBgVs.isValid() && d->envBgFs.isValid()) {
            QRhiGraphicsPipeline *ps = rhi->newGraphicsPipeline();
            ps->setShaderStages({{QRhiShaderStage::Vertex, d->envBgVs}, {QRhiShaderStage::Fragment, d->envBgFs}});
            ps->setVertexInputLayout({});
            ps->setShaderResourceBindings(d->envBgSrb);
            ps->setRenderPassDescriptor(tg.rp);
            ps->setSampleCount(tg.samples);
            ps->setCullMode(QRhiGraphicsPipeline::None);
            // Behind everything: no depth or stencil test, nothing written but the colour.
            if (ps->create())
                tg.envBgPipeline = ps;
            else
                delete ps;
        }
        bool invertible = false;
        Mat4d view = scene.camera.viewMatrix();
        for (int r = 0; r < 3; ++r)
            view.at(r, 3) = 0; // directions only
        const Mat4d worldToClip = scene.camera.projectionMatrix() * view;
        const QMatrix4x4 clipToWorld = worldToClip.inverted(&invertible).toQMatrix() * (clipJitter * corr).inverted();
        if (tg.envBgPipeline && invertible) {
            EnvBackgroundUniforms eu{};
            putMatrix(eu.clipToWorld, clipToWorld);
            const double theta = radians(scene.v4.environmentRotation);
            put4(eu.rotation, std::cos(theta), std::sin(theta), std::max(scene.v4.environmentIntensity, 0.0) / 100, 0);
            const PrefilteredEnvironment::Band &b = env->bands[0];
            put4(eu.band, b.y, b.width, b.height, 0);
            put4(eu.atlas, env->atlasSize.width(), env->atlasSize.height(), 0, 0);
            updates->updateDynamicBuffer(d->envBgUbuf, 0, sizeof eu, &eu);
            envBackground = true;
        }
    }

    for (qsizetype n = 0; n < scene.items.size(); ++n) {
        const DrawItem &item = scene.items[n];
        // A fully transparent item (container, ancestor or material alpha 0) draws nothing:
        // no colour, no key and no depth. Transparent items write depth (RG§2.2 r2), so an
        // alpha-0 one would otherwise cut holes into later coplanar items (a faded-out
        // subtitle over the next one's background) [I: RG-Q alpha0]. Other render modes
        // (ADD …) may still add colour at alpha 0 and are kept; picking keeps every item.
        if (item.alpha <= 1e-6 && !item.maskSource && !options.idPass && item.renderMode == rendermode::Blend
            && item.material.kind != MaterialInfo::Invisible)
            continue;
        Prepared p;
        p.item = &item;
        const Mesh &mesh = *item.mesh;
        // Sharp text (TV§7.1): its quads for the colour pass. The glyph triangles of `mesh`
        // go to the card only in a frame with a pass that draws them (ids, the pre-pass, shadow
        // maps, Masking); a wireframe, a mask source or a shader-plugin stage draws them anyway.
        const bool sharpItem = sharpFrame && item.sharp && item.sharp->quadCount() > 0 && !item.wireframe && !item.maskSource && !item.glowSplat
                            && !(item.shader && item.shader->stageClass && item.shader->stageClass->stageId > 0);
        if (sharpItem) {
            p.sharpVbuf = sharpBuffer(*item.sharp);
            p.sharpIndexCount = quint32(item.sharp->quadCount()) * 6;
        }
        // A particle set (SKA§34.1): instanced quads only (no triangles for ids, shadows or the pre-pass).
        if (item.particles) {
            if (!particleFrame || item.particles->count == 0 || item.maskSource || item.glowSplat || options.idPass)
                continue;
            p.instBuf = particleInstances(item);
            p.instances = item.particles->count;
            if (!p.instBuf)
                continue;
        }
        const bool triangles = !p.instBuf && (!sharpItem || options.idPass || prePass || shadowPlan.active() || scene.masking);
        // Vertex and index buffers by mesh content (NF§2.3): identical meshes
        // share them (a rebuilt plugin host makes equal meshes again, many
        // containers have the same geometry), and a node whose mesh changed
        // (an animated or edited parameter) hands its unshared buffers on, so
        // nothing piles up during playback.
        static Private::GpuMesh noMesh;
        Private::GpuMesh &gm = triangles ? d->gpuMesh(item, updates) : noMesh;
        p.vbuf = gm.vbuf;
        p.skinnedOnCard = gm.skin != nullptr;
        p.lines = item.wireframe;
        QRhiBuffer *&ib = p.lines ? gm.lines : gm.tri;
        quint32 &count = p.lines ? gm.lineCount : gm.triCount;
        bool &filled = p.lines ? gm.linesFilled : gm.triFilled;
        if (triangles && !filled) {
            const QList<quint32> indices = p.lines ? mesh.edgeIndices() : mesh.triangleIndices();
            const quint32 size = quint32(qMax<qsizetype>(indices.size() * 4, 4));
            if (ib && ib->size() != size) {
                delete ib;
                ib = nullptr;
            }
            if (!ib) {
                ib = rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::IndexBuffer, size);
                ib->create();
            }
            count = quint32(indices.size());
            if (!indices.isEmpty())
                updates->uploadStaticBuffer(ib, indices.constData());
            filled = true;
            if (!p.lines)
                gm.triFrom = mesh.primitives;
        }
        if (triangles && count == 0 && !sharpItem && !p.instBuf)
            continue;
        if (triangles && count > 0) {
            p.ibuf = ib;
            p.indexCount = count;
        }

        // Uniforms.
        DrawUniforms u{};
        const Mat4d mvp = viewProj * item.world;
        putMatrix(u.mvp, clipJitter * corr * mvp.toQMatrix());
        putMatrix(u.model, item.world.toQMatrix());
        Mat4d normal = item.world.inverted().transposed();
        normal.at(0, 3) = normal.at(1, 3) = normal.at(2, 3) = 0;
        normal.at(3, 0) = normal.at(3, 1) = normal.at(3, 2) = 0;
        putMatrix(u.normalMatrix, normal.toQMatrix());
        put4(u.toViewer, toViewer.x, toViewer.y, toViewer.z, item.vertexColourDisplay ? 1 : 0);
        put4(u.cameraPos, scene.camera.position.x, scene.camera.position.y, scene.camera.position.z,
             scene.camera.view == CameraParams::Perspective ? 1 : 0);
        const bool v4Material = item.material.kind == MaterialInfo::Phong || item.material.kind == MaterialInfo::Pbr;
        // Coplanar geometry: the later item in tree order must win (RG§2); the
        // interpolated depths of two coplanar triangles differ in the last bits
        // (visible with MSAA), so each item is pulled forward by a tiny step.
        // z: the item receives SSAO (opaque lit V4 items; transparent ones are not its input, R4M§6).
        // w: the item's shadow receiver ALPHA (R4H§4.3; 0 receives none).
        const bool invisible = item.material.kind == MaterialInfo::Invisible; // PIM§6.1: receives shadows
        // Faces (specs/plugins/roll-expert.md PRX§1.5): back faces are culled for every item
        // and material unless its Expert has BACKSIDE (wireframe items stay uncut [I]). The
        // front face is counter-clockwise seen from the side the normals point to; V3 and V4
        // with two-sided lighting compensate a mirroring world matrix (the transformed front
        // stays the front), V4 without it culls by the raw screen winding. The shaders decide
        // by winding (gl_FrontFacing; a rasteriser cull mode gave 1/255 run-to-run MSAA
        // differences on the NVIDIA OpenGL driver): x's sign + front = gl_FrontFacing,
        // − front = !gl_FrontFacing; |x| − 1 bit 0 cull, bit 1 V3 two-sided lighting (back
        // faces lit with −N).
        const double det = item.world.at(0, 0) * (item.world.at(1, 1) * item.world.at(2, 2) - item.world.at(1, 2) * item.world.at(2, 1))
                         - item.world.at(0, 1) * (item.world.at(1, 0) * item.world.at(2, 2) - item.world.at(1, 2) * item.world.at(2, 0))
                         + item.world.at(0, 2) * (item.world.at(1, 0) * item.world.at(2, 1) - item.world.at(1, 1) * item.world.at(2, 0));
        const bool flipped = (!v4 || item.twoSidedLighting) && det < 0;
        p.flipped = flipped;
        const bool cull = !item.backside && !item.wireframe;
        const bool twoSided = !v4 && item.twoSidedLighting;
        const double faces = (flipped ? -1.0 : 1.0) * (1 + (cull ? 1 : 0) + (twoSided ? 2 : 0));
        // SSAO (R4P§1.1): opaque V4 items read the opaque layer; semi-transparent whole
        // surfaces (the SSR pre-pass already holds some of them as opaque) their own layer.
        if (aoTex && v4Material && !item.wireframe && !item.maskSource && item.drawColour && item.depthWrite && item.gbufferWrite) {
            if (!item.transparent || item.sharpOpaque || (preMaterial && ssrSurface(item)))
                p.aoLayer = 1;
            else if (d->pre.pipelineT && item.alpha > 1.0 / 255 && !(item.texture && item.texture->hasAlpha) && item.mesh && !item.mesh->vertexAlpha
                     && item.material.kind != MaterialInfo::Invisible) {
                p.aoLayer = 2;
                anyAoLayerT = true;
            }
        }
        // An opaque Sharp text takes the depth step of its place among the opaque items (DrawItem::sharpPlace).
        double depthOrder = sharpItem && item.sharpOpaque && item.sharpPlace != -1 ? item.sharpPlace : double(n);
        // A text's shadow behind the text's plane takes the step of its text's first item
        // (DrawItem::textShadowBehind): an opaque text is drawn in the opaque pass, its blended
        // shadow many items later, and the steps between them would lift the shadow over it.
        if (item.textShadowBehind) {
            if (const auto parts = scene.textPartsOf.constFind(item.owner); parts != scene.textPartsOf.cend())
                for (const int m : *parts)
                    if (m < n && !scene.items[m].textShadowBehind)
                        depthOrder = std::min(depthOrder, double(m));
        }
        // The scene's depth function (RG§2.2): LEQUAL — at equal depth the later item wins, each
        // item a step nearer than the one before; LESS — the earlier one wins, each a step
        // farther. The compare op stays LessOrEqual so that an item's own passes (its depth
        // first, then its colour) still meet; ZBUFFER_READ 1 still disables the test.
        const double stepSign = scene.v4.laterWinsAtEqualDepth(v4) ? 1.0 : -1.0;
        put4(u.extra, faces, stepSign * DepthStep * depthOrder, p.aoLayer, item.receiverAlpha);
        // The light mask's two 16-bit halves (R4H§8) and the Masking weights (RK§7: the amounts applied).
        put4(u.idColor, double(item.lightMask & 0xFFFF), double(item.lightMask >> 16), item.maskTonemap, item.maskGamma);
        const MaterialInfo &m = item.material;
        put4(u.ambient, m.ambient);
        put4(u.diffuse, m.diffuse);
        put4(u.specular, m.specular);
        put4(u.emission, m.emission);
        // An unlit classic material: its colour (RM§3) in the slot of the V4 base colour.
        put4(u.base, m.kind == MaterialInfo::Classic && !m.lit ? classicUnlit(m) : m.base);
        put4(u.v4diffuse, m.v4Diffuse);
        put4(u.params, m.shininess, item.alpha, double(m.kind), m.lit ? 1 : 0);
        // SSR of a REFLECTIVE Invisible catcher (PIM§6.3) as of a PBR surface
        // (below): the pre-pass flag and the trace roughness.
        if (ssrTex && invisible && ssrReflects(item))
            put4(u.v4LightDir[2], 1, ssrRoughness(item), 0, 0);
        std::array<QRhiTexture *, V4SlotCount> slotTex = whiteSlots;
        std::array<QRhiSampler *, V4SlotCount> slotSamplers = plainSlots;
        std::array<QRhiTexture *, LayerBindings> layerTex = whiteLayers;
        std::array<QRhiSampler *, LayerBindings> layerSamplers = plainLayers;
        QRhiBuffer *itemLights = d->lightsUbuf;
        QRhiTexture *itemEnvTex = envTex;
        if (v4Material) {
            // Texture Slot layers (PTS§5): one atlas of the slot images and one
            // RGBA32F row of their parameters (scene.frag, layerAtlas / layerParams).
            if (!item.textureLayers.isEmpty()) {
                const TextureSlotImages &ts = d->textureSlotImages(item.textureLayers);
                if (!ts.atlas.isNull()) {
                    layerTex[0] = texture(ts.atlas, false);
                    layerTex[1] = texture(ts.params, false);
                    layerSamplers[0] = layerSamplers[1] = d->sampler(QRhiSampler::Nearest, false, true, true);
                }
            }
            // The lit V4 parameters (R4M); the Phong colours carry their intensities.
            put4(u.ambient, m.v4Ambient);
            put4(u.specular, m.v4Specular);
            int mask = 0;
            for (int i = 0; i < V4SlotCount; ++i) {
                const std::optional<TextureInfo> &t = item.v4Maps.slot[size_t(i)];
                if (!t || t->image.isNull())
                    continue;
                mask |= 1 << i;
                slotTex[size_t(i)] = textureOf(*t);
                slotSamplers[size_t(i)] = d->sampler(t->filter == TextureInfo::Nearest ? QRhiSampler::Nearest : QRhiSampler::Linear, t->mipmaps, t->clampU, t->clampV);
            }
            put4(u.v4A, m.roughness, m.roughnessScale, m.metallic, m.metallicScale);
            put4(u.v4B, m.normalMapIntensity, m.aoIntensity, m.baseColorSrgb ? 1 : 0, mask);
            put4(u.v4Emissive, m.emissive);
            // Image-based lighting of PBR (R4E§1, §3): the environment is sampled
            // at Ry(θ)·dir, θ = scene + material rotation; the scale is scene ×
            // material intensity / 100.
            // Alpha Fresnel (R4M§6) in the free v4LightDir[1]: p, range.
            if (m.kind == MaterialInfo::Pbr && m.alphaFresnelPower > 0)
                put4(u.v4LightDir[1], m.alphaFresnelPower, m.alphaFresnelRange[0], m.alphaFresnelRange[1], 0);
            // SSR (R4P§2) in the free v4LightDir[2]: x REFLECTIVE on an item of an
            // SSR frame, y the roughness of the trace (pre-pass).
            if (ssrTex && ssrReflects(item))
                put4(u.v4LightDir[2], 1, ssrRoughness(item), 0, 0);
            // Refraction (R4H§3, R2-6) in the free v4LightDir[3]: x REFRACTIVE_INDEX,
            // y the material's ENVIRONMENT_INTENSITY (not the scene's).
            // A material's own ENVIRONMENT image replaces the scene's for all of
            // it, also in a scene without an environment (R4M§2.1).
            const PrefilteredEnvironment *itemEnv = env;
            if (v4 && m.kind == MaterialInfo::Pbr && m.environment && m.environment.get() != env) {
                if (const Private::MaterialEnv *me = materialEnv(*m.environment, lu)) {
                    itemEnv = m.environment.get();
                    itemLights = me->lights;
                    itemEnvTex = me->tex;
                }
            }
            if (itemEnv && m.kind == MaterialInfo::Pbr && m.refractiveIndex > 0)
                put4(u.v4LightDir[3], m.refractiveIndex, m.environmentIntensity, 0, 0);
            if (itemEnv && m.kind == MaterialInfo::Pbr) {
                const double theta = radians(scene.v4.environmentRotation + m.environmentRotation);
                put4(u.v4LightDir[0], std::cos(theta), std::sin(theta), scene.v4.environmentIntensity / 100 * m.environmentIntensity, 0);
            }
        }
        const TextureInfo *tex = item.texture ? &*item.texture : nullptr;
        // Environment codes of scene.frag: 0 modulate, 1 decal, 2 blend, 3 add, 4 add signed,
        // 5 replace (and INTERPOLATE outside a unit chain: its factor is 0), 6 INTERPOLATE (MTX§5).
        const bool chain = item.chainMaterialAlpha >= 0 && tex && !v4;
        auto envCode = [chain](const TextureInfo &t) {
            switch (t.environment) {
            case TextureInfo::Decal: return 1;
            case TextureInfo::Blend: return 2;
            case TextureInfo::Add: return 3;
            case TextureInfo::AddSigned: return 4;
            case TextureInfo::Replace: return 5;
            case TextureInfo::Interpolate: return chain ? 6 : 5;
            default: return 0;
            }
        };
        const int env = tex ? envCode(*tex) : 0;
        // .w: 0 the vertex coordinates, 1 LINEAR, 3 … 6 a generated classic mapping (RT§2.6).
        put4(u.flags, v4 ? 1 : 0, tex ? 1 : 0, env, !tex ? 0 : tex->generated ? tex->generated : tex->linearMapping ? 1 : 0);
        if (tex) {
            // .w: the anisotropic rate and level bias of a glyph atlas (TE§3.3), 0 for every other texture.
            put4(u.texRow0, tex->affine[0], tex->affine[1], tex->affine[2], tex->stream ? std::clamp(tex->anisotropy, 0.0, 16.0) : 0);
            put4(u.texRow1, tex->affine[3], tex->affine[4], tex->affine[5], tex->stream ? tex->lodBias : 0);
            // .w: the image's format for the classic environment (RT§2.5.1); the constant colour's
            // alpha is not used by any environment.
            put4(u.constColor, tex->constant[0], tex->constant[1], tex->constant[2], tex->v4 ? tex->constant[3] : double(tex->format));
        } else {
            put4(u.texRow0, 1, 0, 0, 0);
            put4(u.texRow1, 0, 1, 0, 0);
        }
        // Classic multitexturing (MTX§3 – §5): the chain's texels are 0 the lowest unit (`tex`),
        // 1 … 3 the further units (bindings 5 … 7, the V4 slots a classic item does not use).
        std::array<QRhiTexture *, 3> unitTex{nullptr, nullptr, nullptr};
        std::array<QRhiSampler *, 3> unitSamplers{nullptr, nullptr, nullptr};
        put4(u.mtxUnit, -1, -1, -1, -1);
        put4(u.mtx, 0, -1, 0, -1);
        // The material alpha (template v4 accessors of shader stages) in mtxFormat.w, and in
        // mtxRow0[0].w the part of it the item alpha applies after the stage.
        const double matAlpha = m.kind == MaterialInfo::Classic ? m.alpha : 1;
        const bool matAlphaInItem = !chain && !(tex && env == 5 && m.kind == MaterialInfo::Classic);
        put4(u.mtxFormat, 0, 0, 0, matAlpha);
        u.mtxRow0[0][3] = float(matAlphaInItem ? matAlpha : 1);
        if (tex && !v4 && !tex->stream) {
            const int further = chain ? std::min<int>(3, int(item.textureUnits.size())) : 0;
            const std::array<const TextureInfo *, 4> texel{tex, further > 0 ? &item.textureUnits[0] : nullptr, further > 1 ? &item.textureUnits[1] : nullptr,
                                                           further > 2 ? &item.textureUnits[2] : nullptr};
            std::array<double, 4> unitAt{-1, -1, -1, -1}; // unit − 1 → texel index
            for (int i = 0; i <= further; ++i)
                unitAt[size_t(std::clamp(texel[size_t(i)]->unit, 0, 3))] = i;
            put4(u.mtxUnit, unitAt[0], unitAt[1], unitAt[2], unitAt[3]);
            // INTERPOLATE's other operand: −1 the previous result (ALL), a texel index, 4 white
            // (a unit without a texture in this stack).
            auto operand = [&](const TextureInfo &t) -> double {
                if (t.sourceUnit < 0)
                    return -1;
                return unitAt[size_t(t.sourceUnit)] >= 0 ? unitAt[size_t(t.sourceUnit)] : 4;
            };
            put4(u.mtx, further, chain ? item.chainMaterialAlpha : -1, tex->blendFactor, operand(*tex));
            double formats[3] = {0, 0, 0};
            for (int i = 0; i < further; ++i) {
                const TextureInfo &t = *texel[size_t(i + 1)];
                put4(u.mtxRow0[i], t.affine[0], t.affine[1], t.affine[2], u.mtxRow0[i][3]);
                put4(u.mtxRow1[i], t.affine[3], t.affine[4], t.affine[5], 0);
                put4(u.mtxParams[i], envCode(t), t.generated ? t.generated : t.linearMapping ? 1 : 0, t.blendFactor, operand(t));
                formats[i] = t.format;
                if (t.live > 0 || !t.image.isNull()) {
                    unitTex[size_t(i)] = textureOf(t);
                    unitSamplers[size_t(i)] = d->sampler(t.filter == TextureInfo::Nearest ? QRhiSampler::Nearest : QRhiSampler::Linear, t.mipmaps, t.clampU, t.clampV);
                }
            }
            put4(u.mtxFormat, formats[0], formats[1], formats[2], matAlpha);
        }
        for (size_t i = 0; i < unitTex.size(); ++i)
            if (unitTex[i]) {
                slotTex[i] = unitTex[i];
                slotSamplers[i] = unitSamplers[i];
            }
        const int lights = std::min<int>(int(scene.lights.size()), MaxLights);
        // A mask source draws only coverage (.w = 2): scene.frag shades it as the item it is and
        // discards the fragments whose final alpha is below the threshold of RK§1.3; both of
        // its faces mask, and it is not clipped.
        put4(u.counts, lights, v4LightCount, item.vertexColorReplaces ? 1 : item.mesh && item.mesh->vertexFlat ? (item.mesh->vertexMaterial ? 5 : 3) : item.mesh && item.mesh->vertexMaterial ? 4 : item.mesh && item.mesh->vertexTint ? 2 : 0, item.maskSource ? 2 : 0);
        for (int i = 0; i < lights; ++i) {
            const SceneLightInfo &l = scene.lights[i];
            put4(u.lightPos[i], l.position.x, l.position.y, l.position.z, l.type);
            put4(u.lightDir[i], l.direction.x, l.direction.y, l.direction.z, l.cutoff);
            put4(u.lightColor[i], l.diffuse[0], l.diffuse[1], l.diffuse[2], l.exponent);
        }
        // Classic shader stage: kind, the target size and its y orientation for
        // positions in % of the frame (bottom-left origin).
        QRhiTexture *maskTex = d->white;
        QRhiSampler *maskSampler = plainSampler;
        if (item.shader && item.shader->stageClass && item.shader->stageClass->stageId > 0) {
            // A shader plugin's stage: its variant of the pipeline, its uniform rows, its
            // texture as binding 2, the frame for positions in % of it (SKA§10.2).
            const StageBinding &st = *item.shader;
            if (d->stageShader(st.stageClass->stageId).isValid()) {
                p.stage = st.stageClass->stageId;
                p.stageOffset = stageUsed * stageStride;
                std::memcpy(d->stageData.data() + p.stageOffset, st.uniforms.data(), StageBlockSize);
                ++stageUsed;
                // .x: the item's texture is an image, not a text's glyph atlas (the texel hook, SKA§30).
                put4(u.stageInfo, tex && !tex->stream ? 1 : 0, size.width(), size.height(), rhi->isYUpInFramebuffer() ? 1 : 0);
                if (st.textureCount > 0 && !st.textures[0].isNull()) {
                    maskTex = texture(st.textures[0], false);
                    const bool clamp = st.samplers[0] == OBC_SAMPLER_LINEAR_CLAMP || st.samplers[0] == OBC_SAMPLER_NEAREST_CLAMP;
                    const bool nearest = st.samplers[0] == OBC_SAMPLER_NEAREST_CLAMP || st.samplers[0] == OBC_SAMPLER_NEAREST_REPEAT;
                    maskSampler = d->sampler(nearest ? QRhiSampler::Nearest : QRhiSampler::Linear, false, clamp, clamp);
                }
            }
        }
        if (sharpItem) // the frame, for the quads' dilation by pixels (scene.vert)
            put4(u.stageInfo, 0, size.width(), size.height(), rhi->isYUpInFramebuffer() ? 1 : 0);
        // B4f (PB4F§1, §2, §7, §9).
        {
            const int planes = item.maskSource ? 0 : std::min<int>(6, int(item.clipPlanes.size()));
            for (int i = 0; i < planes; ++i)
                put4(u.clipPlanes[i], item.clipPlanes[i][0], item.clipPlanes[i][1], item.clipPlanes[i][2], item.clipPlanes[i][3]);
            double rectOn = 0;
            if (item.windowRect) {
                // Window Mask (PWM§3, §6): whole pixels of the output frame, drawn as a test of
                // the pixel (every sample of it is in or out); a frame of another size takes the
                // rectangle's edges scaled to its nearest pixel boundaries [I]. A Mask Source
                // carries a rectangle only where the window limits it (V3, PWM§5). gl_FragCoord
                // is y-up where the framebuffer is.
                const auto &r = *item.windowRect; // left right top bottom, top-down
                const QSize out = scene.outputSize;
                const int W = size.width(), H = size.height();
                auto edge = [](int v, int from, int to) { return from == to || from <= 0 ? double(v) : double(std::llround(double(v) * to / from)); };
                const double x0 = edge(r[0], out.width(), W), x1 = edge(r[1], out.width(), W);
                double y0 = edge(r[2], out.height(), H), y1 = edge(r[3], out.height(), H);
                if (rhi->isYUpInFramebuffer()) {
                    const double t0 = H - y1, t1 = H - y0;
                    y0 = t0;
                    y1 = t1;
                }
                put4(u.screenRect, x0, y0, x1, y1);
                rectOn = 1;
            }
            int projection = 0;
            if (item.projection && !tex) {
                projection = item.projection->applyMaterial ? 1 : 2;
                putMatrix(u.projector, item.projection->viewProjection.toQMatrix());
            }
            if (item.glowSplat) {
                put4(u.glowColor, item.glowColor);
                const double aspect = size.height() > 0 ? double(size.width()) / size.height() : 1;
                put4(u.glowOffset, 2 * item.glowOffset[0] / (1080 * aspect), 2 * item.glowOffset[1] / 1080, 0, 0);
            }
            put4(u.b4f, planes, rectOn, item.glowSplat ? 1 : 0, projection);
        }
        // Expert render modes (render/expert-blending.md XB§4): V4 outputs the straight colour for
        // the states that take it (glowOffset.z 1), or blends an advanced equation in the shader
        // (2, the mode in w) over the destination `advDest` (binding 2, Target::adv) at its pixel
        // (stageInfo.yz the frame). Without the segmented layout an advanced mode draws as BLEND.
        p.renderMode = item.glowSplat ? rendermode::Blend : item.renderMode;
        if (v4 && rendermode::shaderBlended(p.renderMode) && !(tg.adv && !item.maskSource))
            p.renderMode = rendermode::Blend;
        if (v4 && rendermode::shaderBlended(p.renderMode)) {
            put4(u.glowOffset, 0, 0, 2, p.renderMode);
            put4(u.stageInfo, 0, size.width(), size.height(), rhi->isYUpInFramebuffer() ? 1 : 0);
            maskTex = tg.advDest;
            maskSampler = plainSampler;
        } else if (v4 && rendermode::straightColour(p.renderMode)) {
            put4(u.glowOffset, 0, 0, 1, 0);
        }
        if (p.instBuf) {
            // A particle set (SKA§34.1): the quads' axes in the item's space (u.projector columns 0, 1),
            // the atlas (column 2), vertex mapping of the sprite uv (the texture transform applies), and
            // glowColor = (the set's time, 1, 0, −alpha mask threshold) (scene.frag, stage template 5).
            const ParticleSet &set = *item.particles;
            Vec3d ax{1, 0, 0}, ay{0, 1, 0};
            if (set.settings.billboard == OBC_BILLBOARD_PLANE_XZ) {
                ay = {0, 0, -1};
            } else if (set.settings.billboard == OBC_BILLBOARD_CAMERA) {
                const Vec3d right{particleView.at(0, 0), particleView.at(0, 1), particleView.at(0, 2)};
                const Vec3d up{particleView.at(1, 0), particleView.at(1, 1), particleView.at(1, 2)};
                bool invertible = false;
                const Mat4d inv = item.world.inverted(&invertible);
                if (invertible) {
                    ax = inv.mapVector(right).normalized();
                    ay = inv.mapVector(up).normalized();
                }
            }
            std::fill(std::begin(u.projector), std::end(u.projector), 0.0f);
            u.projector[0] = float(ax.x), u.projector[1] = float(ax.y), u.projector[2] = float(ax.z);
            u.projector[4] = float(ay.x), u.projector[5] = float(ay.y), u.projector[6] = float(ay.z);
            u.projector[8] = float(std::max<uint32_t>(1, set.settings.tiles_h));
            u.projector[9] = float(std::max<uint32_t>(1, set.settings.tiles_v));
            u.b4f[3] = 0;
            u.flags[3] = 0;
            u.extra[0] = 1; // both sides of a sprite show (no culling, no two-sided lighting)
            put4(u.glowColor, float(set.time), 1, 0, set.settings.alpha_threshold > 0 ? -std::min(set.settings.alpha_threshold, 1.0f) : 0.0f);
        }
        // The item's uniforms into the ring (one upload per frame); the
        // bindings are shared by every item with the same textures.
        p.offset = quint32(prepared.size()) * stride;
        std::memcpy(d->ringData.data() + p.offset, &u, sizeof(DrawUniforms));

        // Texture and sampler.
        QRhiTexture *t = d->white;
        QRhiSampler *sampler = plainSampler;
        if (tex && (tex->stream || !tex->image.isNull())) {
            t = textureOf(*tex);
            const QRhiSampler::Filter f = tex->filter == TextureInfo::Nearest ? QRhiSampler::Nearest : QRhiSampler::Linear;
            sampler = d->sampler(f, tex->mipmaps, tex->clampU, tex->clampV);
        } else if (item.projection && !item.projection->texture.image.isNull()) {
            t = texture(item.projection->texture.image, false); // the projector's texture (PB4F§9)
            sampler = d->sampler(QRhiSampler::Linear, false, true, true);
        }
        // The extended variant for layers and shadow frames (not for shader-plugin
        // stages: their composed shader is the plain one, notes R2h part 2).
        p.ext = v4 && !p.stage && (shadowPlan.active() || layerTex[0] != d->white) && extLayout();
        // The texture-unit chain variant (MTX§4, §5: several units, INTERPOLATE with a factor); a
        // drawing with one unit keeps the plain one. Stages carry the chain in their template.
        p.mt = !v4 && !p.stage && tex && !tex->stream && item.chainMaterialAlpha >= 0 && d->fsMt.isValid();
        if (sharpItem && !sharpLayout(p.ext)) { // cannot be: the layouts are made from loaded shaders
            p.sharpVbuf = nullptr;
            p.sharpIndexCount = 0;
        }
        p.srb = bindings(d->ring, itemLights, itemEnvTex, t, sampler, maskTex, maskSampler, slotTex, slotSamplers, layerTex, layerSamplers, p.ext,
                         p.sharpVbuf != nullptr);
        p.tex = t;
        p.sampler = sampler;
        if (options.idPass) {
            DrawUniforms iu = u;
            put4(iu.counts, 0, 0, 0, 1);
            const QColor c = idColour(int(n));
            put4(iu.idColor, c.redF(), c.greenF(), c.blueF(), 1);
            std::memcpy(d->idRingData.data() + p.offset, &iu, sizeof(DrawUniforms));
            p.idSrb = bindings(d->idRing, d->lightsUbuf, envTex, d->white, plainSampler, d->white, plainSampler, whiteSlots, plainSlots, whiteLayers, plainLayers, false);
        }
        prepared.append(p);
    }
    if (!prepared.isEmpty()) {
        const quint32 bytes = quint32(prepared.size()) * stride;
        updates->updateDynamicBuffer(d->ring, 0, bytes, d->ringData.constData());
        if (stageUsed > 1)
            updates->updateDynamicBuffer(d->stageRing, 0, stageUsed * stageStride, d->stageData.constData());
        if (options.idPass)
            updates->updateDynamicBuffer(d->idRing, 0, bytes, d->idRingData.constData());
    }
    d->recordSkins(cb); // the new poses, before the first pass that draws them

    // Pipelines by state, kept with the target.
    // TransparentColour: a transparent item's colour, RGB only, depth-tested; Key: its
    // alpha, accumulated over everything without the depth test (RG§2 step 3).
    enum Pass { Colour, DepthOnly, Id, TransparentColour, Key };
    // A shader-plugin stage is a variant of the colour pipelines (one per stage class, SKM§3.5).
    // A mask target (RK§1) is a variant with the stencil test of its layers:
    // drawn where none of them is set (stencil read mask = the layers, ref 0).
    // `ext`: the OBC_EXTENDED variant and layout (Texture Slot layers, shadow maps).
    // `additive`: the Glow splats (PB4F§1): colour added, destination alpha kept.
    // `keyed`: the variants of an item whose key is not simply its alpha (DrawItem::plainKey(),
    // render sequence S§13.1): RgbOnly — a Colour pass that leaves the key alone; KeyTested — a
    // Key pass with the depth test (an opaque item's key, drawn after its colour); KeyScaled —
    // a Key pass whose source alpha is multiplied by the blend constant (DrawItem::keyScale).
    // KeyAdd — the key is added (min(1, key + α·scale), DrawItem::keyAdditive) instead of
    // blended over the key below.
    enum Keyed { RgbOnly = 1, KeyTested = 2, KeyScaled = 4, KeyAdd = 8 };
    // The drawn item's Expert depth options (DrawItem::depthWrite / depthTest): bit 0 no depth
    // write, bit 1 no depth test; not for the Id pass (picking sees the item as drawn in place).
    int itemDepth = 0;
    // The drawn item's Expert render mode (Prepared::renderMode, XB§4): the colour state of its
    // colour passes and, in V4, its key's; and whether the pass draws into the fill target
    // (Target::adv): the colours as on the output, the alpha F = α·α + F·(1 − α) for every mode
    // (XB§4.3, XB-Q3), no key.
    int itemMode = rendermode::Blend;
    bool intoFill = false;
    bool itemMt = false; // the item's Prepared::mt
    bool itemParticle = false; // the item draws a particle set (Prepared::instBuf): instanced quads
    // `sharp`: the OBC_SHARP variants and the vertex layout of a Sharp text's quads (TV§7.1).
    auto pipeline = [&](Pass pass, bool lines, bool depthWrite, int stage = 0, quint8 maskTarget = 0, bool ext = false,
                        bool additive = false, QRhiGraphicsPipeline::CullMode rasterCull = QRhiGraphicsPipeline::None,
                        int keyed = 0, bool sharp = false) -> QRhiGraphicsPipeline * {
        const int depth = pass == Id ? 0 : itemDepth;
        const int mode = pass == Id || pass == DepthOnly || additive ? rendermode::Blend : itemMode;
        const bool fill = intoFill && pass != Id;
        const bool mt = itemMt && !sharp && !ext && !stage;
        if (fill && (pass == Key || additive))
            return nullptr; // the fill target has no key; the Glow splats are V3 only
        if (v4 && pass == Key && rendermode::advanced(mode))
            return nullptr; // V4 ADV_* modes write no key (XB§4.3)
        const quint64 modeKey = mode == rendermode::Blend ? 0 : mode == rendermode::Invalid ? 1 : quint64(mode + 2); // 0 … 32
        const quint64 key = quint64(quint32(rasterCull)) << 32 | modeKey << 34 | quint64(int(pass)) << 40 | quint64(keyed) << 48
                          | quint64(depth) << 56 | quint64(sharp ? 1 : 0) << 60 | quint64(fill ? 1 : 0) << 61 | quint64(mt ? 1 : 0) << 62
                          | quint64(itemParticle && !sharp ? 1 : 0) << 63
                          | quint32(((lines ? 2 : 0) + (depthWrite ? 1 : 0)) + 16 * stage + (int(maskTarget) << 22) + (ext ? 1 << 30 : 0)
                                    + (additive ? 1 << 21 : 0));
        if (QRhiGraphicsPipeline *ps = tg.pipelines.value(key))
            return ps;
        const QShader &fs = sharp ? (ext ? d->fsSharpExt : d->fsSharp) : stage ? d->stageShader(stage) : ext ? d->fsExt : mt ? d->fsMt : d->fs;
        QRhiShaderResourceBindings *srbLayout = sharp ? sharpLayout(ext) : ext ? d->layoutSrbExt : d->layoutSrb;
        if (!fs.isValid() || !srbLayout)
            return nullptr;
        QRhiGraphicsPipeline *ps = rhi->newGraphicsPipeline();
        const bool particle = itemParticle && !sharp;
        const QShader &vs = sharp ? d->vsSharp : particle ? (mt || stage ? d->vsParticleMt : d->vsParticle) : mt || stage ? d->vsMt : d->vs;
        ps->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, fs}});
        QRhiVertexInputLayout layout;
        if (particle) {
            layout.setBindings({{2 * sizeof(float)}, {16 * sizeof(float), QRhiVertexInputBinding::PerInstance}});
            layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0},
                                  {1, 1, QRhiVertexInputAttribute::Float4, 0},
                                  {1, 2, QRhiVertexInputAttribute::Float4, 4 * sizeof(float)},
                                  {1, 3, QRhiVertexInputAttribute::Float4, 8 * sizeof(float)},
                                  {1, 4, QRhiVertexInputAttribute::Float4, 12 * sizeof(float)}});
        } else if (sharp) {
            layout.setBindings({{quint32(sizeof(SharpVertex))}});
            layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                                  {0, 1, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)},
                                  {0, 2, QRhiVertexInputAttribute::Float2, 6 * sizeof(float)},
                                  {0, 3, QRhiVertexInputAttribute::Float4, 8 * sizeof(float)},
                                  {0, 4, QRhiVertexInputAttribute::Float4, 12 * sizeof(float)},
                                  {0, 5, QRhiVertexInputAttribute::Float4, 16 * sizeof(float)},
                                  {0, 6, QRhiVertexInputAttribute::Float4, 20 * sizeof(float)}});
        } else {
            layout.setBindings({{VertexStride}});
            layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                                  {0, 1, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)},
                                  {0, 2, QRhiVertexInputAttribute::Float2, 6 * sizeof(float)},
                                  {0, 3, QRhiVertexInputAttribute::Float4, 8 * sizeof(float)},
                                  {0, 4, QRhiVertexInputAttribute::Float3, 12 * sizeof(float)}});
        }
        ps->setVertexInputLayout(layout);
        ps->setShaderResourceBindings(srbLayout);
        ps->setRenderPassDescriptor(pass == Id ? tg.idRp : fill ? tg.fillRp : tg.rp);
        ps->setSampleCount(pass == Id ? 1 : tg.samples);
        ps->setTopology(lines ? QRhiGraphicsPipeline::Lines : QRhiGraphicsPipeline::Triangles);
        ps->setCullMode(rasterCull);
        ps->setDepthTest((pass != Key || (keyed & KeyTested)) && !(depth & 2));
        ps->setDepthOp(QRhiGraphicsPipeline::LessOrEqual); // later in tree order wins at equal depth (RG§2)
        ps->setDepthWrite(depthWrite && pass != Key && !(depth & 1));
        if (maskTarget && pass != Id) {
            QRhiGraphicsPipeline::StencilOpState st;
            st.failOp = st.depthFailOp = st.passOp = QRhiGraphicsPipeline::Keep;
            st.compareOp = QRhiGraphicsPipeline::Equal;
            ps->setStencilTest(true);
            ps->setStencilFront(st);
            ps->setStencilBack(st);
            ps->setStencilReadMask(maskTarget);
            ps->setStencilWriteMask(0);
        }
        QRhiGraphicsPipeline::TargetBlend blend;
        if (pass == Colour && additive) {
            blend.enable = true;
            blend.srcColor = blend.dstColor = QRhiGraphicsPipeline::One;
            blend.srcAlpha = QRhiGraphicsPipeline::Zero;
            blend.dstAlpha = QRhiGraphicsPipeline::One;
        } else if (pass == Colour || pass == TransparentColour || pass == Key) {
            blend.enable = true;
            blend.srcColor = v4 ? QRhiGraphicsPipeline::One : QRhiGraphicsPipeline::SrcAlpha;
            blend.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            blend.srcAlpha = QRhiGraphicsPipeline::One;
            blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            if (pass == TransparentColour || (pass == Colour && (keyed & RgbOnly)))
                blend.colorWrite = QRhiGraphicsPipeline::R | QRhiGraphicsPipeline::G | QRhiGraphicsPipeline::B;
            else if (pass == Key)
                blend.colorWrite = QRhiGraphicsPipeline::A;
            if (pass == Key && (keyed & KeyScaled)) {
                // key = α · scale + key_dst · (1 − α): the item's key replaces what it covers [I].
                blend.srcAlpha = QRhiGraphicsPipeline::ConstantAlpha;
                ps->setFlags(ps->flags() | QRhiGraphicsPipeline::UsesBlendConstants);
            }
            if (pass == Key && (keyed & KeyAdd))
                blend.dstAlpha = QRhiGraphicsPipeline::One; // key = min(1, key_dst + α · scale) (RQ§2)
        } else if (pass == DepthOnly) {
            blend.colorWrite = {};
        }
        if ((pass == Colour || pass == TransparentColour) && !additive && mode != rendermode::Blend)
            applyRenderMode(blend, mode, v4);
        if (v4 && pass == Key && mode == rendermode::Invalid)
            blend.dstAlpha = QRhiGraphicsPipeline::Zero; // an invalid mode replaces the key: K' = α (XB§4.3)
        if (fill && (pass == Colour || pass == TransparentColour)) {
            blend.colorWrite = QRhiGraphicsPipeline::R | QRhiGraphicsPipeline::G | QRhiGraphicsPipeline::B | QRhiGraphicsPipeline::A;
            blend.srcAlpha = QRhiGraphicsPipeline::SrcAlpha;
            blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            blend.opAlpha = QRhiGraphicsPipeline::Add;
        }
        ps->setTargetBlends({blend});
        if (!ps->create()) {
            delete ps;
            return nullptr;
        }
        tg.pipelines.insert(key, ps);
        return ps;
    };
    // Mask sources (RK§1.3, measured): their coverage into the stencil layers, no colour,
    // no depth test and no depth write (the mask is in screen space, independent of depth
    // and tree order), both faces. `set`: the bits of `layers` become 1 (cut), else 0 (an
    // inverted layer starts cut everywhere and the source uncuts it). The fragment shader
    // is the item's own (with its shader-plugin stage), so that fragments below the alpha
    // threshold are discarded. The stencil is per sample of a multisampled target, V3 and
    // V4 alike (RK§1.7): the edge of the hole is the complement of the geometry's edge.
    auto maskPipeline = [&](bool lines, quint8 layers, bool set, bool ext, int stage, bool mt) -> QRhiGraphicsPipeline * {
        mt = mt && !ext && !stage;
        const qint64 key = -1 - qint64((lines ? 1 : 0) | (set ? 2 : 0) | (int(layers) << 2) | (ext ? 1 << 12 : 0) | (intoFill ? 1 << 13 : 0)
                                       | (mt ? 1 << 14 : 0))
                         - (qint64(stage) << 16);
        if (QRhiGraphicsPipeline *ps = tg.pipelines.value(quint64(key)))
            return ps;
        const QShader &fs = stage ? d->stageShader(stage) : ext ? d->fsExt : mt ? d->fsMt : d->fs;
        if (!fs.isValid())
            return nullptr;
        QRhiGraphicsPipeline *ps = rhi->newGraphicsPipeline();
        ps->setShaderStages({{QRhiShaderStage::Vertex, mt || stage ? d->vsMt : d->vs}, {QRhiShaderStage::Fragment, fs}});
        QRhiVertexInputLayout layout;
        layout.setBindings({{VertexStride}});
        layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                              {0, 1, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)},
                              {0, 2, QRhiVertexInputAttribute::Float2, 6 * sizeof(float)},
                              {0, 3, QRhiVertexInputAttribute::Float4, 8 * sizeof(float)},
                              {0, 4, QRhiVertexInputAttribute::Float3, 12 * sizeof(float)}});
        ps->setVertexInputLayout(layout);
        ps->setShaderResourceBindings(ext ? d->layoutSrbExt : d->layoutSrb);
        ps->setRenderPassDescriptor(intoFill ? tg.fillRp : tg.rp);
        ps->setSampleCount(tg.samples);
        ps->setTopology(lines ? QRhiGraphicsPipeline::Lines : QRhiGraphicsPipeline::Triangles);
        ps->setCullMode(QRhiGraphicsPipeline::None);
        ps->setDepthTest(false);
        ps->setDepthWrite(false);
        QRhiGraphicsPipeline::StencilOpState st;
        st.failOp = st.depthFailOp = QRhiGraphicsPipeline::Keep;
        st.passOp = QRhiGraphicsPipeline::Replace;
        st.compareOp = QRhiGraphicsPipeline::Always;
        ps->setStencilTest(true);
        ps->setStencilFront(st);
        ps->setStencilBack(st);
        ps->setStencilReadMask(0xFF);
        ps->setStencilWriteMask(layers);
        ps->setFlags(ps->flags() | QRhiGraphicsPipeline::UsesStencilRef); // 0xFF to set, 0 to clear
        QRhiGraphicsPipeline::TargetBlend blend;
        blend.colorWrite = {};
        ps->setTargetBlends({blend});
        if (!ps->create()) {
            delete ps;
            return nullptr;
        }
        tg.pipelines.insert(quint64(key), ps);
        return ps;
    };
    const bool masks = scene.maskTargets;

    // Every variant a frame can need, created with the target: none is
    // compiled in the middle of playback (an item turning transparent, NF§2.3).
    // The wireframe (lines) variants only when the frame draws lines: they
    // double the first frame of a new target (≈ 3 ms of program link each on
    // GL), which the take of a V4 scene must fit into a few frame periods
    // (QUESTIONS.md, implementation notes R2c); a later wireframe item creates
    // them on demand. Likewise the shader-plugin stage variants: only those of
    // the stages the frame's items use (each links a full scene.frag; creating
    // them for every loaded stage class cost ≈ 10 links, implementation notes
    // R2d), a stage that appears later on demand.
    if (tg.pipelines.isEmpty()) {
        bool anyLines = false;
        QVarLengthArray<int, 8> stages;
        for (const Prepared &p : prepared) {
            anyLines = anyLines || p.lines;
            if (p.stage > 0 && !stages.contains(p.stage))
                stages.append(p.stage);
        }
        for (bool lines : {false, true}) {
            if (lines && !anyLines)
                continue;
            pipeline(Colour, lines, true);
            pipeline(DepthOnly, lines, true);
            if (tg.ids)
                pipeline(Id, lines, true);
            pipeline(TransparentColour, lines, false);
            pipeline(Key, lines, false);
            for (int stage : stages) {
                pipeline(Colour, lines, true, stage);
                pipeline(TransparentColour, lines, false, stage);
                pipeline(Key, lines, false, stage);
            }
        }
    }

    // `from` … `to` (−1: the end) of the prepared items; `fill`: into the fill target (Target::adv);
    // `withMasks`: the mask layers first (once per target and frame).
    auto drawItems = [&](Pass base, qsizetype from = 0, qsizetype to = -1, bool fill = false, bool withMasks = true) {
        if (to < 0)
            to = prepared.size();
        intoFill = fill;
        QRhiGraphicsPipeline *current = nullptr;
        auto bindPipeline = [&](QRhiGraphicsPipeline *ps, quint32 stencilRef) {
            if (ps != current) {
                cb->setGraphicsPipeline(ps);
                cb->setViewport({0, 0, float(size.width()), float(size.height())});
                current = ps;
                if (masks)
                    cb->setStencilRef(stencilRef);
            }
        };
        if (masks && base == Colour && withMasks) {
            // The mask layers first (RK§1): every source, whatever its place in the tree.
            for (const Prepared &p : prepared) {
                const quint8 l = p.item->maskSource;
                if (!l)
                    continue;
                const QRhiCommandBuffer::VertexInput input(p.vbuf, 0);
                const QRhiCommandBuffer::DynamicOffset offsets[2] = {{0, p.offset}, {3, p.stageOffset}};
                for (const bool set : {true, false}) {
                    const quint8 bits = set ? quint8(l & ~scene.maskInvert) : quint8(l & scene.maskInvert);
                    QRhiGraphicsPipeline *ps = bits ? maskPipeline(p.lines, bits, set, p.ext, p.stage, p.mt) : nullptr;
                    if (!ps)
                        continue;
                    bindPipeline(ps, set ? 0xFF : 0);
                    cb->setShaderResources(p.srb, 2, offsets);
                    cb->setVertexInput(0, 1, &input, p.ibuf, 0, QRhiCommandBuffer::IndexUInt32);
                    cb->drawIndexed(p.indexCount);
                }
            }
        }
        for (qsizetype i = from; i < to; ++i) {
            const Prepared &p = prepared[i];
            if (p.item->maskSource)
                continue; // never drawn on the output (RK§1)
            if (!p.ibuf && !p.sharpVbuf && !p.instBuf)
                continue;
            if (p.instBuf && base == Id)
                continue; // picking does not hit the particles (SKA§34.1)
            itemDepth = (p.item->depthWrite ? 0 : 1) | (p.item->depthTest ? 0 : 2);
            itemMode = base == Id ? rendermode::Blend : p.renderMode;
            itemMt = p.mt;
            itemParticle = p.instBuf != nullptr;
            const bool transparent = p.item->transparent;
            const quint8 target = masks ? p.item->maskTarget : 0;
            const QRhiCommandBuffer::VertexInput input(p.vbuf, 0);
            const QRhiCommandBuffer::DynamicOffset offsets[2] = {{0, p.offset}, {3, p.stageOffset}};
            auto draw = [&](QRhiGraphicsPipeline *ps, QRhiShaderResourceBindings *srb) {
                if (!ps)
                    return;
                bindPipeline(ps, 0);
                cb->setShaderResources(srb, 2, offsets);
                if (p.instBuf) {
                    const QRhiCommandBuffer::VertexInput inputs[2] = {{d->particleQuad, 0}, {p.instBuf, 0}};
                    cb->setVertexInput(0, 2, inputs, d->particleQuadIndex, 0, QRhiCommandBuffer::IndexUInt32);
                    cb->drawIndexed(6, p.instances);
                    return;
                }
                cb->setVertexInput(0, 1, &input, p.ibuf, 0, QRhiCommandBuffer::IndexUInt32);
                cb->drawIndexed(p.indexCount);
            };
            if (p.item->glowSplat) { // after everything, no depth write (PB4F§1)
                if (base != Id)
                    draw(pipeline(Colour, p.lines, false, 0, target, p.ext, true), p.srb);
                continue;
            }
            if (base == Id) {
                draw(pipeline(Id, p.lines, true), p.idSrb);
                continue;
            }
            if (p.sharpVbuf) {
                // Sharp text (TV§7.1): its quads, blended by the glyphs' coverage, with the depth
                // written by the colour draw (a flat text hides nothing of itself). A text that is
                // opaque but for its edges is one draw, its key under the depth test like an opaque
                // geometry's; a blended one adds its key first, without the test, as blended items do.
                const DrawItem &it = *p.item;
                const QRhiCommandBuffer::VertexInput quads(p.sharpVbuf, 0);
                auto drawSharp = [&](QRhiGraphicsPipeline *ps, bool scaledKey = false) {
                    if (!ps)
                        return;
                    bindPipeline(ps, 0);
                    if (scaledKey)
                        cb->setBlendConstants(QColor::fromRgbF(0, 0, 0, float(std::clamp(it.keyScale, 0.0, 1.0))));
                    cb->setShaderResources(p.srb, 2, offsets);
                    cb->setVertexInput(0, 1, &quads, d->sharpIbuf, 0, QRhiCommandBuffer::IndexUInt32);
                    cb->drawIndexed(p.sharpIndexCount);
                };
                const auto none = QRhiGraphicsPipeline::None;
                // An additive key (RQ§2) differs from the blended one only where α·scale < 1.
                const int add = it.keyAdditive && (!it.sharpOpaque || it.keyScale < 1) ? KeyAdd : 0;
                if (!it.plainKey() || add) {
                    if (it.sharpOpaque) {
                        if (it.drawColour)
                            drawSharp(pipeline(Colour, false, true, 0, target, p.ext, false, none, RgbOnly, true));
                        if (it.drawKey)
                            drawSharp(pipeline(Key, false, false, 0, target, p.ext, false, none, KeyScaled | KeyTested | add, true), true);
                    } else {
                        if (it.drawKey)
                            drawSharp(pipeline(Key, false, false, 0, target, p.ext, false, none, KeyScaled | add, true), true);
                        if (it.drawColour)
                            drawSharp(pipeline(TransparentColour, false, true, 0, target, p.ext, false, none, 0, true));
                    }
                } else if (it.sharpOpaque) {
                    drawSharp(pipeline(Colour, false, true, 0, target, p.ext, false, none, 0, true));
                } else {
                    drawSharp(pipeline(Key, false, false, 0, target, p.ext, false, none, 0, true));
                    drawSharp(pipeline(TransparentColour, false, true, 0, target, p.ext, false, none, 0, true));
                }
                continue;
            }

            // Texture text on its plane (DrawItem::depthWithColour, TE§14): nothing of the item
            // hides anything else of it, so no depth pass has to come first — the colour draw
            // writes the depth, one draw less per item. With the shadow in the same item
            // (Mesh::vertexFlat) this is also what keeps the shadow: its quads are behind the
            // text's and come first in the mesh, and a depth pass of the whole item before the
            // colour would hide it under the text's quads.
            const bool oneDraw = transparent && p.item->depthWithColour && !p.lines;
            // An additive key (RQ§2) differs from the blended one only where α·scale < 1.
            const int addKey = p.item->keyAdditive && p.item->drawKey && (transparent || p.item->keyScale < 1) ? KeyAdd : 0;
            if (!p.item->plainKey() || addKey) {
                // The key is not the item's alpha (render sequence S§13.1, Key function PC§4.3):
                // colour and key in passes of their own. An item without colour (Key DRAW_RGB
                // off) writes no depth either: it hides nothing [I].
                const DrawItem &it = *p.item;
                auto drawKey = [&](bool tested, bool lines) {
                    QRhiGraphicsPipeline *ps = it.drawKey ? pipeline(Key, lines, false, p.stage, target, p.ext, false, QRhiGraphicsPipeline::None,
                                                                     KeyScaled | (tested ? KeyTested : 0) | addKey)
                                                          : nullptr;
                    if (!ps)
                        return;
                    bindPipeline(ps, 0);
                    cb->setBlendConstants(QColor::fromRgbF(0, 0, 0, float(std::clamp(it.keyScale, 0.0, 1.0))));
                    draw(ps, p.srb);
                };
                if (!transparent) {
                    if (it.drawColour)
                        draw(pipeline(Colour, p.lines, true, p.stage, target, p.ext, false, QRhiGraphicsPipeline::None, RgbOnly), p.srb);
                    drawKey(true, p.lines);
                } else if (it.backside && !p.lines) {
                    const auto front = p.flipped ? QRhiGraphicsPipeline::Back : QRhiGraphicsPipeline::Front;
                    const auto back = p.flipped ? QRhiGraphicsPipeline::Front : QRhiGraphicsPipeline::Back;
                    if (it.drawColour) {
                        draw(pipeline(TransparentColour, false, false, p.stage, target, p.ext, false, front), p.srb);
                        draw(pipeline(TransparentColour, false, false, p.stage, target, p.ext, false, back), p.srb);
                    }
                    drawKey(false, false);
                    if (it.drawColour)
                        draw(pipeline(DepthOnly, false, true, 0, target, p.ext), p.srb);
                } else if (oneDraw) {
                    drawKey(false, p.lines);
                    if (it.drawColour)
                        draw(pipeline(TransparentColour, p.lines, true, p.stage, target, p.ext), p.srb);
                } else {
                    drawKey(false, p.lines);
                    if (it.drawColour) {
                        draw(pipeline(DepthOnly, p.lines, true, 0, target, p.ext), p.srb);
                        draw(pipeline(TransparentColour, p.lines, false, p.stage, target, p.ext), p.srb);
                    }
                }
                continue;
            }
            if (!transparent) {
                draw(pipeline(Colour, p.lines, true, p.stage, target, p.ext), p.srb);
                continue;
            }
            if (p.item->backside && !p.lines) {
                // Back face culling off (Expert, PRX§1): both sides show, the back
                // ones first; the depth follows for what is drawn after the item [I].
                // The rasteriser's front is the shader's gl_FrontFacing.
                const auto front = p.flipped ? QRhiGraphicsPipeline::Back : QRhiGraphicsPipeline::Front;
                const auto back = p.flipped ? QRhiGraphicsPipeline::Front : QRhiGraphicsPipeline::Back;
                draw(pipeline(TransparentColour, false, false, p.stage, target, p.ext, false, front), p.srb);
                draw(pipeline(TransparentColour, false, false, p.stage, target, p.ext, false, back), p.srb);
                draw(pipeline(Key, false, false, p.stage, target, p.ext), p.srb);
                draw(pipeline(DepthOnly, false, true, 0, target, p.ext), p.srb);
                continue;
            }
            // Transparent items: a depth-only pass first, so that each item
            // shows its nearest surface once (m3_alpha50; R-G1) [I]. The key is
            // not depth-tested: every transparent layer adds to it, also one
            // hidden behind a nearer transparent surface (RG§2) [U].
            draw(pipeline(Key, p.lines, false, p.stage, target, p.ext), p.srb);
            if (oneDraw) {
                draw(pipeline(TransparentColour, p.lines, true, p.stage, target, p.ext), p.srb);
                continue;
            }
            draw(pipeline(DepthOnly, p.lines, true, 0, target, p.ext), p.srb);
            draw(pipeline(TransparentColour, p.lines, false, p.stage, target, p.ext), p.srb);
        }
        itemDepth = 0;
        itemMode = rendermode::Blend;
        intoFill = false;
        itemMt = false;
        itemParticle = false;
    };

    const QColor clear(0, 0, 0, 0); // transparent black (RM§7)
    if (shadowPlan.active()) {
        // The shadow maps (R4H§4.3): each caster's depth into the tiles of
        // the lights its LIGHTS bits select, with the light's polygon offset.
        Private::ShadowPass &sp = d->shadow;
        if (sp.srbRing != d->ring) {
            sp.dropSrbs();
            sp.srbRing = d->ring;
        }
        auto shadowPipeline = [&](double factor, double units, bool translucent) -> QRhiGraphicsPipeline * {
            const QPair<float, int> key(float(factor), int(std::lround(units)) * 2 + (translucent ? 1 : 0));
            if (QRhiGraphicsPipeline *ps = sp.pipelines.value(key))
                return ps;
            QRhiGraphicsPipeline *ps = rhi->newGraphicsPipeline();
            ps->setShaderStages({{QRhiShaderStage::Vertex, d->shadowVs}, {QRhiShaderStage::Fragment, d->shadowFs}});
            QRhiVertexInputLayout layout;
            layout.setBindings({{VertexStride}});
            layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                                  {0, 1, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)},
                                  {0, 2, QRhiVertexInputAttribute::Float2, 6 * sizeof(float)},
                                  {0, 3, QRhiVertexInputAttribute::Float4, 8 * sizeof(float)}});
            ps->setVertexInputLayout(layout);
            ps->setShaderResourceBindings(sp.layout);
            ps->setRenderPassDescriptor(sp.rp);
            ps->setCullMode(QRhiGraphicsPipeline::None);
            ps->setDepthTest(true);
            ps->setDepthOp(QRhiGraphicsPipeline::LessOrEqual);
            QRhiGraphicsPipeline::TargetBlend tb;
            if (!translucent) {
                // Opaque casters: depth only.
                ps->setDepthWrite(true);
                ps->setDepthBias(int(std::lround(units))); // glPolygonOffset(FACTOR, UNITS) [I]
                ps->setSlopeScaledDepthBias(key.first);
                tb.colorWrite = {};
            } else {
                // Translucent casters in front of the opaque depth (R4H§4.3a): the
                // transmittance multiplies (rgb · src), the depth keeps the nearest (min).
                ps->setDepthWrite(false);
                tb.enable = true;
                tb.srcColor = QRhiGraphicsPipeline::Zero;
                tb.dstColor = QRhiGraphicsPipeline::SrcColor;
                tb.opColor = QRhiGraphicsPipeline::Add;
                tb.srcAlpha = QRhiGraphicsPipeline::One;
                tb.dstAlpha = QRhiGraphicsPipeline::One;
                tb.opAlpha = QRhiGraphicsPipeline::Min;
            }
            ps->setTargetBlends({tb});
            if (!ps->create()) {
                delete ps;
                return nullptr;
            }
            sp.pipelines.insert(key, ps);
            return ps;
        };
        auto shadowSrb = [&](QRhiTexture *t, QRhiSampler *smp) {
            QRhiShaderResourceBindings *&b = sp.srbs[qMakePair(t, smp)];
            if (!b) {
                b = rhi->newShaderResourceBindings();
                b->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, d->ring, sizeof(DrawUniforms)),
                                QRhiShaderResourceBinding::sampledTexture(1, fragment, t, smp),
                                QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(2, stages, sp.ubuf, ShadowBlockSize)});
                b->create();
            }
            return b;
        };
        cb->beginPass(sp.rt, QColor::fromRgbF(1, 1, 1, 1), {1.0f, 0}, updates); // transmittance 1, translucent depth far
        updates = nullptr;
        const quint32 blockStride = quint32(rhi->ubufAligned(ShadowBlockSize));
        for (const ShadowLightPlan &sl : shadowPlan.lights) {
            for (int m = sl.first; m < sl.first + sl.count; ++m) {
                const ShadowMapPlan &mp = shadowPlan.maps[m];
                // Opaque casters (and the opaque texels of the others) write depth; then the
                // translucent texels of transparent items darken by their alpha (R4H§4.3a).
                for (int pass = 0; pass < 2; ++pass) {
                    QRhiGraphicsPipeline *ps = shadowPipeline(mp.offsetFactor, mp.offsetUnits, pass == 1);
                    if (!ps)
                        continue;
                    cb->setGraphicsPipeline(ps);
                    cb->setViewport({float(mp.tile.x()), float(mp.tile.y()), float(mp.tile.width()), float(mp.tile.height())});
                    for (const Prepared &p : prepared) {
                        const DrawItem &it = *p.item;
                        if (!it.castsShadow || it.maskSource || p.lines || !p.ibuf || !(it.casterLights & (1u << std::min(sl.bit, 31))))
                            continue;
                        if (pass == 1 && (!it.transparent || it.sharpOpaque))
                            continue;
                        const QRhiCommandBuffer::DynamicOffset offsets[2] = {{0, p.offset}, {2, quint32(2 * m + pass) * blockStride}};
                        const QRhiCommandBuffer::VertexInput input(p.vbuf, 0);
                        cb->setShaderResources(shadowSrb(p.tex ? p.tex : d->white, p.sampler ? p.sampler : plainSampler), 2, offsets);
                        cb->setVertexInput(0, 1, &input, p.ibuf, 0, QRhiCommandBuffer::IndexUInt32);
                        cb->drawIndexed(p.indexCount);
                    }
                }
            }
        }
        cb->endPass();
    }
    if (prePass) {
        // The geometry pre-pass (README §3 step 3): the opaque, non-wireframe
        // items' view normal and depth, then the passes before the lighting (SSAO).
        Private::PrePass &pp = d->pre;
        if (!pp.srb || pp.srbRing != d->ring) {
            delete pp.srb;
            pp.srb = rhi->newShaderResourceBindings();
            pp.srb->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, d->ring, sizeof(DrawUniforms)),
                                 QRhiShaderResourceBinding::uniformBuffer(1, fragment, pp.ubuf)});
            pp.srb->create();
            pp.srbRing = d->ring;
        }
        if (!updates)
            updates = rhi->nextResourceUpdateBatch(); // the shadow pass took the frame's batch
        updates->updateDynamicBuffer(pp.ubuf, 0, 64, scene.camera.viewMatrix().toQMatrix().constData());
        cb->beginPass(pp.rt, clear, {1.0f, 0}, updates);
        updates = nullptr;
        cb->setGraphicsPipeline(pp.pipeline);
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        for (const Prepared &p : prepared) {
            // A REFLECTIVE Invisible catcher (transparent pass) gives SSR its
            // normal, depth and roughness here (plugins/im.md PIM§6.3).
            const bool catcher = preMaterial && p.item->material.kind == MaterialInfo::Invisible && ssrReflects(*p.item);
            if ((p.item->transparent && !p.item->sharpOpaque && !catcher && !(preMaterial && ssrSurface(*p.item))) || p.lines || !p.ibuf || p.item->maskSource
                || !p.item->drawColour || !p.item->depthWrite || !p.item->gbufferWrite) // key only, Expert: no SSR / SSAO surface
                continue;
            const QRhiCommandBuffer::DynamicOffset offset{0, p.offset};
            const QRhiCommandBuffer::VertexInput input(p.vbuf, 0);
            cb->setShaderResources(pp.srb, 1, &offset);
            cb->setVertexInput(0, 1, &input, p.ibuf, 0, QRhiCommandBuffer::IndexUInt32);
            cb->drawIndexed(p.indexCount);
        }
        cb->endPass();
        if (anyAoLayerT && pp.pipelineT) {
            if (!pp.srbT || pp.srbTRing != d->ring) {
                delete pp.srbT;
                pp.srbT = rhi->newShaderResourceBindings();
                pp.srbT->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, d->ring, sizeof(DrawUniforms)),
                                      QRhiShaderResourceBinding::uniformBuffer(1, fragment, pp.ubuf),
                                      QRhiShaderResourceBinding::sampledTexture(2, fragment, pp.normalDepth,
                                                                                d->sampler(QRhiSampler::Nearest, false, true, true))});
                pp.srbT->create();
                pp.srbTRing = d->ring;
            }
            cb->beginPass(pp.rtT, clear, {1.0f, 0});
            cb->setGraphicsPipeline(pp.pipelineT);
            cb->setViewport({0, 0, float(size.width()), float(size.height())});
            for (const Prepared &p : prepared) {
                if (p.aoLayer != 2 || p.lines || !p.ibuf)
                    continue;
                const QRhiCommandBuffer::DynamicOffset offset{0, p.offset};
                const QRhiCommandBuffer::VertexInput input(p.vbuf, 0);
                cb->setShaderResources(pp.srbT, 1, &offset);
                cb->setVertexInput(0, 1, &input, p.ibuf, 0, QRhiCommandBuffer::IndexUInt32);
                cb->drawIndexed(p.indexCount);
            }
            cb->endPass();
        }
        PostInputs in;
        in.normalDepth = pp.normalDepth;
        if (anyAoLayerT && pp.pipelineT) {
            in.normalDepthT = pp.normalDepthT;
            in.alphaT = pp.alphaT;
        }
        in.material = pp.material;
        in.depth = pp.depth;
        in.size = size;
        in.projection = postCorr * scene.camera.projectionMatrix().toQMatrix();
        in.view = scene.camera.viewMatrix().toQMatrix();
        // What a ray-traced reflection shades its hits with (RtReflections.h).
        QList<QRhiTexture *> itemTextures;
        QList<QRhiBuffer *> itemSkinBuffers;
        if (preMaterial && d->rtCapable) {
            itemTextures.fill(nullptr, scene.items.size());
            itemSkinBuffers.fill(nullptr, scene.items.size());
            for (const Prepared &p : prepared) {
                itemTextures[p.item - scene.items.constData()] = p.tex;
                if (p.skinnedOnCard)
                    itemSkinBuffers[p.item - scene.items.constData()] = p.vbuf;
            }
            in.itemTextures = &itemTextures;
            in.itemSkinBuffers = &itemSkinBuffers;
            in.environment = d->envTex;
            in.dfg = d->dfgTex;
        }
        if (!d->post.record(PostPass::Stage::BeforeLighting, rhi, cb, scene, in, nullptr, error))
            return false;
    }
    // The stencil holds the mask layers (RK§1): inverted layers start cut.
    // Render sequences other than AUTO_KEY (RQ§2): the frame starts as the background colour with
    // its key (V3: BACKGROUND*COLOR*ALPHA; V4: 0, FULLSCREEN 1 — every blend keeps a key of 1).
    // V4: the colour is a linear value (0.2 0.3 0.4 shows as 123 147 168, RQ§1).
    QColor sceneClear = clear;
    if (scene.renderSequence != RenderSequence::AutoKey) {
        auto ch = [&](double c) { return float(std::clamp(c, 0.0, 1.0)); };
        sceneClear = QColor::fromRgbF(ch(scene.background[0]), ch(scene.background[1]), ch(scene.background[2]),
                                      float(std::clamp(double(scene.background[3]), 0.0, 1.0)));
    }
    const QRhiDepthStencilClearValue depthClear{1.0f, masks ? quint32(scene.maskInvert) : 0u};
    cb->beginPass(tg.rt, sceneClear, depthClear, updates);
    // FOREGROUND_GRAPHICS_TARGET other than DVE: the graphics are out of the composite (GMA§2.5 [I]).
    auto drawEnvBackground = [&] {
        cb->setGraphicsPipeline(tg.envBgPipeline);
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        cb->setShaderResources(d->envBgSrb);
        cb->draw(3);
    };
    if (envBackground)
        drawEnvBackground();
    if (scene.graphics && tg.adv) {
        // Advanced render modes (Target::adv, XB§4.2): before each item blended in the shader,
        // the fill target catches up with the items before it and its image becomes the item's
        // destination; the output pass then resumes. The fill target holds the same colours
        // (its pipelines differ in the alpha only), so Cd is the output's and Ad the fill alpha.
        qsizetype drawn = 0, filled = 0;
        bool fillStarted = false, mainMasked = false, fillMasked = false;
        for (qsizetype i = 0; i < prepared.size(); ++i) {
            if (!rendermode::shaderBlended(prepared[i].renderMode) || prepared[i].item->maskSource)
                continue;
            drawItems(Colour, drawn, i, false, drawn == 0 && !mainMasked);
            mainMasked = true;
            cb->endPass();
            cb->beginPass(fillStarted ? tg.fillRtKeep : tg.fillRt, sceneClear, depthClear);
            if (!fillStarted && envBackground)
                drawEnvBackground();
            fillStarted = true;
            drawItems(Colour, filled, i, true, filled == 0 && !fillMasked);
            fillMasked = true;
            QRhiResourceUpdateBatch *copy = rhi->nextResourceUpdateBatch();
            cb->endPass();
            copy->copyTexture(tg.advDest, tg.fillRes);
            cb->beginPass(tg.rtKeep, sceneClear, depthClear, copy);
            drawn = i;
            filled = i; // the item itself is drawn into the fill target with the next segment
        }
        drawItems(Colour, drawn, -1, false, !mainMasked);
    } else if (scene.graphics) {
        drawItems(Colour);
    }
    QRhiResourceUpdateBatch *readback = nullptr;
    if (colourRead) {
        readback = rhi->nextResourceUpdateBatch();
        readback->readBackTexture({v4 ? tg.output : tg.colour}, colourRead);
    }
    // Live channels as DVEs (LI§4.2) are composited after the frame is complete:
    // the read-back then follows that pass.
    // With the image zones and the DVEs over the graphics (GMA§2.5, §2.6).
    LivePass::Composite composite;
    composite.under = scene.dves;
    composite.over = scene.dvesOver;
    composite.background = {scene.backgroundPicture.image, scene.backgroundPicture.picture};
    composite.foreground = {scene.foregroundPicture.image, scene.foregroundPicture.picture};
    for (auto it = scene.channelPictures.cbegin(); it != scene.channelPictures.cend(); ++it)
        composite.images.insert(it.key(), {it->image, it->picture});
    if (!options.imageChannels) {
        // A front / back layer scene draws no Image channel (IC§4.8).
        auto none = [](QList<codec::LiveChannelSettings> &l) {
            l.removeIf([](const codec::LiveChannelSettings &c) { return c.kind == codec::MediaKind::Image; });
        };
        none(composite.under);
        none(composite.over);
    }
    // Show DVE Channels: the placeholders of the editor views only (GMA§2.2).
    composite.placeholders = options.dvePlaceholders && scene.showDveChannels;
    const bool dvePass = !composite.isEmpty();
    cb->endPass(v4 || dvePass ? nullptr : readback);
    if (tg.triangle) {
        // RESOLVE*FILTER TRIANGLE (R4H§7): the multisample texture → the colour target.
        QRhiResourceUpdateBatch *ru = rhi->nextResourceUpdateBatch();
        const float rp[4] = {float(size.width()), float(size.height()), float(tg.samples), 0};
        ru->updateDynamicBuffer(tg.resolveUbuf, 0, sizeof rp, rp);
        cb->beginPass(tg.resolveRt, clear, {1.0f, 0}, ru);
        cb->setGraphicsPipeline(tg.resolvePipeline);
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        cb->setShaderResources(tg.resolveSrb);
        cb->draw(3);
        cb->endPass();
    }
    if (maskActive) {
        // Masking (RK§7): per pixel the amounts of tone mapping (r) and gamma
        // correction (g) applied, into a single-sample target made when a scene
        // first masks: (1, 1) where nothing or an item without the built-in is,
        // the weights of the nearest opaque item otherwise. Blended items do not
        // write them (RK§7: a half-transparent masked item is drawn unmasked).
        Private::MaskPass &mp = d->maskPass;
        if (!d->maskFs.isValid())
            d->maskFs = loadShader(QStringLiteral("mask.frag"));
        if (d->maskFs.isValid() && (mp.size != size || !mp.rt)) {
            mp.release();
            mp.size = size;
            auto own = [&mp](auto *r) {
                mp.owned.append(r);
                return r;
            };
            mp.tex = own(rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget));
            QRhiRenderBuffer *depth = own(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1));
            if (!mp.tex->create() || !depth->create())
                return fail(QStringLiteral("cannot create the masking target"));
            QRhiTextureRenderTargetDescription desc{QRhiColorAttachment(mp.tex)};
            desc.setDepthStencilBuffer(depth);
            mp.rt = own(rhi->newTextureRenderTarget(desc));
            mp.rp = own(mp.rt->newCompatibleRenderPassDescriptor());
            mp.rt->setRenderPassDescriptor(mp.rp);
            mp.rt->create();
            QRhiShaderResourceBindings *layout = own(rhi->newShaderResourceBindings());
            layout->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, d->layoutUbuf, sizeof(DrawUniforms))});
            layout->create();
            for (bool opaque : {true}) { // blended items do not write the weights
                QRhiGraphicsPipeline *ps = own(rhi->newGraphicsPipeline());
                ps->setShaderStages({{QRhiShaderStage::Vertex, d->vs}, {QRhiShaderStage::Fragment, d->maskFs}});
                QRhiVertexInputLayout layoutIn;
                layoutIn.setBindings({{VertexStride}});
                layoutIn.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                                        {0, 1, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)},
                                        {0, 2, QRhiVertexInputAttribute::Float2, 6 * sizeof(float)},
                                        {0, 3, QRhiVertexInputAttribute::Float4, 8 * sizeof(float)},
                                        {0, 4, QRhiVertexInputAttribute::Float3, 12 * sizeof(float)}});
                ps->setVertexInputLayout(layoutIn);
                ps->setShaderResourceBindings(layout);
                ps->setRenderPassDescriptor(mp.rp);
                ps->setCullMode(QRhiGraphicsPipeline::None);
                ps->setDepthTest(true);
                ps->setDepthOp(QRhiGraphicsPipeline::LessOrEqual);
                ps->setDepthWrite(opaque);
                if (!ps->create())
                    return fail(QStringLiteral("cannot create the masking pipeline"));
                (opaque ? mp.opaque : mp.transparent) = ps;
            }
        }
        if (mp.rt) {
            if (!mp.srb || mp.srbRing != d->ring) {
                delete mp.srb;
                mp.srb = rhi->newShaderResourceBindings();
                mp.srb->setBindings({QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, d->ring, sizeof(DrawUniforms))});
                mp.srb->create();
                mp.srbRing = d->ring;
            }
            cb->beginPass(mp.rt, QColor::fromRgbF(1.0f, 1.0f, 0.0f, 1.0f), {1.0f, 0});
            {
                cb->setGraphicsPipeline(mp.opaque);
                cb->setViewport({0, 0, float(size.width()), float(size.height())});
                for (const Prepared &p : prepared) {
                    const DrawItem &it = *p.item;
                    if (it.maskSource || !p.ibuf || (it.transparent && !it.sharpOpaque))
                        continue;
                    const QRhiCommandBuffer::DynamicOffset offset{0, p.offset};
                    const QRhiCommandBuffer::VertexInput input(p.vbuf, 0);
                    cb->setShaderResources(mp.srb, 1, &offset);
                    cb->setVertexInput(0, 1, &input, p.ibuf, 0, QRhiCommandBuffer::IndexUInt32);
                    cb->drawIndexed(p.indexCount);
                }
            }
            cb->endPass();
        }
    }
    if (d->usesHistory) {
        // The frame's colour becomes the history of the next (SSR, R4P§2).
        PostInputs in;
        in.colour = tg.colour;
        in.size = size;
        in.projection = postCorr * scene.camera.projectionMatrix().toQMatrix();
        in.view = scene.camera.viewMatrix().toQMatrix();
        d->post.endFrame(rhi, cb, scene, in);
    }
    if (v4) {
        // The effects after the resolve (R4P§3–5: bloom, light glares,
        // chromatic aberration) on the linear HDR colour, before the colour pipeline.
        QRhiTexture *outSource = tg.colour;
        if (post) {
            PostInputs in;
            in.colour = tg.colour;
            in.normalDepth = prePass ? d->pre.normalDepth : nullptr; // depth of field
            in.size = size;
            in.projection = postCorr * scene.camera.projectionMatrix().toQMatrix();
            in.view = scene.camera.viewMatrix().toQMatrix();
            QRhiTexture *result = tg.colour;
            if (!d->post.record(PostPass::Stage::AfterResolve, rhi, cb, scene, in, &result, error))
                return false;
            outSource = result;
        }
        // The output pass's bindings over the post chain's result and the
        // Masking weights (R4H§9), made when first used.
        QRhiShaderResourceBindings *outSrb = tg.outSrb;
        QRhiTexture *outMask = maskActive && d->maskPass.rt ? d->maskPass.tex : d->white;
        if (outSource != tg.colour || outMask != d->white) {
            if (tg.outPostGeneration != postTargetGeneration()) {
                for (QRhiShaderResourceBindings *b : tg.outSrbs)
                    delete b;
                tg.outSrbs.clear();
                tg.outPostGeneration = postTargetGeneration();
            }
            QRhiShaderResourceBindings *&b = tg.outSrbs[qMakePair(outSource, outMask)];
            if (!b) {
                QRhiSampler *nearest = d->sampler(QRhiSampler::Nearest, false, true, true);
                b = rhi->newShaderResourceBindings();
                b->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, d->outUbuf),
                                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, outSource, nearest),
                                QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, d->lut, nearest),
                                QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, outMask, nearest)});
                b->create();
            }
            outSrb = b;
        }
        // The output pass (R4T§5–7): the resolved linear frame → the encoded
        // bytes; with FXAA into the LDR target, then FXAA into the output (R4H§7).
        cb->beginPass(fxaaPass ? tg.ldrRt : tg.outRt, clear, {1.0f, 0});
        cb->setGraphicsPipeline(tg.outPipeline);
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        cb->setShaderResources(outSrb);
        cb->draw(3);
        if (fxaaPass) {
            cb->endPass();
            QRhiResourceUpdateBatch *fu = rhi->nextResourceUpdateBatch();
            const float fp[4] = {float(size.width()), float(size.height()), 1.0f / size.width(), 1.0f / size.height()};
            fu->updateDynamicBuffer(tg.fxaaUbuf, 0, sizeof fp, fp);
            cb->beginPass(tg.outRt, clear, {1.0f, 0}, fu);
            cb->setGraphicsPipeline(tg.fxaaPipeline);
            cb->setViewport({0, 0, float(size.width()), float(size.height())});
            cb->setShaderResources(tg.fxaaSrb);
            cb->draw(3);
        }
        cb->endPass(dvePass ? nullptr : readback);
    }
    if (dvePass) {
        // The output stage (LI§4.2): the DVE rectangles under the finished frame (V3 the
        // colour target, V4 the encoded output), both premultiplied with the key in alpha.
        if (!d->livePass().record(cb, v4 ? tg.output : tg.colour, composite, d->frame, readback, error))
            return false;
    }
    if (options.idPass) {
        cb->beginPass(tg.idRt, QColor(0, 0, 0, 255), {1.0f, 0});
        drawItems(Id);
        QRhiResourceUpdateBatch *idReadback = nullptr;
        if (idRead) {
            idReadback = rhi->nextResourceUpdateBatch();
            idReadback->readBackTexture({tg.idTex}, idRead);
        }
        cb->endPass(idReadback);
    }
    return true;
}

void SceneRenderer::atlasUploads(quint64 *uploads, quint64 *bytes) const
{
    if (uploads)
        *uploads = d->streamUploads;
    if (bytes)
        *bytes = d->streamBytes;
}

void SceneRenderer::evaluateGfxAhead(qint64 nextNs)
{
    if (!d->rootGfx && d->ownGfx)
        d->ownGfx->ahead(nextNs);
}

void SceneRenderer::endFrame()
{
    if (!d->rootGfx && d->ownGfx)
        d->ownGfx->endFrame();
    // Release meshes and textures no frame used for a while.
    bool released = false;
    for (auto it = d->meshKeys.begin(); it != d->meshKeys.end();)
        it = d->frame - it->used > Private::EvictAfter ? d->meshKeys.erase(it) : std::next(it);
    QSet<quint64> evicted;
    for (auto it = d->gpuMeshes.begin(); it != d->gpuMeshes.end();) {
        if (d->frame - it->used > Private::EvictAfter) {
            if (it->skin)
                d->pendingSkins.removeAll(it->skin);
            it->release();
            evicted.insert(it.key());
            it = d->gpuMeshes.erase(it);
        } else {
            ++it;
        }
    }
    if (!evicted.isEmpty())
        for (auto o = d->ownerKeys.begin(); o != d->ownerKeys.end();)
            o = evicted.contains(o.value()) ? d->ownerKeys.erase(o) : std::next(o);
    for (auto it = d->particleBuffers.begin(); it != d->particleBuffers.end();) {
        if (d->frame - it->used > Private::EvictAfter) {
            delete it->buf;
            it = d->particleBuffers.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = d->sharpMeshes.begin(); it != d->sharpMeshes.end();) {
        if (d->frame - it->used > Private::EvictAfter) {
            delete it->vbuf;
            it = d->sharpMeshes.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = d->streams.begin(); it != d->streams.end();) {
        if (d->frame - it->used > Private::EvictStreamsAfter) {
            delete it->tex;
            it = d->streams.erase(it);
            released = true;
        } else {
            ++it;
        }
    }
    for (auto *list : {&d->textures, &d->placeholders})
        for (auto it = list->begin(); it != list->end();) {
            if (d->frame - it->used > Private::EvictTexturesAfter) {
                delete it->tex;
                it = list->erase(it);
                released = true;
            } else {
                ++it;
            }
        }
    if (released)
        ++d->generation;
}

namespace {

QImage toImage8(const QRhiReadbackResult &r, bool flip)
{
    QImage img(reinterpret_cast<const uchar *>(r.data.constData()), r.pixelSize.width(), r.pixelSize.height(),
               QImage::Format_RGBA8888);
    QImage copy = img.copy();
    return flip ? copy.flipped(Qt::Vertical) : copy;
}

} // namespace

QImage SceneRenderer::colourImage(const QRhiReadbackResult &colourRead, bool keepAlpha) const
{
    const bool flip = d->rhi->isYUpInFramebuffer();
    if (colourRead.data.isEmpty())
        return {};
    // V3: the RGBA8 target; V4: the output pass's encoded RGBA8 (outputTexture()). A
    // read-back of the linear V4 target (colourTexture()) is encoded here instead.
    const QRhiTexture::Format format = colourRead.format == QRhiTexture::RGBA8 ? QRhiTexture::RGBA8 : d->target.format;
    if (format == QRhiTexture::RGBA8) {
        QImage image = toImage8(colourRead, flip);
        if (!d->target.v4 && !keepAlpha) // the classic window frame is opaque
            for (int y = 0; y < image.height(); ++y) {
                uchar *line = image.scanLine(y);
                for (int x = 0; x < image.width(); ++x)
                    line[4 * x + 3] = 255;
            }
        return image;
    }
    // Linear premultiplied → encoded premultiplied RGBA8 (RM§5.3).
    QImage img(colourRead.pixelSize, QImage::Format_RGBA8888);
    const int w = colourRead.pixelSize.width(), h = colourRead.pixelSize.height();
    const bool half = format == QRhiTexture::RGBA16F;
    for (int y = 0; y < h; ++y) {
        uchar *out = img.scanLine(flip ? h - 1 - y : y);
        for (int x = 0; x < w; ++x) {
            double c[4];
            for (int k = 0; k < 4; ++k) {
                const qsizetype idx = (qsizetype(y) * w + x) * 4 + k;
                if (half)
                    c[k] = float(reinterpret_cast<const qfloat16 *>(colourRead.data.constData())[idx]);
                else
                    c[k] = reinterpret_cast<const float *>(colourRead.data.constData())[idx];
            }
            for (int k = 0; k < 3; ++k)
                out[4 * x + k] = uchar(std::lround(255.0 * v4Encode(c[k])));
            out[4 * x + 3] = uchar(std::lround(255.0 * std::clamp(c[3], 0.0, 1.0)));
        }
    }
    return img;
}

QImage SceneRenderer::idImage(const QRhiReadbackResult &r) const
{
    return r.data.isEmpty() ? QImage() : toImage8(r, d->rhi->isYUpInFramebuffer());
}

RenderResult OffscreenRenderer::render(const EvaluatedScene &scene, const RenderOptions &options)
{
    RenderResult result;
    QElapsedTimer timer;
    timer.start();
    QRhi *rhi = d->rhi.get();
    QRhiCommandBuffer *cb = nullptr;
    if (rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess) {
        result.error = QStringLiteral("beginOffscreenFrame failed");
        return result;
    }
    QRhiReadbackResult colourRead, idRead;
    if (!d->scene->record(cb, scene, options, options.readback ? &colourRead : nullptr, options.idPass ? &idRead : nullptr,
                          &result.error)) {
        rhi->endOffscreenFrame();
        return result;
    }
    result.cpuMs = timer.nsecsElapsed() / 1e6;
    rhi->endOffscreenFrame(); // waits for the GPU (offscreen frames are synchronous)
    result.frameMs = timer.nsecsElapsed() / 1e6;
    result.gpuMs = cb->lastCompletedGpuTime() * 1000.0;
    d->scene->endFrame();

    if (!options.readback) {
        result.ok = true;
        return result;
    }
    result.image = d->scene->colourImage(colourRead, options.keepAlpha);
    if (options.idPass)
        result.ids = d->scene->idImage(idRead);
    result.ok = !result.image.isNull();
    return result;
}

} // namespace obc::render
