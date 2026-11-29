// PR§7 (specs/output/post.md): the post writer. Every container × codec × alpha
// with an encoder on this machine (the software encoder; the other software and
// the probed hardware encoders once each), 24 frames of 320 × 180 with a moving
// gradient, a transparent band and a half-transparent square; the file is read
// back with libavformat and frame 12 decoded and compared. Image sequences:
// PNG / JPG / TGA names and pixels.
#include "videocodec/PostWriter.h"
#include "videocodec/VideoEncoder.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#if OBC_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}
#endif

using namespace obc::videocodec;

namespace {

constexpr int W = 320, H = 180, N = 24, PROBE = 12;

// Frame f, premultiplied RGBA: an opaque moving gradient, a fully transparent band
// (rows 0…19) and a half-transparent (a = 128) square moving right.
QImage sourceFrame(int f)
{
    QImage img(W, H, QImage::Format_RGBA8888_Premultiplied);
    for (int y = 0; y < H; ++y) {
        uchar *p = img.scanLine(y);
        for (int x = 0; x < W; ++x, p += 4) {
            if (y < 20) {
                p[0] = p[1] = p[2] = p[3] = 0;
                continue;
            }
            p[0] = uchar(x * 255 / (W - 1));
            p[1] = uchar(y * 255 / (H - 1));
            p[2] = uchar(std::lround(128 + 120 * std::sin((x + f * 5) / 30.0)));
            p[3] = 255;
            const int sx = 40 + f * 4;
            if (x >= sx && x < sx + 80 && y >= 60 && y < 140) {
                const int a = 128;
                p[0] = uchar((230 * a + 127) / 255);
                p[1] = uchar((40 * a + 127) / 255);
                p[2] = uchar((90 * a + 127) / 255);
                p[3] = uchar(a);
            }
        }
    }
    return img;
}

enum class Alpha { None, Straight, Premultiplied };

// What the file should hold for `src` (premultiplied), RGBA.
[[maybe_unused]] QImage expected(const QImage &src, Alpha mode)
{
    QImage e = src.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    if (mode != Alpha::Straight)
        return e;
    for (int y = 0; y < H; ++y) {
        uchar *p = e.scanLine(y);
        for (int x = 0; x < W; ++x, p += 4) {
            const int a = p[3];
            if (a == 0) {
                p[0] = p[1] = p[2] = 0;
            } else if (a < 255) {
                for (int c = 0; c < 3; ++c)
                    p[c] = uchar(std::min(255, (p[c] * 255 + a / 2) / a));
            }
        }
    }
    return e;
}

struct Diff {
    double mean = 0; // over the compared channels
    int max = 0;
};

// RGB: the colour channels everywhere (alpha ignored). Alpha: colour where the source a > 0, and alpha.
[[maybe_unused]] Diff compare(const QImage &decoded, const QImage &want, Alpha mode)
{
    Diff d;
    qint64 sum = 0, n = 0;
    for (int y = 0; y < H; ++y) {
        const uchar *a = decoded.constScanLine(y), *b = want.constScanLine(y);
        for (int x = 0; x < W; ++x, a += 4, b += 4) {
            const bool colour = mode == Alpha::None || b[3] > 0;
            for (int c = 0; c < 4; ++c) {
                if (c == 3 ? mode == Alpha::None : !colour)
                    continue;
                const int e = std::abs(int(a[c]) - int(b[c]));
                sum += e;
                ++n;
                d.max = std::max(d.max, e);
            }
        }
    }
    d.mean = n ? double(sum) / double(n) : 0;
    return d;
}

#if OBC_HAVE_FFMPEG
struct ReadBack {
    QString error;
    AVCodecID codec = AV_CODEC_ID_NONE;
    int width = 0, height = 0;
    AVRational rate{0, 1};
    int frames = 0;
    AVFieldOrder fieldOrder = AV_FIELD_UNKNOWN;
    bool frameInterlaced = false, frameTopFirst = false;
    QString pixFmt;
    QImage probe; // RGBA8888 of frame `want`
};

QImage toRgba(const AVFrame *f)
{
    const auto fmt = AVPixelFormat(f->format);
    SwsContext *sws = sws_getContext(f->width, f->height, fmt, f->width, f->height, AV_PIX_FMT_RGBA,
                                     SWS_BICUBIC | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, nullptr, nullptr, nullptr);
    if (!sws)
        return {};
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(fmt);
    if (desc && !(desc->flags & AV_PIX_FMT_FLAG_RGB)) {
        const bool full = f->color_range == AVCOL_RANGE_JPEG || fmt == AV_PIX_FMT_YUVJ420P || fmt == AV_PIX_FMT_YUVJ422P ||
                          fmt == AV_PIX_FMT_YUVJ444P;
        // Unspecified (AVI keeps no colour tags): the writer's BT.709, or BT.601 for JPEG.
        const bool bt601 = f->colorspace == AVCOL_SPC_BT470BG || f->colorspace == AVCOL_SPC_SMPTE170M ||
                           (f->colorspace == AVCOL_SPC_UNSPECIFIED && full);
        const int cs = bt601 ? SWS_CS_ITU601 : SWS_CS_ITU709;
        sws_setColorspaceDetails(sws, sws_getCoefficients(cs), full ? 1 : 0, sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16,
                                 1 << 16);
    }
    QImage img(f->width, f->height, QImage::Format_RGBA8888);
    uint8_t *dst[4] = {img.bits(), nullptr, nullptr, nullptr};
    int ls[4] = {int(img.bytesPerLine()), 0, 0, 0};
    sws_scale(sws, f->data, f->linesize, 0, f->height, dst, ls);
    sws_freeContext(sws);
    return img;
}

ReadBack readBack(const QString &file, int want, const char *decoderName = nullptr)
{
    ReadBack rb;
    AVFormatContext *fmt = nullptr;
    const QByteArray path = QFile::encodeName(file);
    if (int r = avformat_open_input(&fmt, path.constData(), nullptr, nullptr); r < 0) {
        rb.error = QStringLiteral("open: %1").arg(averr(r));
        return rb;
    }
    avformat_find_stream_info(fmt, nullptr);
    const int si = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (si < 0) {
        rb.error = QStringLiteral("no video stream");
        avformat_close_input(&fmt);
        return rb;
    }
    AVStream *st = fmt->streams[si];
    rb.codec = st->codecpar->codec_id;
    rb.width = st->codecpar->width;
    rb.height = st->codecpar->height;
    rb.rate = av_guess_frame_rate(fmt, st, nullptr);
    rb.fieldOrder = st->codecpar->field_order;
    const AVCodec *dec = decoderName ? avcodec_find_decoder_by_name(decoderName) : nullptr;
    if (!dec)
        dec = avcodec_find_decoder(rb.codec);
    AVCodecContext *ctx = dec ? avcodec_alloc_context3(dec) : nullptr;
    if (!ctx || avcodec_parameters_to_context(ctx, st->codecpar) < 0 || avcodec_open2(ctx, dec, nullptr) < 0) {
        rb.error = QStringLiteral("no decoder");
        avcodec_free_context(&ctx);
        avformat_close_input(&fmt);
        return rb;
    }
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    auto receive = [&] {
        while (avcodec_receive_frame(ctx, frame) >= 0) {
            if (rb.frames == want) {
                rb.probe = toRgba(frame);
                rb.pixFmt = QString::fromLatin1(av_get_pix_fmt_name(AVPixelFormat(frame->format)));
                rb.frameInterlaced = frame->flags & AV_FRAME_FLAG_INTERLACED;
                rb.frameTopFirst = frame->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST;
            }
            ++rb.frames;
            av_frame_unref(frame);
        }
    };
    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == si && avcodec_send_packet(ctx, pkt) >= 0)
            receive();
        av_packet_unref(pkt);
    }
    avcodec_send_packet(ctx, nullptr);
    receive();
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fmt);
    return rb;
}
#endif

