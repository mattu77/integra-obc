// The pictures of the 32 Live channels of one process (specs/render/live-inputs.md
// LI§1.1: the picture is global to the engine, the per-scene settings are not;
// specs/render/live-sources.md LS§4 for OBC's sources). A source's decoder
// thread publishes its newest frame; every renderer (program layers, editor
// views, snapshots) of the process reads the newest one when it records a frame
// and uploads it once per frame (no queue: a late frame is replaced by the next).
// Thread-safe; the frames are implicitly shared QImages (RGBA8888, top-down).
#pragma once

#include <QImage>
#include <QSize>
#include <QString>

#include <functional>

namespace obc::render::live {

// Pictures: Live channels 1 … 32, Clip channels as 33 … 64 (codec::pictureOf,
// clip-channels.md CL§1.4: a Clip channel's picture is shown exactly like a Live one) and
// GFX channels as 65 … 96 (gfx-channels.md GFX§8.2: the engine-global GFX channel). A GFX
// picture is never published here: each renderer draws the channel's scene on its GPU in the
// frame that shows it (GfxPass.h); only its resolution is kept here.
constexpr int LiveChannels = 32;
constexpr int GfxBase = 64;
constexpr int Channels = 96;
// Image channels (image-channels.md IC§4.1) are numbered 97 … 128 in the same numbering. Their
// picture is per scene (the image of the scene's record), so nothing is published here: the
// evaluated scene carries the image (EvaluatedScene::channelPictures); only the test card of a
// channel without an image comes from here.
constexpr int ImageBase = 96;
constexpr int Pictures = 128;

// What a channel without a picture shows (LI§4.4; the original's `input_texture_inactive_mode`
// has Black and Transparent): OBC's test card (default, user decision 2026-11-20), opaque
// black, or transparent. Black and Transparent draw no DVE / zone picture, as before.
enum class InactiveMode { Black, Transparent, TestCard };
InactiveMode inactiveMode();
void setInactiveMode(InactiveMode mode);

struct Frame {
    QImage image;      // null: no signal
    quint64 serial = 0; // grows with every published frame of the channel
};

// Producer side (a source thread).
void publish(int channel, const QImage &rgba);
void clear(int channel); // the signal is gone (no picture; the resolution stays)
// The channel's reported resolution (TEXTURE*INFO, RESOLUTION; LI§2.2): the
// source's frame size, 1920 × 1080 without a source.
void setResolution(int channel, QSize size);

// The renderer configuration gives the channel a source (AVAILABLE, LI§1.1: OBC's rule).
void setConfigured(int channel, bool configured);
bool isConfigured(int channel);

// The picture carries alpha (a clip with an alpha channel or a key file, CL§5.4): a
// texture of it is drawn as transparent (straight alpha).
void setHasAlpha(int channel, bool alpha);
bool hasAlpha(int channel);

// Consumer side.
Frame frame(int channel);
QSize resolution(int channel);
bool hasSignal(int channel);
// Grows with every publish / clear of any channel (views redraw on change).
quint64 generation();

// The 1 × 1 picture a texture shows without a signal (inactiveMode()).
QImage noSignalImage();
// A transparent black 1 × 1 picture.
QImage transparentImage();
// OBC (user decision 2026-11-20): what a Live, Clip or GFX channel without a picture (no
// source, no signal, no clip, no scene) shows — a test card (grid, colour circle) with the
// channel's name ("Live 1", "Clip 2", "GFX 3", "Image 4"); `picture` as above (1 … Pictures). With the inactive mode
// Transparent: transparentImage(). Generated once per channel, 960 × 540, thread-safe.
QImage placeholderImage(int picture);
QString placeholderLabel(int picture);
// An opaque black 1 × 1 picture (a clip in black: stage black rules, REPEAT_MODE NONE).
QImage blackImage();

// --- Clip channels driven by the stage (CL§4.3) and the program clock ----------------------

// What a scene's stage clip keys ask of Clip channel n (1 … 32) at the frame being drawn
// (codec::clipKeyFrameAt): a frame of a clip, or black. Posted by the scene renderers
// (LiveScene) on the render threads; the clip players (livein::ClipPlayerManager) answer
// at once when the frame is decoded (the picture is published before the frame records
// it) and otherwise decode it and the following frames on their own thread.
struct StageClipDemand {
    bool black = false;
    QString clip;           // the name as given in the key (path variables unexpanded)
    double clipTime = 0;    // seconds into the clip
    QString sceneName;      // <base_scene_name> / <absolute_scene_name> of the scene [I]
};
using StageClipHandler = std::function<void(int clipChannel, const StageClipDemand &demand)>;
void setStageClipHandler(StageClipHandler handler); // one per process (the players); empty: none
void stageClip(int clipChannel, const StageClipDemand &demand);

// The program clock's tick k at `tickNs` (rate ticks per second): the clip players step
// their transport once per program tick (CL§5.1). Called by the program render thread
// before it records the tick's frame.
using ProgramTickHandler = std::function<void(qint64 tick, qint64 tickNs, double rate)>;
void setProgramTickHandler(ProgramTickHandler handler);
void programTick(qint64 tick, qint64 tickNs, double rate);

} // namespace obc::render::live
