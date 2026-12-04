#include "ClipPlayers.h"

#include "platform/XdgDirs.h"
#include "render/LiveInputs.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHostInfo>
#include <QNetworkInterface>
#include <QStandardPaths>

#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

#if OBC_HAVE_FFMPEG
#include "FfmpegCommon.h"
#endif

namespace obc::livein {

namespace {

using Clock = std::chrono::steady_clock;

qint64 nowNs()
{
    return Clock::now().time_since_epoch().count();
}

constexpr int PictureBase = 32; // codec::ClipPictureBase

QString sanitize(QString s)
{
    s.replace(u'\\', u'/');
    return s;
}

} // namespace

// --- paths ------------------------------------------------------------------------------------

QString defaultClipRoot()
{
    QString base = obc::platform::xdgOverride("XDG_DATA_HOME");
    if (base.isEmpty())
        base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/share");
    return base + QStringLiteral("/obc/clips");
}

ClipPaths parseClipPaths(const QString &roots, const QString &aliases)
{
    ClipPaths p;
    for (const QString &r : roots.split(u';', Qt::SkipEmptyParts))
        if (!r.trimmed().isEmpty())
            p.roots << sanitize(r.trimmed());
    if (p.roots.isEmpty())
        p.roots << defaultClipRoot();
    for (const QString &a : aliases.split(u';', Qt::SkipEmptyParts)) {
        const qsizetype eq = a.indexOf(u'=');
        if (eq <= 0)
            continue;
        p.aliases.append({sanitize(a.left(eq).trimmed()), sanitize(a.mid(eq + 1).trimmed())});
    }
    return p;
}

QString clipRootsText(const ClipPaths &paths)
{
    return paths.roots.join(u';');
}

QString clipAliasesText(const ClipPaths &paths)
{
    QStringList l;
    for (const auto &a : paths.aliases)
        l << a.first + u'=' + a.second;
    return l.join(u';');
}

namespace {

QString withSlash(QString d)
{
    if (!d.isEmpty() && !d.endsWith(u'/'))
        d += u'/';
    return d;
}

// The addresses of the machine's interfaces in order (<if0> … <if2>) [I].
QStringList interfaceAddresses()
{
    QStringList out;
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        if (!(i.flags() & QNetworkInterface::IsUp) || (i.flags() & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                out << e.ip().toString();
    }
    return out;
}

} // namespace

QString resolveClipName(const QString &nameIn, const ClipPaths &paths, const ClipNameContext &ctx, QString *relative, QString *expanded)
{
    QString name = sanitize(nameIn.trimmed());
    if (name.size() >= 2 && name.front() == u'"' && name.back() == u'"')
        name = name.mid(1, name.size() - 2);
    // CL§2.5: the variables other than <clip_root>.
    QString base = ctx.baseScene;
    if (base.isEmpty() && !ctx.absoluteScene.isEmpty())
        base = ctx.absoluteScene.section(u'/', -1);
    name.replace(QLatin1String("<base_scene_name>"), base, Qt::CaseInsensitive);
    name.replace(QLatin1String("<absolute_scene_name>"), ctx.absoluteScene, Qt::CaseInsensitive);
    QString abs2 = ctx.absoluteScene;
    while (abs2.startsWith(u'/'))
        abs2.remove(0, 1);
    name.replace(QLatin1String("<absolute_scene2_name>"), abs2, Qt::CaseInsensitive);
    name.replace(QLatin1String("<hostname>"), QHostInfo::localHostName(), Qt::CaseInsensitive);
    if (name.contains(QLatin1String("<if"), Qt::CaseInsensitive)) {
        const QStringList ifs = interfaceAddresses();
        for (int i = 0; i < 3; ++i)
            name.replace(QStringLiteral("<if%1>").arg(i), ifs.value(i), Qt::CaseInsensitive);
    }
    QStringList candidates;
    QStringList rels;
    const bool rooted = name.startsWith(QLatin1String("<clip_root>"), Qt::CaseInsensitive);
    if (rooted) {
        QString rest = name.mid(11);
        while (rest.startsWith(u'/'))
            rest.remove(0, 1);
        for (const QString &r : paths.roots) {
            candidates << withSlash(r) + rest;
            rels << rest;
        }
    } else {
        QString local = name;
        for (const auto &a : paths.aliases)
            if (!a.first.isEmpty() && name.startsWith(a.first, Qt::CaseInsensitive)) {
                local = withSlash(a.second) + name.mid(a.first.size()).remove(QRegularExpression(QStringLiteral("^/+")));
                break;
            }
        candidates << local;
        // NAME_RELATIVE: the part below a root, if it is below one.
        QString rel;
        for (const QString &r : paths.roots)
            if (local.startsWith(withSlash(r)))
                rel = local.mid(withSlash(r).size());
        rels << (rel.isEmpty() ? name : rel);
        // A relative name is looked up below the roots too [I].
        if (QFileInfo(local).isRelative() && !local.contains(u':'))
            for (const QString &r : paths.roots) {
                candidates << withSlash(r) + local;
                rels << local;
            }
    }
    if (expanded)
        *expanded = candidates.value(0);
    if (relative)
        *relative = rels.value(0);
    for (int i = 0; i < candidates.size(); ++i)
        if (QFileInfo(candidates[i]).isFile()) {
            if (expanded)
                *expanded = candidates[i];
            if (relative)
                *relative = rels[i];
            return candidates[i];
        }
    return {};
}

QString listClipDirectory(const ClipPaths &paths, const QString &subdirIn, QString *error)
{
    const QString root = paths.roots.value(0);
    QString sub = sanitize(subdirIn.trimmed());
    if (sub.size() >= 2 && sub.front() == u'"' && sub.back() == u'"')
        sub = sub.mid(1, sub.size() - 2);
    while (sub.startsWith(u'/'))
        sub.remove(0, 1);
    if (sub.split(u'/').contains(QStringLiteral(".."))) {
        if (error)
            *error = QStringLiteral("outside the clip root");
        return {};
    }
    QDir dir(withSlash(root) + sub);
    if (!dir.exists()) {
        if (sub.isEmpty())
            return {}; // the root not made yet: an empty listing (nothing is created on its own)
        if (error)
            *error = QStringLiteral("no such directory: %1").arg(dir.path());
        return {};
    }
    QStringList lines;
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Readable, QDir::DirsFirst | QDir::Name | QDir::IgnoreCase)) {
        if (fi.fileName().contains(u'\n'))
            continue;
        lines << (fi.isDir() ? QStringLiteral("D %1").arg(fi.fileName()) : QStringLiteral("F %1 %2").arg(fi.fileName()).arg(fi.size()));
    }
    return lines.join(u'\n');
}

// --- probing --------------------------------------------------------------------------------

bool clipDecodingAvailable()
{
    return OBC_HAVE_FFMPEG != 0;
}

QString clipInfoText(const ClipInfo &i)
{
    return QStringLiteral("frame_count %1\nwidth %2\nheight %3\nframe_rate %4/%5\nscan_mode %6\ncolor_space %7\nbpc %8")
        .arg(i.frames)
        .arg(i.width)
        .arg(i.height)
        .arg(i.rateNum)
        .arg(i.rateDen)
        .arg(i.interlaced ? QStringLiteral("Interlaced") : QStringLiteral("Progressive"), i.colorSpace)
        .arg(i.bpc);
}

