#include "StreamOutput.h"

#include "program/ProgramClock.h"
#include "videocodec/VideoEncoder.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#if OBC_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hwcontext.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
}
#endif

namespace obc::output {

Q_LOGGING_CATEGORY(lcStream, "obc.output.stream")

using program::OutputFrame;
using program::OutputRequest;
using program::OutputStatus;
using program::VideoFormat;
using State = OutputStatus::State;

// --- configuration helpers (no FFmpeg) ---------------------------------------------------------

QString StreamConfig::displayUrl() const
{
    if (protocol != Protocol::Rtmp)
        return url;
    // rtmp://host/app/<key>: the key is a credential.
    QUrl u(url);
    const QString path = u.path();
    const qsizetype slash = path.lastIndexOf(u'/');
    if (slash > 0 && slash + 1 < path.size()) {
        u.setPath(path.left(slash + 1) + QStringLiteral("****"));
        u.setQuery(QString());
    }
    u.setPassword(QString());
    return u.toString();
}

bool StreamConfig::parseBitrate(const QString &v, qint64 *out)
{
    static const QRegularExpression re(QStringLiteral(R"(^\s*([0-9]+(?:\.[0-9]+)?)\s*([kKmMgG]?)\s*(?:bit/s|bps|b/s)?\s*$)"));
    const auto m = re.match(v);
    if (!m.hasMatch())
        return false;
    double n = m.captured(1).toDouble();
    const QString unit = m.captured(2).toLower();
    n *= unit == QLatin1String("k") ? 1e3 : unit == QLatin1String("m") ? 1e6 : unit == QLatin1String("g") ? 1e9 : 1.0;
    if (n < 100'000 || n > 1e9)
        return false; // 100 kbit/s … 1 Gbit/s
    if (out)
        *out = qint64(n + 0.5);
    return true;
}

bool StreamConfig::parseGop(const QString &v, double *seconds, int *frames)
{
    static const QRegularExpression re(QStringLiteral(R"(^\s*([0-9]+(?:\.[0-9]+)?)\s*(s|f)?\s*$)"));
    const auto m = re.match(v);
    if (!m.hasMatch())
        return false;
    const double n = m.captured(1).toDouble();
    if (m.captured(2) == QLatin1String("f")) {
        if (n < 1 || n > 10000 || n != std::floor(n))
            return false;
        if (frames)
            *frames = int(n);
        if (seconds)
            *seconds = 0;
        return true;
    }
    if (n < 0.1 || n > 60)
        return false;
    if (seconds)
        *seconds = n;
    if (frames)
        *frames = 0;
    return true;
}

program::OutputRequest StreamOutput::request(const VideoFormat &) const
{
    OutputRequest r;
    r.pixel = OutputRequest::Pixel::NV12;
    r.signal = m_config.signal;
    r.readback = true;
    r.ringSize = 4; // OT§4.2: 4 read-back slots (3 queued + 1 in the encoder)
    return r;
}

#if !OBC_HAVE_FFMPEG

// --- a build without FFmpeg: streams disabled (README O§3) -----------------------------------------

struct StreamOutput::Impl {
};

StreamOutput::StreamOutput(const StreamConfig &config) : m_config(config) {}
StreamOutput::~StreamOutput() = default;
bool StreamOutput::available() { return false; }
QString StreamOutput::libraryVersions() { return QStringLiteral("built without FFmpeg: stream outputs disabled"); }
QString StreamOutput::probeEncoders(const VideoFormat &)
{
    return QStringLiteral("built without FFmpeg (libavformat / libavcodec / libavutil development files were not found): "
                          "SRT and RTMP outputs are disabled\n");
}
QString StreamOutput::pickEncoder(const StreamConfig &, const VideoFormat &, QString *why)
{
    if (why)
        *why = libraryVersions();
    return {};
}
bool StreamOutput::open(const VideoFormat &, QString *error)
{
    if (error)
        *error = libraryVersions();
    return false;
}
void StreamOutput::close() {}
void StreamOutput::deliver(std::shared_ptr<const OutputFrame>) {}
void StreamOutput::skipped(qint64) {}
OutputStatus StreamOutput::status() const
{
    OutputStatus s;
    s.state = State::Failed;
    s.reason = libraryVersions();
    return s;
}

#else // OBC_HAVE_FFMPEG

namespace {

using videocodec::averr;
using videocodec::installFfmpegLog;
using videocodec::VideoEncoder;

// The UUID of OBC's frame-tag SEI (user data unregistered; OT§5.3 "obc:frame=<k>") [I].
constexpr uint8_t kSeiUuid[16] = {0x4f, 0x42, 0x43, 0x2d, 0x66, 0x72, 0x61, 0x6d, 0x65, 0x74, 0x61, 0x67, 0x2d, 0x76, 0x30, 0x31};

int gopFrames(const StreamConfig &cfg, const program::Rational &rate)
{
    if (cfg.gopFrames > 0)
        return cfg.gopFrames;
    return std::max(1, int(std::lround(cfg.gopSeconds * rate.toDouble())));
}

// OO§5.2 through the shared encoder code (src/videocodec), with the stream's settings.
bool openVideoEncoder(const EncoderCandidate &cand, const StreamConfig &cfg, const VideoFormat &fmt, const program::Rational &rate,
                      bool globalHeader, VideoEncoder *out, QString *why)
{
    videocodec::EncoderSettings s;
    s.codec = cfg.codec;
    s.width = fmt.size.width();
    s.height = fmt.size.height();
    s.rateNum = int(rate.num);
    s.rateDen = int(rate.den);
    s.bitrate = cfg.effectiveBitrate();
    s.gopFrames = gopFrames(cfg, rate);
    s.bframes = cfg.bframes;
    s.preset = cfg.preset;
    s.vaapiDevice = cfg.vaapiDevice;
    s.globalHeader = globalHeader;
    return videocodec::openVideoEncoder(cand, s, out, why);
}

// Silent AAC-LC, 48 kHz stereo, 128 kbit/s (OO§5.1 audio = silent).
bool openSilentAac(bool globalHeader, AVCodecContext **out, QString *why)
{
    const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!codec) {
        *why = QStringLiteral("no AAC encoder in this libavcodec");
        return false;
    }
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    ctx->sample_rate = 48000;
    ctx->sample_fmt = AV_SAMPLE_FMT_FLTP;
    av_channel_layout_default(&ctx->ch_layout, 2);
    ctx->bit_rate = 128000;
    ctx->time_base = AVRational{1, 48000};
    ctx->profile = AV_PROFILE_AAC_LOW;
    if (globalHeader)
        ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (const int r = avcodec_open2(ctx, codec, nullptr); r < 0) {
        *why = QStringLiteral("AAC: %1").arg(averr(r));
        avcodec_free_context(&ctx);
        return false;
    }
    *out = ctx;
    return true;
}

} // namespace

// --- the implementation ------------------------------------------------------------------------

struct StreamOutput::Impl {
    explicit Impl(StreamOutput *q) : q(q) {}