[[maybe_unused]] bool losslessRgb(const QString &codec, bool alpha)
{
    if (codec == QLatin1String("png") || codec == QLatin1String("qtrle") || codec == QLatin1String("utvideo") ||
        codec == QLatin1String("rawvideo"))
        return true;
    return alpha && (codec == QLatin1String("ffv1") || codec == QLatin1String("huffyuv")); // bgra; else YUV
}

} // namespace

class TstPostWriter : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir m_dir;
    QList<QImage> m_frames;
    QElapsedTimer m_timer;

    PostSettings clip(const QString &container, const QString &codec, const QString &encoder, Alpha alpha,
                      PostSettings::Fields fields = PostSettings::Fields::Progressive)
    {
        PostSettings s;
        s.container = container;
        s.codec = codec;
        s.encoder = encoder;
        s.alpha = alpha != Alpha::None;
        s.premultiplied = alpha == Alpha::Premultiplied;
        s.fields = fields;
        s.size = QSize(W, H);
        s.rateNum = fields == PostSettings::Fields::Progressive ? 50 : 25;
        static int n = 0;
        s.path = m_dir.filePath(QStringLiteral("clip%1_%2_%3.%4").arg(++n).arg(codec, encoder, PostWriter::extension(s)));
        return s;
    }

private slots:
    void initTestCase()
    {
        if (!available())
            QSKIP("SKIP: built without FFmpeg");
        QVERIFY(m_dir.isValid());
        for (int f = 0; f < N; ++f)
            m_frames << sourceFrame(f);
        m_timer.start();
        const PostCaps &caps = postCaps();
        qInfo().noquote() << "post caps probed in" << m_timer.elapsed() << "ms";
        for (const PostContainer &c : caps.containers) {
            QStringList codecs;
            for (const QString &id : c.codecs) {
                const PostCodec *codec = caps.codec(id);
                QStringList enc;
                for (const PostEncoder &e : codec->encoders)
                    enc << e.name;
                codecs << QStringLiteral("%1%2[%3]").arg(id, codec->alpha ? QStringLiteral("(alpha)") : QString(), enc.join(u','));
            }
            qInfo().noquote() << c.id << "->" << codecs.join(u' ');
        }
    }

    void caps()
    {
        const PostCaps &caps = postCaps();
        QCOMPARE(&caps, &postCaps()); // cached
        QStringList ids;
        for (const PostContainer &c : caps.containers)
            ids << c.id;
        QCOMPARE(ids, (QStringList{"mov", "mkv", "mp4", "avi", "mxf", "webm"}));
        QCOMPARE(caps.container("mov")->extension, QStringLiteral("mov"));
        QVERIFY(!caps.codecs.isEmpty());
        if (caps.codec("prores"))
            QCOMPARE(caps.container("mov")->codecs.value(0), QStringLiteral("prores"));
        for (const QString &id : caps.container("webm")->codecs)
            QVERIFY2(id == QLatin1String("vp9") || id == QLatin1String("av1"), qPrintable(id));
        for (const PostCodec &c : caps.codecs) {
            QVERIFY(!c.encoders.isEmpty());
            bool hw = false;
            for (const PostEncoder &e : c.encoders) {
                QVERIFY(!e.label.isEmpty());
                if (e.kind != QLatin1String("software"))
                    hw = true;
                else
                    QVERIFY2(!hw, "software encoders come first");
            }
        }
        if (const PostCodec *p = postCaps().codec("prores"))
            QVERIFY(p->alpha);
        if (const PostCodec *p = postCaps().codec("h264"))
            QVERIFY(!p->alpha);
        PostSettings s;
        s.container = QStringLiteral("mkv");
        QCOMPARE(PostWriter::extension(s), QStringLiteral("mkv"));
        s.kind = PostSettings::Kind::Tga;
        QCOMPARE(PostWriter::extension(s), QStringLiteral("tga"));
    }

