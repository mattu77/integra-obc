// Ray-traced reflections, an OBC extension (specs/render/v4/rt-reflections.md,
// cited RTR§n): the trace of the SSR pass (PostPass.cpp, R4P§2) done with
// Vulkan ray queries. QRhi knows no acceleration structures, so this is raw
// Vulkan recorded into the QRhi frame's command buffer between
// QRhiCommandBuffer::beginExternal() and endExternal(): a bottom-level
// structure per mesh (by content, like the renderer's vertex buffers), one
// top-level structure rebuilt every frame from the evaluated scene's draw
// items, and one compute dispatch (shaders/rtreflect.comp) that writes the
// two targets ssr.frag writes. Everything after it (ssrtemporal.frag,
// ssrblur.frag, the lighting) is the SSR pass's.
//
// Only on a QRhi whose Vulkan device was created with the ray tracing
// features (RtDevice.h). Any failure is reported to the caller, which falls
// back to the screen-space trace for good (RTR§7).
#pragma once

#include "SceneEvaluator.h"

#include <QList>
#include <QMatrix4x4>
#include <QSize>
#include <QString>

#include <memory>

class QRhi;
class QRhiCommandBuffer;
class QRhiBuffer;
class QRhiTexture;

namespace obc::render {

struct RtFrame {
    const EvaluatedScene *scene = nullptr;
    QRhiTexture *normalDepth = nullptr; // the pre-pass: view normal, view depth
    QRhiTexture *material = nullptr;    // the pre-pass: r roughness, g REFLECTIVE
    QRhiTexture *history = nullptr;     // the previous frame's colour with mips (null: none)
    QRhiTexture *environment = nullptr; // the environment atlas (null: none)
    QRhiTexture *dfg = nullptr;         // the DFG table of the split sum
    QRhiTexture *out = nullptr;         // RGBA16F, UsedWithLoadStore: radiance × weight, denoise radius
    QRhiTexture *outWeight = nullptr;   // RGBA16F, UsedWithLoadStore: the weight
    // The colour texture of each draw item as the frame prepared it (null: none).
    const QList<QRhiTexture *> *itemTextures = nullptr;
    // The vertex buffer of each draw item that is skinned on the card, in the renderer's
    // vertex layout and already deformed for this frame (null: not such an item): the
    // structure of the item is built from it, nothing is deformed on the CPU.
    const QList<QRhiBuffer *> *itemSkinBuffers = nullptr;
    QSize size, outSize;                // of the pre-pass, of the targets
    QMatrix4x4 projection, view, reproj; // view → clip (corrected), world → view, view → the previous frame's clip
    bool historyValid = false;
    quint32 noiseSeed = 0;
    bool denoise = true;
};

// An item rays can hit (RTR§4): drawn geometry that is no mask source, no
// wireframe, no Glow splat, no Invisible catcher and not faded out.
bool rtReflected(const DrawItem &item);

class RtReflections
{
public:
    // Null (with *error) when the device of `rhi` has no ray tracing, the
    // shader is missing or a Vulkan object cannot be created.
    static std::unique_ptr<RtReflections> create(QRhi *rhi, QString *error);
    ~RtReflections();
    RtReflections(const RtReflections &) = delete;
    RtReflections &operator=(const RtReflections &) = delete;

    // Records the acceleration structure updates and the trace on `cb`,
    // outside any render pass. False (with *error): nothing usable was
    // recorded into the targets.
    bool trace(QRhiCommandBuffer *cb, const RtFrame &frame, QString *error);

    struct Stats {
        int instances = 0;      // in the last frame's top-level structure
        int meshes = 0;         // bottom-level structures alive
        int builtLastFrame = 0; // bottom-level structures built in the last frame
        int textures = 0;       // colour textures bound in the last frame
        quint64 bytes = 0;      // device memory of the structures and their buffers
    };
    Stats stats() const;

private:
    RtReflections();
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace obc::render