    StreamOutput *q;
    StreamConfig cfg;
    VideoFormat fmt;
    program::Rational rate;
    QByteArray url;        // with the protocol defaults (no secrets)
    QByteArray passphrase; // SRT, from passphraseFile / OBC_SRT_PASSPHRASE; never logged
    bool listener = false;
    QByteArray catName;
    std::unique_ptr<QLoggingCategory> cat;

    std::thread io;
    std::atomic<bool> stop{false};
    std::atomic<qint64> stopDeadlineNs{0};
    std::atomic<bool> connected{false};
    std::atomic<qint64> writeStartNs{0};
    std::mutex waitMutex;
    std::condition_variable waitCond;

    // render thread → encoder (3 frames, the newest dropped when full: OT§4.2)
    std::mutex fq;
    std::condition_variable fqCond;
    std::deque<std::shared_ptr<const OutputFrame>> frames;
    static constexpr size_t kFrameQueue = 3;

    // encoder → mux / network (2 s of video, whole GOPs dropped when full)
    struct Packet {
        AVPacket *pkt = nullptr;
        int stream = 0; // 0 video, 1 audio
    };
    std::mutex pq;
    std::condition_variable pqCond;
    std::deque<Packet> packets;
    int videoQueued = 0;
    int packetCap = 120;
    bool dropping = false;
    std::atomic<bool> forceKey{false};

    // the current connection
    std::atomic<bool> stopEncoder{false};
    std::atomic<bool> encoderFailed{false};
    QString encoderError;
    QStringList excluded; // encoders that failed at run time (next candidate on reconnect, OO§5.2)

    // status
    mutable QMutex sm;
    State state = State::Off;
    QString reason;
    QString encoderName;
    std::atomic<quint64> delivered{0}, dropped{0}, droppedInternal{0};
    std::atomic<quint64> bytes{0};
    qint64 rateT0 = 0;
    quint64 rateBytes0 = 0;
    double bitrate = 0;
    std::vector<float> latencies = std::vector<float>(1024, 0.f);
    size_t latencyCount = 0;

    void setState(State s, const QString &why)
    {
        QMutexLocker lock(&sm);
        if (s == state && why == reason)
            return;
        state = s;
        reason = why;
        lock.unlock();
        const QString line = OutputStatus::stateName(s) + (why.isEmpty() ? QString() : QStringLiteral(": ") + why);
        if (s == State::Running || s == State::Off || s == State::Opening)
            qCInfo(*cat).noquote() << line;
        else
            qCWarning(*cat).noquote() << line;
    }