namespace {

// `<name>_key.<ext>` next to the fill (CL§5.4).
QString keyFileOf(const QString &path)
{
    const QFileInfo fi(path);
    const QString key = fi.path() + u'/' + fi.completeBaseName() + QStringLiteral("_key.") + fi.suffix();
    return fi.completeBaseName().endsWith(QLatin1String("_key")) || !QFileInfo(key).isFile() ? QString() : key;
}

#if OBC_HAVE_FFMPEG

struct Deadline {
    qint64 at = 0;
    std::atomic<bool> *stop = nullptr;
};

int deadlineCb(void *opaque)
{
    const Deadline *d = static_cast<const Deadline *>(opaque);
    if (d->stop && d->stop->load())
        return 1;
    return d->at > 0 && nowNs() > d->at ? 1 : 0;
}

QString colorSpaceName(AVColorSpace c, int height)
{
    switch (c) {
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:
        return QStringLiteral("ITUR_BT_601");
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:
        return QStringLiteral("ITUR_BT_2020");
    case AVCOL_SPC_BT709:
        return QStringLiteral("ITUR_BT_709");
    default:
        Q_UNUSED(height);
        return QStringLiteral("ITUR_BT_709"); // the engine's answer for an unflagged H.264 clip [V CL§2.6]
    }
}

// Opens a file's video stream (the caller owns the contexts).
struct Opened {
    ff::FormatCloser fmt;
    ff::CodecCloser codec;
    int stream = -1;
    AVStream *st = nullptr;
    AVRational rate{25, 1};
    qint64 startPts = 0;
    qint64 frames = 0;
    bool still = false;
};

bool openVideo(const QString &path, Opened &o, Deadline *deadline, QString *error, bool threads)
{
    ff::init();
    o.fmt.ctx = avformat_alloc_context();
    o.fmt.ctx->interrupt_callback.callback = deadlineCb;
    o.fmt.ctx->interrupt_callback.opaque = deadline;
    int r = avformat_open_input(&o.fmt.ctx, path.toUtf8().constData(), nullptr, nullptr);
    if (r < 0) {
        o.fmt.ctx = nullptr;
        *error = QStringLiteral("cannot open %1: %2").arg(path, ff::error(r));
        return false;
    }
    if ((r = avformat_find_stream_info(o.fmt.ctx, nullptr)) < 0) {
        *error = QStringLiteral("no stream information: %1").arg(ff::error(r));
        return false;
    }
    const AVCodec *codec = nullptr;
    o.stream = av_find_best_stream(o.fmt.ctx, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (o.stream < 0 || !codec) {
        *error = QStringLiteral("no video stream in %1").arg(path);
        return false;
    }
    for (unsigned i = 0; i < o.fmt.ctx->nb_streams; ++i)
        if (int(i) != o.stream)
            o.fmt.ctx->streams[i]->discard = AVDISCARD_ALL;
    o.st = o.fmt.ctx->streams[o.stream];
    o.codec.ctx = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(o.codec.ctx, o.st->codecpar);
    o.codec.ctx->thread_count = threads ? 0 : 1;
    if ((r = avcodec_open2(o.codec.ctx, codec, nullptr)) < 0) {
        *error = QStringLiteral("cannot open the %1 decoder: %2").arg(QString::fromUtf8(codec->name), ff::error(r));
        return false;
    }
    if (o.st->avg_frame_rate.num > 0 && o.st->avg_frame_rate.den > 0)
        o.rate = o.st->avg_frame_rate;
    else if (o.st->r_frame_rate.num > 0 && o.st->r_frame_rate.den > 0)
        o.rate = o.st->r_frame_rate;
    o.startPts = o.st->start_time != AV_NOPTS_VALUE ? o.st->start_time : 0;
    const char *fmtName = o.fmt.ctx->iformat ? o.fmt.ctx->iformat->name : "";
    o.still = (o.st->disposition & AV_DISPOSITION_ATTACHED_PIC) || QByteArray(fmtName).contains("_pipe") || QByteArray(fmtName) == "image2"
              || (codec->id == AV_CODEC_ID_PNG && o.st->nb_frames <= 1 && o.fmt.ctx->duration <= 0);
    if (o.st->nb_frames > 0)
        o.frames = o.st->nb_frames;
    else if (o.st->duration != AV_NOPTS_VALUE && o.st->duration > 0)
        o.frames = qint64(std::llround(double(o.st->duration) * av_q2d(o.st->time_base) * av_q2d(o.rate)));
    else if (o.fmt.ctx->duration > 0)
        o.frames = qint64(std::llround(double(o.fmt.ctx->duration) / AV_TIME_BASE * av_q2d(o.rate)));
    if (o.still)
        o.frames = 1;
    return true;
}

#endif

struct ProbeCache {
    std::mutex m;
    std::map<QString, std::pair<QString, ClipInfo>> entries; // path → (signature, info)
};

ProbeCache &probeCache()
{
    static ProbeCache c;
    return c;
}

} // namespace

ClipInfo probeClip(const QString &path, int timeoutMs)
{
    ClipInfo info;
    const QFileInfo fi(path);
    if (path.isEmpty() || !fi.isFile()) {
        info.error = QStringLiteral("file not found: %1").arg(path);
        return info;
    }
    const QString sig = QStringLiteral("%1 %2").arg(fi.size()).arg(fi.lastModified().toMSecsSinceEpoch());
    {
        std::lock_guard<std::mutex> l(probeCache().m);
        auto it = probeCache().entries.find(path);
        if (it != probeCache().entries.end() && it->second.first == sig)
            return it->second.second;
    }
#if OBC_HAVE_FFMPEG
    Deadline dl;
    dl.at = nowNs() + qint64(timeoutMs) * 1'000'000LL;
    Opened o;
    QString error;
    if (!openVideo(path, o, &dl, &error, false)) {
        info.error = error;
        return info;
    }
    const AVCodecParameters *cp = o.st->codecpar;
    info.ok = true;
    info.width = cp->width;
    info.height = cp->height;
    info.rateNum = o.rate.num;
    info.rateDen = o.rate.den;
    info.frames = o.frames;
    info.still = o.still;
    info.interlaced = cp->field_order != AV_FIELD_PROGRESSIVE && cp->field_order != AV_FIELD_UNKNOWN;
    info.colorSpace = colorSpaceName(cp->color_space, cp->height);
    info.codec = QString::fromUtf8(avcodec_get_name(cp->codec_id));
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(AVPixelFormat(cp->format));
    const int depth = desc ? desc->comp[0].depth : 8;
    info.bpc = cp->codec_id == AV_CODEC_ID_PRORES ? 16 : depth <= 8 ? 8 : depth <= 10 ? 10 : 16; // ProRes: 16 [V CL§2.6]
    info.alpha = desc && (desc->flags & AV_PIX_FMT_FLAG_ALPHA);
    info.keyPath = keyFileOf(path);
    if (info.still) {
        info.frames = 1;
        info.rateNum = 25;
        info.rateDen = 1;
    }
#else
    Q_UNUSED(timeoutMs);
    info.error = QStringLiteral("obc-renderer was built without FFmpeg");
    return info;
#endif
    std::lock_guard<std::mutex> l(probeCache().m);
    if (probeCache().entries.size() > 512)
        probeCache().entries.clear();
    probeCache().entries[path] = {sig, info};
    return info;
}

// --- the decoder of one file ------------------------------------------------------------------

namespace {

// One opened clip (and its key clip): decodes on its own thread the frames around the
// frame the player wants, into a small cache keyed by frame index (CP§5.2).
class Decoder : public std::enable_shared_from_this<Decoder>
{
public:
    using Ready = std::function<void(Decoder *, qint64 index)>;
    Decoder(QString path, int ahead, Ready ready) : m_path(std::move(path)), m_ahead(std::max(1, ahead)), m_ready(std::move(ready)) {}

