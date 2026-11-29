// The GPU side of the Live channels (specs/render/live-inputs.md LI§4,
// live-sources.md LS§5): one texture per channel holding its newest frame
// (uploaded at most once per recorded frame, re-created only when the picture
// size changes), and the DVE pass that composites the channels' rectangles in
// the output stage, under the scene's premultiplied frame (LI§4.2).
#pragma once

#include "codec/LiveChannels.h"

#include <QHash>
#include <QImage>
#include <QList>
#include <QSize>
#include <QString>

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

class GfxPass;

class LivePass
{
public:
    explicit LivePass(QRhi *rhi);
    ~LivePass();
    LivePass(const LivePass &) = delete;
    LivePass &operator=(const LivePass &) = delete;

    // The texture of channel `channel` with its newest frame; null without a
    // signal (the caller draws the no-signal picture). `frame` numbers the
    // renderer's frames: a frame is uploaded once per frame whatever the users.
    // A GFX channel's picture (64 + n) is the one `gfx` drew in this frame (GfxPass.h).
    QRhiTexture *texture(int channel, bool mipmaps, QRhiResourceUpdateBatch *updates, quint64 frame);
    void setGfx(GfxPass *gfx) { m_gfx = gfx; }

    // A full-screen picture of a scene image zone (ui/global-media-assets.md GMA§2.6):
    // a hub image, or a Live / Clip picture (Live n, 32 + Clip n).
    struct ScreenPicture {
        QImage image;
        int picture = 0;
        bool isSet() const { return !image.isNull() || picture > 0; }
    };
    // The output stage of a frame (LI§4.2, GMA§2.5–§2.6), bottom to top: the Background
    // zone's picture, `under` (bottom first), the frame already in the target, `over`
    // (bottom first), the Foreground zone's picture.
    struct Composite {
        QList<codec::LiveChannelSettings> under, over;
        ScreenPicture background, foreground;
        // What the Image channels among the DVEs draw (image-channels.md IC§4; key: the
        // channel 1 … 32): a hub image or another channel's picture; none: its test card.
        QHash<int, ScreenPicture> images;
        bool placeholders = false; // an outline for a DVE without a signal (editor views, "Show DVE Channels")
        bool isEmpty() const { return under.isEmpty() && over.isEmpty() && !background.isSet() && !foreground.isSet(); }
    };

    // Draws `dves` (bottom first) under the content of `target` (an RGBA8
    // single-sample render-target texture holding premultiplied colour and the
    // key); `placeholders`: an outline for a DVE without a signal (editor
    // views, LI§4.2 "Show DVE Channels"). `readback` is attached to the pass.
    bool record(QRhiCommandBuffer *cb, QRhiTexture *target, const QList<codec::LiveChannelSettings> &dves, bool placeholders,
                quint64 frame, QRhiResourceUpdateBatch *readback, QString *error);
    bool record(QRhiCommandBuffer *cb, QRhiTexture *target, const Composite &composite, quint64 frame,
                QRhiResourceUpdateBatch *readback, QString *error);

    // The last frame sampled a channel (a view keeps drawing while one is shown).
    bool usedLive(quint64 frame) const { return m_lastLiveFrame == frame; }

    void release();

private:
    struct Tex {
        QRhiTexture *tex = nullptr;
        quint64 serial = 0, uploadedFrame = 0;
        QSize size;
    };
    QRhi *m_rhi;
    GfxPass *m_gfx = nullptr;
    QHash<int, Tex> m_textures; // channel × 2 + mip flag
    QHash<int, Tex> m_cards;    // the channels' test cards (live::placeholderImage), channel × 2 + mip flag
    QRhiTexture *placeholder(int channel, bool mipmaps, QRhiResourceUpdateBatch *updates);
    quint64 m_lastLiveFrame = 0;

    // The DVE pass.
    QRhiTexture *m_target = nullptr;
    QSize m_targetSize;
    QRhiTextureRenderTarget *m_rt = nullptr;
    QRhiRenderPassDescriptor *m_rp = nullptr;
    QRhiGraphicsPipeline *m_pipeline = nullptr;
    QRhiGraphicsPipeline *m_overPipeline = nullptr; // over the frame (src over)
    struct ImageTex {
        QRhiTexture *tex = nullptr;
        quint64 used = 0;
    };
    QHash<qint64, ImageTex> m_images; // zone images by QImage::cacheKey
    QRhiTexture *imageTexture(const QImage &image, QRhiResourceUpdateBatch *updates, quint64 frame);
    QRhiShaderResourceBindings *m_layout = nullptr;
    QRhiBuffer *m_ubuf = nullptr;
    QRhiSampler *m_sampler = nullptr;
    QRhiTexture *m_white = nullptr;
    bool m_whiteUploaded = false;
    QHash<QRhiTexture *, QRhiShaderResourceBindings *> m_srbs;
    void releaseTarget();
};

} // namespace obc::render