    bool waitSeconds(int s)
    {
        std::unique_lock lock(waitMutex);
        return !waitCond.wait_for(lock, std::chrono::seconds(s), [this] { return stop.load(); });
    }

    static int interrupt(void *opaque)
    {
        auto *d = static_cast<Impl *>(opaque);
        const qint64 now = program::monotonicNs();
        if (d->stop) {
            // close(): a connection gets until the deadline to write its trailer.
            if (!d->connected || now > d->stopDeadlineNs)
                return 1;
        }
        const qint64 w = d->writeStartNs.load();
        return w && now - w > 10'000'000'000 ? 1 : 0; // a write blocked for 10 s: the network is gone
    }

    void clearFrames()
    {
        std::lock_guard lock(fq);
        frames.clear();
    }
    void clearPackets()
    {
        std::lock_guard lock(pq);
        for (Packet &p : packets)
            av_packet_free(&p.pkt);
        packets.clear();
        videoQueued = 0;
        dropping = false;
    }

    void pushPacket(AVPacket *p, int stream)
    {
        std::unique_lock lock(pq);
        if (stream == 0) {
            const bool key = p->flags & AV_PKT_FLAG_KEY;
            if (dropping) {
                if (key && videoQueued < packetCap / 2) {
                    dropping = false;
                    lock.unlock();
                    setState(State::Running, QStringLiteral("network recovered: resumed at a keyframe"));
                    lock.lock();
                } else {
                    ++droppedInternal;
                    if (videoQueued < packetCap / 2)
                        forceKey = true; // resume at the next frame (an IDR)
                    av_packet_free(&p);
                    return;
                }
            } else if (videoQueued >= packetCap) {
                dropping = true;
                ++droppedInternal;
                av_packet_free(&p);
                lock.unlock();
                setState(State::Degraded, QStringLiteral("network too slow: dropping to the next keyframe"));
                return;
            }
            ++videoQueued;
        } else if (dropping || videoQueued >= packetCap) {
            av_packet_free(&p);
            return;
        }
        packets.push_back({p, stream});
        lock.unlock();
        pqCond.notify_one();
    }

    void recordLatency(double ms)
    {
        QMutexLocker lock(&sm);
        latencies[latencyCount % latencies.size()] = float(ms);
        ++latencyCount;
    }

