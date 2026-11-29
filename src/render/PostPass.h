// The post effects of the V4 path (v4/README.md §3, v4/postfx-v4.md R4P):
// renderer core, not plugins (R4§4), run as an ordered chain of PostPass
// objects with one interface — inputs the HDR scene colour, the geometry
// pre-pass (view normal + depth), the colour history; output the HDR colour —
// so that SSR (after the opaque pass), fog / DOF / bloom / glares / CA (after
// the resolve) and the SDK's OBC_HOOK_POST_SCENE (SKA§10.1, after the core
// chain) slot in. A pass creates its GPU resources on first use, so a scene
// without the effect costs nothing (the first frame of a take stays short).
//
// SSAO (R4P§1) runs before the lighting pass: it writes no colour, its AO
// texture is sampled by the lighting (diffuse environment × SSAO, R4E§3).
// SSR (R4P§2) also runs before the lighting: it traces the pre-pass and
// fetches the hit radiance from the previous frame's colour (reprojected), and
// the lighting of REFLECTIVE pixels blends it in place of the environment
// specular; at the end of the frame it keeps the frame's colour as history.
#pragma once

#include "SceneEvaluator.h"

#include <QMatrix4x4>
#include <QSize>
#include <QString>

#include <array>
#include <memory>
#include <vector>

class QRhi;
class QRhiCommandBuffer;
class QRhiBuffer;
class QRhiTexture;

namespace obc::render {

struct PostInputs {
    QRhiTexture *colour = nullptr;      // HDR scene colour, linear premultiplied, single-sample (null before the lighting)
    QRhiTexture *normalDepth = nullptr; // geometry pre-pass (prepass.frag): view normal xyz, view depth w (0: empty)
    QRhiTexture *material = nullptr;    // pre-pass material (OBC_SSR variant): r roughness, g REFLECTIVE (null: none)
    QRhiTexture *depth = nullptr;       // pre-pass view depth alone (OBC_SSR variant, R32F; null: none)
    // The SSAO layer of semi-transparent surfaces (R4P§1.1; null: none this frame):
    // like normalDepth, and r their alpha.
    QRhiTexture *normalDepthT = nullptr;
    QRhiTexture *alphaT = nullptr;
    QRhiTexture *history = nullptr;     // the previous frame's HDR colour (null: none)
    // For ray-traced reflections (RtReflections.h, an OBC extension): the environment atlas
    // (null: none), the DFG table, and each draw item's colour texture as the frame prepared it.
    QRhiTexture *environment = nullptr;
    QRhiTexture *dfg = nullptr;
    const QList<QRhiTexture *> *itemTextures = nullptr;
    const QList<QRhiBuffer *> *itemSkinBuffers = nullptr; // RtFrame::itemSkinBuffers
    QSize size;                         // of colour / normalDepth
    QMatrix4x4 projection;              // view → clip, clip-space corrected
    QMatrix4x4 view;                    // world → view
};

class PostPass
{
public:
    // Where the pass runs in the frame (v4/README.md §3 steps 4, 6, 9).
    enum class Stage { BeforeLighting, AfterOpaque, AfterResolve };

    virtual ~PostPass() = default;
    virtual const char *name() const = 0;
    virtual Stage stage() const = 0;
    virtual bool enabled(const EvaluatedScene &scene) const = 0;
    virtual bool needsNormals() const { return false; }
    // The pre-pass also writes its material target (PostInputs::material).
    virtual bool needsMaterial() const { return false; }
    // Creates or resizes the pass's resources for a frame of `size` (before
    // the frame's bindings are made, so lightingTexture() is valid).
    virtual bool prepare(QRhi *rhi, const EvaluatedScene &scene, QSize size, QString *error) = 0;
    // Records the pass outside any render pass. *colour receives the HDR
    // colour it produced (in.colour when it writes none).
    virtual bool record(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in, QRhiTexture **colour,
                        QString *error) = 0;
    // A texture the lighting pass samples (SSAO: the AO), null when none.
    virtual QRhiTexture *lightingTexture() const { return nullptr; }
    // The reflection the lighting samples (SSR: radiance × weight, weight), null when none.
    virtual QRhiTexture *reflectionTexture() const { return nullptr; }
    // At the end of the frame, outside any render pass: in.colour is the
    // frame's resolved HDR colour (SSR keeps it as the next frame's history).
    virtual void endFrame(QRhi *, QRhiCommandBuffer *, const EvaluatedScene &, const PostInputs &) {}
    // The pass reads the previous frame: a still frame settles after a few more frames.
    virtual bool usesHistory() const { return false; }
    // Ray-traced reflections (v4/rt-reflections.md, an OBC extension): the reflection pass
    // traces with ray queries when asked to and able; rayTraced(): its last frame did.
    virtual void setRayTraced(bool) {}
    virtual bool rayTraced() const { return false; }
    virtual bool rayTracedStats(int * /*instances*/, int * /*meshes*/, quint64 * /*bytes*/) const { return false; }
    virtual void release() = 0;
};

class PostChain
{
public:
    PostChain(); // the core passes in R4P§0 order
    ~PostChain();
    PostChain(const PostChain &) = delete;
    PostChain &operator=(const PostChain &) = delete;