    void start()
    {
        auto self = shared_from_this();
        m_thread = std::thread([self] { self->run(); });
    }
    void stop()
    {
        {
            std::lock_guard<std::mutex> l(m_m);
            m_stop = true;
        }
        m_stopFlag = true;
        m_cv.notify_all();
        if (m_thread.joinable())
            m_thread.detach(); // the thread holds itself (shared_from_this) and ends soon
    }
    const QString &path() const { return m_path; }
    bool ready() const { return m_state.load() == 1; }
    bool failed() const { return m_state.load() == 2; }
    QString error() const
    {
        std::lock_guard<std::mutex> l(m_m);
        return m_error;
    }
    ClipInfo info() const
    {
        std::lock_guard<std::mutex> l(m_m);
        return m_info;
    }
    // The frame wanted now and the direction of play (−1 reverse).
    void want(qint64 index, int direction, bool upscaleLuma)
    {
        {
            std::lock_guard<std::mutex> l(m_m);
            if (m_upscale != upscaleLuma && !m_info.keyPath.isEmpty())
                m_cache.clear(); // the key's range changes every frame
            m_upscale = upscaleLuma;
            m_want = index;
            m_dir = direction < 0 ? -1 : 1;
            ++m_serial;
        }
        m_cv.notify_all();
    }
    QImage frame(qint64 index) const
    {
        std::lock_guard<std::mutex> l(m_m);
        if (m_info.still)
            index = 0;
        auto it = m_cache.find(index);
        return it != m_cache.end() ? it->second : QImage();
    }
    qint64 frames() const
    {
        std::lock_guard<std::mutex> l(m_m);
        return m_info.frames;
    }
    void stats(quint64 *decoded, double *decodeMs, double *convertMs) const
    {
        std::lock_guard<std::mutex> l(m_m);
        *decoded = m_decoded;
        *decodeMs = m_decoded ? m_decodeMs / double(m_decoded) : 0;
        *convertMs = m_decoded ? m_convertMs / double(m_decoded) : 0;
    }

private:
    void run();
    void fail(const QString &e)
    {
        {
            std::lock_guard<std::mutex> l(m_m);
            m_error = e;
        }
        m_state = 2;
        if (m_ready)
            m_ready(this, -1);
    }

    const QString m_path;
    const int m_ahead;
    Ready m_ready;
    std::thread m_thread;
    mutable std::mutex m_m;
    std::condition_variable m_cv;
    std::atomic<bool> m_stopFlag{false};
    bool m_stop = false;
    std::atomic<int> m_state{0}; // 0 opening, 1 ready, 2 failed
    QString m_error;
    ClipInfo m_info;
    std::map<qint64, QImage> m_cache;
    qint64 m_want = 0;
    int m_dir = 1;
    quint64 m_serial = 0;
    bool m_upscale = false;
    quint64 m_decoded = 0;
    double m_decodeMs = 0, m_convertMs = 0;
};

#if OBC_HAVE_FFMPEG

// One stream being decoded sequentially, with seeking (the fill or the key clip).
struct Stream {
    Opened o;
    ff::PacketCloser pkt;
    ff::FrameCloser frame;
    ff::SwsCloser sws;
    qint64 next = -1;        // the index the next decoded frame is expected to have (−1 unknown)
    bool eof = false;        // demuxer drained
    bool drained = false;    // decoder drained too
    qint64 lastIndex = -1;