    void runIo();
    bool connectOnce(QString *why, bool *peerWait);
    void runEncoder(VideoEncoder *venc, AVCodecContext *aenc);
};

StreamOutput::StreamOutput(const StreamConfig &config) : m_config(config), m_impl(std::make_unique<Impl>(this))
{
    m_impl->cfg = config;
    m_impl->catName = QStringLiteral("obc.output.%1").arg(config.id).toUtf8();
    m_impl->cat = std::make_unique<QLoggingCategory>(m_impl->catName.constData());
}

StreamOutput::~StreamOutput()
{
    close();
}

bool StreamOutput::available()
{
    return true;
}

QString StreamOutput::libraryVersions()
{
    auto v = [](unsigned x) { return QStringLiteral("%1.%2.%3").arg(x >> 16).arg((x >> 8) & 0xff).arg(x & 0xff); };
    return QStringLiteral("libavformat %1, libavcodec %2, libavutil %3").arg(v(avformat_version()), v(avcodec_version()), v(avutil_version()));
}

QString StreamOutput::pickEncoder(const StreamConfig &config, const VideoFormat &format, QString *why)
{
    installFfmpegLog();
    QStringList reasons;
    for (const EncoderCandidate &c : encoderCandidates(config.codec, config.encoder)) {
        VideoEncoder e;
        QString w;
        if (openVideoEncoder(c, config, format, format.clockRate, false, &e, &w)) {
            const QString name = e.name;
            e.release();
            return name;
        }
        reasons << w;
    }
    if (why)
        *why = reasons.join(QStringLiteral("; "));
    return {};
}

QString StreamOutput::probeEncoders(const VideoFormat &format)
{
    installFfmpegLog();
    QString out = QStringLiteral("FFmpeg: %1\nprobe format: %2 (%3 x %4 at %5 frames/s, NV12)\n")
                      .arg(libraryVersions(), format.id)
                      .arg(format.size.width())
                      .arg(format.size.height())
                      .arg(format.clockRate.toDouble(), 0, 'f', 3);
    for (const char *codec : {"h264", "hevc", "av1"}) {
        StreamConfig cfg;
        cfg.codec = QLatin1String(codec);
        QString pick;
        out += QStringLiteral("%1:\n").arg(QLatin1String(codec));
        for (const EncoderCandidate &c : encoderCandidates(cfg.codec, QStringLiteral("auto"))) {
            VideoEncoder e;
            QString why;
            if (openVideoEncoder(c, cfg, format, format.clockRate, false, &e, &why)) {
                out += QStringLiteral("  %1 %2: ok%3\n").arg(c.kind, c.name, e.device.isEmpty() ? QString() : QStringLiteral(" on ") + e.device);
                if (pick.isEmpty())
                    pick = c.name;
                e.release();
            } else {
                out += QStringLiteral("  %1 %2: unavailable (%3)\n").arg(c.kind, c.name, why);
            }
        }
        out += QStringLiteral("  auto -> %1\n").arg(pick.isEmpty() ? QStringLiteral("none") : pick);
    }
    out += QStringLiteral("protocols: srt %1, rtmp %2, rtmps %3\n")
               .arg(avio_check("srt://127.0.0.1:1", 0) == AVERROR_PROTOCOL_NOT_FOUND ? "no" : "yes")
               .arg(avio_check("rtmp://127.0.0.1:1/a/b", 0) == AVERROR_PROTOCOL_NOT_FOUND ? "no" : "yes")
               .arg(avio_check("rtmps://127.0.0.1:1/a/b", 0) == AVERROR_PROTOCOL_NOT_FOUND ? "no" : "yes");
    return out;
}

bool StreamOutput::open(const VideoFormat &format, QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    Impl &d = *m_impl;
    if (d.io.joinable())
        return true;
    installFfmpegLog();
    const StreamConfig &c = m_config;
    if (format.size.width() % 4 || format.size.height() % 2)
        return fail(QStringLiteral("the stream outputs need a frame width divisible by 4 and an even height"));
    const QUrl u(c.url);
    const QString scheme = u.scheme().toLower();
    if (c.protocol == StreamConfig::Protocol::Srt) {
        if (scheme != QLatin1String("srt"))
            return fail(QStringLiteral("url must be srt://host:port[?options] (got %1)").arg(c.url.isEmpty() ? QStringLiteral("nothing") : scheme + QStringLiteral("://…")));
        if (u.port() <= 0)
            return fail(QStringLiteral("url: the SRT port is missing"));
        QUrlQuery q(u);
        if (q.hasQueryItem(QStringLiteral("passphrase")))
            return fail(QStringLiteral("url: the SRT passphrase must not be in the URL; use passphraseFile (a file readable only by "
                                       "the user) or OBC_SRT_PASSPHRASE"));
        const QString mode = q.queryItemValue(QStringLiteral("mode"));
        if (!mode.isEmpty() && mode != QLatin1String("caller") && mode != QLatin1String("listener") && mode != QLatin1String("rendezvous"))
            return fail(QStringLiteral("url: mode must be caller, listener or rendezvous"));
        d.listener = mode == QLatin1String("listener");
        // OO§5.4 defaults: latency 120 ms, 1316-byte packets (appended to the URL as written:
        // FFmpeg's srt protocol decodes streamid itself).
        QString full = c.url;
        auto add = [&full](const QString &kv) { full += (full.contains(u'?') ? u'&' : u'?') + kv; };
        if (!q.hasQueryItem(QStringLiteral("latency")))
            add(QStringLiteral("latency=120000"));
        if (!q.hasQueryItem(QStringLiteral("pkt_size")))
            add(QStringLiteral("pkt_size=1316"));
        d.url = full.toUtf8();
        d.passphrase.clear();
        if (!c.passphraseFile.isEmpty()) {
            const QFileInfo fi(c.passphraseFile);
            if (!fi.exists())
                return fail(QStringLiteral("passphraseFile %1 not found").arg(c.passphraseFile));
            if (fi.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther))
                return fail(QStringLiteral("passphraseFile %1 is readable by others: refused").arg(c.passphraseFile));
            QFile f(c.passphraseFile);
            if (!f.open(QIODevice::ReadOnly))
                return fail(QStringLiteral("passphraseFile %1 cannot be read").arg(c.passphraseFile));
            d.passphrase = f.readLine().trimmed();
        } else {
            d.passphrase = qgetenv("OBC_SRT_PASSPHRASE").trimmed();
        }
        if (!d.passphrase.isEmpty() && (d.passphrase.size() < 10 || d.passphrase.size() > 79))
            return fail(QStringLiteral("the SRT passphrase must have 10 to 79 characters"));
    } else {
        if (scheme != QLatin1String("rtmp") && scheme != QLatin1String("rtmps"))
            return fail(QStringLiteral("url must be rtmp://host/app/key or rtmps://… (got %1)").arg(c.url.isEmpty() ? QStringLiteral("nothing") : scheme + QStringLiteral("://…")));
        d.url = c.url.toUtf8();
    }
    if (c.interlaced)
        qCWarning(*d.cat) << "interlaced = true is not implemented: encoded progressive at the field rate (OD6 default)";
    if (encoderCandidates(c.codec, c.encoder).isEmpty())
        return fail(QStringLiteral("no encoder for codec %1 and encoder %2").arg(c.codec, c.encoder));
    d.fmt = format;
    d.rate = format.clockRate; // OD6: interlaced formats stream progressive at the field rate
    d.packetCap = std::max(4, int(std::ceil(2.0 * d.rate.toDouble())));
    d.stop = false;
    d.excluded.clear();
    d.setState(State::Opening, QStringLiteral("connecting to %1").arg(c.displayUrl()));
    d.io = std::thread([&d] { d.runIo(); });
    return true;
}

