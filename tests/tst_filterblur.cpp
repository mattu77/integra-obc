// The classic FilterBlur shader plugin as measured (specs/plugins/b4g.md PB4G§2.1): frames of
// classic (V3) scenes drawn at 640 × 360 against the law of PB4G§2.1.2 evaluated here on the CPU
// — the container's image texture read at st + (i, j) · Range / 10000 with the texture's own
// wrap and filter modes, the three tap patterns with their weights, straight rgba averaged
// (alpha included), the lit / material colour multiplying the result — then what stays
// unchanged (no image texture, classic text, Range 0, V4), descendants and the
// nearest-active-shader rule, the commands and the stored form with its byte-exact round trip.
// Uses only OBC's own data (generated textures, the expectations are the law's); the render
// checks skip when no QRhi backend can be created.
#include "ShaderFilterTestUtil.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QTemporaryDir>

using namespace obc;
using namespace obc::filtertest;

namespace {

struct Diff {
    int max = 0; // largest channel difference against the rounded law, levels
    int compared = 0, skipped = 0;
    QString where;
};

QString dejaVuPath()
{
    const QByteArray env = qgetenv("OBC_DEJAVU_SANS");
    QStringList candidates;
    if (!env.isEmpty())
        candidates << QString::fromLocal8Bit(env);
    candidates << QStringLiteral("/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf") << QStringLiteral("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf")
               << QStringLiteral("/usr/share/fonts/TTF/DejaVuSans.ttf") << QStringLiteral("/usr/share/fonts/dejavu/DejaVuSans.ttf");
    for (const QString &c : candidates)
        if (QFile::exists(c))
            return c;
    return {};
}

void grab(const QImage &image, const QString &name)
{
    const QString dir = qEnvironmentVariable("OBC_FILTER_GRAB_DIR");
    if (dir.isEmpty())
        return;
    QImage out(image.size(), QImage::Format_RGB888);
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = image.pixel(x, y);
            const int bg = ((x / 16 + y / 16) & 1) ? 70 : 40, a = qAlpha(p);
            out.setPixel(x, y, qRgb(qRed(p) + bg * (255 - a) / 255, qGreen(p) + bg * (255 - a) / 255, qBlue(p) + bg * (255 - a) / 255));
        }
    QDir().mkpath(dir);
    out.save(dir + u'/' + name + QStringLiteral(".png"));
}

int worstDifference(const QImage &a, const QImage &b)
{
    int worst = 0;
    for (int y = 0; y < a.height(); ++y) {
        const uchar *p = a.constScanLine(y), *q = b.constScanLine(y);
        for (int i = 0; i < 4 * a.width(); ++i)
            worst = std::max(worst, std::abs(p[i] - q[i]));
    }
    return worst;
}

} // namespace