    qint64 indexOf(const AVFrame *f) const
    {
        const qint64 ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
        if (ts == AV_NOPTS_VALUE)
            return next >= 0 ? next : 0;
        const double secs = double(ts - o.startPts) * av_q2d(o.st->time_base);
        return qint64(std::llround(secs * av_q2d(o.rate)));
    }
    void seek(qint64 index)
    {
        // The keyframe at or before the frame (decoded forward from there).
        const qint64 ts = o.startPts + av_rescale_q(std::max<qint64>(0, index), av_inv_q(o.rate), o.st->time_base);
        if (av_seek_frame(o.fmt.ctx, o.stream, ts, AVSEEK_FLAG_BACKWARD) < 0)
            av_seek_frame(o.fmt.ctx, o.stream, o.startPts, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(o.codec.ctx);
        next = -1;
        eof = false;
        drained = false;
    }
    // The next decoded frame into `frame` (its index in *index); false at the end.
    bool decodeNext(qint64 *index)
    {
        for (;;) {
            const int r = avcodec_receive_frame(o.codec.ctx, frame.f);
            if (r >= 0) {
                *index = indexOf(frame.f);
                next = *index + 1;
                lastIndex = *index;
                return true;
            }
            if (r == AVERROR_EOF) {
                drained = true;
                return false;
            }
            if (eof) {
                avcodec_send_packet(o.codec.ctx, nullptr);
                continue;
            }
            const int rr = av_read_frame(o.fmt.ctx, pkt.p);
            if (rr < 0) {
                eof = true;
                continue;
            }
            if (pkt.p->stream_index == o.stream)
                avcodec_send_packet(o.codec.ctx, pkt.p);
            av_packet_unref(pkt.p);
        }
    }
};

#endif

void Decoder::run()
{
    auto self = shared_from_this();
#if OBC_HAVE_FFMPEG
    Deadline dl;
    dl.stop = &m_stopFlag;
    dl.at = nowNs() + 10'000'000'000LL;
    Stream fill;
    QString error;
    if (!openVideo(m_path, fill.o, &dl, &error, true)) {
        fail(error);
        return;
    }
    ClipInfo info = probeClip(m_path);
    if (!info.ok) {
        // Not cached by probeClip (a race with a file being written): from the opened stream.
        info.ok = true;
        info.width = fill.o.st->codecpar->width;
        info.height = fill.o.st->codecpar->height;
        info.rateNum = fill.o.rate.num;
        info.rateDen = fill.o.rate.den;
        info.frames = fill.o.frames;
        info.still = fill.o.still;
    }
    std::unique_ptr<Stream> key;
    if (!info.keyPath.isEmpty()) {
        key = std::make_unique<Stream>();
        Deadline kdl;
        kdl.stop = &m_stopFlag;
        kdl.at = nowNs() + 10'000'000'000LL;
        QString e;
        if (!openVideo(info.keyPath, key->o, &kdl, &e, true))
            key.reset(); // a broken key clip: the fill alone, opaque [I]
    }
    dl.at = 0;
    {
        std::lock_guard<std::mutex> l(m_m);
        m_info = info;
        if (!key)
            m_info.keyPath.clear();
    }
    m_state = 1;
    if (m_ready)
        m_ready(this, -1);
    std::map<qint64, QByteArray> keyPending; // decoded key frames not yet merged
    qint64 knownEnd = info.still ? 1 : std::max<qint64>(0, info.frames); // corrected at the real end
    bool endKnown = info.still;
    auto lumaOf = [&](qint64 index, QSize size, bool upscale) -> QByteArray {
        if (!key)
            return {};
        auto hit = keyPending.find(index);
        if (hit != keyPending.end())
            return hit->second;
        if (key->next < 0 || index < key->next || index > key->next + 2 * m_ahead + 8)
            key->seek(index);
        qint64 k = 0;
        while (!m_stopFlag && key->decodeNext(&k)) {
            QByteArray y = ff::toLuma(key->sws, key->frame.f, size);
            av_frame_unref(key->frame.f);
            if (upscale)
                for (char &c : y)
                    c = char(std::clamp((int(quint8(c)) - 16) * 255 / 219, 0, 255)); // UPSCALE_LUMA: 16–235 → 0–255
            if (k == index)
                return y;
            if (k > index) {
                keyPending[k] = y;
                break;
            }
        }
        return {};
    };
    int fruitless = 0; // windows decoded without a new frame (a damaged file)
    while (!m_stopFlag) {
        qint64 want = 0;
        int dir = 1;
        bool upscale = false;
        qint64 lo = 0, hi = 0, start = 0;
        {
            std::unique_lock<std::mutex> l(m_m);
            for (;;) {
                if (m_stop) {
                    m_stopFlag = true;
                    return;
                }
                want = std::max<qint64>(0, m_want);
                if (endKnown && knownEnd > 0)
                    want = std::min(want, knownEnd - 1);
                dir = m_dir;
                upscale = m_upscale;
                lo = std::max<qint64>(0, dir > 0 ? want : want - m_ahead);
                hi = dir > 0 ? want + m_ahead : want;
                if (endKnown)
                    hi = std::min(hi, knownEnd - 1);
                if (info.still)
                    lo = hi = want = 0;
                // The wanted frame first, then the rest of the window in order.
                start = -1;
                if (m_cache.find(want) == m_cache.end())
                    start = dir > 0 ? want : lo;
                else
                    for (qint64 i = lo; i <= hi; ++i)
                        if (m_cache.find(i) == m_cache.end()) {
                            start = i;
                            break;
                        }
                if (start >= 0 && hi >= lo)
                    break;
                fruitless = 0;
                m_cv.wait(l);
            }
            // Evict what is far from the wanted frame.
            const qint64 keepLo = want - 2 * m_ahead - 2, keepHi = want + 2 * m_ahead + 2;
            for (auto it = m_cache.begin(); it != m_cache.end();)
                it = (it->first < keepLo || it->first > keepHi) ? m_cache.erase(it) : std::next(it);
        }
        if (fruitless >= 3) {
            // A frame that cannot be decoded: black in its place, so the player moves on [I].
            QImage black(std::max(1, info.width), std::max(1, info.height), QImage::Format_RGBA8888);
            black.fill(QColor(0, 0, 0, 255));
            std::lock_guard<std::mutex> l(m_m);
            for (qint64 i = lo; i <= hi; ++i)
                if (m_cache.find(i) == m_cache.end())
                    m_cache[i] = black;
            fruitless = 0;
            continue;
        }
        const double fps = av_q2d(fill.o.rate) > 0 ? av_q2d(fill.o.rate) : 25.0;
        int seeks = 0;
        bool afterSeek = false;
        if (fill.next < 0 || start < fill.next || start > fill.next + std::max<qint64>(m_ahead, 12)) {
            fill.seek(start); // from the keyframe at or before the frame
            seeks = 1;
            afterSeek = true;
        }
        bool stored = false;
        for (int guard = 0; !m_stopFlag && guard < 8 * m_ahead + 256; ++guard) {
            qint64 index = 0;
            const auto t0 = Clock::now();
            if (!fill.decodeNext(&index)) {
                // The real end of the clip.
                std::lock_guard<std::mutex> l(m_m);
                if (fill.lastIndex >= 0 && !info.still) {
                    knownEnd = std::max<qint64>(1, fill.lastIndex + 1);
                    endKnown = true;
                    m_info.frames = knownEnd;
                    info.frames = knownEnd;
                }
                if (info.still) {
                    endKnown = true;
                    knownEnd = 1;
                }
                fill.next = -1; // decode again only after a seek
                break;
            }
            const double decodeMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            if (afterSeek) {
                afterSeek = false;
                if (index > start && !info.still && seeks < 3) {
                    // The seek landed after the frame (few keyframes): earlier, then from the start.
                    av_frame_unref(fill.frame.f);
                    fill.seek(seeks == 1 ? std::max<qint64>(0, start - qint64(std::ceil(4 * fps))) : 0);
                    ++seeks;
                    afterSeek = true;
                    continue;
                }
            }
            if (index < lo || index > hi) {
                av_frame_unref(fill.frame.f);
                if (index > hi)
                    break;
                continue;
            }
            {
                std::lock_guard<std::mutex> l(m_m);
                if (m_cache.find(index) != m_cache.end()) {
                    av_frame_unref(fill.frame.f);
                    continue;
                }
            }
            const auto c0 = Clock::now();
            QImage img = ff::toRgba(fill.sws, fill.frame.f);
            av_frame_unref(fill.frame.f);
            if (img.isNull())
                continue;
            if (key) {
                const QByteArray y = lumaOf(index, img.size(), upscale);
                if (y.size() == img.width() * img.height())
                    for (int row = 0; row < img.height(); ++row) {
                        uchar *line = img.scanLine(row);
                        const char *ky = y.constData() + row * img.width();
                        for (int x = 0; x < img.width(); ++x)
                            line[4 * x + 3] = uchar(ky[x]);
                    }
                for (auto it = keyPending.begin(); it != keyPending.end();)
                    it = it->first <= index ? keyPending.erase(it) : std::next(it);
            }
            const double convertMs = std::chrono::duration<double, std::milli>(Clock::now() - c0).count();
            bool retarget = false, full = true;
            {
                std::lock_guard<std::mutex> l(m_m);
                m_cache[index] = img;
                ++m_decoded;
                m_decodeMs += decodeMs;
                m_convertMs += convertMs;
                retarget = m_want != want || m_dir != dir;
                for (qint64 i = lo; i <= hi && full; ++i)
                    full = m_cache.find(i) != m_cache.end();
            }
            stored = true;
            if (m_ready)
                m_ready(this, index);
            if (info.still || retarget || full)
                break;
        }
        fruitless = stored ? 0 : fruitless + 1;
        if (info.still) {
            // One picture: nothing more to decode until it is evicted.
            std::unique_lock<std::mutex> l(m_m);
            m_cv.wait(l, [&] { return m_stop || m_cache.find(0) == m_cache.end(); });
            if (m_stop)
                m_stopFlag = true;
            fill.seek(0);
        }
    }
#else
    fail(QStringLiteral("obc-renderer was built without FFmpeg"));
#endif
}

} // namespace

// --- the players ------------------------------------------------------------------------------

namespace {

enum class State { Empty, Loading, Cued, Playing, Paused, Stopped, Eof, Error };

QString stateName(State s)
{
    switch (s) {
    case State::Empty: return QStringLiteral("EMPTY");
    case State::Loading: return QStringLiteral("LOADING");
    case State::Cued: return QStringLiteral("CUED");
    case State::Playing: return QStringLiteral("PLAYING");
    case State::Paused: return QStringLiteral("PAUSED");
    case State::Stopped: return QStringLiteral("STOPPED");
    case State::Eof: return QStringLiteral("EOF");
    case State::Error: return QStringLiteral("ERROR");
    }
    return {};
}

struct Track {
    std::shared_ptr<Decoder> dec;
    ClipLoad load;
    ClipInfo info;
    bool infoReady = false;
    qint64 in = 0, out = 0; // frames, out exclusive (set once the clip is open)
    bool valid() const { return dec != nullptr; }
};

struct Player {
    int channel = 0;
    Track active;
    Track pending;
    bool pendingPlay = false;
    bool swapAtEof = false;
    QList<ClipQueueEntry> queue;
    ClipParams params;
    State state = State::Empty;
    State afterLoad = State::Cued; // Playing with autorun
    double pos = 0;                // the transport counter (clip frames)
    qint64 shown = 0;
    int loopsDone = 0;
    QString error;
    // Stage clip keys (CL§4.3): while their demands keep coming, they drive the player.
    qint64 stageUntilNs = 0;
    QList<Track> stageTracks; // most recent first
    QString stageClip;
    qint64 stageIndex = 0;
    bool stageBlack = false;
    // What is on the picture now.
    const void *publishedDec = nullptr;
    qint64 publishedIndex = -2; // −2 nothing, −1 black
    quint64 shownFrames = 0, lateFrames = 0;
    bool stageMode(qint64 now) const { return stageUntilNs > now; }
};

} // namespace

struct ClipPlayerManager::Private : std::enable_shared_from_this<ClipPlayerManager::Private> {
    mutable std::mutex m;
    std::array<Player, ClipChannels> players;
    int channels = ClipChannels;
    ClipPaths paths = parseClipPaths(QString(), QString());
    int ahead = 8;
    double rate = 50, frameRate = 25;
    bool manual = false;
    bool stageDriven = true;
    std::atomic<qint64> lastProgramTickNs{0};
    std::thread clockThread;
    std::atomic<bool> stopClock{false};
    std::condition_variable clockCv;
    std::mutex clockM;

