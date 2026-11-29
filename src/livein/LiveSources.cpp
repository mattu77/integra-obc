#include "LiveSources.h"

#include "render/LiveInputs.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QUrl>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#if OBC_HAVE_FFMPEG
#include "FfmpegCommon.h"
extern "C" {
#include <libavutil/dict.h>
#if OBC_HAVE_AVDEVICE
#include <libavdevice/avdevice.h>
#endif
}
#endif

namespace obc::livein {

namespace {

using Clock = std::chrono::steady_clock;

bool validChannel(int c)
{
    return c >= 1 && c <= Channels;
}

// The source that owns a channel's picture: a replaced one stops publishing.
std::array<std::atomic<quint64>, Channels + 1> &owners()
{
    static std::array<std::atomic<quint64>, Channels + 1> o{};
    return o;
}

std::atomic<quint64> &nextSourceId()
{
    static std::atomic<quint64> n{1};
    return n;
}

} // namespace

// --- source strings ------------------------------------------------------------------------

ParsedSource parseSource(const QString &sourceIn, const QString &inputFormat, bool allowFile)
{
    ParsedSource p;
    const QString source = sourceIn.trimmed();
    if (source.isEmpty())
        return p;
    auto device = [&](const QString &name) {
        p.kind = SourceKind::Device;
#if defined(Q_OS_WIN)
        p.format = QStringLiteral("dshow");
        p.url = name.startsWith(QLatin1String("video=")) ? name : QStringLiteral("video=") + name;
#else
        p.format = QStringLiteral("v4l2");
        p.url = name;
#endif
        if (name.trimmed().isEmpty()) {
            p.kind = SourceKind::Invalid;
            p.error = QStringLiteral("no device named");
        }
    };
    const QString lower = source.toLower();
    if (lower.startsWith(QLatin1String("device:")))
        device(source.mid(7).trimmed());
    else if (lower.startsWith(QLatin1String("v4l2:"))) {
        device(source.mid(5).trimmed());
#if defined(Q_OS_WIN)
        p.kind = SourceKind::Invalid;
        p.error = QStringLiteral("v4l2 devices exist on Linux only (dshow:<name> on Windows)");
#endif
    } else if (lower.startsWith(QLatin1String("dshow:"))) {
        device(source.mid(6).trimmed());
#if !defined(Q_OS_WIN)
        p.kind = SourceKind::Invalid;
        p.error = QStringLiteral("DirectShow devices exist on Windows only (v4l2:/dev/videoN on Linux)");
#endif
    } else if (lower.startsWith(QLatin1String("lavfi:"))) {
        p.kind = SourceKind::Lavfi;
        p.format = QStringLiteral("lavfi");
        p.url = source.mid(6);
    } else if (QRegularExpression(QStringLiteral("^/dev/video\\d+$")).match(source).hasMatch()) {
        device(source);
#if defined(Q_OS_WIN)
        p.kind = SourceKind::Invalid;
        p.error = QStringLiteral("/dev/video devices exist on Linux only");
#endif
    } else {
        static const QStringList schemes{QStringLiteral("rtmp"),  QStringLiteral("rtmps"), QStringLiteral("rtmpt"), QStringLiteral("srt"),
                                         QStringLiteral("rtsp"),  QStringLiteral("rtsps"), QStringLiteral("http"),  QStringLiteral("https"),
                                         QStringLiteral("udp"),   QStringLiteral("rtp"),   QStringLiteral("tcp"),   QStringLiteral("hls")};
        const qsizetype colon = source.indexOf(QLatin1String("://"));
        const QString scheme = colon > 0 ? lower.left(colon) : QString();
        if (scheme == QLatin1String("file")) {
            p.kind = SourceKind::File;
            p.url = QUrl(source).toLocalFile();
        } else if (schemes.contains(scheme)) {
            p.kind = SourceKind::Network;
            p.url = source;
        } else if (colon > 0) {
            p.kind = SourceKind::Invalid;
            p.error = QStringLiteral("unsupported URL scheme %1").arg(scheme);
        } else {
            p.kind = SourceKind::File;
            p.url = QDir::fromNativeSeparators(source);
        }
    }
    if (p.kind == SourceKind::File && !allowFile) {
        p.kind = SourceKind::Invalid;
        p.error = QStringLiteral("a file is not a live input (files are played by Clip channels)");
    }
    if (!inputFormat.trimmed().isEmpty() && p.kind != SourceKind::Invalid)
        p.format = inputFormat.trimmed();
    return p;
}

QString redactedSource(const QString &source)
{
    QString s = source;
    // user:password@ in any URL.
    static const QRegularExpression userinfo(QStringLiteral("^([a-zA-Z][a-zA-Z0-9+.-]*://)[^/@]+@"));
    s.replace(userinfo, QStringLiteral("\\1***@"));
    // SRT passphrase / stream id; RTMP stream key (the last path segment).
    static const QRegularExpression srtSecret(QStringLiteral("([?&](?:passphrase|streamid)=)[^&]*"), QRegularExpression::CaseInsensitiveOption);
    s.replace(srtSecret, QStringLiteral("\\1***"));
    if (s.startsWith(QLatin1String("rtmp"), Qt::CaseInsensitive)) {
        const qsizetype scheme = s.indexOf(QLatin1String("://"));
        const qsizetype app = s.indexOf(u'/', scheme + 3);
        const qsizetype key = app >= 0 ? s.indexOf(u'/', app + 1) : -1;
        if (key > 0 && key + 1 < s.size())
            s = s.left(key + 1) + QStringLiteral("***");
    }
    return s;
}

bool decodingAvailable()
{
    return OBC_HAVE_FFMPEG != 0;
}

bool devicesAvailable()
{
    return OBC_HAVE_FFMPEG != 0 && OBC_HAVE_AVDEVICE != 0;
}

QStringList captureDevices()
{
    QStringList out;
#if defined(Q_OS_LINUX)
    // sysfs only: the node's name and index (index 0 = the capture node of a USB camera;
    // metadata nodes have 1). No device is opened (LS§3.2).
    const QString root = qEnvironmentVariable("OBC_LIVEIN_SYSFS", QStringLiteral("/sys/class/video4linux"));
    QDir dir(root);
    QStringList nodes = dir.entryList({QStringLiteral("video*")}, QDir::Dirs | QDir::System | QDir::NoDotAndDotDot);
    std::sort(nodes.begin(), nodes.end(), [](const QString &a, const QString &b) { return a.mid(5).toInt() < b.mid(5).toInt(); });
    for (const QString &n : nodes) {
        auto readLine = [&](const QString &f) {
            QFile file(dir.filePath(n + u'/' + f));
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readLine()).trimmed() : QString();
        };
        const QString index = readLine(QStringLiteral("index"));
        if (!index.isEmpty() && index != QLatin1String("0"))
            continue;
        out << QStringLiteral("/dev/%1\t%2").arg(n, readLine(QStringLiteral("name")));
    }
#elif defined(Q_OS_WIN) && OBC_HAVE_FFMPEG && OBC_HAVE_AVDEVICE
    avdevice_register_all();
    const AVInputFormat *dshow = av_find_input_format("dshow");
    AVDeviceInfoList *list = nullptr;
    if (dshow && avdevice_list_input_sources(dshow, nullptr, nullptr, &list) >= 0 && list) {
        for (int i = 0; i < list->nb_devices; ++i) {
            const AVDeviceInfo *d = list->devices[i];
            bool video = false;
            for (int k = 0; k < d->nb_media_types; ++k)
                video = video || d->media_types[k] == AVMEDIA_TYPE_VIDEO;
            if (video)
                out << QStringLiteral("dshow:%1\t%2").arg(QString::fromUtf8(d->device_description), QString::fromUtf8(d->device_description));
        }
        avdevice_free_list_devices(&list);
    }
#endif
    return out;
}