class TstFilterBlur : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;
    int m_worst = 0;

    Drawn drawn(Session &s, const QString &scene) { return drawScene(*m_renderer, s, scene); }
    Frame frame(Session &s, const QString &scene) { return drawScene(*m_renderer, s, scene).frame; }

    // The frame against colour · Σ w · texture(st + taps) at every pixel of the textured item
    // (`colour`: the colour without texture, straight rgba). Pixels with a nearest lookup on a
    // texel border are skipped and counted.
    Diff compare(const Drawn &d, int quality, double range, const Rgba &colour = {1, 1, 1, 1}, const QImage *coverage = nullptr)
    {
        Diff out;
        const render::DrawItem *item = texturedItem(d.scene);
        if (!item)
            return out;
        const TexelMap map = texelMap(*item, d.scene.camera);
        const Lookup tex = lookupOf(*item);
        const QImage &image = d.frame.image;
        for (int y = 0; y < image.height(); ++y) {
            const uchar *row = image.constScanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                if (coverage && qAlpha(coverage->pixel(x, y)) != 255)
                    continue; // outside the geometry or on its edge
                const auto st = map.st(x, y);
                bool border = false;
                const Rgba b = blurred(tex, quality, range, st[0], st[1], &border);
                if (border) {
                    ++out.skipped;
                    continue;
                }
                const double a = colour[3] * b[3];
                const double want[4] = {std::clamp(colour[0] * b[0], 0.0, 1.0) * a * 255, std::clamp(colour[1] * b[1], 0.0, 1.0) * a * 255,
                                        std::clamp(colour[2] * b[2], 0.0, 1.0) * a * 255, a * 255};
                for (int ch = 0; ch < 4; ++ch) {
                    const int levels = int(std::ceil(std::abs(row[4 * x + ch] - want[ch]) - 0.5 - 1e-6));
                    if (levels > out.max) {
                        out.max = levels;
                        out.where = QStringLiteral("(%1, %2) channel %3: %4, law %5").arg(x).arg(y).arg(ch).arg(row[4 * x + ch]).arg(want[ch], 0, 'f', 2);
                    }
                }
                ++out.compared;
            }
        }
        m_worst = std::max(m_worst, out.max);
        return out;
    }
    // The scene of PB4G§2.1.1: the generated 64 × 48 image on a rectangle larger than the frame
    // (one tile 100 × 75 units = 1792 × 1008 px, one texel = 28 × 21 px), the wrap corner of the
    // tiles at the frame centre: half a tile either way (TEXTURE*POSITION 5 48.75).
    QString corner(Session &s, QString *c, const char *quality = "PIXEL", bool alpha = false)
    {
        const QString sc = s.newScene();
        const QString image = s.addImage(alpha ? QStringLiteral("ix_rgba") : QStringLiteral("ix_rgb"), testImage(alpha));
        *c = texturedRect(s, sc, QStringLiteral("full"), image, 20.6048, 15.4536, quality);
        s.run(*c + QStringLiteral("*TEXTURE*POSITION SET 5 48.75 0"));
        return sc;
    }
    // The whole image on a rectangle inside the frame (448 × 336 px).
    QString small(Session &s, QString *c, const QImage &picture, const char *quality = "PIXEL")
    {
        const QString sc = s.newScene();
        const QString image = s.addImage(QStringLiteral("picture"), picture);
        *c = texturedRect(s, sc, QStringLiteral("full"), image, 5.1512, 3.8634, quality);
        return sc;
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frame checks skipped", qPrintable(e));
        else
            qInfo("renderer: %s / %s", qPrintable(m_renderer->backendName()), qPrintable(m_renderer->deviceName()));
    }

    // PB4G§2.1.2: the kernels.
    void kernels()
    {
        const QList<Tap> low = blurTaps(0), normal = blurTaps(1), high = blurTaps(2);
        QCOMPARE(low.size(), 4);
        QCOMPARE(normal.size(), 8);
        QCOMPARE(high.size(), 25);
        for (const QList<Tap> &k : {low, normal, high}) {
            double sum = 0;
            for (const Tap &t : k)
                sum += t.weight;
            QVERIFY(std::abs(sum - 1) < 1e-12);
        }
        for (const Tap &t : low)
            QVERIFY(std::abs(t.i) == 1 && std::abs(t.j) == 1); // the diagonals, no centre
        for (const Tap &t : normal)
            QVERIFY(t.i != 0 || t.j != 0); // the ring, no centre
        QCOMPARE(high[12].weight, 41 / 273.0);
        QCOMPARE(high[0].weight, 1 / 273.0);
        QCOMPARE(high[7].weight, 26 / 273.0);
        QCOMPARE(high[6].weight, 16 / 273.0);
        QCOMPARE(high[2].weight, 7 / 273.0);
        QCOMPARE(high[1].weight, 4 / 273.0);
    }

    // PB4G§2.1.2: the three qualities at several ranges on the unfiltered image: every frame
    // pixel is the weighted sum of the texels its taps land in, within 1 level.
    void law_data()
    {
        QTest::addColumn<int>("quality");
        QTest::addColumn<double>("range");
        for (int q = 0; q < 3; ++q)
            for (double r : {100.0, 50.0, 37.5, 25.0, 10.0})
                QTest::newRow(qPrintable(QStringLiteral("quality %1 range %2").arg(q).arg(r))) << q << r;
    }
    void law()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(int, quality);
        QFETCH(double, range);
        Session s;
        QString c;
        const QString sc = corner(s, &c);
        setBlur(s, c, quality, range);
        const Drawn d = drawn(s, sc);
        QVERIFY(d.frame.ok);
        QVERIFY2(d.frame.approximations.isEmpty(), qPrintable(d.frame.approximations.join(u'\n')));
        const Diff diff = compare(d, quality, range);
        QVERIFY2(diff.compared > 100000, qPrintable(QStringLiteral("%1 compared, %2 skipped").arg(diff.compared).arg(diff.skipped)));
        QVERIFY2(diff.max <= 1, qPrintable(diff.where));
        if (range == 100)
            grab(d.frame.image, QStringLiteral("blur_%1_range100").arg(QLatin1String(quality == 0 ? "low" : quality == 1 ? "normal" : "high")));
    }

    // The facts of PB4G§2.1.2 on the corner scene: the four flat quadrants around the frame
    // centre, Low splits a step edge into two half steps at ± d (17.92 px across, 10.08 px down
    // at Range 100 on the 1792 × 1008 px tile) with no centre tap, High reaches twice as far.
    void staircase()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        QString c;
        const QString sc = corner(s, &c);
        const Frame base = frame(s, sc);
        QVERIFY(base.ok);
        grab(base.image, QStringLiteral("blur_none"));
        // The quadrants (PB4G§2.1.1): 252 235 27 | 0 0 255 over 252 0 189 | 255 0 0.
        QCOMPARE(base.image.pixel(300, 170), qRgba(252, 235, 27, 255));
        QCOMPARE(base.image.pixel(340, 170), qRgba(0, 0, 255, 255));
        QCOMPARE(base.image.pixel(300, 190), qRgba(252, 0, 189, 255));
        QCOMPARE(base.image.pixel(340, 190), qRgba(255, 0, 0, 255));
        // Where the red channel of a row changes, left to right.
        auto steps = [](const QImage &i, int y, int x0, int x1) {
            QList<int> at;
            for (int x = x0; x < x1; ++x)
                if (std::abs(qRed(i.pixel(x, y)) - qRed(i.pixel(x + 1, y))) > 20)
                    at << x + 1;
            return at;
        };
        QCOMPARE(steps(base.image, 100, 280, 360), QList<int>{320});
        setBlur(s, c, 0, 100);
        Frame f = frame(s, sc);
        // Low: 252 | 126 | 0 with the steps 17.92 px either side of the edge (pixel centres x + 0.5).
        QCOMPARE(steps(f.image, 100, 280, 360), (QList<int>{302, 338}));
        QCOMPARE(qRed(f.image.pixel(320, 100)), 126);
        QVERIFY(qRed(f.image.pixel(300, 100)) >= 248); // 252 and its neighbour column 248
        QVERIFY(qRed(f.image.pixel(340, 100)) <= 2);   // 0 and its neighbour column 4
        setBlur(s, c, 0, 50);
        f = frame(s, sc);
        QCOMPARE(steps(f.image, 100, 280, 360), (QList<int>{311, 329})); // ± 8.96 px
        setBlur(s, c, 1, 100);
        f = frame(s, sc);
        // Normal: the ring has three columns of taps (3/8, 2/8, 3/8): steps at −d, 0, +d.
        QCOMPARE(steps(f.image, 100, 280, 360), (QList<int>{302, 320, 338}));
        QVERIFY(std::abs(qRed(f.image.pixel(310, 100)) - 252 * 5 / 8.0) <= 3);
        QVERIFY(std::abs(qRed(f.image.pixel(330, 100)) - 252 * 3 / 8.0) <= 3);
        setBlur(s, c, 2, 100);
        f = frame(s, sc);
        // High: five columns, the outermost 2d = 35.84 px away.
        QCOMPARE(steps(f.image, 100, 270, 370), (QList<int>{302, 320, 338}));
        QVERIFY(qRed(f.image.pixel(283, 100)) >= 248);
        // The outer column weighs 17 / 273: its step at 320 − 35.84 px.
        QVERIFY(std::abs(qRed(f.image.pixel(283, 100)) - qRed(f.image.pixel(290, 100)) - 252 * 17 / 273.0) <= 1.5);
        // The vertical step (green 235 | 0 at y = 180) moves by 10.08 px: the same d on the v axis.
        setBlur(s, c, 0, 100);
        f = frame(s, sc);
        QList<int> rows;
        for (int y = 150; y < 210; ++y)
            if (std::abs(qGreen(f.image.pixel(250, y)) - qGreen(f.image.pixel(250, y + 1))) > 20)
                rows << y + 1;
        QCOMPARE(rows, (QList<int>{170, 190}));
    }

    // PB4G§2.1.2 "Texture space": the offset is a fraction of the image, not a number of texels
    // or pixels: the law holds for another image size, another drawn size and a scaled texture.
    void textureSpace()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QImage wide(32, 16, QImage::Format_RGBA8888);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 32; ++x)
                wide.setPixelColor(x, y, QColor((x * 37 + y * 11) % 256, (x * 5 + y * 91) % 256, (x * 73 + y * 29) % 256));
        for (int which = 0; which < 4; ++which) {
            Session s;
            QString c;
            const QString sc = which == 0 ? small(s, &c, wide) : which == 1 ? small(s, &c, testImage()) : corner(s, &c);
            if (which == 2)
                s.run(c + QStringLiteral("*TEXTURE*SCALING SET 2 2 1")); // twice the 100 × 75 tile
            if (which == 3)
                s.run(c + QStringLiteral("*TEXTURE*SCALING SET 0.5 0.5 1"));
            const Frame base = frame(s, sc);
            for (int q : {0, 2}) {
                setBlur(s, c, q, 100);
                const Drawn d = drawn(s, sc);
                const Diff diff = compare(d, q, 100, {1, 1, 1, 1}, &base.image);
                QVERIFY2(diff.compared > 50000 && diff.max <= 1, qPrintable(QStringLiteral("scene %1 quality %2: %3 (%4 compared)").arg(which).arg(q).arg(diff.where).arg(diff.compared)));
            }
        }
    }

    // PB4G§2.1.2 "Texture filter": each tap is an ordinary filtered lookup.
    void filters()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        for (const char *quality : {"LINEAR", "MIPMAP"}) {
            Session s;
            QString c;
            const QString sc = corner(s, &c, quality);
            for (int q : {0, 1, 2}) {
                setBlur(s, c, q, 100);
                const Drawn d = drawn(s, sc);
                // The card's bilinear weights have 8 fractional bits: one more level across the
                // full-range steps of the wrap corner.
                const Diff diff = compare(d, q, 100);
                QVERIFY2(diff.compared > 200000 && diff.max <= 2, qPrintable(QStringLiteral("%1 quality %2: %3").arg(QLatin1String(quality)).arg(q).arg(diff.where)));
            }
        }
    }

    // PB4G§2.1.2 "Edges": the taps follow the texture's wrap mode — REPEAT bleeds the opposite
    // border in, CLAMP repeats the border texel —; the geometry's edge is not blurred.
    void wrap()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        // Left column black, right column white, grey between: the border shows the bleed.
        QImage ramp(16, 8, QImage::Format_RGBA8888);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 16; ++x)
                ramp.setPixelColor(x, y, QColor(x * 17, 255 - x * 17, 40 + 20 * y));
        for (const char *mode : {"REPEAT", "CLAMP"}) {
            Session s;
            QString c;
            const QString sc = small(s, &c, ramp);
            s.run(c + QStringLiteral("*TEXTURE*WRAP SET ") + QLatin1String(mode));
            const Drawn base = drawn(s, sc);
            QVERIFY(base.frame.ok);
            const render::DrawItem *item = texturedItem(base.scene);
            QVERIFY(item);
            QCOMPARE(item->texture->clampU, QLatin1String(mode) == QLatin1String("CLAMP"));
            // The rectangle's left border in the frame.
            int left = 0;
            while (left < W && qAlpha(base.frame.image.pixel(left, 180)) == 0)
                ++left;
            QVERIFY(left > 50 && left < 150);
            QCOMPARE(qRed(base.frame.image.pixel(left + 2, 180)), 0);
            for (int q : {0, 2}) {
                setBlur(s, c, q, 100);
                const Drawn d = drawn(s, sc);
                const Diff diff = compare(d, q, 100, {1, 1, 1, 1}, &base.frame.image);
                QVERIFY2(diff.compared > 50000 && diff.max <= 1, qPrintable(QStringLiteral("%1 quality %2: %3").arg(QLatin1String(mode)).arg(q).arg(diff.where)));
                // The coverage is the same in every frame: nothing drawn outside, the edge unblurred.
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x)
                        QCOMPARE(qAlpha(d.frame.image.pixel(x, y)), qAlpha(base.frame.image.pixel(x, y)));
                // At the left border the white right column bleeds in under REPEAT only.
                const int red = qRed(d.frame.image.pixel(left + 2, 180));
                if (QLatin1String(mode) == QLatin1String("REPEAT"))
                    QVERIFY2(red > (q == 0 ? 100 : 60), qPrintable(QString::number(red)));
                else
                    QVERIFY2(red == 0, qPrintable(QString::number(red)));
            }
            s.run(c + QStringLiteral("*SHADER*ACTIVE SET 0"));
        }
    }

    // PB4G§2.1.2 "Alpha": the texture's alpha is blurred with the same kernel; colour and alpha
    // are averaged separately on straight values (transparent texels' colours count fully).
    void alpha()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        {
            Session s;
            QString c;
            const QString sc = corner(s, &c, "PIXEL", true);
            for (int q : {0, 1, 2}) {
                setBlur(s, c, q, 100);
                const Drawn d = drawn(s, sc);
                const Diff diff = compare(d, q, 100);
                QVERIFY2(diff.compared > 100000 && diff.max <= 1, qPrintable(QStringLiteral("quality %1: %2").arg(q).arg(diff.where)));
            }
        }
        // The measured sample: 252 10 193 α 252 beside 255 0 0 α 0, half of the Low taps on each
        // side: straight 253 4 96 with α 126 → the frame 125 2 47 126 (a premultiplied average
        // would give blue 96).
        QImage two(2, 1, QImage::Format_RGBA8888);
        two.setPixelColor(0, 0, QColor(252, 10, 193, 252));
        two.setPixelColor(1, 0, QColor(255, 0, 0, 0));
        Session s;
        QString c;
        const QString sc = small(s, &c, two);
        setBlur(s, c, 0, 100);
        const Drawn d = drawn(s, sc);
        const render::DrawItem *item = texturedItem(d.scene);
        QVERIFY(item);
        const TexelMap map = texelMap(*item, d.scene.camera);
        int found = 0;
        for (int x = 100; x < 540; ++x) {
            const double u = map.st(x, 180)[0];
            if (std::abs(u - 0.5) > 0.008)
                continue; // the taps at ± 0.01 straddle the texel border at u = 0.5
            const QRgb p = d.frame.image.pixel(x, 180);
            QVERIFY2(std::abs(qRed(p) - 125) <= 1 && std::abs(qGreen(p) - 2) <= 1 && std::abs(qBlue(p) - 47) <= 1 && qAlpha(p) == 126,
                     qPrintable(QStringLiteral("x %1: %2 %3 %4 %5").arg(x).arg(qRed(p)).arg(qGreen(p)).arg(qBlue(p)).arg(qAlpha(p))));
            ++found;
        }
        QVERIFY(found >= 4);
    }

    // PB4G§2.1.2 "Material": the colour multiplies the blurred sample; the alpha is the blurred
    // texture alpha × the material alpha.
    void material()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        QString c;
        const QString sc = corner(s, &c, "PIXEL", true);
        unlitMaterial(s, c, 1, 0.5, 0.25);
        s.run(c + QStringLiteral("*MATERIAL*ALPHA SET 50"));
        for (int q : {0, 2}) {
            setBlur(s, c, q, 100);
            const Drawn d = drawn(s, sc);
            const Diff diff = compare(d, q, 100, {1, 0.5, 0.25, 0.5});
            QVERIFY2(diff.compared > 100000 && diff.max <= 1, qPrintable(QStringLiteral("quality %1: %2").arg(q).arg(diff.where)));
        }
        // A lit material: the lit colour of the flat rectangle is one value (read from the frame
        // of the same rectangle without its image).
        Session lit, plain;
        QString cl;
        const QString sl = corner(lit, &cl);
        const QString sp = plain.newScene();
        const QString cp = plain.rect(sp, QStringLiteral("full"), 100, 100);
        plain.run(cp + QStringLiteral("*TRANSFORMATION*SCALING SET 20.6048 15.4536 1"));
        lit.run(cl + QStringLiteral("*MATERIAL CREATE"));
        plain.run(cp + QStringLiteral("*MATERIAL CREATE"));
        const Frame k = frame(plain, sp);
        QVERIFY(k.ok);
        const QRgb mid = k.image.pixel(320, 180);
        QVERIFY2(qRed(mid) > 60 && qRed(mid) < 250, qPrintable(QString::number(mid, 16)));
        QCOMPARE(k.image.pixel(100, 60), mid);
        setBlur(lit, cl, 1, 100);
        const Drawn d = drawn(lit, sl);
        const Diff diff = compare(d, 1, 100, {qRed(mid) / 255.0, qGreen(mid) / 255.0, qBlue(mid) / 255.0, 1});
        QVERIFY2(diff.compared > 100000 && diff.max <= 1, qPrintable(diff.where));
    }

    // PB4G§2.1.2: nothing happens without an image texture, on a classic text and at Range 0.
    void identity()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        // Untextured geometry under a group with the shader.
        {
            Session s;
            const QString sc = s.newScene();
            const QString g = s.container(sc, QStringLiteral("g"));
            for (int i = 0; i < 6; ++i) {
                const QString k = s.rect(sc, QStringLiteral("p%1").arg(i), 70, 70, -250 + 100 * i, 10 * i - 20, 0, g);
                unlitMaterial(s, k, i / 5.0, 1 - i / 5.0, 0.3 + 0.1 * i);
                s.run(QStringLiteral("%1*TRANSFORMATION*ROTATION SET 0 0 %2").arg(k).arg(7 * i));
            }
            const Frame base = frame(s, sc);
            for (int q : {0, 2}) {
                setBlur(s, g, q, 100);
                const Frame f = frame(s, sc);
                QVERIFY(f.ok && f.approximations.isEmpty());
                QVERIFY2(f.image == base.image, qPrintable(QStringLiteral("quality %1: %2 levels").arg(q).arg(worstDifference(f.image, base.image))));
            }
        }
        // Range 0 on a textured rectangle.
        {
            Session s;
            QString c;
            const QString sc = corner(s, &c, "LINEAR");
            const Frame base = frame(s, sc);
            for (int q : {0, 1, 2}) {
                setBlur(s, c, q, 0);
                const Frame f = frame(s, sc);
                QVERIFY2(f.image == base.image, qPrintable(QStringLiteral("quality %1: %2 levels").arg(q).arg(worstDifference(f.image, base.image))));
            }
        }
        // A classic text.
        const QString ttf = dejaVuPath();
        if (ttf.isEmpty())
            QSKIP("DejaVuSans.ttf not found (set OBC_DEJAVU_SANS): the classic text is not checked");
        Session s;
        const QString imported = s.run(QStringLiteral("FONT IMPORT \"/f\" fb_dv \"%1\"").arg(ttf));
        QVERIFY2(!imported.startsWith(QLatin1String("ERROR")), qPrintable(imported));
        const auto font = s.store->idOf(QStringLiteral("/f/fb_dv"));
        QVERIFY(font);
        const QString sc = s.newScene();
        const QString t = s.container(sc, QStringLiteral("t"));
        s.run(t + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        s.run(t + QStringLiteral("*GEOM*FONT SET ") + font->toEngineString(true));
        s.run(t + QStringLiteral("*GEOM*TEXT SET HHHH"));
        s.run(t + QStringLiteral("*TRANSFORMATION*POSITION SET -150 -30 0"));
        s.run(t + QStringLiteral("*TRANSFORMATION*SCALING SET 3 3 1"));
        const Frame base = frame(s, sc);
        int drawnPixels = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                drawnPixels += qAlpha(base.image.pixel(x, y)) > 0;
        QVERIFY(drawnPixels > 500);
        for (int q : {0, 2}) {
            setBlur(s, t, q, 100);
            const Frame f = frame(s, sc);
            QVERIFY(f.ok && f.approximations.isEmpty());
            QVERIFY2(f.image == base.image, qPrintable(QStringLiteral("text, quality %1: %2 levels").arg(q).arg(worstDifference(f.image, base.image))));
        }
    }

    // PB4G§2.1.2 "Children": the shader on a group without geometry blurs the textured child as
    // a shader on the child itself; a child's own active shader (of another class) replaces it;
    // an inactive one inherits.
    void hierarchy()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session own;
        QString c0;
        const QString s0 = corner(own, &c0);
        setBlur(own, c0, 1, 100);
        const Frame direct = frame(own, s0);
        own.run(c0 + QStringLiteral("*SHADER*ACTIVE SET 0"));
        const Frame unblurred = frame(own, s0);
        QVERIFY(direct.ok && unblurred.ok && worstDifference(direct.image, unblurred.image) > 50);

        Session s;
        const QString sc = s.newScene();
        const QString g = s.container(sc, QStringLiteral("g"));
        const QString image = s.addImage(QStringLiteral("ix_rgb"), testImage());
        const QString c = texturedRect(s, sc, QStringLiteral("full"), image, 20.6048, 15.4536, "PIXEL", g);
        s.run(c + QStringLiteral("*TEXTURE*POSITION SET 5 48.75 0"));
        QVERIFY(frame(s, sc).image == unblurred.image);
        setBlur(s, g, 1, 100);
        Frame f = frame(s, sc);
        QVERIFY2(f.image == direct.image, qPrintable(QString::number(worstDifference(f.image, direct.image))));
        // The child's own FilterColorBalance (Brightness 50): unblurred × 0.5.
        setBalance(s, c, {50, 100, 100, 0, 0});
        f = frame(s, sc);
        QVERIFY(f.approximations.isEmpty());
        int worst = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const QRgb p = f.image.pixel(x, y), u = unblurred.image.pixel(x, y);
                worst = std::max({worst, int(std::ceil(std::abs(qRed(p) - qRed(u) * 0.5) - 0.5)), int(std::ceil(std::abs(qGreen(p) - qGreen(u) * 0.5) - 0.5)),
                                  int(std::ceil(std::abs(qBlue(p) - qBlue(u) * 0.5) - 0.5))});
            }
        QVERIFY2(worst <= 1, qPrintable(QString::number(worst)));
        // That shader inactive: blurred again.
        s.run(c + QStringLiteral("*SHADER*ACTIVE SET 0"));
        f = frame(s, sc);
        QVERIFY(f.image == direct.image);
        // The group's shader inactive too: unblurred.
        s.run(g + QStringLiteral("*SHADER*ACTIVE SET 0"));
        QVERIFY(frame(s, sc).image == unblurred.image);
    }

    // PB4G§2.1.3: the commands.
    void commands()
    {
        Session s;
        const QString sc = s.newScene();
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        const QString S = c + QStringLiteral("*SHADER");
        QCOMPARE(s.run(S + QStringLiteral(" SET BUILT_IN*SHADER*FilterBlur")), QString());
        QCOMPARE(s.run(S + QStringLiteral(" GET")), S + QStringLiteral("*FilterBlur"));
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE GET")), QStringLiteral("1"));
        QCOMPARE(s.run(S + QStringLiteral("*DATA GET_WITH_ESCAPED_CHARS")).trimmed(), QStringLiteral("{ 0 1 1 1 }  { 25.000000 1 1 1 }  { {} 1}"));
        struct SetGet { const char *name, *set, *get; };
        const SetGet table[] = {
            {"Range", "-1", "0"},   {"Range", "101", "100"}, {"Range", "2.5", "2.5"}, {"Range", "1e1", "10"}, {"Range", "12,5", "12"}, {"Range", "", "25"},
            {"Quality", "1", "1"},  {"Quality", "2", "2"},   {"Quality", "3", "2"},   {"Quality", "-1", "0"}, {"Quality", "1.5", "1"}, {"Quality", "", "0"},
        };
        for (const SetGet &t : table) {
            const QString p = S + u'*' + QLatin1String(t.name);
            QVERIFY2(s.run(p + QStringLiteral(" SET ") + QLatin1String(t.set)).isEmpty(), t.name);
            QVERIFY2(s.run(p + QStringLiteral(" GET")) == QLatin1String(t.get),
                     qPrintable(QStringLiteral("%1 SET %2 → %3").arg(QLatin1String(t.name), QLatin1String(t.set), s.run(p + QStringLiteral(" GET")))));
        }
        for (const char *bad : {"Range SET abc", "Quality SET abc", "Quality SET Low"}) {
            const QString name = QString::fromLatin1(bad).section(u' ', 0, 0);
            const QString before = s.run(S + u'*' + name + QStringLiteral(" GET"));
            QCOMPARE(s.run(S + u'*' + QLatin1String(bad)), QStringLiteral("ERROR <%1*%2 > : internal error").arg(S, QLatin1String(bad)));
            QCOMPARE(s.run(S + u'*' + name + QStringLiteral(" GET")), before);
        }
        s.run(S + QStringLiteral("*Range SET 37.5"));
        QCOMPARE(s.run(S + QStringLiteral("*DATA*Range GET")), QStringLiteral("37.5"));
        QCOMPARE(s.run(S + QStringLiteral("*FilterBlur*Range GET")), QStringLiteral("37.5"));
        for (const char *name : {"uOffset", "uTextureColor", "info", "Nope"})
            QCOMPARE(s.run(S + u'*' + QLatin1String(name) + QStringLiteral(" GET")), QStringLiteral("ERROR <%1*%2 GET > : invalid command GET").arg(S, QLatin1String(name)));
        const QString d = s.run(QStringLiteral("BUILT_IN*SHADER*FilterBlur*PARAMETER GET_WITH_ESCAPED_CHARS"));
        QVERIFY2(d.contains(QLatin1String("\"Quality\" \"Quality\" RADIO")) && d.contains(QLatin1String("\"Range\" \"Range\" FLOAT 25.000000 0.000000 100.000000")), qPrintable(d));
        QVERIFY(!d.contains(QLatin1String("uOffset")));
    }

    // PB4G§2.1.4: the stored block and its byte-exact round trip.
    void storedForm()
    {
        using namespace native::el;
        using softmask::containerNamed;
        using softmask::dataOf;
        Session s;
        const QString sc = s.newScene();
        const QString g = s.container(sc, QStringLiteral("g"));
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900, 0, 0, 0, g);
        setBlur(s, c, 2, 37.5);
        setBlur(s, g, 1, 100);
        const auto item = s.save(sc, QStringLiteral("stored"));
        QVERIFY(item);
        const codec::Element root = dataOf(*item);
        const codec::Element *k = containerNamed(&root, QStringLiteral("full"));
        QVERIFY(k);
        const int flag = k->childIndex(0x0336);
        QVERIFY(flag >= 0);
        QCOMPARE(k->children[size_t(flag)].payload(), QByteArray(1, '\1'));
        QCOMPARE(k->childIndex(0x0335), flag + 1);
        const codec::Element *inst = kid(kid(k, 0x0335), 0x0A80);
        QVERIFY(inst);
        QCOMPARE(getString(kid(inst, 0x0623)), QStringLiteral("FilterBlur"));
        QCOMPARE(kid(inst, 0x0621)->payload(), QByteArray(1, '\1'));
        const codec::Element *block = kid(inst, 0x0624);
        QVERIFY(block);
        struct P { const char *name; quint32 kind; quint16 value; const char *hex; };
        const P order[] = {{"Quality", 5, 0x062D, "02000000"}, {"Range", 1, 0x062A, "00001642"}, {"uOffset", 18, 0, ""}, {"uTextureColor", 21, 0, ""}, {"info", 10, 0, ""}};
        size_t i = 0;
        for (const P &p : order) {
            QVERIFY2(i + 1 < block->children.size(), p.name);
            QCOMPARE(block->children[i].id, quint16(0x062E));
            QCOMPARE(getString(&block->children[i]), QLatin1String(p.name));
            QCOMPARE(block->children[i + 1].id, quint16(0x0631));
            QCOMPARE(getU32(&block->children[i + 1]), p.kind);
            i += 2;
            if (p.value) {
                QVERIFY2(i < block->children.size() && block->children[i].id == p.value, p.name);
                QCOMPARE(block->children[i].payload(), QByteArray::fromHex(p.hex));
                ++i;
            }
        }
        QCOMPARE(i, block->children.size());
        const QString l = s.load(*item);
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        QCOMPARE(s.run(s.named(l, QStringLiteral("full")) + QStringLiteral("*SHADER*Range GET")), QStringLiteral("37.5"));
        QCOMPARE(s.run(s.named(l, QStringLiteral("full")) + QStringLiteral("*SHADER*Quality GET")), QStringLiteral("2"));
        QCOMPARE(s.run(s.named(l, QStringLiteral("g")) + QStringLiteral("*SHADER*Quality GET")), QStringLiteral("1"));
        const auto again = s.save(l, QStringLiteral("again"));
        QVERIFY(again);
        const codec::Element r2 = dataOf(*again);
        for (const char *name : {"full", "g"}) {
            const codec::Element *a = containerNamed(&root, QLatin1String(name)), *b = containerNamed(&r2, QLatin1String(name));
            QVERIFY(a && b);
            QVERIFY2(codec::ElementStream::serialize(*a) == codec::ElementStream::serialize(*b), name);
        }
        const QByteArray data = item->unit("Data")->decoded().raw;
        auto doc = codec::SceneDocument::decode(data, item->referenceIds());
        QVERIFY(doc);
        QVERIFY(doc->encode() == data);
    }

    // PB4G§0: in a V4 scene the shader is stored and answered but draws nothing.
    void v4NoEffect()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = s.newScene(true);
        const QString image = s.addImage(QStringLiteral("ix_rgb"), testImage());
        const QString c = s.rect(sc, QStringLiteral("full"), 600, 400);
        s.run(c + QStringLiteral("*IMAGE SET ") + image);
        const Frame before = frame(s, sc);
        setBlur(s, c, 2, 100);
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*Range GET")), QStringLiteral("100"));
        const Frame after = frame(s, sc);
        QVERIFY(before.ok && after.ok);
        QVERIFY(before.image == after.image);
    }

    // The stage's uniform row: d = Range / 10000 and the quality; not reported approximate.
    void uniforms()
    {
        Session s;
        const QString sc = s.newScene();
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        setBlur(s, c, 2, 37.5);
        render::LiveScene &live = s.mirror(sc).live();
        const render::LiveNode *n = live.findByName(QStringLiteral("full"));
        QVERIFY(n && n->shader);
        const auto stage = live.shaderStage(*n);
        QVERIFY(stage && stage->stageClass && stage->stageClass->name == QLatin1String("FilterBlur"));
        QVERIFY(!live.shaderGuessed(*n));
        QCOMPARE(stage->uniforms[0], 0.00375f);
        QCOMPARE(stage->uniforms[1], 2.0f);
    }

    void cleanupTestCase() { qInfo("largest difference against the law: %d level(s)", m_worst); }
};

int main(int argc, char **argv)
{
    // Settings, data and the plugin host's state stay in a directory of this run.
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", home.path().toLocal8Bit() + "/config");
    qputenv("XDG_DATA_HOME", home.path().toLocal8Bit() + "/data");
    qputenv("OBC_PLUGIN_STATE_DIR", home.path().toLocal8Bit() + "/state");
    QLoggingCategory::setFilterRules(QStringLiteral("obc.plugin*.info=false")); // one line per loaded module
    QGuiApplication app(argc, argv);
    TstFilterBlur test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_filterblur.moc"