    Player &p(int n) { return players[size_t(n - 1)]; }
    const Player &p(int n) const { return players[size_t(n - 1)]; }
    static bool valid(int n) { return n >= 1 && n <= ClipChannels; }

    std::shared_ptr<Decoder> openDecoder(int n, const QString &path)
    {
        std::weak_ptr<Private> weak = shared_from_this();
        auto dec = std::make_shared<Decoder>(path, ahead, [weak, n](Decoder *d, qint64 index) {
            if (auto self = weak.lock())
                self->decoderEvent(n, d, index);
        });
        dec->start();
        return dec;
    }
    void decoderEvent(int n, Decoder *d, qint64 index);
    void startTrack(Player &pl, Track &t);
    void settleTrack(Player &pl, Track &t);
    void present(Player &pl);
    void publish(Player &pl, const Track *t, qint64 index);
    void publishBlack(Player &pl, QSize size);
    void step(Player &pl);
    void advanceQueue(Player &pl);
    void loadInto(Player &pl, const ClipLoad &l, bool play);
    void tickAll();
    void onStage(int n, const render::live::StageClipDemand &d);
    void clockLoop();
    qint64 frameOf(const Track &t, double seconds) const
    {
        return qint64(std::floor(seconds * t.info.fps() + 1e-6));
    }
};

void ClipPlayerManager::Private::startTrack(Player &pl, Track &t)
{
    t.dec = openDecoder(pl.channel, t.load.path);
    t.infoReady = false;
}

void ClipPlayerManager::Private::settleTrack(Player &pl, Track &t)
{
    // The clip is open: in / out in frames (CL§2.3), the window of the transport.
    Q_UNUSED(pl);
    if (!t.dec || t.infoReady || !t.dec->ready())
        return;
    t.info = t.dec->info();
    t.infoReady = true;
    const qint64 frames = std::max<qint64>(1, t.info.frames);
    t.in = t.load.in > 0 ? std::clamp<qint64>(qint64(std::llround(t.load.in * t.info.fps())), 0, frames - 1) : 0;
    t.out = t.load.out > 0 ? std::clamp<qint64>(qint64(std::llround(t.load.out * t.info.fps())), t.in + 1, frames) : frames;
    if (t.info.still) {
        t.in = 0;
        t.out = 1;
    }
}

void ClipPlayerManager::Private::loadInto(Player &pl, const ClipLoad &l, bool play)
{
    if (pl.active.dec)
        pl.active.dec->stop();
    pl.active = Track{};
    pl.active.load = l;
    pl.error.clear();
    pl.loopsDone = 0;
    pl.pos = 0;
    pl.shown = 0;
    if (l.path.isEmpty()) {
        pl.state = State::Error;
        pl.error = QStringLiteral("file not found: %1").arg(l.name);
        present(pl);
        return;
    }
    startTrack(pl, pl.active);
    pl.state = State::Loading;
    pl.afterLoad = play ? State::Playing : State::Cued;
}

void ClipPlayerManager::Private::decoderEvent(int n, Decoder *d, qint64 index)
{
    std::lock_guard<std::mutex> l(m);
    Player &pl = p(n);
    if (pl.active.dec.get() == d) {
        if (d->failed()) {
            pl.state = State::Error;
            pl.error = d->error();
            present(pl);
            return;
        }
        if (pl.state == State::Loading && d->ready()) {
            settleTrack(pl, pl.active);
            pl.pos = double(pl.active.in);
            pl.shown = pl.active.in;
            pl.state = pl.afterLoad;
            render::live::setResolution(PictureBase + n, QSize(pl.active.info.width, pl.active.info.height));
            render::live::setHasAlpha(PictureBase + n, pl.active.info.alpha || !pl.active.info.keyPath.isEmpty());
            d->want(pl.shown, pl.params.speed < 0 ? -1 : 1, pl.params.upscaleLuma);
        }
    }
    if (pl.pending.dec.get() == d && d->ready())
        settleTrack(pl, pl.pending);
    for (Track &t : pl.stageTracks)
        if (t.dec.get() == d && d->ready() && !t.infoReady)
            settleTrack(pl, t);
    if (index >= -1)
        present(pl);
}

void ClipPlayerManager::Private::publish(Player &pl, const Track *t, qint64 index)
{
    const int picture = PictureBase + pl.channel;
    if (pl.publishedDec == t->dec.get() && pl.publishedIndex == index)
        return;
    const QImage img = t->dec->frame(index);
    if (img.isNull()) {
        ++pl.lateFrames; // not decoded yet: the previous picture stays (CP§5.3)
        return;
    }
    render::live::publish(picture, img);
    render::live::setHasAlpha(picture, t->info.alpha || !t->info.keyPath.isEmpty());
    pl.publishedDec = t->dec.get();
    pl.publishedIndex = index;
    ++pl.shownFrames;
}

void ClipPlayerManager::Private::publishBlack(Player &pl, QSize size)
{
    if (pl.publishedIndex == -1)
        return;
    const int picture = PictureBase + pl.channel;
    render::live::publish(picture, render::live::blackImage());
    render::live::setHasAlpha(picture, false);
    if (!size.isEmpty())
        render::live::setResolution(picture, size);
    pl.publishedDec = nullptr;
    pl.publishedIndex = -1;
}

void ClipPlayerManager::Private::present(Player &pl)
{
    const int picture = PictureBase + pl.channel;
    if (pl.stageMode(nowNs())) {
        if (pl.stageBlack) {
            publishBlack(pl, {});
            return;
        }
        for (Track &t : pl.stageTracks)
            if (t.load.path == pl.stageClip && t.dec) {
                if (t.dec->failed()) {
                    publishBlack(pl, {});
                    return;
                }
                if (t.infoReady)
                    publish(pl, &t, std::clamp<qint64>(pl.stageIndex, 0, std::max<qint64>(1, t.info.frames) - 1));
                return;
            }
        return;
    }
    switch (pl.state) {
    case State::Empty:
        if (pl.publishedIndex != -2) {
            render::live::clear(picture);
            render::live::setHasAlpha(picture, false);
            pl.publishedDec = nullptr;
            pl.publishedIndex = -2;
        }
        return;
    case State::Error:
        publishBlack(pl, {}); // "black when the clip is in an erroneous state" (CL§5.2)
        return;
    case State::Loading:
        return; // the previous picture until the clip is open
    case State::Eof:
        if (pl.params.repeatMode == 0) {
            publishBlack(pl, QSize(pl.active.info.width, pl.active.info.height)); // REPEAT_MODE NONE at the end (CP§5.3)
            return;
        }
        [[fallthrough]];
    default:
        if (pl.active.dec && pl.active.infoReady)
            publish(pl, &pl.active, pl.shown);
        return;
    }
}

void ClipPlayerManager::Private::advanceQueue(Player &pl)
{
    const ClipQueueEntry e = pl.queue.takeFirst();
    ClipLoad l;
    l.name = e.name;
    QString rel, exp;
    l.path = resolveClipName(e.name, paths, {}, &rel, &exp);
    l.relative = rel;
    l.expanded = exp;
    l.in = e.in;
    l.out = e.out;
    if (e.loopOut >= 0) {
        pl.params.loopIn = std::max(0.0, e.loopIn);
        pl.params.loopOut = e.loopOut;
        pl.params.loopCount = e.loopCount;
    }
    loadInto(pl, l, pl.params.autorun || pl.queue.size() >= 0);
}

void ClipPlayerManager::Private::step(Player &pl)
{
    // CL§5.1 / CP§5.1: position += SPEED × clip rate / output rate per program tick.
    if (pl.state != State::Playing || !pl.active.infoReady)
        return;
    const Track &t = pl.active;
    const double fps = t.info.fps();
    const double speed = pl.params.speed;
    const double inc = speed * fps / std::max(1.0, rate);
    pl.pos += inc;
    const double in = double(t.in), out = double(t.out);
    // The 4-point loop (CL§2.3 ANIMATION*LOOPIN/OUT/COUNT, §5.2).
    if (pl.params.loopOut > 0 && pl.params.loopCount != 0 && inc > 0) {
        const double li = std::max(in, std::floor(pl.params.loopIn * fps + 1e-6));
        const double lo = std::min(out, std::floor(pl.params.loopOut * fps + 1e-6));
        if (lo > li && pl.pos >= lo && (pl.params.loopCount < 0 || pl.loopsDone < pl.params.loopCount)) {
            pl.pos -= (lo - li);
            ++pl.loopsDone;
        }
    }
    if (inc > 0 && pl.pos >= out) {
        if (pl.params.loopMode && out > in) {
            pl.pos = in + std::fmod(pl.pos - in, out - in);
            pl.loopsDone = 0;
        } else if (pl.swapAtEof && pl.pending.valid()) {
            pl.swapAtEof = false;
            const bool play = true;
            if (pl.active.dec)
                pl.active.dec->stop();
            pl.active = pl.pending;
            pl.pending = Track{};
            pl.loopsDone = 0;
            pl.state = pl.active.infoReady ? (play ? State::Playing : State::Cued) : State::Loading;
            pl.afterLoad = State::Playing;
            pl.pos = double(pl.active.in);
        } else if (!pl.queue.isEmpty()) {
            advanceQueue(pl);
            return;
        } else {
            pl.pos = out - 1;
            pl.state = State::Eof;
        }
    } else if (inc < 0 && pl.pos < in) {
        if (pl.params.loopMode && out > in)
            pl.pos = out - std::fmod(in - pl.pos, out - in);
        else {
            pl.pos = in;
            pl.state = State::Eof;
        }
    }
    pl.shown = std::clamp<qint64>(qint64(std::floor(pl.pos + 1e-9)), pl.active.in, std::max(pl.active.in, pl.active.out - 1));
    if (pl.active.dec)
        pl.active.dec->want(pl.shown, speed < 0 ? -1 : 1, pl.params.upscaleLuma);
}

void ClipPlayerManager::Private::tickAll()
{
    std::lock_guard<std::mutex> l(m);
    const qint64 now = nowNs();
    for (int n = 1; n <= ClipChannels; ++n) {
        Player &pl = p(n);
        if (pl.stageMode(now))
            continue;
        if (pl.stageUntilNs != 0) {
            // The stage stopped driving the player: its own transport again.
            pl.stageUntilNs = 0;
            for (Track &t : pl.stageTracks)
                if (t.dec)
                    t.dec->stop();
            pl.stageTracks.clear();
            pl.publishedIndex = -3;
        }
        step(pl);
        present(pl);
    }
}

void ClipPlayerManager::Private::onStage(int n, const render::live::StageClipDemand &dm)
{
    if (!valid(n) || n > channels)
        return;
    std::lock_guard<std::mutex> l(m);
    Player &pl = p(n);
    pl.stageUntilNs = nowNs() + 500'000'000LL; // the stage drives while its demands keep coming
    pl.stageBlack = dm.black;
    if (!dm.black) {
        ClipNameContext ctx;
        ctx.absoluteScene = dm.sceneName;
        const QString path = resolveClipName(dm.clip, paths, ctx);
        pl.stageClip = path;
        if (path.isEmpty()) {
            pl.stageBlack = true; // a missing clip: black (CL§5.2 error)
        } else {
            int found = -1;
            for (int i = 0; i < pl.stageTracks.size(); ++i)
                if (pl.stageTracks[i].load.path == path)
                    found = i;
            if (found < 0) {
                Track t;
                t.load.name = dm.clip;
                t.load.path = path;
                startTrack(pl, t);
                pl.stageTracks.prepend(t);
                while (pl.stageTracks.size() > 3) {
                    if (pl.stageTracks.last().dec)
                        pl.stageTracks.last().dec->stop();
                    pl.stageTracks.removeLast();
                }
                found = 0;
            } else if (found > 0) {
                pl.stageTracks.move(found, 0);
                found = 0;
            }
            Track &t = pl.stageTracks[found];
            settleTrack(pl, t);
            const double fps = t.infoReady ? t.info.fps() : probeClip(path).fps();
            pl.stageIndex = qint64(std::floor(dm.clipTime * fps + 1e-6));
            t.dec->want(pl.stageIndex, 1, pl.params.upscaleLuma);
            if (t.infoReady)
                render::live::setResolution(PictureBase + n, QSize(t.info.width, t.info.height));
        }
    }
    present(pl);
}

void ClipPlayerManager::Private::clockLoop()
{
    // The internal clock (CP§5.1): steps the transport while no program ticks arrive.
    auto next = Clock::now();
    while (!stopClock) {
        const double r = std::max(1.0, rate);
        next += std::chrono::nanoseconds(qint64(1e9 / r));
        {
            std::unique_lock<std::mutex> l(clockM);
            clockCv.wait_until(l, next, [&] { return stopClock.load(); });
        }
        if (stopClock)
            break;
        const auto now = Clock::now();
        if (now - next > std::chrono::milliseconds(200))
            next = now; // overloaded or suspended: no catch-up burst
        if (manual)
            continue;
        if (nowNs() - lastProgramTickNs.load() < 3 * qint64(1e9 / r) + 20'000'000)
            continue; // the program clock steps the players
        tickAll();
    }
}

// --- ClipPlayerManager -----------------------------------------------------------------------------

namespace {
// The manager that answers the process-wide hooks (the newest one).
std::atomic<const void *> g_hookOwner{nullptr};
} // namespace

ClipPlayerManager::ClipPlayerManager() : d(std::make_shared<Private>())
{
    g_hookOwner = d.get();
    for (int n = 1; n <= ClipChannels; ++n)
        d->p(n).channel = n;
    std::weak_ptr<Private> weak = d;
    render::live::setProgramTickHandler([weak](qint64, qint64, double rate) {
        auto self = weak.lock();
        if (!self || self->manual)
            return;
        self->lastProgramTickNs = nowNs();
        if (rate > 0)
            self->rate = rate;
        self->tickAll();
    });
    render::live::setStageClipHandler([weak](int n, const render::live::StageClipDemand &dm) {
        if (auto self = weak.lock(); self && self->stageDriven)
            self->onStage(n, dm);
    });
    d->clockThread = std::thread([p = d.get()] { p->clockLoop(); });
}

ClipPlayerManager::~ClipPlayerManager()
{
    stopAll();
}

void ClipPlayerManager::stopAll(int timeoutMs)
{
    Q_UNUSED(timeoutMs);
    const void *me = d.get();
    if (g_hookOwner.compare_exchange_strong(me, nullptr)) {
        render::live::setProgramTickHandler({});
        render::live::setStageClipHandler({});
    }
    d->stopClock = true;
    d->clockCv.notify_all();
    if (d->clockThread.joinable())
        d->clockThread.join();
    std::lock_guard<std::mutex> l(d->m);
    for (Player &pl : d->players) {
        for (Track *t : {&pl.active, &pl.pending})
            if (t->dec)
                t->dec->stop();
        for (Track &t : pl.stageTracks)
            if (t.dec)
                t.dec->stop();
        pl.stageTracks.clear();
        pl.active = Track{};
        pl.pending = Track{};
        if (pl.publishedIndex != -2)
            render::live::clear(PictureBase + pl.channel);
        pl.publishedIndex = -2;
        pl.state = State::Empty;
    }
}

void ClipPlayerManager::setChannels(int count)
{
    std::lock_guard<std::mutex> l(d->m);
    d->channels = std::clamp(count, 0, ClipChannels);
    for (int n = 1; n <= ClipChannels; ++n)
        render::live::setConfigured(PictureBase + n, n <= d->channels);
}

int ClipPlayerManager::channels() const
{
    std::lock_guard<std::mutex> l(d->m);
    return d->channels;
}

bool ClipPlayerManager::available(int n) const
{
    std::lock_guard<std::mutex> l(d->m);
    return Private::valid(n) && n <= d->channels;
}

void ClipPlayerManager::setPaths(const ClipPaths &paths)
{
    std::lock_guard<std::mutex> l(d->m);
    d->paths = paths;
}

ClipPaths ClipPlayerManager::paths() const
{
    std::lock_guard<std::mutex> l(d->m);
    return d->paths;
}

void ClipPlayerManager::setBufferFrames(int frames)
{
    std::lock_guard<std::mutex> l(d->m);
    d->ahead = std::clamp(frames, 2, 60);
}

int ClipPlayerManager::bufferFrames() const
{
    std::lock_guard<std::mutex> l(d->m);
    return d->ahead;
}

void ClipPlayerManager::setOutputRate(double ticksPerSecond, double framesPerSecond)
{
    if (ticksPerSecond > 0)
        d->rate = ticksPerSecond;
    if (framesPerSecond > 0)
        d->frameRate = framesPerSecond;
}

void ClipPlayerManager::setManualClock(bool manual)
{
    d->manual = manual;
}

void ClipPlayerManager::setStageDriven(bool on)
{
    d->stageDriven = on;
}

void ClipPlayerManager::tick()
{
    d->tickAll();
}

void ClipPlayerManager::load(int n, const ClipLoad &load, const ClipParams &params)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    pl.params = params;
    pl.swapAtEof = false;
    d->loadInto(pl, load, params.autorun);
}

void ClipPlayerManager::loadPending(int n, const ClipLoad &load)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    if (pl.pending.dec)
        pl.pending.dec->stop();
    pl.pending = Track{};
    pl.pending.load = load;
    pl.pendingPlay = false;
    if (!load.path.isEmpty()) {
        d->startTrack(pl, pl.pending);
        pl.pending.dec->want(0, 1, pl.params.upscaleLuma); // pre-roll the first frames (CL§2.2 pending player)
    }
}

