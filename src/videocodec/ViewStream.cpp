#include "ViewStream.h"

#include "VideoEncoder.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QSemaphore>
#include <QThread>
#include <QThreadPool>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#if OBC_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
}
#endif

namespace obc::videocodec {

QString streamCodecName(StreamCodec c)
{
    switch (c) {
    case StreamCodec::H264: return QStringLiteral("h264");
    case StreamCodec::Hevc444: return QStringLiteral("hevc-444");
    case StreamCodec::Qoi: return QStringLiteral("qoi");
    default: return QStringLiteral("none");
    }
}

namespace {

qint64 nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

inline uchar clamp8(int v)
{
    return uchar(v < 0 ? 0 : v > 255 ? 255 : v);
}

void putBe32(QByteArray &out, quint32 v)
{
    const char b[4] = {char(v >> 24), char(v >> 16), char(v >> 8), char(v)};
    out.append(b, 4);
}

} // namespace

// --- QOI ----------------------------------------------------------------------------------------

QByteArray qoiEncode(const uchar *rgba, int width, int height, qsizetype stride)
{
    QByteArray out;
    if (width <= 0 || height <= 0)
        return out;
    out.reserve(14 + qsizetype(width) * height + 8);
    out.append("qoif", 4);
    putBe32(out, quint32(width));
    putBe32(out, quint32(height));
    out.append(char(4)); // channels
    out.append(char(0)); // colour space: sRGB with linear alpha (informative)
    struct Px {
        uchar r, g, b, a;
    };
    Px index[64];
    std::memset(index, 0, sizeof index);
    Px prev{0, 0, 0, 255};
    int run = 0;
    QByteArray buf;
    buf.resize(qsizetype(width) * 5 + 8);
    for (int y = 0; y < height; ++y) {
        const uchar *row = rgba + qsizetype(y) * stride;
        char *o = buf.data();
        char *const o0 = o;
        for (int x = 0; x < width; ++x) {
            const Px px{row[4 * x], row[4 * x + 1], row[4 * x + 2], 255};
            if (px.r == prev.r && px.g == prev.g && px.b == prev.b) {
                if (++run == 62) {
                    *o++ = char(0xc0 | (run - 1));
                    run = 0;
                }
                continue;
            }
            if (run) {
                *o++ = char(0xc0 | (run - 1));
                run = 0;
            }
            const int h = (px.r * 3 + px.g * 5 + px.b * 7 + px.a * 11) % 64;
            if (index[h].r == px.r && index[h].g == px.g && index[h].b == px.b && index[h].a == px.a) {
                *o++ = char(h);
            } else {
                index[h] = px;
                const int dr = int(px.r) - prev.r, dg = int(px.g) - prev.g, db = int(px.b) - prev.b;
                // QOI arithmetic wraps (mod 256).
                const int wr = qint8(dr), wg = qint8(dg), wb = qint8(db);
                const int dr_dg = qint8(wr - wg), db_dg = qint8(wb - wg);
                if (wr >= -2 && wr <= 1 && wg >= -2 && wg <= 1 && wb >= -2 && wb <= 1) {
                    *o++ = char(0x40 | ((wr + 2) << 4) | ((wg + 2) << 2) | (wb + 2));
                } else if (wg >= -32 && wg <= 31 && dr_dg >= -8 && dr_dg <= 7 && db_dg >= -8 && db_dg <= 7) {
                    *o++ = char(0x80 | (wg + 32));
                    *o++ = char(((dr_dg + 8) << 4) | (db_dg + 8));
                } else {
                    *o++ = char(0xfe);
                    *o++ = char(px.r);
                    *o++ = char(px.g);
                    *o++ = char(px.b);
                }
            }
            prev = px;
        }
        out.append(o0, o - o0);
    }
    if (run)
        out.append(char(0xc0 | (run - 1)));
    static const char end[8] = {0, 0, 0, 0, 0, 0, 0, 1};
    out.append(end, 8);
    return out;
}

QImage qoiDecode(const QByteArray &data)
{
    if (data.size() < 14 + 8 || std::memcmp(data.constData(), "qoif", 4) != 0)
        return {};
    auto be32 = [&data](int at) {
        const uchar *p = reinterpret_cast<const uchar *>(data.constData()) + at;
        return quint32(p[0]) << 24 | quint32(p[1]) << 16 | quint32(p[2]) << 8 | quint32(p[3]);
    };
    const quint32 w = be32(4), h = be32(8);
    if (!w || !h || w > 16384 || h > 16384)
        return {};
    QImage img(int(w), int(h), QImage::Format_RGBA8888);
    if (img.isNull())
        return {};
    const uchar *p = reinterpret_cast<const uchar *>(data.constData()) + 14;
    const uchar *end = reinterpret_cast<const uchar *>(data.constData()) + data.size() - 8;
    uchar index[64][4];
    std::memset(index, 0, sizeof index);
    uchar px[4] = {0, 0, 0, 255};
    int run = 0;
    for (quint32 y = 0; y < h; ++y) {
        uchar *row = img.scanLine(int(y));
        for (quint32 x = 0; x < w; ++x) {
            if (run > 0) {
                --run;
            } else if (p < end) {
                const uchar b1 = *p++;
                if (b1 == 0xfe) {
                    if (end - p < 3)
                        return {};
                    px[0] = p[0];
                    px[1] = p[1];
                    px[2] = p[2];
                    p += 3;
                } else if (b1 == 0xff) {
                    if (end - p < 4)
                        return {};
                    px[0] = p[0];
                    px[1] = p[1];
                    px[2] = p[2];
                    px[3] = p[3];
                    p += 4;
                } else if ((b1 & 0xc0) == 0x00) {
                    std::memcpy(px, index[b1], 4);
                } else if ((b1 & 0xc0) == 0x40) {
                    px[0] = uchar(px[0] + ((b1 >> 4) & 3) - 2);
                    px[1] = uchar(px[1] + ((b1 >> 2) & 3) - 2);
                    px[2] = uchar(px[2] + (b1 & 3) - 2);
                } else if ((b1 & 0xc0) == 0x80) {
                    if (p >= end)
                        return {};
                    const uchar b2 = *p++;
                    const int vg = (b1 & 0x3f) - 32;
                    px[0] = uchar(px[0] + vg - 8 + ((b2 >> 4) & 0x0f));
                    px[1] = uchar(px[1] + vg);
                    px[2] = uchar(px[2] + vg - 8 + (b2 & 0x0f));
                } else {
                    run = b1 & 0x3f;
                }
                std::memcpy(index[(px[0] * 3 + px[1] * 5 + px[2] * 7 + px[3] * 11) % 64], px, 4);
            } else {
                return {};
            }
            std::memcpy(row + 4 * x, px, 4);
        }
    }
    return img;
}

// --- colour conversion ----------------------------------------------------------------------------
// BT.709, limited range, 16-bit fixed point (OO§2.3): Y' = 16 + 219·(0.2126 R + 0.7152 G + 0.0722 B) / 255 …

namespace {

// Rows [r0, r1) of a picture (r0, r1 even) on up to four pool threads: a 1080p conversion is a few
// milliseconds on one core, the view stream's latency budget is two frames (SV§9, SA27).
template<typename Fn>
void parallelRows(int rows, Fn fn)
{
    const int bands = rows >= 256 ? std::clamp(QThread::idealThreadCount() / 4, 1, 4) : 1;
    if (bands == 1) {
        fn(0, rows);
        return;
    }
    const int per = ((rows + bands - 1) / bands + 1) & ~1;
    QSemaphore done;
    int started = 0;
    for (int b = 1; b < bands; ++b) {
        const int r0 = b * per, r1 = std::min(rows, (b + 1) * per);
        if (r0 >= r1)
            continue;
        ++started;
        QThreadPool::globalInstance()->start([&fn, &done, r0, r1] {
            fn(r0, r1);
            done.release();
        });
    }
    fn(0, std::min(rows, per));
    done.acquire(started);
}

void rgbaToNv12Rows(const uchar *rgba, qsizetype stride, int width, int height, uchar *y, int yStride, uchar *uv, int uvStride, int codedWidth,
                    int rowBegin, int rowEnd)
{
    constexpr int YR = 11966, YG = 40254, YB = 4064;            // × 65536
    constexpr int UR = -6596, UG = -22189, UB = 28785;          // Cb
    constexpr int VR = 28785, VG = -26145, VB = -2639;          // Cr
    for (int row = rowBegin; row < rowEnd; ++row) {
        uchar *__restrict yr = y + qsizetype(row) * yStride;
        if (row >= height) {
            std::memset(yr, 16, size_t(codedWidth));
            continue;
        }
        const uchar *__restrict s = rgba + qsizetype(row) * stride;
        for (int x = 0; x < width; ++x)
            yr[x] = uchar(((YR * s[4 * x] + YG * s[4 * x + 1] + YB * s[4 * x + 2] + 32768) >> 16) + 16);
        if (codedWidth > width)
            std::memset(yr + width, 16, size_t(codedWidth - width));
    }
    const int pairs = width / 2; // full 2 × 2 blocks; an odd last column repeats itself
    for (int row = rowBegin / 2; row < rowEnd / 2; ++row) {
        uchar *__restrict c = uv + qsizetype(row) * uvStride;
        const int y0 = 2 * row, y1 = std::min(2 * row + 1, height - 1);
        if (y0 >= height) {
            std::memset(c, 128, size_t(codedWidth));
            continue;
        }
        const uchar *__restrict s0 = rgba + qsizetype(y0) * stride, *__restrict s1 = rgba + qsizetype(y1) * stride;
        for (int x = 0; x < pairs; ++x) {
            const int r = s0[8 * x] + s0[8 * x + 4] + s1[8 * x] + s1[8 * x + 4];
            const int g = s0[8 * x + 1] + s0[8 * x + 5] + s1[8 * x + 1] + s1[8 * x + 5];
            const int b = s0[8 * x + 2] + s0[8 * x + 6] + s1[8 * x + 2] + s1[8 * x + 6];
            // Bounded by construction (|coefficients| sum ≤ 0.88 × 4 × 255): no clamp needed.
            c[2 * x] = uchar(((UR * r + UG * g + UB * b + 131072) >> 18) + 128);
            c[2 * x + 1] = uchar(((VR * r + VG * g + VB * b + 131072) >> 18) + 128);
        }
        int x = pairs;
        if (width & 1) {
            const int xx = width - 1;
            const int r = 2 * (s0[4 * xx] + s1[4 * xx]), g = 2 * (s0[4 * xx + 1] + s1[4 * xx + 1]), b = 2 * (s0[4 * xx + 2] + s1[4 * xx + 2]);
            c[2 * x] = clamp8(((UR * r + UG * g + UB * b + 131072) >> 18) + 128);
            c[2 * x + 1] = clamp8(((VR * r + VG * g + VB * b + 131072) >> 18) + 128);
            ++x;
        }
        for (; x < codedWidth / 2; ++x) {
            c[2 * x] = 128;
            c[2 * x + 1] = 128;
        }
    }
}

} // namespace

void rgbaToNv12(const uchar *rgba, qsizetype stride, int width, int height, uchar *y, int yStride, uchar *uv, int uvStride, int codedWidth,
                int codedHeight)
{
    parallelRows(codedHeight & ~1, [=](int r0, int r1) { rgbaToNv12Rows(rgba, stride, width, height, y, yStride, uv, uvStride, codedWidth, r0, r1); });
}

namespace {

// Tables of the inverse conversion (BT.709 limited → RGB, × 65536): no multiplications and no
// branches per pixel; the clamp is a table on the sum's range.
struct YuvTables {
    int y[256], rv[256], gu[256], gv[256], bu[256];
    uchar clamp[1024]; // index v + 384, v in [-384, 640)
    YuvTables()
    {
        for (int i = 0; i < 256; ++i) {
            y[i] = (i - 16) * 76309 + 32768;  // 1.16438, with the rounding
            rv[i] = (i - 128) * 117489;       // 1.79274
            gu[i] = (i - 128) * -13975;       // −0.21325
            gv[i] = (i - 128) * -34925;       // −0.53291
            bu[i] = (i - 128) * 138438;       // 2.11240
        }
        for (int i = 0; i < 1024; ++i)
            clamp[i] = uchar(std::clamp(i - 384, 0, 255));
    }
};
const YuvTables &yuvTables()
{
    static const YuvTables t;
    return t;
}

void yuv420ToRgbaRows(const uchar *y, int yStride, const uchar *cb, int cbStride, const uchar *cr, int crStride, int width, uchar *rgba,
                      qsizetype stride, int rowBegin, int rowEnd)
{
    const YuvTables &t = yuvTables();
    const uchar *cl = t.clamp + 384;
    const bool nv12 = cr == nullptr;
    const int step = nv12 ? 2 : 1;
    for (int row = rowBegin; row < rowEnd; ++row) {
        const uchar *__restrict yr = y + qsizetype(row) * yStride;
        const uchar *__restrict ur = cb + qsizetype(row / 2) * cbStride;
        const uchar *__restrict vr = nv12 ? ur + 1 : cr + qsizetype(row / 2) * crStride;
        uchar *__restrict o = rgba + qsizetype(row) * stride;
        for (int x = 0; x < width; x += 2) {
            const int u = ur[(x / 2) * step], v = vr[(x / 2) * step];
            const int r = t.rv[v], g = t.gu[u] + t.gv[v], b = t.bu[u];
            const int c0 = t.y[yr[x]];
            o[4 * x] = cl[(c0 + r) >> 16];
            o[4 * x + 1] = cl[(c0 + g) >> 16];
            o[4 * x + 2] = cl[(c0 + b) >> 16];
            o[4 * x + 3] = 255;
            if (x + 1 < width) {
                const int c1 = t.y[yr[x + 1]];
                o[4 * x + 4] = cl[(c1 + r) >> 16];
                o[4 * x + 5] = cl[(c1 + g) >> 16];
                o[4 * x + 6] = cl[(c1 + b) >> 16];
                o[4 * x + 7] = 255;
            }
        }
    }
}

} // namespace

void yuv420ToRgba(const uchar *y, int yStride, const uchar *cb, int cbStride, const uchar *cr, int crStride, int width, int height, uchar *rgba,
                  qsizetype stride)
{
    parallelRows(height, [=](int r0, int r1) { yuv420ToRgbaRows(y, yStride, cb, cbStride, cr, crStride, width, rgba, stride, r0, r1); });
}

// --- the encoder ----------------------------------------------------------------------------------

struct ViewStreamEncoder::Impl {
    StreamEncoderSettings settings;
    Sink sink;
    std::function<quint64()> queuedBytes;
    std::thread thread;
    mutable std::mutex m;
    std::condition_variable cond;
    std::deque<std::pair<QImage, StreamFrameMeta>> queue;
    bool stop = false;
    std::atomic<bool> forceKey{true};
    // Diagnostics.
    mutable QMutex info;
    QString name, error;
    std::atomic<qint64> bitrate{0};
    std::atomic<quint64> encoded{0}, stills{0};

