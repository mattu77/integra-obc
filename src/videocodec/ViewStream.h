// The encoded view stream of remote renderers (specs/native/split/
// view-transport.md SV§9): the renderer's view frames (RGBA8, display
// encoded, SV§2.3) as low-latency H.264 through the shared encoder selection
// of OO§5.2 (NVENC → VAAPI → libx264 ultrafast / zerolatency), frames only on
// change, a keyframe on start, on resize and every 2 s while changing, a
// bitrate cap lowered on congestion, and after `stillDelayMs` without change
// one lossless still (QOI) so that a static view is exact (SA27). The editor
// decodes with FFmpeg (software; SV§9 "hardware decode when available" is not
// used, see QUESTIONS S6) into RGBA8.
//
// Threads: ViewStreamEncoder has one encoder thread (render thread → encoder:
// at most the frames the editor's credits allow, never dropped; encoder →
// sink: called on the encoder thread). ViewStreamDecoder is synchronous (the
// caller's decode thread).
#pragma once

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>

#include <functional>
#include <memory>

namespace obc::videocodec {

// SV§9 `u32 codec` of the FRAME_READY packet [I: the numbers are OBC's].
enum class StreamCodec : quint32 { None = 0, H264 = 1, Hevc444 = 2, Qoi = 3 };
QString streamCodecName(StreamCodec c);

// --- QOI (the "Quite OK Image" format, public specification qoiformat.org) ---------------------
// Opaque RGBA8 rows in, a QOI file out (the alpha is written as 255: SV§2.3, the view is opaque).
QByteArray qoiEncode(const uchar *rgba, int width, int height, qsizetype stride);
// A QOI file → RGBA8888 (null on a malformed file).
QImage qoiDecode(const QByteArray &data);

// --- colour conversion (BT.709 limited range, the stream outputs' OO§2.3) ---------------------
// `rgba` (width × height) into NV12 planes of codedWidth × codedHeight (≥ the
// picture, even); the rest is black. Chroma: the mean of each 2 × 2 block.
void rgbaToNv12(const uchar *rgba, qsizetype stride, int width, int height, uchar *y, int yStride, uchar *uv, int uvStride,
                int codedWidth, int codedHeight);
// Planar YUV 4:2:0 (cb / cr planes; NV12 when `cr` is null and `cb` interleaves them) → RGBA8888 of `width × height`.
void yuv420ToRgba(const uchar *y, int yStride, const uchar *cb, int cbStride, const uchar *cr, int crStride, int width, int height,
                  uchar *rgba, qsizetype stride);

// --- the renderer side --------------------------------------------------------------------------
struct StreamFrameMeta {
    // Opaque to the encoder; handed back with the packet (FRAME_READY's fields, SV§3.5).
    quint32 generation = 0;
    quint64 frameNumber = 0, requestSeq = 0, lastInputSeq = 0;
    double sceneTime = 0;
    quint32 flags = 0, renderCpuUs = 0, gpuUs = 0;
    QSize content;
};
struct StreamPacket {
    StreamCodec codec = StreamCodec::None; // None: the frame was skipped (congestion), nothing to show
    bool keyframe = false;
    bool still = false;                    // the lossless still of a static view
    QByteArray data;
    qint64 encodeUs = 0;                   // conversion + encode time on the encoder thread
};

struct StreamEncoderSettings {
    QString encoder = QStringLiteral("auto"); // view.streamEncoder: auto | nvenc | vaapi | software (OO§5.2)
    qint64 bitrate = 20'000'000;              // view.streamBitrate (SV§9: 20 Mbit/s cap)
    int stillDelayMs = 200;                   // view.stillDelayMs
    int keyframeIntervalMs = 2000;            // SV§9: every 2 s while changing
    int rate = 60;                            // the nominal frame rate (time base, rate control)
    QString vaapiDevice;
};

class ViewStreamEncoder
{
public:
    // `sink` runs on the encoder thread; `queuedBytes` (any thread) says how much of the
    // connection's send queue is still unsent (congestion, SV§9).
    using Sink = std::function<void(const StreamFrameMeta &meta, const StreamPacket &packet)>;
    ViewStreamEncoder(const StreamEncoderSettings &settings, Sink sink, std::function<quint64()> queuedBytes = {});
    ~ViewStreamEncoder();

    // Render thread: one frame (RGBA8, top-down, content size), never dropped.
    void submit(QImage frame, const StreamFrameMeta &meta);
    // The next frame is a keyframe (a new editor, a decoder that lost sync).
    void requestKeyframe();
    // Frames waiting for the encoder thread.
    int pending() const;

    // Diagnostics (any thread).
    QString encoderName() const;   // "h264_nvenc", … ("" before the first frame / none)
    QString lastError() const;
    qint64 currentBitrate() const;
    quint64 framesEncoded() const;
    quint64 stillsSent() const;

    struct Impl;

private:
    std::unique_ptr<Impl> d;
};

// --- the editor side ----------------------------------------------------------------------------
class ViewStreamDecoder
{
public:
    ViewStreamDecoder();
    ~ViewStreamDecoder();
    // One packet → the picture (RGBA8888, `content` size); a null image on an error (`error`
    // says why) or while the decoder has no picture yet (it waits for a keyframe).
    QImage decode(StreamCodec codec, const QByteArray &data, QSize content, QString *error = nullptr);
    QString decoderName() const;
    struct Impl;

private:
    std::unique_ptr<Impl> d;
};

} // namespace obc::videocodec