void ClipPlayerManager::control(int n, const QString &cmd)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    const Track &t = pl.active;
    auto restart = [&] {
        pl.pos = double(t.in);
        pl.shown = t.in;
        pl.loopsDone = 0;
    };
    if (cmd == QLatin1String("PLAY")) {
        if (pl.state == State::Loading)
            pl.afterLoad = State::Playing;
        else if (pl.state == State::Eof || pl.state == State::Stopped) {
            restart();
            pl.state = State::Playing;
        } else if (pl.state == State::Cued || pl.state == State::Paused)
            pl.state = State::Playing;
    } else if (cmd == QLatin1String("PAUSE")) {
        if (pl.state == State::Playing)
            pl.state = State::Paused;
        else if (pl.state == State::Loading)
            pl.afterLoad = State::Cued;
    } else if (cmd == QLatin1String("CONTINUE")) {
        if (pl.state == State::Paused || pl.state == State::Cued || pl.state == State::Stopped)
            pl.state = State::Playing;
        else if (pl.state == State::Eof && pl.params.loopOnContinue) {
            restart();
            pl.state = State::Playing;
        } else if (pl.state == State::Loading)
            pl.afterLoad = State::Playing;
    } else if (cmd == QLatin1String("STOP")) {
        if (pl.state == State::Playing || pl.state == State::Paused || pl.state == State::Cued)
            pl.state = State::Stopped;
        else if (pl.state == State::Loading)
            pl.afterLoad = State::Cued;
    } else if (cmd == QLatin1String("FLUSH")) {
        // "clear the active clip player and reset all parameters to their default value … black" (CL§2.2).
        if (pl.active.dec)
            pl.active.dec->stop();
        pl.active = Track{};
        pl.params = ClipParams{};
        pl.state = State::Empty;
        pl.queue.clear();
        pl.error.clear();
    } else if (cmd == QLatin1String("INC_FRAME") || cmd == QLatin1String("DEC_FRAME")) {
        if (!t.infoReady)
            return;
        if (pl.state == State::Playing || pl.state == State::Eof || pl.state == State::Stopped)
            pl.state = State::Paused;
        const qint64 f = std::clamp<qint64>(pl.shown + (cmd == QLatin1String("INC_FRAME") ? 1 : -1), t.in, std::max(t.in, t.out - 1));
        pl.shown = f;
        pl.pos = double(f);
        if (pl.state == State::Cued || pl.state == State::Paused) {
        } else
            pl.state = State::Paused;
    } else {
        return;
    }
    if (pl.active.dec && t.infoReady)
        pl.active.dec->want(pl.shown, pl.params.speed < 0 ? -1 : 1, pl.params.upscaleLuma);
    d->present(pl);
}

