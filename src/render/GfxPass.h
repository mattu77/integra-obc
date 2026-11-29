// GFX channels drawn on the GPU (specs/render/gfx-channels.md GFX§6, §8.2.5): the scene of a GFX
// channel is rendered inside the frame of the renderer that shows it — same QRhi, same command
// buffer, no read-back — into an offscreen target of the channel size, once per frame whatever the
// number of uses, and only when the frame uses the channel (a texture, a V4 slot, an image zone or
// a DVE). Its picture is then sampled like a Live picture (LivePass): straight alpha, top row first.
//
// The scenes come from a process-wide source (gfx::setSource): the native layer's GFX channel
// table (native/GfxChannels.h) evaluates channel n's scene at the frame's time and hands the
// evaluation over; a new evaluation carries a new version, and an unchanged one is not drawn again.
#pragma once

#include "SceneEvaluator.h"

#include <QSize>
#include <QString>

#include <array>
#include <functional>
#include <memory>

class QRhi;
class QRhiBuffer;
class QRhiCommandBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderPassDescriptor;
class QRhiResourceUpdateBatch;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiTexture;
class QRhiTextureRenderTarget;

namespace obc::render {

struct RenderOptions;
class SceneRenderer;

namespace gfx {

constexpr int Channels = 32;

// Channel n's scene as evaluated for a frame (null scene: the channel shows nothing).
struct Frame {
    std::shared_ptr<const EvaluatedScene> scene;
    QSize size{1920, 1080}; // the channel's render size (RESOLUTION, else the output size)
    quint64 version = 0;    // grows with every new evaluation of the channel
};
// `timeNs` on the steady clock (the director clocks' time base).
using Source = std::function<Frame(int channel, qint64 timeNs)>;
// The caller's next frame will be at `nextNs`: the source may evaluate channel n for it on a
// worker meanwhile (the program's next tick).
using Ahead = std::function<void(int channel, qint64 nextNs)>;
void setSource(Source source, Ahead ahead = {}); // one per process (the native GFX table); empty: none
bool hasSource();
Frame frame(int channel, qint64 timeNs);
void ahead(int channel, qint64 nextNs);
// How many times any renderer of the process drew channel n's scene (tests, benchmarks).
quint64 framesRendered(int channel);

} // namespace gfx

// The GFX channels of one root SceneRenderer (and of the renderers nested in it).
class GfxPass
{
public:
    explicit GfxPass(QRhi *rhi);
    ~GfxPass();
    GfxPass(const GfxPass &) = delete;
    GfxPass &operator=(const GfxPass &) = delete;

    // The root renderer starts a frame (every channel may be drawn once again).
    void beginFrame() { ++m_frame; }
    // Draws every GFX channel `scene` uses that is not drawn yet in this frame (recursively: a
    // channel's scene may use other channels; a cycle draws nothing), before the caller's passes.
    bool prepare(QRhiCommandBuffer *cb, const EvaluatedScene &scene, const RenderOptions &options, QString *error);
    // The picture of channel n (1 … 32) drawn this frame, null when it has none; `mipmaps`: a
    // mipmapped copy, made in `updates`.
    QRhiTexture *texture(int channel, bool mipmaps, QRhiResourceUpdateBatch *updates);
    // After the frame was submitted (the nested renderers release unused resources).
    void endFrame();
    // The channels drawn in this frame are wanted again at `nextNs` (evaluated ahead, gfx::ahead).
    void ahead(qint64 nextNs);

private:
    struct Channel;
    bool draw(int channel, QRhiCommandBuffer *cb, const RenderOptions &options, QString *error);
    bool convert(Channel &c, QRhiCommandBuffer *cb, QRhiTexture *frame, QString *error);

    QRhi *m_rhi;
    quint64 m_frame = 0;
    std::array<std::unique_ptr<Channel>, gfx::Channels + 1> m_channels;
    QRhiBuffer *m_ubuf = nullptr;
    QRhiSampler *m_sampler = nullptr;
    QRhiShaderResourceBindings *m_layout = nullptr;
    bool m_shadersLoaded = false;
};

} // namespace obc::render