void StreamOutput::close()
{
    Impl &d = *m_impl;
    if (!d.io.joinable())
        return;
    d.stopDeadlineNs = program::monotonicNs() + 1'500'000'000;
    d.stop = true;
    d.waitCond.notify_all();
    d.fqCond.notify_all();
    d.pqCond.notify_all();
    d.io.join();
    m_active = false;
    d.clearFrames();
    d.clearPackets();
    d.setState(State::Off, QString());
}

void StreamOutput::deliver(std::shared_ptr<const OutputFrame> frame)
{
    // Render thread: enqueue and return (OO§1.1); a full queue drops this, the newest frame (OT§4.2).
    Impl &d = *m_impl;
    if (!m_active)
        return;
    {
        std::lock_guard lock(d.fq);
        if (d.frames.size() >= Impl::kFrameQueue) {
            ++d.droppedInternal;
            return;
        }
        d.frames.push_back(std::move(frame));
    }
    d.fqCond.notify_one();
}

void StreamOutput::skipped(qint64)
{
    if (m_active)
        ++m_impl->dropped;
}

OutputStatus StreamOutput::status() const
{
    const Impl &d = *m_impl;
    OutputStatus s;
    s.framesDelivered = d.delivered;
    s.framesDropped = d.dropped;
    s.framesDroppedInternal = d.droppedInternal;
    s.connections = d.connected ? 1 : 0;
    QMutexLocker lock(&d.sm);
    s.state = d.state;
    s.reason = d.reason;
    s.encoder = d.encoderName;
    s.bitrate = d.bitrate;
    const size_t n = std::min(d.latencyCount, d.latencies.size());
    if (n) {
        std::vector<float> v(d.latencies.begin(), d.latencies.begin() + qsizetype(n));
        std::sort(v.begin(), v.end());
        s.latencyMsP50 = v[n / 2];
        s.latencyMsP99 = v[std::min(n - 1, size_t(double(n) * 0.99))];
    }
    return s;
}

// The mux / IO thread: connect, open the encoder, stream, reconnect (OO§1.4, §5.3, §5.4).
void StreamOutput::Impl::runIo()
{
    static const int kBackoff[] = {1, 2, 4, 8, 16, 30};
    int attempt = 0;
    while (!stop) {
        QString why;
        bool peerWait = false;
        const bool ok = connectOnce(&why, &peerWait);
        if (stop)
            break;
        if (ok) {
            attempt = 0; // the connection ran: the next retry starts at 1 s
            setState(State::Retrying, why);
        } else if (peerWait) {
            continue; // a listener keeps listening
        } else {
            setState(attempt == 0 && q->m_connectionCount == 0 ? State::Failed : State::Retrying, why);
        }
        const int wait = kBackoff[std::min<size_t>(size_t(attempt), std::size(kBackoff) - 1)];
        ++attempt;
        if (!waitSeconds(wait))
            break;
    }
}