void ClipPlayerManager::pendingControl(int n, const QString &cmd)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    if (cmd == QLatin1String("SWAP")) {
        if (!pl.pending.valid())
            return;
        if (pl.active.dec)
            pl.active.dec->stop();
        pl.active = pl.pending;
        pl.pending = Track{};
        pl.loopsDone = 0;
        const bool play = pl.pendingPlay || pl.params.autorun;
        d->settleTrack(pl, pl.active);
        if (pl.active.infoReady) {
            pl.pos = double(pl.active.in);
            pl.shown = pl.active.in;
            pl.state = play ? State::Playing : State::Cued;
            pl.active.dec->want(pl.shown, 1, pl.params.upscaleLuma);
        } else {
            pl.state = State::Loading;
            pl.afterLoad = play ? State::Playing : State::Cued;
        }
        pl.swapAtEof = false;
        d->present(pl);
    } else if (cmd == QLatin1String("SWAP_EOF")) {
        pl.swapAtEof = pl.pending.valid();
    } else if (cmd == QLatin1String("PLAY") || cmd == QLatin1String("CONTINUE")) {
        pl.pendingPlay = true;
    } else if (cmd == QLatin1String("PAUSE") || cmd == QLatin1String("STOP")) {
        pl.pendingPlay = false;
    } else if (cmd == QLatin1String("FLUSH")) {
        if (pl.pending.dec)
            pl.pending.dec->stop();
        pl.pending = Track{};
        pl.pendingPlay = false;
        pl.swapAtEof = false;
    }
}

void ClipPlayerManager::setParams(int n, const ClipParams &params)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    const bool upscaleChanged = pl.params.upscaleLuma != params.upscaleLuma;
    pl.params = params;
    if (upscaleChanged && pl.active.dec && pl.active.infoReady) {
        pl.publishedIndex = -3;
        pl.active.dec->want(pl.shown, params.speed < 0 ? -1 : 1, params.upscaleLuma);
    }
    d->present(pl);
}

