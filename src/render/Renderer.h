// Offscreen QRhi renderer of an evaluated scene (the OBC Renderer's GPU side).
// GPU resources persist across render() calls: buffers per mesh, textures
// per image, pipelines per target; per frame only uniforms are written.
// Vulkan or OpenGL on Linux, selected by OBC_RHI (vulkan | gl); D3D and Metal
// are the natural backends elsewhere (README.md, "OBC Renderer").
//
// V3 scenes render into an RGBA8 target without multisampling: classic
// values are 8-bit linear and blending happens on them (materials-lighting.md
// §4, §5.2). V4 scenes render premultiplied linear colour into RGBA16F with
// MSAA, lit as v4/materials.md and v4/lights.md say; the output pass encodes
// the resolved frame like the engine's snapshot (v4/tonemapping.md §5–7).
#pragma once

#include "SceneEvaluator.h"

#include <QImage>
#include <QSize>
#include <QString>

#include <functional>
#include <memory>

class QOffscreenSurface;
class QRhi;
class QSurfaceFormat;
class QRhiCommandBuffer;
class QRhiResourceUpdateBatch;
class QRhiTexture;
struct QRhiReadbackResult;

namespace obc::render {

class GfxPass;

struct RenderOptions {
    QSize size{1920, 1080};
    int samples = -1;     // -1: classicSamples for V3, the largest supported ≤ 8 for V4
    // V3 with samples -1, the largest supported ≤ it. 1: the reference frames' look (no AA);
    // the live view and the program use 8, as V4 (polygon text would have stepped edges).
    int classicSamples = 1;
    bool idPass = false;  // also render a flat per-item id image (edge masks of the diff)
    bool readback = true; // false: render only (benchmarks; `image` stays null)
    // Texture uploads per frame (bytes; 0 = no limit). Over the budget, a
    // texture not yet resident is drawn with a 1 × 1 texture of its average
    // colour and uploaded in a later frame (the native view, NF§2.3).
    qint64 uploadBudget = 0;
    // A Live channel DVE without a signal is drawn as an outline (editor views,
    // live-inputs.md LI§4.2 "Show DVE Channels"); off: nothing (program, snapshots).
    bool dvePlaceholders = false;
    // Image channels drawn as DVEs (image-channels.md IC§4.8): off for a front / back layer
    // scene, which shows none.
    bool imageChannels = true;
    // OffscreenRenderer: V3 frames keep their alpha (the key) instead of being made opaque
    // (a GFX channel's picture, gfx-channels.md GFX§6).
    bool keepAlpha = false;
    // The frame's time on the steady clock (the director clocks' base): the time the GFX channels'
    // scenes are evaluated at (GfxPass.h); 0: now.
    qint64 timeNs = 0;
};

struct RenderResult {
    bool ok = false;
    QString error;
    QImage image; // RGBA8888: V3 opaque RGB (alpha 255); V4 encoded premultiplied RGBA
    QImage ids;   // RGBA8888, one colour per draw item, black background (idPass)
    double cpuMs = 0;   // resource updates and command recording
    double frameMs = 0; // the whole frame, including the wait for the GPU
    double gpuMs = 0;   // GPU time of the frame (0 when the backend has no timestamps)
};

// The scene pass on a QRhi the caller owns: records an evaluated scene into
// the renderer's own colour target (V3 RGBA8; V4 RGBA16F/32F with MSAA
// resolved into it) inside a frame the caller has begun, offscreen
// (OffscreenRenderer) or before compositing into a swapchain (the native
// view, specs/native/view.md NV§1). GPU resources persist across frames; per
// frame only uniforms are written. One instance per QRhi and thread.
class SceneRenderer
{
public:
    explicit SceneRenderer(QRhi *rhi); // the shaders come from the obcrender resources
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer &) = delete;
    SceneRenderer &operator=(const SceneRenderer &) = delete;

    bool isValid() const; // shaders loaded
    QRhi *rhi() const;
    // A renderer drawn inside another one's frame (a GFX channel's scene, GfxPass.h) draws the
    // GFX channels its scene uses with its root's pass; by default a renderer has its own.
    void setGfxPass(GfxPass *root);