// --- one source ----------------------------------------------------------------------------

class Source : public std::enable_shared_from_this<Source>
{
public:
    Source(int channel, SourceConfig config, LiveInputManager::Logger logger)
        : m_channel(channel), m_config(std::move(config)), m_logger(std::move(logger)), m_id(nextSourceId()++)
    {
    }
    void start()
    {
        owners()[size_t(m_channel)] = m_id;
        auto self = shared_from_this();
        m_thread = std::thread([self] { self->run(); });
    }
    void requestStop()
    {
        {
            std::lock_guard<std::mutex> l(m_waitMutex);
            m_stop = true;
        }
        m_wake.notify_all();
    }
    bool finished() const { return m_finished; }
    void join()
    {
        if (m_thread.joinable())
            m_thread.join();
    }
    void detach()
    {
        if (m_thread.joinable())
            m_thread.detach();
    }
    QString status() const
    {
        std::lock_guard<std::mutex> l(m_mutex);
        return m_status;
    }
    SourceStats stats() const
    {
        std::lock_guard<std::mutex> l(m_mutex);
        return m_stats;
    }
    const SourceConfig &config() const { return m_config; }
    bool stopping() const { return m_stop; }

    // FFmpeg's interrupt callback: a stop, or a stalled open / read.
    bool interrupted() const
    {
        if (m_stop)
            return true;
        const qint64 d = m_deadlineNs.load();
        return d > 0 && Clock::now().time_since_epoch().count() > d;
    }

private:
    void run();
    void setStatus(const QString &s, bool error = false)
    {
        bool changed = false;
        {
            std::lock_guard<std::mutex> l(m_mutex);
            changed = s != m_status;
            m_status = s;
        }
        // Rate limit (LS§4): a new state, or the same error again after 30 s.
        const qint64 now = Clock::now().time_since_epoch().count();
        if (m_logger && (changed || (error && now - m_lastLogNs > 30'000'000'000LL))) {
            m_lastLogNs = now;
            m_logger(m_channel, s.startsWith(QLatin1String("OK ")) ? QStringLiteral("receiving %1 (%2)").arg(s.mid(3), redactedSource(m_config.source))
                                                                     : s,
                     error);
        }
    }
    bool waitFor(int ms)
    {
        std::unique_lock<std::mutex> l(m_waitMutex);
        return !m_wake.wait_for(l, std::chrono::milliseconds(ms), [this] { return m_stop.load(); });
    }
    void publish(const QImage &img)
    {
        if (owners()[size_t(m_channel)] != m_id || m_stop)
            return;
        render::live::publish(m_channel, img);
    }
#if OBC_HAVE_FFMPEG
    bool session(QString *error); // one open → read → decode run; false: retry after a pause
#endif

    const int m_channel;
    const SourceConfig m_config;
    LiveInputManager::Logger m_logger;
    const quint64 m_id;
    std::thread m_thread;
    std::atomic<bool> m_stop{false}, m_finished{false};
    std::mutex m_waitMutex;
    std::condition_variable m_wake;
    mutable std::mutex m_mutex;
    QString m_status = QStringLiteral("CONNECTING");
    SourceStats m_stats;
    std::atomic<qint64> m_deadlineNs{0};
    qint64 m_lastLogNs = 0;
};

#if OBC_HAVE_FFMPEG

namespace {

using namespace ff;

QString averr(int e)
{
    return ff::error(e);
}

int interruptCb(void *opaque)
{
    return static_cast<const Source *>(opaque)->interrupted() ? 1 : 0;
}

qint64 nowNs()
{
    return Clock::now().time_since_epoch().count();
}

void initFfmpeg()
{
    ff::init();
}

} // namespace

bool Source::session(QString *error)
{
    initFfmpeg();
    const ParsedSource ps = parseSource(m_config.source, m_config.inputFormat, m_config.allowFile);
    if (ps.kind == SourceKind::Invalid) {
        *error = ps.error;
        return false;
    }
    if ((ps.kind == SourceKind::Device || ps.kind == SourceKind::Lavfi) && !devicesAvailable()) {
        *error = QStringLiteral("capture devices disabled: obc-renderer was built without libavdevice");
        return false;
    }
    if (ps.kind == SourceKind::File && !QFileInfo::exists(ps.url)) {
        *error = QStringLiteral("file not found: %1").arg(ps.url);
        return false;
    }
    const AVInputFormat *fmt = nullptr;
    if (!ps.format.isEmpty()) {
        fmt = av_find_input_format(ps.format.toUtf8().constData());
        if (!fmt) {
            *error = QStringLiteral("unknown input format %1").arg(ps.format);
            return false;
        }
    }
    AVDictionary *opts = nullptr;
    auto opt = [&opts](const char *k, const QString &v) { av_dict_set(&opts, k, v.toUtf8().constData(), 0); };
    const bool network = ps.kind == SourceKind::Network;
    const int latency = m_config.latencyMs;
    if (ps.kind == SourceKind::Device) {
        if (m_config.width > 0 && m_config.height > 0)
            opt("video_size", QStringLiteral("%1x%2").arg(m_config.width).arg(m_config.height));
        if (m_config.fps > 0)
            opt("framerate", QString::number(m_config.fps));
        if (!m_config.pixelFormat.isEmpty())
            opt(ps.format == QLatin1String("dshow") ? "pixel_format" : "input_format", m_config.pixelFormat);
    }
    if (network) {
        const QString scheme = ps.url.section(QStringLiteral("://"), 0, 0).toLower();
        // Low delay (LS§3.3): small probes, no demuxer buffering beyond `latency`.
        opt("probesize", QStringLiteral("1000000"));
        opt("analyzeduration", QStringLiteral("1000000"));
        opt("fflags", QStringLiteral("nobuffer"));
        opt("rw_timeout", QStringLiteral("5000000"));
        if (scheme == QLatin1String("srt") && latency >= 0 && !ps.url.contains(QLatin1String("latency=")))
            opt("latency", QString::number(qint64(latency) * 1000)); // microseconds
        if (scheme.startsWith(QLatin1String("rtmp"))) {
            opt("rtmp_live", QStringLiteral("live"));
            if (latency >= 0)
                opt("rtmp_buffer", QString::number(latency));
        }
        if (scheme.startsWith(QLatin1String("rtsp"))) {
            opt("rtsp_transport", QStringLiteral("tcp"));
            opt("max_delay", QString::number(qint64(latency >= 0 ? latency : 500) * 1000));
        }
        if (scheme == QLatin1String("udp") || scheme == QLatin1String("rtp")) {
            opt("overrun_nonfatal", QStringLiteral("1"));
            opt("fifo_size", QStringLiteral("278876"));
        }
        if (scheme.startsWith(QLatin1String("http"))) {
            opt("reconnect", QStringLiteral("1"));
            opt("reconnect_streamed", QStringLiteral("1"));
            opt("live_start_index", QStringLiteral("-1"));
        }
    }
    FormatCloser fc;
    fc.ctx = avformat_alloc_context();
    fc.ctx->interrupt_callback.callback = interruptCb;
    fc.ctx->interrupt_callback.opaque = this;
    // A capture device is read without blocking: a camera that stops delivering (USB errors)
    // would hold the read in the kernel, out of reach of the interrupt check, and keep the
    // device open for good (a reconfigured channel then finds it busy).
    if (ps.format == QLatin1String("v4l2"))
        fc.ctx->flags |= AVFMT_FLAG_NONBLOCK;
    // Opening may wait for a listener / a peer: interruptible, at most 10 s per attempt.
    m_deadlineNs = nowNs() + 10'000'000'000LL;
    int r = avformat_open_input(&fc.ctx, ps.url.toUtf8().constData(), fmt, &opts);
    av_dict_free(&opts);
    if (r < 0) {
        fc.ctx = nullptr; // freed by avformat_open_input
        *error = m_stop ? QString() : QStringLiteral("cannot open %1: %2").arg(redactedSource(m_config.source), averr(r));
        return false;
    }
    m_deadlineNs = nowNs() + 10'000'000'000LL;
    // v4l2 knows its stream at open (size, format, rate); probing it would spin on the
    // non-blocking reads of a device that sends nothing.
    if (ps.format != QLatin1String("v4l2") && (r = avformat_find_stream_info(fc.ctx, nullptr)) < 0) {
        *error = m_stop ? QString() : QStringLiteral("no stream information: %1").arg(averr(r));
        return false;
    }
    const AVCodec *codec = nullptr;
    const int vs = av_find_best_stream(fc.ctx, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (vs < 0 || !codec) {
        *error = QStringLiteral("no video stream in %1").arg(redactedSource(m_config.source));
        return false;
    }
    // Audio is out of scope (LS§2): every other stream is discarded by the demuxer.
    for (unsigned i = 0; i < fc.ctx->nb_streams; ++i)
        if (int(i) != vs)
            fc.ctx->streams[i]->discard = AVDISCARD_ALL;
    AVStream *st = fc.ctx->streams[vs];
    CodecCloser cc;
    cc.ctx = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(cc.ctx, st->codecpar);
    cc.ctx->thread_count = 0; // auto
    // Live sources: slice threads (frame threads hold back a frame per thread, LS§3.3); files: frame threads.
    if (ps.kind == SourceKind::Network || ps.kind == SourceKind::Device)
        cc.ctx->thread_type = FF_THREAD_SLICE;
    cc.ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    if ((r = avcodec_open2(cc.ctx, codec, nullptr)) < 0) {
        *error = QStringLiteral("cannot open the %1 decoder: %2").arg(QString::fromUtf8(codec->name), averr(r));
        return false;
    }
    double nominal = 0;
    if (st->avg_frame_rate.num > 0 && st->avg_frame_rate.den > 0)
        nominal = av_q2d(st->avg_frame_rate);
    else if (st->r_frame_rate.num > 0 && st->r_frame_rate.den > 0)
        nominal = av_q2d(st->r_frame_rate);
    const double tb = av_q2d(st->time_base);
    // Pacing (LS§3.4): frames are shown at their timestamps' pace (a file or a burst of a
    // segmented stream is not drawn faster than real time); late frames are not held back.
    const bool pace = ps.kind == SourceKind::File || ps.kind == SourceKind::Lavfi || ps.kind == SourceKind::Network;
    qint64 clockBaseNs = 0;
    double clockBasePts = 0;
    bool haveClock = false;
    PacketCloser pkt;
    FrameCloser frame;
    SwsCloser sws;
    QElapsedTimer rate;
    rate.start();
    quint64 framesAtRate = 0;
    bool announced = false;
    double decodeMsSum = 0, convertMsSum = 0;
    quint64 frames = 0;
    const qint64 stallNs = qint64(std::max(5000, 3 * std::max(0, latency))) * 1'000'000LL;
    auto deliver = [&](AVFrame *f) -> bool {
        QElapsedTimer conv;
        conv.start();
        const bool deint = m_config.deinterlace == QLatin1String("on") || (m_config.deinterlace == QLatin1String("auto") && isInterlaced(f));
        const int w = f->width, h = f->height;
        if (w <= 0 || h <= 0)
            return true;
        // A cheap deinterlace (LS§5): the top field (every second line) scaled to the full height.
        const QImage img = ff::toRgba(sws, f, deint);
        if (img.isNull())
            return false;
        convertMsSum += conv.nsecsElapsed() / 1e6;
        // Pace by the timestamps (no queue: this thread waits, the renderer keeps drawing the previous frame).
        const qint64 pts = f->best_effort_timestamp;
        if (pace && pts != AV_NOPTS_VALUE) {
            const double t = pts * tb;
            const qint64 now = nowNs();
            if (!haveClock || t < clockBasePts) {
                haveClock = true;
                clockBasePts = t;
                clockBaseNs = now;
            }
            const qint64 due = clockBaseNs + qint64((t - clockBasePts) * 1e9);
            if (due - now > 2'000'000'000LL) {
                clockBasePts = t; // a jump in the timestamps: start again
                clockBaseNs = now;
            } else if (due > now + 1'000'000) {
                if (!waitFor(int((due - now) / 1'000'000)))
                    return false;
            } else if (now - due > 1'000'000'000LL) {
                clockBasePts = t; // far behind (a stall): catch up from here
                clockBaseNs = now;
            }
        }
        publish(img);
        render::live::setResolution(m_channel, img.size());
        ++frames;
        {
            std::lock_guard<std::mutex> l(m_mutex);
            m_stats.size = img.size();
            m_stats.nominalFps = nominal;
            ++m_stats.frames;
            m_stats.decodeMs = decodeMsSum / double(frames);
            m_stats.convertMs = convertMsSum / double(frames);
        }
        ++framesAtRate;
        if (rate.elapsed() >= 1000) {
            std::lock_guard<std::mutex> l(m_mutex);
            m_stats.fps = framesAtRate * 1000.0 / rate.elapsed();
            framesAtRate = 0;
            rate.restart();
        }
        if (!announced) {
            announced = true;
            const double shown = nominal > 0 ? nominal : 0;
            setStatus(QStringLiteral("OK %1 %2 %3").arg(w).arg(h).arg(shown > 0 ? QString::number(shown, 'g', 4) : QStringLiteral("0")));
        }
        return true;
    };
    // The stall clock runs from the last packet with data (an empty one is no picture).
    qint64 lastData = nowNs();
    for (;;) {
        if (m_stop)
            return true;
        m_deadlineNs = lastData + stallNs;
        r = av_read_frame(fc.ctx, pkt.p);
        if (r == AVERROR(EAGAIN)) {
            // A non-blocking device with no frame yet.
            if (interrupted()) {
                if (m_stop)
                    return true;
                *error = QStringLiteral("no data for %1 s").arg(stallNs / 1'000'000'000LL);
                return false;
            }
            if (!waitFor(2))
                return true;
            continue;
        }
        if (r == AVERROR_EOF && (ps.kind == SourceKind::File) && m_config.loop) {
            // A file starts again at its end (LS§2 loop).
            avcodec_flush_buffers(cc.ctx);
            av_seek_frame(fc.ctx, vs, st->start_time != AV_NOPTS_VALUE ? st->start_time : 0, AVSEEK_FLAG_BACKWARD);
            haveClock = false;
            continue;
        }
        if (r < 0) {
            if (m_stop)
                return true;
            *error = r == AVERROR_EOF ? QStringLiteral("end of stream") : r == AVERROR_EXIT ? QStringLiteral("no data for %1 s").arg(stallNs / 1'000'000'000LL)
                                                                                               : QStringLiteral("read: %1").arg(averr(r));
            return false;
        }
        if (pkt.p->stream_index != vs || pkt.p->size <= 0) {
            av_packet_unref(pkt.p);
            continue;
        }
        QElapsedTimer dec;
        dec.start();
        r = avcodec_send_packet(cc.ctx, pkt.p);
        av_packet_unref(pkt.p);
        if (r < 0 && r != AVERROR(EAGAIN)) {
            // A damaged packet: keep reading (the next keyframe recovers).
            continue;
        }
        while ((r = avcodec_receive_frame(cc.ctx, frame.f)) >= 0) {
            decodeMsSum += dec.nsecsElapsed() / 1e6;
            const bool ok = deliver(frame.f);
            av_frame_unref(frame.f);
            dec.restart(); // the pacing wait in deliver() is not decoding
            if (!ok)
                return m_stop.load();
        }
        lastData = nowNs();
    }
}

#endif

void Source::run()
{
    if (m_config.isEmpty()) {
        setStatus(QStringLiteral("NO_SOURCE"));
        m_finished = true;
        return;
    }
#if OBC_HAVE_FFMPEG
    bool first = true;
    while (!m_stop) {
        if (!first) {
            std::lock_guard<std::mutex> l(m_mutex);
            ++m_stats.reconnects;
        }
        setStatus(QStringLiteral("CONNECTING"));
        QString error;
        const bool stopped = session(&error);
        if (owners()[size_t(m_channel)] == m_id)
            render::live::clear(m_channel); // no signal: the no-signal picture (LS§6)
        if (stopped || m_stop)
            break;
        setStatus(QStringLiteral("ERROR ") + (error.isEmpty() ? QStringLiteral("disconnected") : error), true);
        // Streams and unplugged devices retry forever (LS§3.5).
        if (!waitFor(std::max(1, m_config.reconnectS) * 1000))
            break;
        first = false;
    }
#else
    setStatus(QStringLiteral("ERROR obc-renderer was built without FFmpeg"), true);
#endif
    m_finished = true;
}

// --- the manager ---------------------------------------------------------------------------

struct LiveInputManager::Private {
    mutable std::mutex mutex;
    std::array<std::shared_ptr<Source>, Channels + 1> sources;
    std::array<SourceConfig, Channels + 1> configs;
    QList<std::shared_ptr<Source>> retiring;
    Logger logger;
    void reap()
    {
        for (auto it = retiring.begin(); it != retiring.end();) {
            if ((*it)->finished()) {
                (*it)->join();
                it = retiring.erase(it);
            } else {
                ++it;
            }
        }
    }
};

LiveInputManager::LiveInputManager() : d(std::make_unique<Private>()) {}

LiveInputManager::~LiveInputManager()
{
    stopAll();
}

void LiveInputManager::setLogger(Logger logger)
{
    std::lock_guard<std::mutex> l(d->mutex);
    d->logger = std::move(logger);
}

void LiveInputManager::configure(int channel, const SourceConfig &config)
{
    if (!validChannel(channel))
        return;
    std::lock_guard<std::mutex> l(d->mutex);
    d->reap();
    if (d->configs[size_t(channel)] == config && (d->sources[size_t(channel)] || config.isEmpty()))
        return;
    d->configs[size_t(channel)] = config;
    if (auto old = d->sources[size_t(channel)]) {
        old->requestStop();
        d->retiring.append(old);
        d->sources[size_t(channel)].reset();
    }
    owners()[size_t(channel)] = 0;
    render::live::clear(channel);
    render::live::setResolution(channel, QSize(1920, 1080));
    render::live::setConfigured(channel, !config.isEmpty());
    if (config.isEmpty())
        return;
    auto s = std::make_shared<Source>(channel, config, d->logger);
    d->sources[size_t(channel)] = s;
    s->start();
}

SourceConfig LiveInputManager::config(int channel) const
{
    if (!validChannel(channel))
        return {};
    std::lock_guard<std::mutex> l(d->mutex);
    return d->configs[size_t(channel)];
}

QString LiveInputManager::status(int channel) const
{
    if (!validChannel(channel))
        return QStringLiteral("NO_SOURCE");
    std::lock_guard<std::mutex> l(d->mutex);
    const auto &s = d->sources[size_t(channel)];
    return s ? s->status() : QStringLiteral("NO_SOURCE");
}

SourceStats LiveInputManager::stats(int channel) const
{
    if (!validChannel(channel))
        return {};
    std::lock_guard<std::mutex> l(d->mutex);
    const auto &s = d->sources[size_t(channel)];
    return s ? s->stats() : SourceStats{};
}

void LiveInputManager::stopAll(int timeoutMs)
{
    QList<std::shared_ptr<Source>> all;
    {
        std::lock_guard<std::mutex> l(d->mutex);
        for (int c = 1; c <= Channels; ++c)
            if (auto s = d->sources[size_t(c)]) {
                s->requestStop();
                all.append(s);
                d->sources[size_t(c)].reset();
                owners()[size_t(c)] = 0;
                render::live::clear(c);
                render::live::setConfigured(c, false);
            }
        all += d->retiring;
        d->retiring.clear();
        for (auto &s : all)
            s->requestStop();
    }
    QElapsedTimer t;
    t.start();
    for (auto &s : all) {
        while (!s->finished() && t.elapsed() < timeoutMs)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (s->finished())
            s->join();
        else
            s->detach(); // a call that does not return to its interrupt check; the thread ends on its own
    }
}

// --- configuration keys ---------------------------------------------------------------------

QStringList configKeyNames()
{
    return {QStringLiteral("source"), QStringLiteral("width"), QStringLiteral("height"), QStringLiteral("fps"), QStringLiteral("pixelFormat"),
            QStringLiteral("inputFormat"), QStringLiteral("latency"), QStringLiteral("loop"), QStringLiteral("deinterlace"),
            QStringLiteral("audio"), QStringLiteral("reconnect")};
}

QString configValue(const SourceConfig &c, const QString &key)
{
    if (key == QLatin1String("source"))
        return c.source;
    if (key == QLatin1String("width"))
        return QString::number(c.width);
    if (key == QLatin1String("height"))
        return QString::number(c.height);
    if (key == QLatin1String("fps"))
        return QString::number(c.fps);
    if (key == QLatin1String("pixelFormat"))
        return c.pixelFormat;
    if (key == QLatin1String("inputFormat"))
        return c.inputFormat;
    if (key == QLatin1String("latency"))
        return QString::number(c.latencyMs);
    if (key == QLatin1String("loop"))
        return c.loop ? QStringLiteral("true") : QStringLiteral("false");
    if (key == QLatin1String("deinterlace"))
        return c.deinterlace;
    if (key == QLatin1String("audio"))
        return c.audio ? QStringLiteral("on") : QStringLiteral("off");
    if (key == QLatin1String("reconnect"))
        return QString::number(c.reconnectS);
    return {};
}

bool setConfigValue(SourceConfig &c, const QString &key, const QString &valueIn, QString *error)
{
    const QString value = valueIn.trimmed();
    auto bad = [&](const QString &why) {
        if (error)
            *error = QStringLiteral("%1 = \"%2\": %3").arg(key, valueIn, why);
        return false;
    };
    auto integer = [&](int lo, int hi, int *out) {
        bool ok = false;
        const int n = value.toInt(&ok);
        if (!ok || n < lo || n > hi)
            return bad(QStringLiteral("expected an integer from %1 to %2").arg(lo).arg(hi));
        *out = n;
        return true;
    };
    if (key == QLatin1String("source")) {
        const ParsedSource p = parseSource(value);
        if (p.kind == SourceKind::Invalid)
            return bad(p.error);
        c.source = value;
        return true;
    }
    if (key == QLatin1String("width"))
        return integer(0, 16384, &c.width);
    if (key == QLatin1String("height"))
        return integer(0, 16384, &c.height);
    if (key == QLatin1String("fps")) {
        bool ok = false;
        const double f = value.toDouble(&ok);
        if (!ok || f < 0 || f > 1000)
            return bad(QStringLiteral("expected a number from 0 to 1000"));
        c.fps = f;
        return true;
    }
    if (key == QLatin1String("pixelFormat")) {
        c.pixelFormat = value;
        return true;
    }
    if (key == QLatin1String("inputFormat")) {
        c.inputFormat = value;
        return true;
    }
    if (key == QLatin1String("latency")) {
        if (value.isEmpty()) {
            c.latencyMs = -1;
            return true;
        }
        return integer(-1, 60000, &c.latencyMs);
    }
    if (key == QLatin1String("loop") || key == QLatin1String("audio")) {
        const QString l = value.toLower();
        const bool on = l == QLatin1String("true") || l == QLatin1String("1") || l == QLatin1String("yes") || l == QLatin1String("on");
        const bool off = l == QLatin1String("false") || l == QLatin1String("0") || l == QLatin1String("no") || l == QLatin1String("off");
        if (!on && !off)
            return bad(QStringLiteral("expected true or false"));
        if (key == QLatin1String("audio")) {
            if (on)
                return bad(QStringLiteral("audio is not supported (live-sources.md LS§2): off"));
            c.audio = false;
        } else {
            c.loop = on;
        }
        return true;
    }
    if (key == QLatin1String("deinterlace")) {
        const QString l = value.toLower();
        if (l != QLatin1String("auto") && l != QLatin1String("on") && l != QLatin1String("off"))
            return bad(QStringLiteral("allowed: auto, on, off"));
        c.deinterlace = l;
        return true;
    }
    if (key == QLatin1String("reconnect"))
        return integer(1, 3600, &c.reconnectS);
    return bad(QStringLiteral("unknown key"));
}

QString fileKeyOf(const QString &guiKey)
{
    static const QHash<QString, QString> m{{QStringLiteral("SOURCE"), QStringLiteral("source")},
                                           {QStringLiteral("WIDTH"), QStringLiteral("width")},
                                           {QStringLiteral("HEIGHT"), QStringLiteral("height")},
                                           {QStringLiteral("FPS"), QStringLiteral("fps")},
                                           {QStringLiteral("PIXELFORMAT"), QStringLiteral("pixelFormat")},
                                           {QStringLiteral("INPUTFORMAT"), QStringLiteral("inputFormat")},
                                           {QStringLiteral("LATENCY"), QStringLiteral("latency")},
                                           {QStringLiteral("LOOP"), QStringLiteral("loop")},
                                           {QStringLiteral("DEINTERLACE"), QStringLiteral("deinterlace")},
                                           {QStringLiteral("RECONNECT"), QStringLiteral("reconnect")}};
    return m.value(guiKey);
}

namespace {

QString quoted(const QString &s)
{
    QString q = s;
    q.replace(u'"', QStringLiteral("\\\""));
    return u'"' + q + u'"';
}

} // namespace

std::optional<QString> keyGet(const LiveInputManager &m, const QString &key)
{
    if (key == QLatin1String("OBC_LIVEIN_DEVICES")) {
        QStringList out;
        for (const QString &d : captureDevices())
            out << QStringLiteral("{ %1 %2 }").arg(quoted(d.section(u'\t', 0, 0)), quoted(d.section(u'\t', 1)));
        return out.join(u' ');
    }
    if (key == QLatin1String("OBC_LIVEIN*INACTIVE_MODE"))
        return render::live::inactiveMode() == render::live::InactiveMode::Transparent ? QStringLiteral("TRANSPARENT")
               : render::live::inactiveMode() == render::live::InactiveMode::Black     ? QStringLiteral("BLACK")
                                                                                       : QStringLiteral("TESTCARD");
    const QStringList p = key.split(u'*');
    if (p.size() != 3 || p[0] != QLatin1String("OBC_LIVEIN"))
        return std::nullopt;
    bool ok = false;
    const int n = p[1].toInt(&ok);
    if (!ok || n < 1 || n > Channels)
        return std::nullopt;
    if (p[2] == QLatin1String("STATUS"))
        return m.status(n);
    const QString fk = fileKeyOf(p[2]);
    if (fk.isEmpty())
        return std::nullopt;
    return configValue(m.config(n), fk);
}

QString keySet(LiveInputManager &m, const QString &key, const QString &value, int *channel)
{
    if (channel)
        *channel = 0;
    if (key == QLatin1String("OBC_LIVEIN*INACTIVE_MODE")) {
        const QString v = value.trimmed().toUpper();
        if (v != QLatin1String("BLACK") && v != QLatin1String("TRANSPARENT") && v != QLatin1String("TESTCARD"))
            return QStringLiteral("allowed: TESTCARD, BLACK, TRANSPARENT");
        render::live::setInactiveMode(v == QLatin1String("TRANSPARENT") ? render::live::InactiveMode::Transparent
                                      : v == QLatin1String("BLACK")     ? render::live::InactiveMode::Black
                                                                        : render::live::InactiveMode::TestCard);
        return {};
    }
    const QStringList p = key.split(u'*');
    bool ok = false;
    const int n = p.size() == 3 && p[0] == QLatin1String("OBC_LIVEIN") ? p[1].toInt(&ok) : 0;
    if (!ok || n < 1 || n > Channels)
        return QStringLiteral("invalid command SET");
    const QString fk = fileKeyOf(p[2]);
    if (fk.isEmpty())
        return p[2] == QLatin1String("STATUS") ? QStringLiteral("read only") : QStringLiteral("invalid command SET");
    SourceConfig c = m.config(n);
    QString e;
    if (!setConfigValue(c, fk, value, &e))
        return e;
    m.configure(n, c); // restarts only this channel, and only when changed
    if (channel)
        *channel = n;
    return {};
}

} // namespace obc::livein