    void append(std::unique_ptr<PostPass> pass);
    bool anyEnabled(const EvaluatedScene &scene) const;
    bool needsNormals(const EvaluatedScene &scene) const;
    bool needsMaterial(const EvaluatedScene &scene) const;
    bool usesHistory(const EvaluatedScene &scene) const;
    bool prepare(QRhi *rhi, const EvaluatedScene &scene, QSize size, QString *error);
    // The enabled passes of `stage` in order; the colour flows from one to the next.
    bool record(PostPass::Stage stage, QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, PostInputs in,
                QRhiTexture **colour, QString *error);
    // The AO the lighting samples (an enabled SSAO), else null.
    QRhiTexture *lightingTexture(const EvaluatedScene &scene) const;
    // The reflection of an enabled SSR, else null.
    QRhiTexture *reflectionTexture(const EvaluatedScene &scene) const;
    void endFrame(QRhi *rhi, QRhiCommandBuffer *cb, const EvaluatedScene &scene, const PostInputs &in);
    // The reflections of GLOBALS*SSR by ray queries instead of the screen-space trace
    // (only on a device with ray tracing, RtDevice.h; the pass falls back by itself).
    void setRayTracedReflections(bool on);
    bool rayTracedReflections() const; // the last recorded reflection was ray traced
    bool rayTracedStats(int *instances, int *meshes, quint64 *bytes) const;
    void release();

private:
    std::vector<std::unique_ptr<PostPass>> m_passes;
};

std::unique_ptr<PostPass> makeSsaoPass();
std::unique_ptr<PostPass> makeSsrPass();

// SSR takes part in a frame: GLOBALS*SSR on and an opaque, lit PBR item with
// REFLECTIVE 1 (R4P§2); without one the frame has no SSR cost.
bool ssrActive(const EvaluatedScene &scene);
// Bumped whenever a pass creates a target: bindings over a pass's output
// (the output pass's) are remade when it changes.
quint64 postTargetGeneration();

// The effects after the resolve (R4P§3–5) take part in a frame: their switch
// on in a V4 scene (chromatic aberration: also a non-zero offset).
bool bloomActive(const EvaluatedScene &scene);
bool glaresActive(const EvaluatedScene &scene);
bool chromaticAberrationActive(const EvaluatedScene &scene);
// The bloom's half-resolution levels: ITERATIONS clamped to 2…5 (pfx2d_bl_it1
// = it2, pfx2d_bl_it8 ≈ five levels) [I].
int bloomLevels(const V4Settings &settings);

// Light glares (R4P§5) [I, fitted to pfx2d_glare*]: a streak's taps cover
// t ∈ [0, 1) in three thirds, one per spectral colour, each gathered to the
// middle fraction GlareFill of its third; a tap lies length · (GlareStart + t)
// frame units from its source (length = GlareLengthScale · LENGTH) and weighs
// INTENSITY × its third's GlareWeights / (taps / 3).
constexpr double GlareStart = 0.12, GlareLengthScale = 0.01581, GlareFill = 0.55;
constexpr double GlareWeights[3] = {0.003087, 0.002012, 0.000923};
constexpr double GlareTent = 1.0; // the half-resolution glare's upsample tent (texels)
struct GlareGeometry {
    std::vector<double> angles; // radians, counter-clockwise from +x on screen
    std::array<double, 2> axes{1, 1}; // uv per frame unit along x / y (y with the framebuffer's sign)
    int taps = 50;
    double length = 0; // frame units
};
GlareGeometry glareGeometry(const V4Settings &settings, QSize frame, bool yUpInFramebuffer);

// R4H§7: TAA / FXAA take part in a frame (ANTIALIASING_MODE in a V4 scene).
// TAA jitters the projection by taaJitter(frame) pixels (Halton 2, 3 over
// TaaJitterPeriod frames, JITTER 1) and a still image settles after
// TaaSettleFrames.
bool taaActive(const EvaluatedScene &scene);
bool fxaaActive(const EvaluatedScene &scene);
constexpr int TaaJitterPeriod = 8, TaaSettleFrames = 64;
std::array<double, 2> taaJitter(quint64 index);

// Depth of field (R4H§6) [I]: DEFOCUS_MODE ACTIVE with a perspective camera.
// Thin lens: f-number FSTOP (FSTOP_OVERRIDE) else FOCAL_F_STOP, focal length
// FOCAL_LENGTH (FOCAL_LENGTH_OVERRIDE) else from the vertical field of view
// on a DofSensorHeightMm sensor, millimetres = world units × 10 (world units
// in cm); the CoC in pixels is k·|z − P|/z outside the in-focus band.
bool defocusActive(const EvaluatedScene &scene);
constexpr double DofSensorHeightMm = 24, DofMillimetresPerUnit = 10, DofMinFStop = 0.5, DofMaxRadius = 32;
struct DofLens {
    double focus = 500, halfRange = 0, k = 0, scaleNear = 1, scaleFar = 1;
    int taps = 24;
};
DofLens dofLens(const CameraParams &camera, int frameHeight);
double dofCoc(const DofLens &lens, double viewDepth); // pixels; viewDepth ≤ 0: the empty background

// An item whose pixels SSR traces (R4P§2): an opaque lit PBR item with
// REFLECTIVE, or an Invisible catcher with REFLECTIVE (plugins/im.md PIM§6.3).
// In the pre-pass of an SSR frame: rays hit it (R4P§2).
bool ssrSurface(const DrawItem &item);
bool ssrReflects(const DrawItem &item);

// The roughness of an item's material the SSR trace uses (the pre-pass has
// no texture maps: a roughness map counts with its mid value) [I].
double ssrRoughness(const DrawItem &item);

// SSAO blur parameters of BLUR_KERNEL / BLUR_FACTOR / BLUR_ITERATIONS (R4P§1) [I]:
// texels of the half-resolution AO either side, the Gaussian σ, the passes.
struct SsaoBlur {
    int radius = 4, iterations = 1;
    double sigma = 2, depthTolerance = 0.1;
};
SsaoBlur ssaoBlur(const V4Settings &settings);

} // namespace obc::render