// One connection: true when it was established (and has ended), with the reason it ended.
bool StreamOutput::Impl::connectOnce(QString *why, bool *peerWait)
{
    const bool srt = cfg.protocol == StreamConfig::Protocol::Srt;
    AVFormatContext *oc = nullptr;
    if (const int r = avformat_alloc_output_context2(&oc, nullptr, srt ? "mpegts" : "flv", nullptr); r < 0 || !oc) {
        *why = QStringLiteral("muxer: %1").arg(averr(r));
        return false;
    }
    oc->interrupt_callback.callback = &Impl::interrupt;
    oc->interrupt_callback.opaque = this;
    const bool globalHeader = oc->oformat->flags & AVFMT_GLOBALHEADER;

    VideoEncoder venc;
    AVCodecContext *aenc = nullptr;
    bool headerWritten = false;
    bool established = false;
    auto cleanup = [&] {
        if (oc) {
            if (oc->pb)
                avio_closep(&oc->pb);
            avformat_free_context(oc);
            oc = nullptr;
        }
        venc.release();
        avcodec_free_context(&aenc);
        connected = false;
    };

    // 1. The network (a listener waits here for its peer; the encoder stays closed).
    if (listener)
        setState(State::Retrying, QStringLiteral("waiting for SRT peer on %1").arg(cfg.displayUrl()));
    AVDictionary *popts = nullptr;
    if (srt && !passphrase.isEmpty())
        av_dict_set(&popts, "passphrase", passphrase.constData(), 0);
    if (srt && !listener)
        av_dict_set(&popts, "connect_timeout", "3000", 0);
    if (!srt)
        av_dict_set(&popts, "tcp_nodelay", "1", 0);
    const int r = avio_open2(&oc->pb, url.constData(), AVIO_FLAG_WRITE, &oc->interrupt_callback, &popts);
    av_dict_free(&popts);
    if (r < 0) {
        *why = QStringLiteral("cannot connect to %1: %2").arg(cfg.displayUrl(), averr(r));
        *peerWait = listener && !stop;
        cleanup();
        return false;
    }
    connected = true;

    // 2. The encoders (OO§5.2: the first candidate that opens).
    QStringList reasons;
    for (const EncoderCandidate &c : encoderCandidates(cfg.codec, cfg.encoder)) {
        if (excluded.contains(c.name))
            continue;
        QString w;
        if (openVideoEncoder(c, cfg, fmt, rate, globalHeader, &venc, &w))
            break;
        reasons << w;
        qCInfo(*cat).noquote() << "encoder" << c.name << "unavailable:" << w;
    }
    if (!venc.ctx) {
        if (!excluded.isEmpty()) {
            excluded.clear(); // every candidate failed at run time once: start over
            *why = QStringLiteral("every encoder failed (%1); starting over").arg(reasons.join(QStringLiteral("; ")));
        } else {
            *why = QStringLiteral("no encoder: %1").arg(reasons.join(QStringLiteral("; ")));
        }
        cleanup();
        return false;
    }
    {
        QMutexLocker lock(&sm);
        encoderName = venc.name;
    }
    qCInfo(*cat).noquote() << "encoder" << venc.name << (venc.device.isEmpty() ? QString() : QStringLiteral("on ") + venc.device)
                           << QStringLiteral("%1 x %2 at %3 frames/s, %4 kbit/s CBR, GOP %5")
                                  .arg(fmt.size.width())
                                  .arg(fmt.size.height())
                                  .arg(rate.toDouble(), 0, 'f', 3)
                                  .arg(cfg.effectiveBitrate() / 1000)
                                  .arg(venc.ctx->gop_size);
    if (cfg.silentAudio()) {
        QString w;
        if (!openSilentAac(globalHeader, &aenc, &w)) {
            *why = w;
            cleanup();
            return false;
        }
    }
    AVStream *vs = avformat_new_stream(oc, nullptr);
    avcodec_parameters_from_context(vs->codecpar, venc.ctx);
    vs->time_base = venc.ctx->time_base;
    vs->avg_frame_rate = venc.ctx->framerate;
    vs->r_frame_rate = venc.ctx->framerate;
    AVStream *as = nullptr;
    if (aenc) {
        as = avformat_new_stream(oc, nullptr);
        avcodec_parameters_from_context(as->codecpar, aenc);
        as->time_base = aenc->time_base;
    }
    AVDictionary *mopts = nullptr;
    if (srt) {
        av_dict_set(&mopts, "pcr_period", "40", 0); // OO§5.4: PCR every 40 ms
        oc->flags |= AVFMT_FLAG_FLUSH_PACKETS;
    } else {
        av_dict_set(&mopts, "flvflags", "no_duration_filesize", 0);
        oc->flags |= AVFMT_FLAG_FLUSH_PACKETS;
    }
    const int hr = avformat_write_header(oc, &mopts);
    av_dict_free(&mopts);
    if (hr < 0) {
        *why = QStringLiteral("stream header: %1").arg(averr(hr));
        cleanup();
        return false;
    }
    headerWritten = true;
    established = true;
    q->m_connectionCount++;

    // 3. Stream: the encoder thread fills the packet queue, this thread writes.
    clearFrames();
    clearPackets();
    stopEncoder = false;
    encoderFailed = false;
    forceKey = false;
    std::thread enc([this, &venc, aenc] { runEncoder(&venc, aenc); });
    q->m_active = true; // the render thread converts and reads back from now on
    setState(State::Running, QStringLiteral("%1 via %2").arg(cfg.displayUrl(), venc.name));
    {
        QMutexLocker lock(&sm);
        rateT0 = program::monotonicNs();
        rateBytes0 = bytes;
    }
    QString ended;
    while (!stop) {
        Packet p;
        {
            std::unique_lock lock(pq);
            pqCond.wait_for(lock, std::chrono::milliseconds(100), [this] { return !packets.empty() || stop || encoderFailed; });
            if (encoderFailed && packets.empty())
                break;
            if (packets.empty())
                continue;
            p = packets.front();
            packets.pop_front();
            if (p.stream == 0)
                --videoQueued;
        }
        while (q->m_testStall && !stop)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        AVStream *st = p.stream == 0 ? vs : as;
        av_packet_rescale_ts(p.pkt, p.stream == 0 ? venc.ctx->time_base : aenc->time_base, st->time_base);
        p.pkt->stream_index = st->index;
        const int size = p.pkt->size;
        writeStartNs = program::monotonicNs();
        const int wr = av_interleaved_write_frame(oc, p.pkt);
        writeStartNs = 0;
        av_packet_free(&p.pkt);
        if (wr < 0) {
            ended = QStringLiteral("connection lost (%1)").arg(averr(wr));
            break;
        }
        bytes += quint64(size);
        if (p.stream == 0)
            ++delivered;
        const qint64 now = program::monotonicNs();
        QMutexLocker lock(&sm);
        if (now - rateT0 >= 1'000'000'000) {
            bitrate = double(bytes - rateBytes0) * 8.0 * 1e9 / double(now - rateT0);
            rateT0 = now;
            rateBytes0 = bytes;
        }
    }
    q->m_active = false;
    stopEncoder = true;
    fqCond.notify_all();
    enc.join();
    if (encoderFailed) {
        excluded << venc.name; // OO§5.2: reopen with the next candidate
        ended = QStringLiteral("encoder %1 failed (%2): reopening with the next candidate").arg(venc.name, encoderError);
    }
    clearFrames();
    clearPackets();
    if (headerWritten && ended.isEmpty())
        av_write_trailer(oc); // a clean close (the interrupt deadline bounds it)
    {
        QMutexLocker lock(&sm);
        bitrate = 0;
    }
    cleanup();
    *why = ended.isEmpty() ? QStringLiteral("closed") : ended;
    return established;
}