    // Encoder thread only.
    VideoEncoder enc;
    QStringList failed;       // encoders that failed: the next candidate (OO§5.2)
    QSize coded;              // grow-only (64-px steps, SV§2.5), shrunk after 2 s smaller
    qint64 smallerSinceNs = 0;
    qint64 pts = 0;
    qint64 lastKeyNs = 0, lastFrameNs = 0, lastRaiseNs = 0;
    QImage last;
    StreamFrameMeta lastMeta;
    bool lastIsExact = true;  // nothing lossy shown since the last still (or nothing at all)
    double avgBytes = 0;
    bool warned = false;

    void run();
    void encodeOne(const QImage &img, const StreamFrameMeta &meta);
    void sendStill();
    bool ensureEncoder(QSize content, QString *why);
    void closeEncoder();
};

ViewStreamEncoder::ViewStreamEncoder(const StreamEncoderSettings &settings, Sink sink, std::function<quint64()> queuedBytes)
    : d(std::make_unique<Impl>())
{
    d->settings = settings;
    d->sink = std::move(sink);
    d->queuedBytes = std::move(queuedBytes);
    d->bitrate = settings.bitrate;
    d->thread = std::thread([impl = d.get()] { impl->run(); });
}

ViewStreamEncoder::~ViewStreamEncoder()
{
    {
        std::lock_guard lock(d->m);
        d->stop = true;
    }
    d->cond.notify_all();
    if (d->thread.joinable())
        d->thread.join();
}

void ViewStreamEncoder::submit(QImage frame, const StreamFrameMeta &meta)
{
    {
        std::lock_guard lock(d->m);
        d->queue.emplace_back(std::move(frame), meta);
    }
    d->cond.notify_one();
}

void ViewStreamEncoder::requestKeyframe()
{
    d->forceKey = true;
}

int ViewStreamEncoder::pending() const
{
    std::lock_guard lock(d->m);
    return int(d->queue.size());
}

QString ViewStreamEncoder::encoderName() const
{
    QMutexLocker lock(&d->info);
    return d->name;
}

QString ViewStreamEncoder::lastError() const
{
    QMutexLocker lock(&d->info);
    return d->error;
}

qint64 ViewStreamEncoder::currentBitrate() const
{
    return d->bitrate;
}

quint64 ViewStreamEncoder::framesEncoded() const
{
    return d->encoded;
}

quint64 ViewStreamEncoder::stillsSent() const
{
    return d->stills;
}

void ViewStreamEncoder::Impl::run()
{
    while (true) {
        std::pair<QImage, StreamFrameMeta> job;
        bool have = false;
        {
            std::unique_lock lock(m);
            const auto stillDue = [this] {
                return !lastIsExact && !last.isNull() ? lastFrameNs + qint64(settings.stillDelayMs) * 1'000'000 : 0;
            };
            while (!stop && queue.empty()) {
                const qint64 due = stillDue();
                if (due && nowNs() >= due)
                    break;
                if (due)
                    cond.wait_for(lock, std::chrono::nanoseconds(std::max<qint64>(due - nowNs(), 100'000)));
                else
                    cond.wait(lock);
            }
            if (stop)
                break;
            if (!queue.empty()) {
                job = std::move(queue.front());
                queue.pop_front();
                have = true;
            }
        }
        if (have)
            encodeOne(job.first, job.second);
        else
            sendStill();
    }
    closeEncoder();
}

void ViewStreamEncoder::Impl::sendStill()
{
    // SV§9 / SA27: after stillDelayMs without change, the exact picture.
    QElapsedTimer t;
    t.start();
    StreamPacket p;
    p.codec = StreamCodec::Qoi;
    p.keyframe = true;
    p.still = true;
    p.data = qoiEncode(last.constBits(), last.width(), last.height(), last.bytesPerLine());
    p.encodeUs = t.nsecsElapsed() / 1000;
    StreamFrameMeta meta = lastMeta;
    meta.requestSeq = 0;
    lastIsExact = true;
    ++stills;
    if (sink)
        sink(meta, p);
}

#if OBC_HAVE_FFMPEG

void ViewStreamEncoder::Impl::closeEncoder()
{
    enc.release();
    enc = VideoEncoder{};
}

bool ViewStreamEncoder::Impl::ensureEncoder(QSize content, QString *why)
{
    const qint64 now = nowNs();
    const QSize need(int((content.width() + 63) & ~63), int((content.height() + 15) & ~15));
    QSize want = coded;
    if (want.isEmpty() || need.width() > want.width() || need.height() > want.height()) {
        want = want.isEmpty() ? need : want.expandedTo(need);
        smallerSinceNs = 0;
    } else if (need != want) {
        if (!smallerSinceNs)
            smallerSinceNs = now;
        else if (now - smallerSinceNs > 2'000'000'000) {
            want = need;
            smallerSinceNs = 0;
        }
    } else {
        smallerSinceNs = 0;
    }
    if (enc.ctx && want == coded)
        return true;
    closeEncoder();
    EncoderSettings s;
    s.codec = QStringLiteral("h264");
    s.width = want.width();
    s.height = want.height();
    s.rateNum = std::max(1, settings.rate);
    s.rateDen = 1;
    s.bitrate = bitrate;
    s.gopFrames = std::max(1, settings.rate) * 3600; // keyframes are forced by time (SV§9)
    s.nvencPreset = QStringLiteral("p1");
    s.nvencTune = QStringLiteral("ull");
    s.softwarePreset = QStringLiteral("ultrafast");
    s.softwareTune = QStringLiteral("zerolatency");
    s.vaapiDevice = settings.vaapiDevice;
    s.frameTag = false;
    s.strictCbr = false;
    s.constantBitrate = false; // a cap: frames come only on change (SV§9)
    QStringList reasons;
    for (const EncoderCandidate &c : encoderCandidates(s.codec, settings.encoder)) {
        if (failed.contains(c.name))
            continue;
        QString w;
        if (openVideoEncoder(c, s, &enc, &w))
            break;
        reasons << w;
        qCDebug(lcVideoCodec).noquote() << "view stream: encoder" << c.name << "unavailable:" << w;
    }
    if (!enc.ctx) {
        failed.clear(); // try every candidate again next time
        *why = QStringLiteral("no H.264 encoder: %1").arg(reasons.join(QStringLiteral("; ")));
        if (!warned) {
            warned = true;
            qCWarning(lcVideoCodec).noquote() << "view stream:" << *why << "- every frame goes as a lossless still (QOI)";
        }
        return false;
    }
    coded = want;
    forceKey = true;
    {
        QMutexLocker lock(&info);
        name = enc.name;
    }
    qCInfo(lcVideoCodec).noquote() << "view stream:" << enc.name << (enc.device.isEmpty() ? QString() : QStringLiteral("on ") + enc.device)
                                   << QStringLiteral("%1 x %2, %3 kbit/s").arg(want.width()).arg(want.height()).arg(bitrate / 1000);
    return true;
}

void ViewStreamEncoder::Impl::encodeOne(const QImage &img0, const StreamFrameMeta &meta)
{
    QElapsedTimer t;
    t.start();
    const qint64 now = nowNs();
    const QImage img = img0.format() == QImage::Format_RGBA8888 || img0.format() == QImage::Format_RGBX8888 ? img0
                                                                                                          : img0.convertToFormat(QImage::Format_RGBA8888);
    last = img;
    lastMeta = meta;
    lastFrameNs = now;
    lastIsExact = false;
    StreamPacket p;
    // SV§9 congestion: a send queue of more than 2 frames lowers the bitrate (−30 %, ≥ 2 Mbit/s);
    // beyond 8 frames the frame is skipped (the still repairs the picture once it settles).
    const quint64 q = queuedBytes ? queuedBytes() : 0;
    const double frameBytes = std::max(avgBytes, 16384.0);
    if (q > quint64(2 * frameBytes)) {
        if (now - lastRaiseNs > 250'000'000) {
            bitrate = std::max<qint64>(2'000'000, qint64(double(bitrate) * 0.7));
            lastRaiseNs = now;
            if (enc.ctx) {
                enc.ctx->bit_rate = bitrate;
                enc.ctx->rc_max_rate = bitrate;
            }
        }
        if (q > quint64(8 * frameBytes)) {
            p.encodeUs = t.nsecsElapsed() / 1000;
            if (sink)
                sink(meta, p); // codec None: nothing to show, the credit comes back
            return;
        }
    } else if (bitrate < settings.bitrate && now - lastRaiseNs > 1'000'000'000) {
        bitrate = std::min<qint64>(settings.bitrate, qint64(double(bitrate) * 1.15) + 1);
        lastRaiseNs = now;
        if (enc.ctx) {
            enc.ctx->bit_rate = bitrate;
            enc.ctx->rc_max_rate = bitrate;
        }
    }
    QString why;
    if (!ensureEncoder(img.size(), &why)) {
        {
            QMutexLocker lock(&info);
            error = why;
        }
        // No encoder at all: every frame goes as a still (exact, larger).
        lastIsExact = true;
        p.codec = StreamCodec::Qoi;
        p.keyframe = true;
        p.data = qoiEncode(img.constBits(), img.width(), img.height(), img.bytesPerLine());
        p.encodeUs = t.nsecsElapsed() / 1000;
        if (sink)
            sink(meta, p);
        return;
    }
    AVCodecContext *ctx = enc.ctx;
    AVFrame *f = av_frame_alloc();
    f->format = AV_PIX_FMT_NV12;
    f->width = coded.width();
    f->height = coded.height();
    av_frame_get_buffer(f, 64);
    rgbaToNv12(img.constBits(), img.bytesPerLine(), img.width(), img.height(), f->data[0], f->linesize[0], f->data[1], f->linesize[1],
               coded.width(), coded.height());
    AVFrame *send = f;
    AVFrame *hw = nullptr;
    if (enc.vaapi) {
        hw = av_frame_alloc();
        int r = av_hwframe_get_buffer(ctx->hw_frames_ctx, hw, 0);
        if (r >= 0)
            r = av_hwframe_transfer_data(hw, f, 0);
        if (r < 0) {
            av_frame_free(&hw);
            av_frame_free(&f);
            failed << enc.name;
            closeEncoder();
            coded = QSize();
            p.encodeUs = t.nsecsElapsed() / 1000;
            if (sink)
                sink(meta, p);
            return;
        }
        send = hw;
    }
    const bool key = forceKey.exchange(false) || now - lastKeyNs >= qint64(settings.keyframeIntervalMs) * 1'000'000;
    send->pts = pts++;
    send->pict_type = key ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
    if (key)
        send->flags |= AV_FRAME_FLAG_KEY;
    send->color_range = AVCOL_RANGE_MPEG;
    send->colorspace = AVCOL_SPC_BT709;
    send->color_primaries = AVCOL_PRI_BT709;
    send->color_trc = AVCOL_TRC_BT709;
    int r = avcodec_send_frame(ctx, send);
    av_frame_free(&hw);
    av_frame_free(&f);
    AVPacket *pkt = av_packet_alloc();
    bool gotKey = false;
    while (r >= 0) {
        r = avcodec_receive_packet(ctx, pkt);
        if (r < 0)
            break;
        p.data.append(reinterpret_cast<const char *>(pkt->data), pkt->size);
        gotKey = gotKey || (pkt->flags & AV_PKT_FLAG_KEY);
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    if (r < 0 && r != AVERROR(EAGAIN) && r != AVERROR_EOF) {
        {
            QMutexLocker lock(&info);
            error = QStringLiteral("%1: %2").arg(enc.name, averr(r));
        }
        failed << enc.name;
        closeEncoder();
        coded = QSize();
    }
    if (!p.data.isEmpty()) {
        p.codec = StreamCodec::H264;
        p.keyframe = gotKey;
        if (gotKey)
            lastKeyNs = now;
        avgBytes = avgBytes == 0 ? double(p.data.size()) : avgBytes * 0.9 + double(p.data.size()) * 0.1;
        ++encoded;
    }
    p.encodeUs = t.nsecsElapsed() / 1000;
    if (sink)
        sink(meta, p);
}

// --- the decoder ----------------------------------------------------------------------------------

struct ViewStreamDecoder::Impl {
    AVCodecContext *ctx = nullptr;
    AVFrame *frame = nullptr;
    AVPacket *pkt = nullptr;
    QString name;
    ~Impl()
    {
        avcodec_free_context(&ctx);
        av_frame_free(&frame);
        av_packet_free(&pkt);
    }
    bool open(QString *error)
    {
        if (ctx)
            return true;
        installFfmpegLog();
        const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
        if (!codec) {
            *error = QStringLiteral("no H.264 decoder in this libavcodec");
            return false;
        }
        ctx = avcodec_alloc_context3(codec);
        ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
        ctx->thread_count = std::clamp(QThread::idealThreadCount() / 2, 1, 8);
        ctx->thread_type = FF_THREAD_SLICE; // frame threads would delay every frame
        if (const int r = avcodec_open2(ctx, codec, nullptr); r < 0) {
            *error = QStringLiteral("H.264 decoder: %1").arg(averr(r));
            avcodec_free_context(&ctx);
            return false;
        }
        frame = av_frame_alloc();
        pkt = av_packet_alloc();
        name = QString::fromLatin1(codec->name);
        return true;
    }
};

ViewStreamDecoder::ViewStreamDecoder() : d(std::make_unique<Impl>()) {}
ViewStreamDecoder::~ViewStreamDecoder() = default;

QString ViewStreamDecoder::decoderName() const
{
    return d->name;
}

QImage ViewStreamDecoder::decode(StreamCodec codec, const QByteArray &data, QSize content, QString *error)
{
    QString e;
    if (codec == StreamCodec::Qoi) {
        QImage img = qoiDecode(data);
        if (img.isNull()) {
            if (error)
                *error = QStringLiteral("malformed QOI still");
            return {};
        }
        if (content.isValid() && img.size() != content)
            img = img.copy(QRect(QPoint(0, 0), content));
        return img;
    }
    if (codec != StreamCodec::H264) {
        if (error)
            *error = QStringLiteral("codec %1 is not supported").arg(quint32(codec));
        return {};
    }
    if (!d->open(&e)) {
        if (error)
            *error = e;
        return {};
    }
    if (av_new_packet(d->pkt, int(data.size())) < 0)
        return {};
    std::memcpy(d->pkt->data, data.constData(), size_t(data.size()));
    int r = avcodec_send_packet(d->ctx, d->pkt);
    av_packet_unref(d->pkt);
    if (r < 0 && r != AVERROR(EAGAIN)) {
        if (error)
            *error = QStringLiteral("decode: %1").arg(averr(r));
        return {};
    }
    QImage out;
    while (true) {
        r = avcodec_receive_frame(d->ctx, d->frame);
        if (r < 0)
            break;
        AVFrame *f = d->frame;
        const int w = content.isValid() ? std::min(content.width(), f->width) : f->width;
        const int h = content.isValid() ? std::min(content.height(), f->height) : f->height;
        out = QImage(w, h, QImage::Format_RGBA8888);
        if (f->format == AV_PIX_FMT_NV12)
            yuv420ToRgba(f->data[0], f->linesize[0], f->data[1], f->linesize[1], nullptr, 0, w, h, out.bits(), out.bytesPerLine());
        else if (f->format == AV_PIX_FMT_YUV420P || f->format == AV_PIX_FMT_YUVJ420P)
            yuv420ToRgba(f->data[0], f->linesize[0], f->data[1], f->linesize[1], f->data[2], f->linesize[2], w, h, out.bits(), out.bytesPerLine());
        else
            out = QImage();
        av_frame_unref(f);
    }
    if (out.isNull() && error && error->isEmpty())
        *error = QStringLiteral("no picture yet");
    return out;
}

#else // !OBC_HAVE_FFMPEG

void ViewStreamEncoder::Impl::closeEncoder() {}
bool ViewStreamEncoder::Impl::ensureEncoder(QSize, QString *why)
{
    *why = libraryVersions();
    return false;
}

void ViewStreamEncoder::Impl::encodeOne(const QImage &img0, const StreamFrameMeta &meta)
{
    // Without FFmpeg every frame is a lossless still (exact, larger; SV§9's codecs need FFmpeg).
    QElapsedTimer t;
    t.start();
    const QImage img = img0.convertToFormat(QImage::Format_RGBA8888);
    last = img;
    lastMeta = meta;
    lastFrameNs = nowNs();
    lastIsExact = true;
    StreamPacket p;
    p.codec = StreamCodec::Qoi;
    p.keyframe = true;
    p.data = qoiEncode(img.constBits(), img.width(), img.height(), img.bytesPerLine());
    p.encodeUs = t.nsecsElapsed() / 1000;
    if (sink)
        sink(meta, p);
}

struct ViewStreamDecoder::Impl {
};
ViewStreamDecoder::ViewStreamDecoder() : d(std::make_unique<Impl>()) {}
ViewStreamDecoder::~ViewStreamDecoder() = default;
QString ViewStreamDecoder::decoderName() const
{
    return QStringLiteral("qoi only");
}
QImage ViewStreamDecoder::decode(StreamCodec codec, const QByteArray &data, QSize content, QString *error)
{
    if (codec != StreamCodec::Qoi) {
        if (error)
            *error = QStringLiteral("built without FFmpeg: only lossless stills");
        return {};
    }
    QImage img = qoiDecode(data);
    if (!img.isNull() && content.isValid() && img.size() != content)
        img = img.copy(QRect(QPoint(0, 0), content));
    return img;
}

#endif

} // namespace obc::videocodec
