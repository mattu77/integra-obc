// The SRT and RTMP stream outputs (specs/output/outputs.md OO§5, milestone O4):
// the program frame converted to NV12 on the GPU by the program channel and
// read back asynchronously (OO§5.3), encoded with FFmpeg on the output's own
// encoder thread (NVENC → VAAPI → software, OO§5.2) and written to the
// network by its mux / IO thread (MPEG-TS over SRT, FLV over RTMP / RTMPS).
// The render thread only enqueues (a 3-frame queue, the newest frame dropped
// when it is full); a slow network fills the 2-second packet queue and whole
// GOPs are dropped up to the next keyframe; a dead receiver is retried with
// back-off 1, 2, 4, 8, 16, 30 s and the encoder is closed meanwhile (no GPU
// work for the output). Nothing here can stall or drop a program frame.
//
// FFmpeg (libavformat, libavcodec, libavutil) is linked dynamically from the
// system; a build without its development files has the class with open()
// failing ("built without FFmpeg"), so streams are reported at run time.
#pragma once

#include "program/Output.h"
#include "videocodec/VideoEncoder.h"

#include <QByteArray>
#include <QLoggingCategory>
#include <QMutex>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>

namespace obc::output {

Q_DECLARE_LOGGING_CATEGORY(lcStream)

struct StreamConfig {
    QString id = QStringLiteral("srt1");
    enum class Protocol { Srt, Rtmp } protocol = Protocol::Srt;
    QString url;                        // srt://host:port?mode=…&latency=<µs>&streamid=… | rtmp(s)://host/app/key
    QString codec = QStringLiteral("h264");      // h264 | hevc | av1
    QString encoder = QStringLiteral("auto");    // auto | nvenc | vaapi | software
    qint64 bitrate = 0;                 // bit/s CBR; 0: 12 Mbit/s (SRT), 6 Mbit/s (RTMP)
    double gopSeconds = 2.0;            // keyframe interval in seconds (frames = gop × rate) …
    int gopFrames = 0;                  // … or in frames when > 0
    int bframes = 0;                    // 0 … 2
    QString preset;                     // empty: p4 (NVENC), veryfast (x264 / x265), driver default (VAAPI)
    enum class Audio { Default, Silent, None } audio = Audio::Default; // Default: silent (RTMP), none (SRT)
    // OO§5.6: what the stream carries — the fill (shaped: premultiplied colour, i.e. over black;
    // or unshaped: straight colour) or the key (α as luma).
    program::OutputRequest::Signal signal = program::OutputRequest::Signal::Fill;
    bool interlaced = false;            // OD6 woven fields (not implemented: progressive at the field rate)
    QString passphraseFile;             // SRT: a file readable only by the user (else OBC_SRT_PASSPHRASE)
    QString vaapiDevice;                // empty: the first /dev/dri/renderD12x whose VA driver opens
    bool enabled = true;

    qint64 effectiveBitrate() const { return bitrate > 0 ? bitrate : (protocol == Protocol::Srt ? 12'000'000 : 6'000'000); }
    bool silentAudio() const { return audio == Audio::Silent || (audio == Audio::Default && protocol == Protocol::Rtmp); }
    // The URL as it may be logged: an RTMP stream key is masked.
    QString displayUrl() const;

    // Value parsers of the configuration keys (OO§5.1): "12M", "6000k", "12 Mbit/s", "12000000";
    // gop "2", "2s", "1.5 s" (seconds) or "120f" (frames).
    static bool parseBitrate(const QString &v, qint64 *out);
    static bool parseGop(const QString &v, double *seconds, int *frames);
};

// OO§5.2: the encoder candidates of `codec` for `encoder` (auto: NVENC, VAAPI, software),
// shared with the encoded view stream (src/videocodec).
using EncoderCandidate = videocodec::EncoderCandidate;
using videocodec::encoderCandidates;

class StreamOutput : public program::Output
{
public:
    explicit StreamOutput(const StreamConfig &config);
    ~StreamOutput() override;

    const StreamConfig &config() const { return m_config; }

    // Whether this build has FFmpeg (streams enabled).
    static bool available();
    // FFmpeg's library versions ("libavformat 62.12.103, …") or why streams are off.
    static QString libraryVersions();
    // --list-encoders (OO§6.2): opens every candidate of every codec at `format`
    // with the stream settings and says what `auto` picks.
    static QString probeEncoders(const program::VideoFormat &format);
    // Opens (and closes) the first working candidate; its name, or empty with `why`.
    static QString pickEncoder(const StreamConfig &config, const program::VideoFormat &format, QString *why);

    // program::Output
    QString id() const override { return m_config.id; }
    QString kind() const override { return m_config.protocol == StreamConfig::Protocol::Srt ? QStringLiteral("srt") : QStringLiteral("rtmp"); }
    program::Clocking clocking() const override { return program::Clocking::Paced; }
    program::OutputRequest request(const program::VideoFormat &) const override;
    bool open(const program::VideoFormat &format, QString *error) override; // control thread
    void close() override;                                                  // control thread, ≤ 2 s
    bool active() const override { return m_active.load(); }
    void record(QRhiCommandBuffer *, const program::ProgramFrameGpu &) override {}
    void deliver(std::shared_ptr<const program::OutputFrame> frame) override;
    void skipped(qint64 programFrame) override;
    program::OutputStatus status() const override;

    // Tests (OX§6): the mux thread stops writing to the network while stalled
    // (a receiver that does not read), so the packet queue fills.
    void setTestStall(bool on) { m_testStall = on; }
    // Connections made so far (reconnects + 1).
    int connectionCount() const { return m_connectionCount.load(); }

    struct Impl;

private:
    StreamConfig m_config;
    std::unique_ptr<Impl> m_impl;
    std::atomic<bool> m_active{false};
    std::atomic<bool> m_testStall{false};
    std::atomic<int> m_connectionCount{0};
};

} // namespace obc::output