// The encoder thread of one connection (OT§2.1): frames in, packets out.
void StreamOutput::Impl::runEncoder(VideoEncoder *venc, AVCodecContext *aenc)
{
    AVCodecContext *ctx = venc->ctx;
    const bool srt = cfg.protocol == StreamConfig::Protocol::Srt;
    AVFrame *in = av_frame_alloc();
    AVFrame *conv = nullptr; // YUV420P or the VAAPI surface
    AVFrame *silence = nullptr;
    AVPacket *pkt = av_packet_alloc();
    qint64 base = -1, lastPts = -1;
    qint64 audioNext = 0; // next audio sample (pts, 1/48000)
    struct Pending {
        qint64 pts, tickNs;
    };
    std::deque<Pending> pending; // pts → tick, for the latency (OT§6)
    auto fail = [this](const QString &e) {
        encoderError = e;
        encoderFailed = true;
        pqCond.notify_all();
    };
    if (aenc) {
        silence = av_frame_alloc();
        silence->format = aenc->sample_fmt;
        silence->nb_samples = aenc->frame_size > 0 ? aenc->frame_size : 1024;
        av_channel_layout_copy(&silence->ch_layout, &aenc->ch_layout);
        silence->sample_rate = aenc->sample_rate;
        av_frame_get_buffer(silence, 0);
        av_samples_set_silence(silence->data, 0, silence->nb_samples, aenc->ch_layout.nb_channels, AVSampleFormat(silence->format));
    }
    auto drainVideo = [&]() -> bool {
        while (true) {
            const int r = avcodec_receive_packet(ctx, pkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF)
                return true;
            if (r < 0) {
                fail(averr(r));
                return false;
            }
            const qint64 now = program::monotonicNs();
            while (!pending.empty() && pending.front().pts < pkt->pts)
                pending.pop_front();
            if (!pending.empty() && pending.front().pts == pkt->pts) {
                recordLatency(double(now - pending.front().tickNs) / 1e6);
                pending.pop_front();
            }
            pushPacket(av_packet_clone(pkt), 0);
            av_packet_unref(pkt);
        }
    };
    while (!stopEncoder && !stop) {
        std::shared_ptr<const OutputFrame> f;
        {
            std::unique_lock lock(fq);
            fqCond.wait_for(lock, std::chrono::milliseconds(50), [this] { return !frames.empty() || stopEncoder || stop; });
            if (frames.empty())
                continue;
            f = std::move(frames.front());
            frames.pop_front();
        }
        if (f->pixel != OutputRequest::Pixel::NV12 || f->size != fmt.size)
            continue;
        if (base < 0) {
            // OO§5.3: pts = the program frame number (SRT). RTMP starts at 0 per
            // connection (FLV / ingest timestamps) [I]; the SEI keeps the number.
            base = srt ? 0 : f->programFrame;
            audioNext = av_rescale_q(f->programFrame - base, ctx->time_base, AVRational{1, 48000});
        }
        const qint64 pts = f->programFrame - base;
        if (pts <= lastPts)
            continue;
        lastPts = pts;
        const qint64 tickNs = f->tickNs;
        const int w = fmt.size.width(), h = fmt.size.height();
        // The read-back slot as an AVFrame, no copy: the slot returns to the ring when FFmpeg releases it.
        av_frame_unref(in);
        in->format = AV_PIX_FMT_NV12;
        in->width = w;
        in->height = h;
        auto *holder = new std::shared_ptr<const OutputFrame>(f);
        in->buf[0] = av_buffer_create(const_cast<uint8_t *>(f->planes[0]), size_t(w) * size_t(h) * 3 / 2,
                                      [](void *opaque, uint8_t *) { delete static_cast<std::shared_ptr<const OutputFrame> *>(opaque); },
                                      holder, AV_BUFFER_FLAG_READONLY);
        in->data[0] = const_cast<uint8_t *>(f->planes[0]);
        in->data[1] = const_cast<uint8_t *>(f->planes[1]);
        in->linesize[0] = f->strides[0];
        in->linesize[1] = f->strides[1];
        f.reset();
        AVFrame *send = in;
        if (venc->vaapi) {
            if (!conv)
                conv = av_frame_alloc();
            av_frame_unref(conv);
            int r = av_hwframe_get_buffer(ctx->hw_frames_ctx, conv, 0);
            if (r >= 0)
                r = av_hwframe_transfer_data(conv, in, 0);
            if (r < 0) {
                fail(QStringLiteral("VAAPI upload: %1").arg(averr(r)));
                break;
            }
            av_frame_unref(in);
            send = conv;
        } else if (venc->planar) {
            if (!conv) {
                conv = av_frame_alloc();
                conv->format = AV_PIX_FMT_YUV420P;
                conv->width = w;
                conv->height = h;
                av_frame_get_buffer(conv, 0);
            }
            av_frame_make_writable(conv);
            for (int y = 0; y < h; ++y)
                std::memcpy(conv->data[0] + qsizetype(y) * conv->linesize[0], in->data[0] + qsizetype(y) * in->linesize[0], size_t(w));
            for (int y = 0; y < h / 2; ++y) {
                const uint8_t *s = in->data[1] + qsizetype(y) * in->linesize[1];
                uint8_t *cb = conv->data[1] + qsizetype(y) * conv->linesize[1], *cr = conv->data[2] + qsizetype(y) * conv->linesize[2];
                for (int x = 0; x < w / 2; ++x) {
                    cb[x] = s[2 * x];
                    cr[x] = s[2 * x + 1];
                }
            }
            av_frame_unref(in);
            send = conv;
        }
        send->pts = pts;
        send->color_range = AVCOL_RANGE_MPEG;
        send->colorspace = AVCOL_SPC_BT709;
        send->color_primaries = AVCOL_PRI_BT709;
        send->color_trc = AVCOL_TRC_BT709;
        send->chroma_location = AVCHROMA_LOC_LEFT;
        if (forceKey.exchange(false)) {
            send->pict_type = AV_PICTURE_TYPE_I;
            send->flags |= AV_FRAME_FLAG_KEY;
        } else {
            send->pict_type = AV_PICTURE_TYPE_NONE;
            send->flags &= ~AV_FRAME_FLAG_KEY;
        }
        av_frame_remove_side_data(send, AV_FRAME_DATA_SEI_UNREGISTERED);
        if (venc->sei) {
            // OT§5.3: the frame tag "obc:frame=<k>" (absolute program frame).
            const QByteArray tag = "obc:frame=" + QByteArray::number(pts + base);
            if (AVFrameSideData *sd = av_frame_new_side_data(send, AV_FRAME_DATA_SEI_UNREGISTERED, size_t(16 + tag.size()))) {
                std::memcpy(sd->data, kSeiUuid, 16);
                std::memcpy(sd->data + 16, tag.constData(), size_t(tag.size()));
            }
        }
        pending.push_back({pts, tickNs});
        const int r = avcodec_send_frame(ctx, send);
        if (send == in)
            av_frame_unref(in);
        if (r < 0) {
            fail(averr(r));
            break;
        }
        if (!drainVideo())
            break;
        // Silent audio up to the end of this video frame (OO§5.1).
        if (aenc) {
            const qint64 until = av_rescale_q(pts + 1, ctx->time_base, AVRational{1, 48000});
            while (audioNext + silence->nb_samples <= until) {
                silence->pts = audioNext;
                audioNext += silence->nb_samples;
                if (avcodec_send_frame(aenc, silence) < 0)
                    break;
                while (avcodec_receive_packet(aenc, pkt) == 0) {
                    pushPacket(av_packet_clone(pkt), 1);
                    av_packet_unref(pkt);
                }
            }
        }
    }
    av_packet_free(&pkt);
    av_frame_free(&in);
    av_frame_free(&conv);
    av_frame_free(&silence);
}

#endif // OBC_HAVE_FFMPEG

} // namespace obc::output