ClipParams ClipPlayerManager::params(int n) const
{
    if (!Private::valid(n))
        return {};
    std::lock_guard<std::mutex> l(d->m);
    return d->p(n).params;
}

void ClipPlayerManager::setInOut(int n, double in, double out)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    Track &t = pl.active;
    if (in >= 0)
        t.load.in = in;
    if (out >= 0)
        t.load.out = out;
    if (t.infoReady) {
        t.infoReady = false;
        d->settleTrack(pl, t);
        pl.shown = std::clamp<qint64>(pl.shown, t.in, std::max(t.in, t.out - 1));
        pl.pos = std::clamp(pl.pos, double(t.in), double(std::max(t.in, t.out - 1)));
        t.dec->want(pl.shown, 1, pl.params.upscaleLuma);
    }
    d->present(pl);
}

void ClipPlayerManager::cue(int n, double seconds)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    Track &t = pl.active;
    if (!t.infoReady)
        return;
    const qint64 f = std::clamp<qint64>(d->frameOf(t, seconds), t.in, std::max(t.in, t.out - 1));
    pl.shown = f;
    pl.pos = double(f);
    pl.loopsDone = 0;
    if (pl.state != State::Playing)
        pl.state = State::Cued;
    t.dec->want(f, pl.params.speed < 0 ? -1 : 1, pl.params.upscaleLuma);
    d->present(pl);
}

void ClipPlayerManager::queueInsert(int n, const ClipQueueEntry &e, int position)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    if (position < 0 || position > pl.queue.size())
        pl.queue.append(e);
    else
        pl.queue.insert(position, e);
    // An idle player starts on the first queued entry at once (CL§2.2).
    if (pl.state == State::Empty || pl.state == State::Eof || pl.state == State::Error) {
        d->advanceQueue(pl);
        pl.afterLoad = State::Playing;
    }
}

void ClipPlayerManager::queueReplace(int n, const ClipQueueEntry &e, int position)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    if (position >= 0 && position < pl.queue.size())
        pl.queue[position] = e;
}

void ClipPlayerManager::queueDelete(int n, int position)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    if (position >= 0 && position < pl.queue.size())
        pl.queue.removeAt(position);
}

void ClipPlayerManager::queueMove(int n, int from, int to)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    Player &pl = d->p(n);
    if (from >= 0 && from < pl.queue.size() && to >= 0 && to < pl.queue.size())
        pl.queue.move(from, to);
}

void ClipPlayerManager::queueFlush(int n)
{
    if (!Private::valid(n))
        return;
    std::lock_guard<std::mutex> l(d->m);
    d->p(n).queue.clear();
}

QList<ClipQueueEntry> ClipPlayerManager::queue(int n) const
{
    if (!Private::valid(n))
        return {};
    std::lock_guard<std::mutex> l(d->m);
    return d->p(n).queue;
}

ClipPlayerStatus ClipPlayerManager::status(int n) const
{
    ClipPlayerStatus s;
    if (!Private::valid(n))
        return s;
    std::lock_guard<std::mutex> l(d->m);
    const Player &pl = d->p(n);
    const Track &t = pl.active;
    s.state = stateName(pl.state);
    s.name = t.load.name;
    s.expanded = t.load.expanded;
    s.relative = t.load.relative;
    s.path = t.load.path;
    s.error = pl.error;
    s.stage = pl.stageMode(nowNs());
    if (t.infoReady) {
        s.position = pl.shown;
        s.length = t.info.still ? 1 : t.info.frames;
        s.markIn = t.in;
        s.markOut = t.out;
        s.fps = t.info.fps();
        s.size = QSize(t.info.width, t.info.height);
        s.alpha = t.info.alpha || !t.info.keyPath.isEmpty();
    }
    if (s.stage)
        s.position = pl.stageIndex;
    s.outputRate = d->frameRate;
    s.pendingName = pl.pending.load.name;
    s.pendingState = pl.pending.valid() ? (pl.pending.dec->failed() ? QStringLiteral("ERROR") : pl.pending.dec->ready() ? QStringLiteral("CUED") : QStringLiteral("LOADING"))
                                        : QStringLiteral("EMPTY");
    s.queued = int(pl.queue.size());
    s.shownFrames = pl.shownFrames;
    s.lateFrames = pl.lateFrames;
    if (t.dec)
        t.dec->stats(&s.decodedFrames, &s.decodeMs, &s.convertMs);
    return s;
}

QString ClipPlayerManager::statusText(int n) const
{
    // CL§2.6 (EG "VML Clip Player"): duration current_position play_mode file_name frame_rate
    // markin markout output_frame_rate; play_mode = the state, `scrubbing` while the stage
    // drives it, EOF appended at the end [I].
    const ClipPlayerStatus s = status(n);
    QString mode = s.stage ? QStringLiteral("scrubbing") : s.state.toLower();
    if (s.state == QLatin1String("EOF"))
        mode = QStringLiteral("paused EOF");
    QString out = QStringLiteral("duration %1\ncurrent_position %2\nplay_mode %3\nfile_name %4\nframe_rate %5\nmarkin %6\nmarkout %7\noutput_frame_rate %8")
                      .arg(s.length)
                      .arg(s.position)
                      .arg(mode, s.expanded.isEmpty() ? s.name : s.expanded)
                      .arg(QString::number(s.fps, 'f', 8))
                      .arg(s.markIn)
                      .arg(s.markOut)
                      .arg(QString::number(s.outputRate, 'f', 8));
    if (!s.error.isEmpty())
        out += QStringLiteral("\nerror ") + s.error;
    return out;
}

QString ClipPlayerManager::statusLine(int n) const
{
    if (!available(n))
        return QStringLiteral("INACTIVE");
    const ClipPlayerStatus s = status(n);
    if (s.state == QLatin1String("EMPTY"))
        return QStringLiteral("EMPTY");
    if (s.state == QLatin1String("ERROR"))
        return QStringLiteral("ERROR ") + s.error;
    return QStringLiteral("%1 %2 %3/%4 %5x%6 %7%8")
        .arg(s.stage ? QStringLiteral("STAGE") : s.state, s.relative.isEmpty() ? s.name : s.relative)
        .arg(s.position)
        .arg(s.length)
        .arg(s.size.width())
        .arg(s.size.height())
        .arg(QString::number(s.fps, 'g', 6))
        .arg(s.alpha ? QStringLiteral(" alpha") : QString());
}

bool ClipPlayerManager::waitShown(int n, int timeoutMs)
{
    if (!Private::valid(n))
        return false;
    const qint64 until = nowNs() + qint64(timeoutMs) * 1'000'000LL;
    while (nowNs() < until) {
        {
            std::lock_guard<std::mutex> l(d->m);
            Player &pl = d->p(n);
            if (!pl.stageMode(nowNs()) && (pl.state == State::Error || pl.state == State::Empty))
                return true;
            if (pl.stageMode(nowNs())) {
                if (pl.stageBlack && pl.publishedIndex == -1)
                    return true;
                for (const Track &t : pl.stageTracks)
                    if (t.load.path == pl.stageClip && t.dec && t.dec->failed())
                        return true;
                if (!pl.stageBlack && pl.publishedIndex == pl.stageIndex && pl.publishedDec && !pl.stageTracks.isEmpty()
                    && pl.publishedDec == pl.stageTracks.first().dec.get())
                    return true;
                d->present(pl);
            } else if (pl.state != State::Loading) {
                if (pl.state == State::Eof && pl.params.repeatMode == 0 && pl.publishedIndex == -1)
                    return true;
                if (pl.publishedDec == pl.active.dec.get() && pl.publishedIndex == pl.shown)
                    return true;
                d->present(pl);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

} // namespace obc::livein
