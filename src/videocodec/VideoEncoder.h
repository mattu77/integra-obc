// FFmpeg video encoders shared by the program's stream outputs (specs/output/
// outputs.md OO§5.2, src/output/StreamOutput) and the encoded view stream of
// remote renderers (specs/native/split/view-transport.md SV§9): the candidate
// list NVENC → VAAPI → software and the opening of one candidate with the
// low-latency CBR settings of OO§5.2. FFmpeg (libavcodec, libavutil) is linked
// dynamically from the system; without its development files the library is
// built with available() = false and no encoder (OBC_HAVE_FFMPEG = 0).
#pragma once

#include <QList>
#include <QLoggingCategory>
#include <QString>

struct AVCodecContext;
struct AVBufferRef;

namespace obc::videocodec {

Q_DECLARE_LOGGING_CATEGORY(lcVideoCodec)

// Whether this build has FFmpeg.
bool available();
// "libavformat 62.12.103, …" or why FFmpeg is off.
QString libraryVersions();
// FFmpeg's own log lines go to obc.videocodec (debug): OBC logs its own reason for
// every failure, and probing encoders produces expected errors.
void installFfmpegLog();
// av_strerror() as a QString.
QString averr(int code);

// OO§5.2: one encoder of the candidate list.
struct EncoderCandidate {
    QString kind; // nvenc | vaapi | software
    QString name; // the FFmpeg encoder ("h264_nvenc", "libx264", …)
};
// The candidates of `codec` (h264 | hevc | av1) for `encoder` (auto: NVENC, VAAPI, software).
QList<EncoderCandidate> encoderCandidates(const QString &codec, const QString &encoder);

// What one encoder is opened with (OO§5.1 / §5.2; SV§9 for the view stream).
struct EncoderSettings {
    QString codec = QStringLiteral("h264");
    int width = 0, height = 0;
    int rateNum = 60, rateDen = 1;   // frames per second (the time base is its inverse)
    qint64 bitrate = 12'000'000;     // CBR: bitrate = maxrate, buffer 1 s
    int gopFrames = 120;             // closed GOP of this many frames
    int bframes = 0;                 // 0 … 2
    QString preset;                  // explicit: for every kind (OO§5.1 `preset`)
    QString nvencPreset = QStringLiteral("p4");          // when `preset` is empty
    QString nvencTune = QStringLiteral("ll");
    QString softwarePreset = QStringLiteral("veryfast"); // libx264 / libx265 when `preset` is empty
    QString softwareTune = QStringLiteral("zerolatency");
    QString vaapiDevice;             // empty: the first /dev/dri/renderD12x whose VA driver opens
    bool globalHeader = false;       // the muxer wants extradata (FLV)
    bool frameTag = true;            // user-data-unregistered SEI where the encoder supports it
    bool strictCbr = true;           // libx264 nal-hrd=cbr (filler data up to the bitrate; off for the view stream)
    // false: `bitrate` is a cap (VBR with maxrate = bitrate: NVENC rc vbr, VAAPI VBR, x264 ABR + VBV),
    // for the view stream, which sends frames only on change (SV§9); true: CBR (OO§5.1).
    bool constantBitrate = true;
};

// One opened encoder.
struct VideoEncoder {
    AVCodecContext *ctx = nullptr;
    AVBufferRef *hwDevice = nullptr;
    QString name, kind, device;
    bool planar = false; // the encoder takes YUV420P: the NV12 chroma is de-interleaved first
    bool vaapi = false;  // frames are uploaded to VAAPI surfaces (ctx->hw_frames_ctx)
    bool sei = false;    // carries the frame-tag SEI
    void release();
};

// Opens `cand` with `settings` (a VAAPI candidate tries every render node, low power first).
bool openVideoEncoder(const EncoderCandidate &cand, const EncoderSettings &settings, VideoEncoder *out, QString *why);

} // namespace obc::videocodec
