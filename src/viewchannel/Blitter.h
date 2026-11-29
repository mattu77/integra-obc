// One textured quad over a render target (SV§2.5, §4, §6.2): the editor
// presents a shared view frame with it (nearest when sizes match, bilinear
// while a resize is in flight), the renderer scales the program monitor.
#pragma once

#include <QHash>
#include <QPair>
#include <QRectF>
#include <QSize>

class QRhi;
class QRhiBuffer;
class QRhiCommandBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderPassDescriptor;
class QRhiRenderTarget;
class QRhiResourceUpdateBatch;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiTexture;

namespace obc::viewchannel {

class Blitter
{
public:
    explicit Blitter(QRhi *rhi);
    ~Blitter();
    Blitter(const Blitter &) = delete;
    Blitter &operator=(const Blitter &) = delete;

    // Before the pass: the quad will sample `uv` (normalised, top-left origin)
    // of `texture`; the uniform update goes into `updates` (pass it to beginPass).
    bool prepare(QRhiResourceUpdateBatch *updates, QRhiRenderPassDescriptor *rp, QRhiTexture *texture, QRectF uv, bool linear, int signal = 0,
                 bool unshaped = false);
    // `signal` (a MonitorSignal) and `unshaped` are the program monitor's (SV§6.2): the key is the
    // texture's alpha as a grey, an unshaped fill its colour divided by the alpha.
    // Inside the pass: records the quad over the whole target.
    void draw(QRhiCommandBuffer *cb, QSize targetPixels);
    // A texture is about to be destroyed: drop its bindings.
    void forget(QRhiTexture *texture);

private:
    bool ensure(QRhiRenderPassDescriptor *rp, QRhiTexture *texture, bool linear);

    QRhi *m_rhi;
    QRhiBuffer *m_ubuf = nullptr;
    QRhiSampler *m_nearest = nullptr, *m_linear = nullptr;
    QHash<QPair<QRhiTexture *, bool>, QRhiShaderResourceBindings *> m_srbs;
    QRhiShaderResourceBindings *m_srb = nullptr; // the one of the next draw
    QRhiGraphicsPipeline *m_ps = nullptr;
    QRhiRenderPassDescriptor *m_rp = nullptr;
};

} // namespace obc::viewchannel