#if OBC_HAVE_FFMPEG
    void clips_data()
    {
        QTest::addColumn<QString>("container");
        QTest::addColumn<QString>("codec");
        QTest::addColumn<QString>("encoder");
        QTest::addColumn<int>("alpha");
        QTest::addColumn<int>("fields");
        const PostCaps &caps = postCaps();
        QSet<QString> extraDone;
        auto row = [](const QString &c, const QString &codec, const QString &enc, Alpha a, PostSettings::Fields f) {
            static const char *an[] = {"rgb", "straight", "premul"};
            static const char *fn[] = {"", " interlaced-top", " interlaced-bottom"};
            QTest::addRow("%s %s %s %s%s", qPrintable(c), qPrintable(codec), qPrintable(enc), an[int(a)], fn[int(f)])
                << c << codec << enc << int(a) << int(f);
        };
        QSet<QString> premulDone;
        for (const PostContainer &c : caps.containers) {
            for (const QString &id : c.codecs) {
                const PostCodec *codec = caps.codec(id);
                const QString sw = codec->encoders.first().name;
                row(c.id, id, sw, Alpha::None, PostSettings::Fields::Progressive);
                const bool vp9Matroska = id != QLatin1String("vp9") || c.id == QLatin1String("mkv") || c.id == QLatin1String("webm");
                if (codec->alpha && vp9Matroska) {
                    row(c.id, id, sw, Alpha::Straight, PostSettings::Fields::Progressive);
                    if (!premulDone.contains(id)) {
                        premulDone.insert(id);
                        row(c.id, id, sw, Alpha::Premultiplied, PostSettings::Fields::Progressive);
                    }
                }
                // The other encoders (software alternatives, hardware) once each.
                for (int i = 1; i < codec->encoders.size(); ++i) {
                    const QString &e = codec->encoders[i].name;
                    if (extraDone.contains(e))
                        continue;
                    extraDone.insert(e);
                    row(c.id, id, e, Alpha::None, PostSettings::Fields::Progressive);
                }
            }
        }
        // One interlaced case per interlace-capable family.
        auto interlaced = [&](const char *container, const char *codec, PostSettings::Fields f, const char *encoder = nullptr) {
            const PostContainer *c = caps.container(QLatin1String(container));
            const PostCodec *k = caps.codec(QLatin1String(codec));
            if (!c || !k || !c->codecs.contains(k->id))
                return;
            QString enc = k->encoders.first().name;
            if (encoder) {
                enc.clear();
                for (const PostEncoder &e : k->encoders)
                    if (e.name == QLatin1String(encoder))
                        enc = e.name;
                if (enc.isEmpty())
                    return;
            }
            row(c->id, k->id, enc, Alpha::None, f);
        };
        interlaced("mov", "prores", PostSettings::Fields::TopFirst);
        interlaced("mov", "prores", PostSettings::Fields::BottomFirst);
        // Not dnxhd: DNxHR has no interlaced mode and FFmpeg's mov / mxf muxers do not store its field order.
        interlaced("mp4", "h264", PostSettings::Fields::BottomFirst);
        interlaced("mkv", "h264", PostSettings::Fields::TopFirst, "h264_nvenc");
        interlaced("mxf", "mpeg2video", PostSettings::Fields::TopFirst);
        interlaced("mkv", "ffv1", PostSettings::Fields::BottomFirst);
    }

    void clips()
    {
        QFETCH(QString, container);
        QFETCH(QString, codec);
        QFETCH(QString, encoder);
        QFETCH(int, alpha);
        QFETCH(int, fields);
        const auto mode = Alpha(alpha);
        const auto f = PostSettings::Fields(fields);
        const PostSettings s = clip(container, codec, encoder, mode, f);
        QElapsedTimer t;
        t.start();
        {
            PostWriter w;
            QString e;
            QVERIFY2(w.open(s, &e), qPrintable(e));
            QCOMPARE(w.path(), s.path);
            QCOMPARE(w.encoderName(), encoder);
            for (const QImage &img : std::as_const(m_frames))
                QVERIFY2(w.write(img, &e), qPrintable(e));
            QVERIFY2(w.close(&e), qPrintable(e));
            QVERIFY2(w.close(&e), "close is idempotent");
        }
        const qint64 writeMs = t.elapsed();
        const char *decoder = codec == QLatin1String("vp9") && mode != Alpha::None ? "libvpx-vp9" : nullptr;
        const ReadBack rb = readBack(s.path, PROBE, decoder);
        QVERIFY2(rb.error.isEmpty(), qPrintable(rb.error));
        const AVCodec *enc = avcodec_find_encoder_by_name(encoder.toLatin1().constData());
        QCOMPARE(int(rb.codec), int(enc->id));
        QCOMPARE(rb.width, W);
        QCOMPARE(rb.height, H);
        QCOMPARE(rb.rate.num * s.rateDen, s.rateNum * rb.rate.den);
        QCOMPARE(rb.frames, N);
        QVERIFY(!rb.probe.isNull());

        const QImage want = expected(m_frames[PROBE], mode);
        const Diff diff = compare(rb.probe, want, mode);
        const bool exact = losslessRgb(codec, mode != Alpha::None);
        qInfo().noquote() << QStringLiteral("%1 %2 %3: %4 ms, decoded %5, mean %6, max %7")
                                 .arg(container, codec, encoder)
                                 .arg(writeMs)
                                 .arg(rb.pixFmt)
                                 .arg(diff.mean, 0, 'f', 2)
                                 .arg(diff.max);
        if (exact)
            QVERIFY2(diff.max == 0, qPrintable(QStringLiteral("lossless: max %1").arg(diff.max)));
        else
            QVERIFY2(diff.mean <= 6, qPrintable(QStringLiteral("mean %1").arg(diff.mean)));

        if (f != PostSettings::Fields::Progressive) {
            const bool top = f == PostSettings::Fields::TopFirst;
            const AVFieldOrder fo = rb.fieldOrder;
            const bool containerFlag = top ? (fo == AV_FIELD_TT || fo == AV_FIELD_TB) : (fo == AV_FIELD_BB || fo == AV_FIELD_BT);
            const bool frameFlag = rb.frameInterlaced && rb.frameTopFirst == top;
            qInfo() << "field order" << int(fo) << "frame interlaced" << rb.frameInterlaced << "tff" << rb.frameTopFirst;
            QVERIFY2(containerFlag || frameFlag, "the field order is flagged");
        }
    }

    void images_data()
    {
        QTest::addColumn<int>("kind");
        QTest::addColumn<int>("alpha");
        QTest::addRow("png rgb") << int(PostSettings::Kind::Png) << int(Alpha::None);
        QTest::addRow("png straight") << int(PostSettings::Kind::Png) << int(Alpha::Straight);
        QTest::addRow("png premul") << int(PostSettings::Kind::Png) << int(Alpha::Premultiplied);
        QTest::addRow("jpg") << int(PostSettings::Kind::Jpg) << int(Alpha::None);
        QTest::addRow("tga rgb") << int(PostSettings::Kind::Tga) << int(Alpha::None);
        QTest::addRow("tga straight") << int(PostSettings::Kind::Tga) << int(Alpha::Straight);
    }

    void images()
    {
        QFETCH(int, kind);
        QFETCH(int, alpha);
        const auto mode = Alpha(alpha);
        PostSettings s;
        s.kind = PostSettings::Kind(kind);
        s.alpha = mode != Alpha::None;
        s.premultiplied = mode == Alpha::Premultiplied;
        s.quality = 95;
        s.size = QSize(W, H);
        s.firstFrame = 10;
        const QString ext = PostWriter::extension(s);
        s.path = m_dir.filePath(QStringLiteral("seq/%1_%2/shot").arg(ext).arg(alpha));
        const int count = 14;
        {
            PostWriter w;
            QString e;
            QVERIFY2(w.open(s, &e), qPrintable(e));
            QCOMPARE(w.path(), QStringLiteral("%1_00010.%2").arg(s.path, ext));
            for (int i = 0; i < count; ++i)
                QVERIFY2(w.write(m_frames[i], &e), qPrintable(e));
            QVERIFY2(w.close(&e), qPrintable(e));
        }
        QStringList want;
        for (int i = 0; i < count; ++i)
            want << QStringLiteral("shot_%1.%2").arg(10 + i, 5, 10, QLatin1Char('0')).arg(ext);
        QCOMPARE(QDir(QFileInfo(s.path).path()).entryList(QDir::Files, QDir::Name), want);

        const QString file = QStringLiteral("%1_%2.%3").arg(s.path).arg(10 + PROBE, 5, 10, QLatin1Char('0')).arg(ext);
        const ReadBack rb = readBack(file, 0);
        QVERIFY2(rb.error.isEmpty(), qPrintable(rb.error));
        QCOMPARE(rb.width, W);
        QCOMPARE(rb.height, H);
        const Diff diff = compare(rb.probe, expected(m_frames[PROBE], mode), mode);
        qInfo().noquote() << ext << rb.pixFmt << "mean" << diff.mean << "max" << diff.max;
        if (s.kind == PostSettings::Kind::Jpg)
            QVERIFY2(diff.mean <= 6, qPrintable(QStringLiteral("mean %1").arg(diff.mean)));
        else
            QVERIFY2(diff.max == 0, qPrintable(QStringLiteral("max %1").arg(diff.max)));
        if (mode != Alpha::None)
            QVERIFY(rb.pixFmt == QLatin1String("rgba") || rb.pixFmt == QLatin1String("bgra"));
    }

    // PR§5.3: errors are sticky, close() is idempotent, a destroyed writer leaves a playable clip.
    void robustness()
    {
        PostWriter w;
        QString e;
        QVERIFY(w.close(&e));
        QVERIFY(!w.write(m_frames[0], &e));

        PostSettings bad = clip(QStringLiteral("mov"), QStringLiteral("nosuchcodec"), QString(), Alpha::None);
        QVERIFY(!w.open(bad, &e));
        QVERIFY2(e.contains(QLatin1String("nosuchcodec")), qPrintable(e));
        bad.container = QStringLiteral("flv");
        QVERIFY(!w.open(bad, &e));
        QVERIFY(e.contains(QLatin1String("flv")));
        if (const PostCodec *h = postCaps().codec("h264")) {
            PostSettings a = clip(QStringLiteral("mp4"), h->id, QString(), Alpha::Straight);
            QVERIFY(!w.open(a, &e));
            QVERIFY2(e.contains(QLatin1String("alpha")), qPrintable(e));
        }
        PostSettings jpgAlpha;
        jpgAlpha.kind = PostSettings::Kind::Jpg;
        jpgAlpha.alpha = true;
        jpgAlpha.size = QSize(W, H);
        jpgAlpha.path = m_dir.filePath(QStringLiteral("jpgalpha"));
        QVERIFY(!w.open(jpgAlpha, &e));

        // Wrong frame size: an error, sticky for later writes.
        const PostCodec *c = postCaps().codec("ffv1");
        if (!c)
            c = &postCaps().codecs.first();
        QString container;
        for (const PostContainer &k : postCaps().containers)
            if (k.codecs.contains(c->id) && container.isEmpty())
                container = k.id;
        const PostSettings s = clip(container, c->id, QString(), Alpha::None);
        QVERIFY2(w.open(s, &e), qPrintable(e));
        QVERIFY(w.write(m_frames[0], &e));
        QVERIFY(!w.write(m_frames[0].scaled(W / 2, H / 2), &e));
        const QString first = e;
        QVERIFY(first.contains(QLatin1String("160")));
        QVERIFY(!w.write(m_frames[1], &e));
        QCOMPARE(e, first);
        QVERIFY(!w.close(&e)); // reports the error, but the file is finished
        QVERIFY(w.close(&e));
        QCOMPARE(readBack(s.path, 0).frames, 1);

        // Re-open after an error works; a writer destroyed while open finalizes the clip.
        const PostSettings s2 = clip(container, c->id, QString(), Alpha::None);
        {
            PostWriter w2;
            QVERIFY2(w2.open(s2, &e), qPrintable(e));
            for (int i = 0; i < 5; ++i)
                QVERIFY(w2.write(m_frames[i], &e));
        }
        const ReadBack rb = readBack(s2.path, 0);
        QVERIFY2(rb.error.isEmpty(), qPrintable(rb.error));
        QCOMPARE(rb.frames, 5);
    }
#endif

    void cleanupTestCase()
    {
        if (m_timer.isValid())
            qInfo() << "total" << m_timer.elapsed() << "ms";
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstPostWriter t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_post_writer.moc"