    // Records the colour pass (and the id pass with options.idPass) on `cb`.
    // `readback` (optional) receives the colour / id textures when the frame
    // has completed; `extraUpdates` is merged into the first pass.
    bool record(QRhiCommandBuffer *cb, const EvaluatedScene &scene, const RenderOptions &options,
                QRhiReadbackResult *colourReadback, QRhiReadbackResult *idReadback, QString *error,
                QRhiResourceUpdateBatch *extraUpdates = nullptr);
    // Releases meshes and textures no frame used for a while; call once the
    // frame of record() was submitted.
    void endFrame();
    // The next frame will be drawn at `nextNs` (steady clock): the scenes of the GFX channels the
    // last record() drew are evaluated for it ahead, on a worker (the program's next tick).
    void evaluateGfxAhead(qint64 nextNs);
    // Textures the last record() drew with their placeholder (uploadBudget).
    int pendingUploads() const;
    // Glyph atlas pages of texture text (TE§3.3): the uploads made so far (a whole page, or the
    // cells added to one) and their bytes.
    void atlasUploads(quint64 *uploads, quint64 *bytes) const;
    // Sharp text (specs/render/text-v4.md TV§7.1): the uploads made so far — parts of the curve
    // store (one per frame that met new glyphs) with their bytes, and vertex buffers of texts'
    // quads (one per text whose content was new).
    void sharpUploads(quint64 *curveUploads, quint64 *curveBytes, quint64 *meshUploads) const;
    // The last record() read the previous frame (SSR, R4P§2): a still image
    // settles after a few more frames (SceneRenderer::SettleFrames).
    bool usesHistory() const;
    // The last record() drew a Live channel's frame (live-inputs.md LI§4): a view
    // keeps drawing while one is shown (each frame may bring a new picture).
    bool usesLive() const;
    static constexpr int SettleFrames = 3;
    // The frames a still image needs after a change: 0 without history,
    // SettleFrames with SSR, TaaSettleFrames with TAA (PostPass.h).
    int settleFrames() const;
    // Ray-traced reflections (v4/rt-reflections.md, an OBC extension): the last record()
    // traced its reflections with ray queries (false: screen-space, or no reflections);
    // the tracer's instance count, mesh structures and device memory (false: no tracer).
    bool reflectionsRayTraced() const;
    bool rayTracingStats(int *instances, int *meshes, quint64 *bytes) const;
    // R2h resources (made on first use): the shadow atlas (empty: none) and
    // the Masking target (render/v4/r2h.md R4H§4.3, §9).
    QSize shadowAtlasSize() const;
    bool hasMaskTarget() const;

    // The target of the last record(): the scene colour (V3 RGBA8; V4 linear
    // premultiplied RGBA16F), and the frame as grabFrame() returns it (V3 the
    // same texture; V4 the output pass's encoded RGBA8, R4T§7).
    QRhiTexture *colourTexture() const;
    QRhiTexture *outputTexture() const;
    bool targetIsV4() const;
    QSize targetSize() const;
    // A colour read-back of outputTexture() → the RGBA8888 image OffscreenRenderer
    // returns (V3 opaque; V4 encoded premultiplied, linear alpha, RM§5.3). A
    // read-back of the linear V4 colourTexture() is encoded on the CPU.
    // keepAlpha: V3 frames keep their alpha (the key) instead of being made opaque.
    QImage colourImage(const QRhiReadbackResult &readback, bool keepAlpha = false) const;
    QImage idImage(const QRhiReadbackResult &readback) const;

private:
    struct Private;
    std::unique_ptr<Private> d;
};

class OffscreenRenderer
{
public:
    enum class Backend { Auto, Vulkan, OpenGL, Metal };

    // Needs a QGuiApplication. Auto: OBC_RHI if set, else Vulkan (Metal on macOS), then OpenGL.
    // `glSurface` hands out the OpenGL fallback surface of a format (made on
    // the GUI thread, kept by the caller) for a renderer created on another
    // thread; without it (or when it answers null) one is made here.
    using GlSurfaceFactory = std::function<QOffscreenSurface *(const QSurfaceFormat &)>;
    static std::unique_ptr<OffscreenRenderer> create(Backend backend = Backend::Auto, QString *error = nullptr,
                                                     const GlSurfaceFactory &glSurface = {});
    ~OffscreenRenderer();

    QString backendName() const;
    QString deviceName() const;
    // The device was created with ray tracing (RtDevice.h): reflections can be ray traced.
    bool rayTracingAvailable() const;
    QRhi *rhi() const;
    SceneRenderer &sceneRenderer() const;

    RenderResult render(const EvaluatedScene &scene, const RenderOptions &options);

private:
    OffscreenRenderer();
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace obc::render
