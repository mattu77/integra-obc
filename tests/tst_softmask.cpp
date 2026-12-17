// The classic SoftMask shader plugin as measured (specs/plugins/shaders.md PSH§2): frames of
// classic (V3) scenes drawn at 640 × 360 against the law of PSH§2.2 evaluated here on the CPU
// (profile, widths, centre, rotation, Progress, Blank, Mirror, Invert, the hard step), the mask's
// frame space, the premultiplied product, descendants and the own-shader rule, trackedObject,
// SHADER*ACTIVE with the stored field 0336, the commands of PSH§2.5 and the stored form of
// PSH§2.6 with its byte-exact round trip. Uses only OBC's own data (the expectations are the
// law's, not recorded frames); the render checks skip when no QRhi backend can be created.
#include "SoftMaskTestUtil.h"

#include "render/AssetLibrary.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QTemporaryDir>

Q_DECLARE_METATYPE(obc::softmask::Mask)

using namespace obc;
using namespace obc::softmask;

namespace {

struct Diff {
    int max = 0;      // largest channel difference, levels
    double rms = 0;
    int compared = 0, skipped = 0;
    QString where;
};

// `image` against `base` × law(m) on all four channels (`base` null: opaque white). Pixels on a
// step of the law (steep()) are skipped and counted.
Diff compare(const QImage &image, const Mask &m, const QImage *base = nullptr)
{
    Diff d;
    double sum = 0;
    for (int y = 0; y < image.height(); ++y) {
        const uchar *row = image.constScanLine(y);
        const uchar *b = base ? base->constScanLine(y) : nullptr;
        for (int x = 0; x < image.width(); ++x) {
            if (b && b[4 * x + 3] == 0 && row[4 * x + 3] == 0)
                continue; // nothing drawn here
            if (steep(m, x, y)) {
                ++d.skipped;
                continue;
            }
            const double a = law(m, x, y, image.width(), image.height());
            for (int ch = 0; ch < 4; ++ch) {
                const double want = (b ? b[4 * x + ch] : 255) * a;
                const double diff = std::abs(row[4 * x + ch] - want);
                sum += diff * diff;
                // Against the rounded value, as the measurement was (max 1 LSB).
                const int levels = int(std::abs(row[4 * x + ch] - std::lround(want)));
                if (levels > d.max) {
                    d.max = levels;
                    d.where = QStringLiteral("(%1, %2) channel %3: %4, law %5").arg(x).arg(y).arg(ch).arg(row[4 * x + ch]).arg(want, 0, 'f', 2);
                }
            }
            ++d.compared;
        }
    }
    d.rms = d.compared ? std::sqrt(sum / (4.0 * d.compared)) : 0;
    return d;
}

int alphaAt(const QImage &i, int x, int y)
{
    return qAlpha(i.pixel(x, y));
}

// Where the alpha of row y rises through one half, in continuous pixel coordinates (−1: nowhere):
// one half of the gradient width before the opaque edge.
double halfPoint(const QImage &i, int y)
{
    for (int x = 0; x + 1 < i.width(); ++x) {
        const double a = alphaAt(i, x, y), b = alphaAt(i, x + 1, y);
        if (a < 127.5 && b >= 127.5)
            return x + 0.5 + (127.5 - a) / (b - a);
    }
    return -1;
}

} // namespace

class TstSoftMask : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;
    int m_worst = 0;

    Frame frame(Session &s, const QString &scene, QSize size = {W, H}) { return draw(*m_renderer, s, scene, size); }
    // A scene with one rectangle that covers the frame, named "full".
    static QString fullFrame(Session &s, QString *c)
    {
        const QString sc = s.newScene();
        *c = s.rect(sc, QStringLiteral("full"), 1600, 900);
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

    // PSH§2.2: every parameter on a white rectangle that covers the frame; all four channels are
    // round(255 · a) within 1 level (the measurement's own residual; 2 allowed at GradientWidth 1).
    void law_data()
    {
        QTest::addColumn<Mask>("mask");
        auto row = [](const char *name, const Mask &m) { QTest::newRow(name) << m; };
        Mask m;
        row("defaults", m);
        for (double g : {0.0, 1.0, 2.0, 10.0, 16.0, 30.0, 50.0, 100.0}) {
            m = {};
            m.gradientWidth = g;
            row(qPrintable(QStringLiteral("width %1").arg(g)), m);
        }
        for (double p : {-100.0, -50.0, -20.0, -10.3, 10.0, 20.0, 25.7, 50.0, 100.0, 300.0}) {
            m = {};
            m.progress = p;
            row(qPrintable(QStringLiteral("progress %1").arg(p)), m);
        }
        for (double r : {45.0, 51.0, 90.0, 135.0, 180.0, 270.0, 360.0, 405.0, 720.5, 3600.0}) {
            for (double p : {0.0, 20.0}) {
                m = {};
                m.gradientWidth = 16;
                m.rotation = r;
                m.progress = p;
                row(qPrintable(QStringLiteral("rotation %1 progress %2").arg(r).arg(p)), m);
            }
        }
        m = {};
        m.gradientWidth = 16;
        m.rotation = 51;
        m.keepAspect = false;
        m.progress = 20;
        row("keep aspect off, rotation 51, progress 20", m);
        struct C { double x, y, r; };
        for (const C &c : {C{25, 50, 0}, C{50, 25, 0}, C{25, 75, 90}, C{25, 75, 45}, C{0, 50, 0}, C{100, 50, 0}, C{50, 0, 90}, C{30, 60, 51}}) {
            m = {};
            m.gradientWidth = 16;
            m.centerX = c.x;
            m.centerY = c.y;
            m.rotation = c.r;
            row(qPrintable(QStringLiteral("centre %1 %2 rotation %3").arg(c.x).arg(c.y).arg(c.r)), m);
        }
        m = {};
        m.invert = true;
        row("invert", m);
        m.gradientWidth = 16;
        m.rotation = 51;
        row("invert, width 16, rotation 51", m);
        m.rotation = 90;
        m.progress = -10;
        row("invert, width 16, rotation 90, progress -10", m);
        for (double b : {20.0, 50.0, 100.0}) {
            m = {};
            m.gradientWidth = 16;
            m.blank = b;
            row(qPrintable(QStringLiteral("blank %1").arg(b)), m);
        }
        m = {};
        m.gradientWidth = 16;
        m.blank = 20;
        m.invert = true;
        row("blank 20, invert", m);
        m.invert = false;
        m.progress = 10;
        row("blank 20, progress 10", m);
        m = {};
        m.mirror = true;
        row("mirror", m);
        m.gradientWidth = 16;
        row("mirror, width 16", m);
        for (double p : {-30.0, -5.0, 5.0, 20.0}) {
            m.progress = p;
            row(qPrintable(QStringLiteral("mirror, width 16, progress %1").arg(p)), m);
        }
        m.progress = 0;
        m.blank = 20;
        row("mirror, width 16, blank 20", m);
        m.progress = -10;
        row("mirror, width 16, blank 20, progress -10", m);
        m.invert = true;
        m.progress = 0;
        row("mirror, invert, width 16, blank 20", m);
        m.blank = 0;
        row("mirror, invert, width 16", m);
        m = {};
        m.mirror = true;
        m.gradientWidth = 16;
        m.rotation = 51;
        m.progress = 10;
        row("mirror, width 16, rotation 51, progress 10", m);
        m.rotation = 90;
        row("mirror, width 16, rotation 90, progress 10", m);
        m = {};
        m.mirror = true;
        m.gradientWidth = 30;
        m.blank = 10;
        m.progress = 15;
        row("mirror, width 30, blank 10, progress 15", m);
        m = {};
        m.mirror = true;
        m.gradientWidth = 100;
        m.progress = 50;
        row("mirror, width 100, progress 50", m);
        m = {};
        m.mirror = true;
        m.gradientWidth = 0;
        m.blank = 20;
        row("mirror, width 0, blank 20 (a hard band)", m);
        m.blank = 0;
        m.progress = 20;
        row("mirror, width 0, blank 0 (nothing drawn)", m);
    }
    void law()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(Mask, mask);
        Session s;
        QString c;
        const QString sc = fullFrame(s, &c);
        s.mask(c, mask);
        const Frame f = frame(s, sc);
        QVERIFY(f.ok);
        QVERIFY2(f.approximations.isEmpty(), qPrintable(f.approximations.join(u'\n'))); // PSH§2.8 point 12
        const Diff d = compare(f.image, mask);
        m_worst = std::max(m_worst, d.max);
        QVERIFY2(d.max <= (mask.gradientWidth == 1 ? 2 : 1), qPrintable(d.where));
        QVERIFY2(d.rms < 0.45, qPrintable(QString::number(d.rms)));
        // Only a hard step or the tip of a mirror band has pixels on a step of the law.
        QVERIFY2(d.skipped <= 2 * (W + H), qPrintable(QString::number(d.skipped)));
        QVERIFY(d.compared > W * H - 2 * (W + H) - 1);
    }

    // The law's facts in pixels of the 640 × 360 frame (PSH§2.2), as numbers.
    void facts()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        QString c;
        const QString sc = fullFrame(s, &c);
        auto drawn = [&](const Mask &m) {
            s.mask(c, m);
            return frame(s, sc).image;
        };
        auto near = [](int a, int b) { return std::abs(a - b) <= 1; };
        Mask m;
        // Defaults: the left half is gone, the right half stays; the ramp is a smoothstep that
        // ENDS at the centre line and starts 5 % of the width (32 px) before it.
        QImage i = drawn(m);
        QCOMPARE(alphaAt(i, 100, 180), 0);
        QCOMPARE(alphaAt(i, 287, 180), 0);
        QCOMPARE(alphaAt(i, 320, 180), 255);
        QCOMPARE(alphaAt(i, 600, 20), 255);
        QVERIFY(near(alphaAt(i, 304, 180), 133)); // t = 0.515625: t²(3 − 2t) = 0.5234 (a linear ramp: 131)
        QVERIFY(near(alphaAt(i, 311, 180), 211)); // t = 0.734375: 0.8258 (a linear ramp: 187)
        QVERIFY(near(alphaAt(i, 296, 180), 44));  // t = 0.265625: 0.1742 (a linear ramp: 68)
        QCOMPARE(qRed(i.pixel(304, 180)), alphaAt(i, 304, 180)); // premultiplied: colour = alpha
        // Width 0: a hard step between x = 319 and 320.
        m.gradientWidth = 0;
        i = drawn(m);
        QCOMPARE(alphaAt(i, 319, 180), 0);
        QCOMPARE(alphaAt(i, 320, 180), 255);
        // Rotation turns clockwise on screen: 90 → opaque at the bottom, 180 left, 270 top.
        m.gradientWidth = 16;
        m.rotation = 90;
        i = drawn(m);
        QCOMPARE(alphaAt(i, 320, 20), 0);
        QCOMPARE(alphaAt(i, 320, 181), 255);
        m.rotation = 180;
        i = drawn(m);
        QCOMPARE(alphaAt(i, 100, 180), 255);
        QCOMPARE(alphaAt(i, 600, 180), 0);
        m.rotation = 270;
        i = drawn(m);
        QCOMPARE(alphaAt(i, 320, 20), 255);
        QCOMPARE(alphaAt(i, 320, 340), 0);
        m.rotation = 45; // n points right-down
        i = drawn(m);
        QCOMPARE(alphaAt(i, 600, 340), 255);
        QCOMPARE(alphaAt(i, 40, 20), 0);
        // Progress moves the line towards +direction by % of the width at 0° (20 → 128 px) and of
        // the height at 90° (20 → 72 px).
        m = {};
        m.gradientWidth = 16;
        m.progress = 20;
        QVERIFY(std::abs(halfPoint(drawn(m), 180) - (448 - 51.2)) < 0.5);
        m.rotation = 90;
        i = drawn(m);
        QCOMPARE(alphaAt(i, 320, 252), 255);                // the line at y = 252
        QVERIFY(near(alphaAt(i, 320, 201), 130));           // one half of the ramp (51.2 px) above it
        QCOMPARE(alphaAt(i, 320, 252 - 103), 0);
        // The centre: X from the left, Y from the bottom.
        m = {};
        m.gradientWidth = 16;
        m.centerX = 25;
        QVERIFY(std::abs(halfPoint(drawn(m), 180) - (160 - 51.2)) < 0.5);
        m.centerY = 75;
        m.rotation = 90;
        i = drawn(m);
        QCOMPARE(alphaAt(i, 320, 90), 255); // 90 px below the top
        QVERIFY(near(alphaAt(i, 320, 39), 130));
        // Blank moves the edge towards −direction: 20 → opaque from 128 px before the line.
        m = {};
        m.gradientWidth = 16;
        m.blank = 20;
        QVERIFY(std::abs(halfPoint(drawn(m), 180) - (192 - 51.2)) < 0.5);
        // Invert: 1 − a at the same place.
        m = {};
        m.invert = true;
        i = drawn(m);
        QCOMPARE(alphaAt(i, 100, 180), 255);
        QCOMPARE(alphaAt(i, 320, 180), 0);
        QVERIFY(near(alphaAt(i, 304, 180), 255 - 133));
        // Mirror: a band on the line, opaque within Blank, 0 at Blank + GradientWidth.
        m = {};
        m.mirror = true;
        m.gradientWidth = 0;
        m.blank = 20;
        i = drawn(m);
        QCOMPARE(alphaAt(i, 191, 180), 0);
        QCOMPARE(alphaAt(i, 193, 180), 255);
        QCOMPARE(alphaAt(i, 447, 180), 255);
        QCOMPARE(alphaAt(i, 449, 180), 0);
        m.gradientWidth = 16;
        i = drawn(m);
        QCOMPARE(alphaAt(i, 320, 180), 255);
        QCOMPARE(alphaAt(i, 89, 180), 0);   // 128 + 102.4 px from the line
        QVERIFY(alphaAt(i, 100, 180) > 0);
        QCOMPARE(alphaAt(i, 551, 180), 0);
    }

    // The law is in % of the frame width at every size (PSH§2.2; measured at 640 × 360 only, SM-Q2).
    void otherSizes()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        QString c;
        const QString sc = fullFrame(s, &c);
        Mask m;
        m.gradientWidth = 16;
        m.rotation = 51;
        m.progress = 10;
        m.blank = 5;
        s.mask(c, m);
        for (const QSize size : {QSize(320, 180), QSize(1280, 720), QSize(1920, 1080)}) {
            const Frame f = frame(s, sc, size);
            QVERIFY(f.ok);
            QCOMPARE(f.image.size(), size);
            int worst = 0;
            for (int y = 0; y < size.height(); y += 7)
                for (int x = 0; x < size.width(); x += 5)
                    worst = std::max(worst, std::abs(alphaAt(f.image, x, y) - int(std::lround(255 * softmask::law(m, x, y, size.width(), size.height())))));
            QVERIFY2(worst <= 1, qPrintable(QStringLiteral("%1: %2").arg(size.width()).arg(worst)));
        }
    }

    // PSH§2.2 "screen space": the mask is fixed to the frame; moving, scaling, rotating or pushing
    // back the container, moving or panning the camera changes the drawn shape, not the mask.
    void screenSpace_data()
    {
        QTest::addColumn<QStringList>("setup");
        QTest::addColumn<Mask>("mask");
        Mask m;
        m.centerX = m.centerY = 70;
        m.gradientWidth = 16;
        QTest::newRow("centre 70 70") << QStringList{} << m;
        m.rotation = 51;
        QTest::newRow("rotation 51") << QStringList{} << m;
        QTest::newRow("moved") << QStringList{QStringLiteral("{Q}*TRANSFORMATION*POSITION SET 100 60 0")} << m;
        QTest::newRow("scaled") << QStringList{QStringLiteral("{Q}*TRANSFORMATION*SCALING SET 2 1.5 1")} << m;
        QTest::newRow("rotated z") << QStringList{QStringLiteral("{Q}*TRANSFORMATION*ROTATION SET 0 0 30")} << m;
        QTest::newRow("rotated y") << QStringList{QStringLiteral("{Q}*TRANSFORMATION*ROTATION SET 0 50 30")} << m;
        QTest::newRow("pushed back") << QStringList{QStringLiteral("{Q}*TRANSFORMATION*POSITION SET 100 60 -400")} << m;
        QTest::newRow("camera moved") << QStringList{QStringLiteral("{SC}*CAMERA1*POSITION SET 80 -40 700")} << m;
        QTest::newRow("camera panned") << QStringList{QStringLiteral("{SC}*CAMERA1*PAN SET 5")} << m;
        Mask b;
        b.centerX = b.centerY = 70;
        b.rotation = 45;
        b.mirror = true;
        b.blank = 5;
        QTest::newRow("mirror band") << QStringList{} << b;
        Mask p;
        p.progress = 20;
        p.gradientWidth = 30;
        QTest::newRow("progress 20, width 30") << QStringList{} << p;
    }
    void screenSpace()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(QStringList, setup);
        QFETCH(Mask, mask);
        Session s;
        const QString sc = s.newScene();
        const QString q = s.rect(sc, QStringLiteral("q"), 200, 100, 150, 80, 0);
        for (QString c : setup) {
            c.replace(QLatin1String("{Q}"), q).replace(QLatin1String("{SC}"), sc);
            const QString r = s.run(c);
            QVERIFY2(r.isEmpty(), qPrintable(c + QStringLiteral(" → ") + r));
        }
        s.mask(q, mask);
        const Frame on = frame(s, sc);
        QCOMPARE(s.run(q + QStringLiteral("*SHADER*ACTIVE SET 0")), QString());
        const Frame off = frame(s, sc);
        QVERIFY(on.ok && off.ok);
        int drawn = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                drawn += alphaAt(off.image, x, y) == 255;
        QVERIFY2(drawn > 2000, qPrintable(QString::number(drawn))); // the shape is in the frame
        const Diff d = compare(on.image, mask, &off.image);
        m_worst = std::max(m_worst, d.max);
        QVERIFY2(d.max <= 1, qPrintable(d.where));
    }

    // PSH§2.3: out = in × a on all four premultiplied channels, whatever draws the container: an
    // unlit classic material, MATERIAL*ALPHA 50, the Alpha function on top, an image texture.
    void premultipliedProduct()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        QString c;
        const QString sc = fullFrame(s, &c);
        Mask m;
        m.gradientWidth = 16;
        m.rotation = 51;
        QRgb base = 0;
        auto check = [&](const char *what, int tolerance) {
            s.mask(c, m);
            const Frame on = frame(s, sc);
            s.run(c + QStringLiteral("*SHADER*ACTIVE SET 0"));
            const Frame off = frame(s, sc);
            QVERIFY(on.ok && off.ok);
            const Diff d = compare(on.image, m, &off.image);
            QVERIFY2(d.max <= tolerance, qPrintable(QLatin1String(what) + QStringLiteral(": ") + d.where));
            base = off.image.pixel(320, 180);
        };
        s.run(c + QStringLiteral("*MATERIAL CREATE"));
        QCOMPARE(s.run(c + QStringLiteral("*MATERIAL*ENLIGHTED SET 0")), QString());
        s.run(c + QStringLiteral("*MATERIAL*COLOR SET 1 0.5 0.25"));
        check("unlit material", 1);
        QVERIFY2(qRed(base) > qGreen(base) + 40 && qGreen(base) > qBlue(base) + 20 && qAlpha(base) == 255, qPrintable(QString::number(base, 16)));
        s.run(c + QStringLiteral("*MATERIAL*ALPHA SET 50"));
        check("material alpha 50", 2);
        QVERIFY2(std::abs(qAlpha(base) - 127) <= 1 && qRed(base) <= qAlpha(base), qPrintable(QString::number(base, 16)));
        s.run(c + QStringLiteral("*ALPHA SET ALPHA*ALPHA"));
        s.run(c + QStringLiteral("*ALPHA*ALPHA SET 40"));
        check("material alpha 50 and Alpha 40", 1);
        QVERIFY2(std::abs(qAlpha(base) - 51) <= 1, qPrintable(QString::number(base, 16)));
        // A rectangle with an image texture (one colour: a filtered picture's base would be known
        // to 8 bits only, and the product of two rounded values is not the rounded product).
        QImage picture(16, 16, QImage::Format_RGBA8888);
        picture.fill(QColor(200, 100, 50, 255));
        Session t;
        const QString sc2 = t.newScene();
        const QString tex = t.rect(sc2, QStringLiteral("full"), 1600, 900);
        const QString image = t.addImage(QStringLiteral("four"), picture);
        QVERIFY(!image.isEmpty());
        QCOMPARE(t.run(tex + QStringLiteral("*IMAGE SET ") + image), QString());
        t.mask(tex, m);
        const Frame on = frame(t, sc2);
        t.run(tex + QStringLiteral("*SHADER*ACTIVE SET 0"));
        const Frame off = frame(t, sc2);
        QVERIFY(on.ok && off.ok);
        int coloured = 0;
        for (int y = 10; y < H; y += 20)
            for (int x = 10; x < W; x += 20)
                coloured += qRed(off.image.pixel(x, y)) != qBlue(off.image.pixel(x, y));
        QVERIFY2(coloured > 100, qPrintable(QString::number(coloured))); // the texture is drawn
        const Diff d = compare(on.image, m, &off.image);
        QVERIFY2(d.max <= 1, qPrintable(QStringLiteral("textured: ") + d.where));
        QVERIFY(on.approximations.isEmpty());
    }

    // PSH§2.3: the container's drawing and all its descendants; siblings untouched; a descendant's
    // own ACTIVE shader replaces the inherited one (masks do not multiply); an inactive one inherits.
    void hierarchy()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = s.newScene();
        // S (sibling) top right, Q left with its child K below it, G a group without geometry with one child.
        const QString sib = s.rect(sc, QStringLiteral("s"), 200, 100, 200, 120, 0);
        const QString q = s.rect(sc, QStringLiteral("q"), 300, 100, -150, 100, 0);
        const QString k = s.rect(sc, QStringLiteral("k"), 300, 100, 60, -170, 0, q);
        Mask mq, mk;
        mq.gradientWidth = 16;
        mq.centerX = 30;
        mk.gradientWidth = 10;
        mk.rotation = 90;
        mk.centerY = 40;
        mk.centerX = 20;
        const Frame base = frame(s, sc);
        QVERIFY(base.ok);
        // The regions of the three rectangles in the base frame (they do not overlap).
        auto region = [&](const QImage &i, int x0, int y0, int x1, int y1, const Mask *m, const Mask *m2 = nullptr) {
            int worst = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    if (m && (steep(*m, x, y) || (m2 && steep(*m2, x, y))))
                        continue;
                    const double a = (m ? softmask::law(*m, x, y) : 1.0) * (m2 ? softmask::law(*m2, x, y) : 1.0);
                    worst = std::max(worst, std::abs(alphaAt(i, x, y) - int(std::lround(alphaAt(base.image, x, y) * a))));
                }
            return worst;
        };
        const int upper[4] = {0, 0, W, 180}, lower[4] = {0, 180, W, H}; // Q and S above the middle, K below
        const int left[4] = {0, 0, 330, 180}, right[4] = {330, 0, W, 180};
        QVERIFY(alphaAt(base.image, 190, 93) == 255 && alphaAt(base.image, 494, 76) == 255 && alphaAt(base.image, 242, 240) == 255);
        QVERIFY(alphaAt(base.image, 330, 93) == 0);

        // h_q: the shader on Q masks Q and K; S is unchanged.
        s.mask(q, mq);
        Frame f = frame(s, sc);
        QVERIFY(region(f.image, left[0], left[1], left[2], left[3], &mq) <= 1);
        QVERIFY(region(f.image, lower[0], lower[1], lower[2], lower[3], &mq) <= 1);
        QCOMPARE(region(f.image, right[0], right[1], right[2], right[3], nullptr), 0);
        // h_qk: K's own active shader replaces Q's: K = base × mask(K) only.
        s.mask(k, mk);
        f = frame(s, sc);
        QVERIFY(region(f.image, lower[0], lower[1], lower[2], lower[3], &mk) <= 1);
        QVERIFY(region(f.image, lower[0], lower[1], lower[2], lower[3], &mk, &mq) > 40); // not the product
        QVERIFY(region(f.image, left[0], left[1], left[2], left[3], &mq) <= 1);
        // h_q_kinactive: an inactive shader inherits like no shader.
        s.run(k + QStringLiteral("*SHADER*ACTIVE SET 0"));
        f = frame(s, sc);
        QVERIFY(region(f.image, lower[0], lower[1], lower[2], lower[3], &mq) <= 1);
        // h_k_only: Q inactive, K active: K masked by its own, Q and S unchanged.
        s.run(k + QStringLiteral("*SHADER*ACTIVE SET 1"));
        s.run(q + QStringLiteral("*SHADER*ACTIVE SET 0"));
        f = frame(s, sc);
        QVERIFY(region(f.image, lower[0], lower[1], lower[2], lower[3], &mk) <= 1);
        QCOMPARE(region(f.image, upper[0], upper[1], upper[2], upper[3], nullptr), 0);
        // Both inactive: the frame without shader.
        s.run(k + QStringLiteral("*SHADER*ACTIVE SET 0"));
        f = frame(s, sc);
        QCOMPARE(region(f.image, 0, 0, W, H, nullptr), 0);
        // A group container without geometry masks its children, grandchildren included.
        Session t;
        const QString sc2 = t.newScene();
        const QString g = t.container(sc2, QStringLiteral("g"));
        const QString mid = t.container(sc2, QStringLiteral("mid"), g);
        t.rect(sc2, QStringLiteral("leaf"), 600, 300, 0, 0, 0, mid);
        const Frame plain = frame(t, sc2);
        t.mask(g, mq);
        const Frame masked = frame(t, sc2);
        QVERIFY(plain.ok && masked.ok && alphaAt(plain.image, 320, 180) == 255);
        const Diff d = compare(masked.image, mq, &plain.image);
        QVERIFY2(d.max <= 1, qPrintable(d.where));
        QVERIFY(masked.approximations.isEmpty());
    }

    // PSH§2.4: a visible tracked container's origin, projected through the camera, replaces the
    // centre; a hidden one gives the frame centre; an unresolved reference CenterX / CenterY.
    void tracking()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = s.newScene();
        const QString target = s.rect(sc, QStringLiteral("t"), 20, 20, 100, 0, 0);
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900, 0, 0, -1);
        s.run(target + QStringLiteral("*ACTIVE SET 1"));
        Mask m;
        m.gradientWidth = 16;
        s.mask(c, m);
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*trackedObject SET ") + target), QString());
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*trackedObject GET")), target);
        // Where the camera puts a world point, as a fraction of the frame (the default camera:
        // 1 scene unit = 0.869 px at z = 0 in the 640 × 360 frame).
        auto projected = [&](double x, double y, double z) {
            const render::CameraParams cam = *s.mirror(sc).camera(1);
            const render::Vec3d ndc = cam.projectNdc({x, y, z});
            return std::array<double, 2>{(ndc.x + 1) / 2, (1 - ndc.y) / 2};
        };
        // The full-frame rectangle lies 1 unit behind, the small target in front of it is drawn
        // unmasked: compare where the base is the masked container (outside the target's box).
        auto check = [&](const Mask &want, const char *what) {
            const Frame f = frame(s, sc);
            QVERIFY2(f.ok, what);
            QVERIFY2(f.approximations.isEmpty(), qPrintable(f.approximations.join(u'\n')));
            int worst = 0;
            QString where;
            for (int y = 0; y < H; y += 3)
                for (int x = 0; x < W; ++x) {
                    if (steep(want, x, y))
                        continue;
                    const int a = int(std::lround(255 * softmask::law(want, x, y)));
                    const int got = alphaAt(f.image, x, y);
                    if (got == 255 && a < 255)
                        continue; // the target itself
                    if (std::abs(got - a) > worst) {
                        worst = std::abs(got - a);
                        where = QStringLiteral("%1 at (%2, %3): %4, law %5").arg(QLatin1String(what)).arg(x).arg(y).arg(got).arg(a);
                    }
                }
            QVERIFY2(worst <= 1, qPrintable(where));
        };
        Mask want = m;
        want.centre = projected(100, 0, 0);
        QVERIFY(std::abs(((*want.centre)[0] - 0.5) * W - 86.91) < 0.05); // 100 units · 180 / (500 · tan 22.5°)
        check(want, "target at (100, 0, 0)");
        // CenterX / CenterY are ignored while tracking; Progress still moves the centre.
        s.run(c + QStringLiteral("*SHADER*CenterX SET 30"));
        check(want, "CenterX ignored");
        s.run(c + QStringLiteral("*SHADER*Progress SET 10"));
        want.progress = 10;
        check(want, "Progress added");
        s.run(c + QStringLiteral("*SHADER*Progress SET 0"));
        want.progress = 0;
        // Rotation 90: the target 50 units up puts the line above the frame centre.
        s.run(target + QStringLiteral("*TRANSFORMATION*POSITION SET 100 50 0"));
        s.run(c + QStringLiteral("*SHADER*Rotation SET 90"));
        s.run(c + QStringLiteral("*SHADER*CenterY SET 30"));
        want.rotation = 90;
        want.centre = projected(100, 50, 0);
        QVERIFY(std::abs((0.5 - (*want.centre)[1]) * H - 43.46) < 0.05); // 50 units above the centre
        check(want, "target at (100, 50, 0), rotation 90");
        s.run(c + QStringLiteral("*SHADER*Rotation SET 51"));
        s.run(c + QStringLiteral("*SHADER*KeepAspect SET 0"));
        want.rotation = 51;
        check(want, "rotation 51, keep aspect off");
        // Perspective: pushed back by 300 the offsets shrink by 500 / 800.
        s.run(target + QStringLiteral("*TRANSFORMATION*POSITION SET 100 50 -300"));
        s.run(c + QStringLiteral("*TRANSFORMATION*POSITION SET 0 0 -301"));
        s.run(c + QStringLiteral("*TRANSFORMATION*SCALING SET 2 2 1"));
        want.centre = projected(100, 50, -300);
        QVERIFY(std::abs(((*want.centre)[0] - 0.5) * W - 86.91 * 500 / 800) < 0.05);
        check(want, "target pushed back");
        // The target's scaling does not matter; the camera's position does.
        s.run(target + QStringLiteral("*TRANSFORMATION*POSITION SET 100 50 0"));
        s.run(target + QStringLiteral("*TRANSFORMATION*SCALING SET 3 3 3"));
        s.run(c + QStringLiteral("*SHADER*Rotation SET 0"));
        want.rotation = 0;
        want.centre = projected(100, 50, 0);
        check(want, "scaled target");
        s.run(sc + QStringLiteral("*CAMERA1*POSITION SET 60 0 500"));
        want.centre = projected(100, 50, 0);
        QVERIFY(std::abs(((*want.centre)[0] - 0.5) * W - 34.76) < 0.05); // 40 units right of the camera's axis
        check(want, "camera moved");
        s.run(sc + QStringLiteral("*CAMERA1*POSITION SET 0 0 500"));
        // A hidden target: the frame centre, not CenterX / CenterY and not the target.
        s.run(target + QStringLiteral("*ACTIVE SET 0"));
        want.centre = std::array<double, 2>{0.5, 0.5};
        check(want, "hidden target");
        s.run(target + QStringLiteral("*ACTIVE SET 1"));
        // A child target: its world position. The masked container itself can be the target.
        const QString kid = s.rect(sc, QStringLiteral("kid"), 10, 10, 50, 0, 0, target);
        s.run(target + QStringLiteral("*TRANSFORMATION*SCALING SET 1 1 1"));
        s.run(target + QStringLiteral("*TRANSFORMATION*POSITION SET 30 0 0"));
        s.run(c + QStringLiteral("*SHADER*trackedObject SET ") + kid);
        want.centre = projected(80, 0, 0);
        check(want, "child target");
        s.run(c + QStringLiteral("*TRANSFORMATION*SCALING SET 3 3 1"));
        s.run(c + QStringLiteral("*TRANSFORMATION*POSITION SET -40 20 -301"));
        s.run(c + QStringLiteral("*SHADER*trackedObject SET ") + c);
        want.centre = projected(-40, 20, -301);
        check(want, "itself as the target");
        // An unresolved reference: CenterX (30) / CenterY (30) are used; the value is kept as text.
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*trackedObject SET #999999")), QString());
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*trackedObject GET")), QStringLiteral("#999999"));
        want.centre.reset();
        want.centerX = want.centerY = 30;
        check(want, "unresolved reference");
        // Cleared: CenterX / CenterY again.
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*trackedObject SET")), QString());
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*trackedObject GET")), QString());
        check(want, "cleared");
    }

    // PSH§2.4: a save while tracking writes the tracked centre into CenterX / CenterY, GET keeps
    // the commanded value, and that value is back in the file once the reference is cleared; a
    // reference that names no container is saved empty; the stored reference is the tree path.
    void trackingSave()
    {
        Session s;
        const QString sc = s.newScene();
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        const QString target = s.rect(sc, QStringLiteral("t"), 20, 20, 100, 50, 0); // created second: the first root
        s.mask(c, Mask{});
        s.run(c + QStringLiteral("*SHADER*CenterX SET 30"));
        s.run(c + QStringLiteral("*SHADER*trackedObject SET ") + target);
        auto stored = [&](const char *name) -> std::optional<codec::ScenePlugin> {
            const auto item = s.save(sc, QLatin1String(name));
            if (!item)
                return std::nullopt;
            auto doc = codec::SceneDocument::decode(item->unit("Data")->decoded().raw, item->referenceIds());
            if (!doc)
                return std::nullopt;
            const codec::SceneContainer *k = doc->findContainer(QStringLiteral("full"));
            return k && k->shader ? k->shader : std::nullopt;
        };
        auto p = stored("track");
        QVERIFY(p);
        // 50 + 100 · 86.91 / 640 and 50 + 100 · 43.46 / 360.
        QVERIFY2(std::abs(p->param(QStringLiteral("CenterX"))->toFloat() - 63.580) < 0.01, qPrintable(QString::number(p->param(QStringLiteral("CenterX"))->toFloat())));
        QVERIFY2(std::abs(p->param(QStringLiteral("CenterY"))->toFloat() - 62.071) < 0.01, qPrintable(QString::number(p->param(QStringLiteral("CenterY"))->toFloat())));
        QCOMPARE(p->param(QStringLiteral("trackedObject"))->toText(), QStringLiteral("CONTAINER|T0/1"));
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*CenterX GET")), QStringLiteral("30")); // the commanded value stays
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*CenterY GET")), QStringLiteral("50"));
        // Hidden target: 50 / 50.
        s.run(target + QStringLiteral("*ACTIVE SET 0"));
        p = stored("hidden");
        QVERIFY(p);
        QCOMPARE(p->param(QStringLiteral("CenterX"))->toFloat(), 50.0f);
        QCOMPARE(p->param(QStringLiteral("CenterY"))->toFloat(), 50.0f);
        // No such container: kept as text for GET, saved as an empty reference with CenterX as set.
        s.run(c + QStringLiteral("*SHADER*trackedObject SET nosuch"));
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*trackedObject GET")), QStringLiteral("nosuch"));
        p = stored("unresolved");
        QVERIFY(p);
        QCOMPARE(p->param(QStringLiteral("trackedObject"))->toText(), QString());
        QCOMPARE(p->param(QStringLiteral("CenterX"))->toFloat(), 30.0f);
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*trackedObject GET")), QStringLiteral("nosuch")); // the save changed nothing here
        // Cleared: the commanded values are in the file again.
        s.run(c + QStringLiteral("*SHADER*trackedObject SET"));
        p = stored("cleared");
        QVERIFY(p);
        QCOMPARE(p->param(QStringLiteral("CenterX"))->toFloat(), 30.0f);
        QCOMPARE(p->param(QStringLiteral("CenterY"))->toFloat(), 50.0f);
        QCOMPARE(p->param(QStringLiteral("trackedObject"))->toText(), QString());
    }

    // PSH§2.5: replies, clamps, BOOL parsing and the error texts.
    void commands()
    {
        Session s;
        const QString sc = s.newScene();
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        const QString other = s.rect(sc, QStringLiteral("other"), 10, 10);
        const QString S = c + QStringLiteral("*SHADER");
        // Without a shader.
        QCOMPARE(s.run(S + QStringLiteral(" GET")), QString());
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE GET")), QStringLiteral("0"));
        QCOMPARE(s.run(S + QStringLiteral("*Progress GET")), QStringLiteral("ERROR <%1*Progress GET > :  at location <SHADER>").arg(S));
        // An unknown name or no value: an empty reply, nothing changes.
        QCOMPARE(s.run(S + QStringLiteral(" SET BUILT_IN*SHADER*NoSuchShader")), QString());
        QCOMPARE(s.run(S + QStringLiteral(" GET")), QString());
        QCOMPARE(s.run(S + QStringLiteral(" SET BUILT_IN*SHADER*SoftMask")), QString());
        QCOMPARE(s.run(S + QStringLiteral(" GET")), S + QStringLiteral("*SoftMask"));
        QCOMPARE(s.run(S + QStringLiteral(" SET")), QString());
        QCOMPARE(s.run(S + QStringLiteral(" GET")), S + QStringLiteral("*SoftMask"));
        // ACTIVE: 1 after the SET; SET 2 reads back 0.
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE GET")), QStringLiteral("1"));
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE SET 2")), QString());
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE GET")), QStringLiteral("0"));
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE SET 1")), QString());
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE GET")), QStringLiteral("1"));
        QCOMPARE(s.run(S + QStringLiteral("*SoftMask*ACTIVE GET")), QStringLiteral("1")); // the same flag through the class name
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE SET 0")), QString());
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE GET")), QStringLiteral("0"));
        s.run(S + QStringLiteral("*ACTIVE SET 1"));
        // Defaults.
        const QString defaults = QStringLiteral("{ 0.000000 1 1 1 }  { 0.000000 1 1 1 }  { 1 1 1 1 }  { 50.000000 1 1 1 }  { 50.000000 1 1 1 }  "
                                                "{ 5.000000 1 1 1 }  { 0 1 1 1 }  { 0 1 1 1 }  { 0.000000 1 1 1 }  %1  { {} 1}");
        QCOMPARE(s.run(S + QStringLiteral("*DATA GET_WITH_ESCAPED_CHARS")).trimmed(), defaults.arg(QStringLiteral("{ \"\" 1 1 1 }")));
        QCOMPARE(s.run(S + QStringLiteral("*DATA GET")).trimmed(), defaults.arg(QStringLiteral("{ {} 1 1 1 }")));
        QCOMPARE(s.run(S + QStringLiteral("*m_iDataVersion GET")), QStringLiteral("1"));
        // SET → GET (shortest decimal; clamped to the range).
        struct SetGet { const char *name, *set, *get; };
        const SetGet table[] = {
            {"Progress", "500", "300"},      {"Progress", "-500", "-300"},   {"Progress", "300.5", "300"},  {"Progress", "1e2", "100"},
            {"Progress", "12,5", "12"},      {"Progress", "", "0"},          {"Progress", "-24", "-24"},    {"Progress", "25.7", "25.7"},
            {"Rotation", "-10", "0"},        {"Rotation", "3700", "3600"},   {"Rotation", "720.5", "720.5"},
            {"CenterX", "-5", "0"},          {"CenterX", "150", "100"},      {"CenterY", "-5", "0"},        {"CenterY", "150", "100"},
            {"GradientWidth", "-1", "0"},    {"GradientWidth", "150", "100"}, {"Blank", "-1", "0"},         {"Blank", "150", "100"},
            {"KeepAspect", "2", "0"},        {"KeepAspect", "1", "1"},       {"KeepAspect", "-1", "0"},     {"KeepAspect", "ON", "1"},
            {"KeepAspect", "OFF", "0"},      {"Invert", "5", "0"},           {"Invert", "ON", "1"},         {"Invert", "0", "0"},
            {"Invert", "TRUE", "1"},         {"Invert", "OFF", "0"},         {"MirrorGradient", "1", "1"},  {"MirrorGradient", "0", "0"},
        };
        for (const SetGet &t : table) {
            const QString p = S + u'*' + QLatin1String(t.name);
            QVERIFY2(s.run(p + QStringLiteral(" SET ") + QLatin1String(t.set)).isEmpty(), t.name);
            QVERIFY2(s.run(p + QStringLiteral(" GET")) == QLatin1String(t.get),
                     qPrintable(QStringLiteral("%1 SET %2 → %3").arg(QLatin1String(t.name), QLatin1String(t.set), s.run(p + QStringLiteral(" GET")))));
        }
        // Text: an error, the value kept.
        s.run(S + QStringLiteral("*Progress SET 15"));
        QCOMPARE(s.run(S + QStringLiteral("*Progress SET abc")), QStringLiteral("ERROR <%1*Progress SET abc > : internal error").arg(S));
        QCOMPARE(s.run(S + QStringLiteral("*Progress GET")), QStringLiteral("15"));
        // `#c*SHADER*<Name>*<param>` reaches the instance too.
        QCOMPARE(s.run(S + QStringLiteral("*SoftMask*Progress GET")), QStringLiteral("15"));
        // trackedObject.
        const QString T = S + QStringLiteral("*trackedObject");
        QCOMPARE(s.run(T + QStringLiteral(" GET")), QString());
        QCOMPARE(s.run(T + QStringLiteral(" SET ") + other), QString());
        QCOMPARE(s.run(T + QStringLiteral(" GET")), other);
        QVERIFY(s.run(S + QStringLiteral("*DATA GET_WITH_ESCAPED_CHARS")).trimmed().endsWith(QStringLiteral("{ \"%1\" 1 1 1 }  { {} 1}").arg(other)));
        for (const char *v : {"#999999", "nosuch", "\"\""}) {
            QCOMPARE(s.run(T + QStringLiteral(" SET ") + QLatin1String(v)), QString());
            QCOMPARE(s.run(T + QStringLiteral(" GET")), QLatin1String(v));
        }
        QCOMPARE(s.run(T + QStringLiteral(" SET")), QString());
        QCOMPARE(s.run(T + QStringLiteral(" GET")), QString());
        // What is no property.
        for (const char *name : {"Nope", "info", "uCenterPoint", "SoftMask"})
            QCOMPARE(s.run(S + u'*' + QLatin1String(name) + QStringLiteral(" GET")),
                     QStringLiteral("ERROR <%1*%2 GET > : invalid command GET").arg(S, QLatin1String(name)));
        // The descriptor's labels.
        const QString d = s.run(QStringLiteral("BUILT_IN*SHADER*SoftMask*PARAMETER GET_WITH_ESCAPED_CHARS"));
        int at = 0;
        for (const char *label : {"Progress", "Rotation", "Keep Aspect", "Center X", "Center Y", "Gradient Width", "Invert", "Mirror Gradient", "Blank", "Tracking"}) {
            at = int(d.indexOf(u'"' + QLatin1String(label) + u'"', at));
            QVERIFY2(at >= 0, label);
        }
        // A second SHADER SET replaces the first: defaults again, active.
        s.run(S + QStringLiteral("*ACTIVE SET 0"));
        QCOMPARE(s.run(S + QStringLiteral(" SET BUILT_IN*SHADER*SoftMask")), QString());
        QCOMPARE(s.run(S + QStringLiteral("*Progress GET")), QStringLiteral("0"));
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE GET")), QStringLiteral("1"));
    }

    // PSH§2.6: the container field 0336 directly before the slot 0335, the parameter block with
    // every declared parameter in the measured order, and the same bytes after load + save.
    void storedForm()
    {
        using namespace native::el;
        Session s;
        const QString sc = s.newScene();
        const QString plain = s.rect(sc, QStringLiteral("plain"), 10, 10);
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        const QString off = s.rect(sc, QStringLiteral("off"), 10, 10);
        Q_UNUSED(plain);
        Mask m;
        m.progress = 15;
        m.gradientWidth = 30;
        m.invert = true;
        s.mask(c, m);
        s.run(c + QStringLiteral("*SHADER*trackedObject SET ") + off);
        s.mask(off, Mask{});
        s.run(off + QStringLiteral("*SHADER*ACTIVE SET 0"));
        const auto item = s.save(sc, QStringLiteral("stored"));
        QVERIFY(item);
        const codec::Element root = dataOf(*item);
        auto slotOf = [&](const codec::Element &r, const QString &name) { return containerNamed(&r, name); };
        const codec::Element *k = slotOf(root, QStringLiteral("full"));
        QVERIFY(k);
        // 0336 [01] directly followed by 0335 → 0A80 → { 0623 "SoftMask", 0624 …, 0621 [01] }.
        const int flag = k->childIndex(0x0336);
        QVERIFY(flag >= 0);
        QCOMPARE(k->children[size_t(flag)].payload(), QByteArray(1, '\1'));
        QCOMPARE(k->childIndex(0x0335), flag + 1);
        const codec::Element *inst = kid(kid(k, 0x0335), 0x0A80);
        QVERIFY(inst);
        QCOMPARE(getString(kid(inst, 0x0623)), QStringLiteral("SoftMask"));
        QCOMPARE(kid(inst, 0x0621)->payload(), QByteArray(1, '\1'));
        // The inactive one: 0336 [00], its instance flag 0621 stays 01.
        const codec::Element *ko = slotOf(root, QStringLiteral("off"));
        QVERIFY(ko && kid(ko, 0x0336));
        QCOMPARE(kid(ko, 0x0336)->payload(), QByteArray(1, '\0'));
        QCOMPARE(ko->childIndex(0x0335), ko->childIndex(0x0336) + 1);
        QCOMPARE(kid(kid(kid(ko, 0x0335), 0x0A80), 0x0621)->payload(), QByteArray(1, '\1'));
        // A container without shader: no slot, the flag (if written) is 00.
        const codec::Element *kp = slotOf(root, QStringLiteral("plain"));
        QVERIFY(kp && !kid(kp, 0x0335));
        if (const codec::Element *f = kid(kp, 0x0336))
            QCOMPARE(f->payload(), QByteArray(1, '\0'));
        // The parameter block: name, kind and, for the stored kinds, the value.
        struct P { const char *name; quint32 kind; quint16 value; };
        const P order[] = {{"Progress", 1, 0x062A}, {"Rotation", 1, 0x062A}, {"KeepAspect", 3, 0x0625}, {"CenterX", 1, 0x062A}, {"CenterY", 1, 0x062A},
                           {"GradientWidth", 1, 0x062A}, {"Invert", 3, 0x0625}, {"MirrorGradient", 3, 0x0625}, {"Blank", 1, 0x062A},
                           {"uCenterPoint", 19, 0}, {"uCenterDirection", 19, 0}, {"uGradientWidth", 18, 0}, {"uInvert", 22, 0}, {"uMirror", 22, 0},
                           {"uBlank", 18, 0}, {"uVerticalMultiplier", 18, 0}, {"uTextureColor", 21, 0}, {"trackedObject", 16, 0x0627},
                           {"resolution_aspect_ratio", 18, 0}, {"camera_aspect_ratio", 18, 0}, {"aspect_ratio_correction", 22, 0},
                           {"m_iDataVersion", 2, 0x062D}, {"info", 10, 0}};
        const codec::Element *block = kid(inst, 0x0624);
        QVERIFY(block);
        size_t i = 0;
        QHash<QString, QByteArray> values;
        for (const P &p : order) {
            QVERIFY2(i + 1 < block->children.size(), p.name);
            QCOMPARE(block->children[i].id, quint16(0x062E));
            QCOMPARE(getString(&block->children[i]), QLatin1String(p.name));
            QCOMPARE(block->children[i + 1].id, quint16(0x0631));
            QCOMPARE(getU32(&block->children[i + 1]), p.kind);
            i += 2;
            if (p.value) {
                QVERIFY2(i < block->children.size() && block->children[i].id == p.value, p.name);
                values.insert(QLatin1String(p.name), block->children[i].payload());
                ++i;
            }
        }
        QCOMPARE(i, block->children.size());
        QCOMPARE(values.value(QStringLiteral("Progress")), QByteArray::fromHex("00007041"));      // 15
        QCOMPARE(values.value(QStringLiteral("GradientWidth")), QByteArray::fromHex("0000F041")); // 30
        QCOMPARE(values.value(QStringLiteral("Invert")), QByteArray(1, '\1'));
        QCOMPARE(values.value(QStringLiteral("KeepAspect")), QByteArray(1, '\1'));
        QCOMPARE(values.value(QStringLiteral("m_iDataVersion")), QByteArray::fromHex("01000000"));
        QVERIFY(values.value(QStringLiteral("trackedObject")).endsWith("CONTAINER|T0/1")); // `off`, created last: the first root

        // Loaded and saved again: the same Data unit, and the values answer.
        const QString l = s.load(*item);
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString lc = s.named(l, QStringLiteral("full")), lo = s.named(l, QStringLiteral("off"));
        QCOMPARE(s.run(lc + QStringLiteral("*SHADER*Progress GET")), QStringLiteral("15"));
        QCOMPARE(s.run(lc + QStringLiteral("*SHADER*ACTIVE GET")), QStringLiteral("1"));
        QCOMPARE(s.run(lo + QStringLiteral("*SHADER*ACTIVE GET")), QStringLiteral("0"));
        QCOMPARE(s.run(lc + QStringLiteral("*SHADER*trackedObject GET")), lo);
        s.run(lc + QStringLiteral("*SHADER*trackedObject SET")); // not tracking: nothing is rewritten by the save
        s.run(c + QStringLiteral("*SHADER*trackedObject SET"));
        const auto first = s.save(sc, QStringLiteral("first"));
        const QString l2 = s.load(*first);
        const auto again = s.save(l2, QStringLiteral("again"));
        QVERIFY(first && again);
        const codec::Element r1 = dataOf(*first), r2 = dataOf(*again);
        for (const char *name : {"full", "off", "plain"}) {
            const codec::Element *a = slotOf(r1, QLatin1String(name)), *b = slotOf(r2, QLatin1String(name));
            QVERIFY(a && b);
            QVERIFY2(codec::ElementStream::serialize(*a) == codec::ElementStream::serialize(*b), name);
        }
        // The decoded document round-trips byte for byte and reads the flag.
        const QByteArray data = first->unit("Data")->decoded().raw;
        auto doc = codec::SceneDocument::decode(data, first->referenceIds());
        QVERIFY(doc);
        QVERIFY(doc->encode() == data);
        const codec::SceneContainer *dk = doc->findContainer(QStringLiteral("off"));
        QVERIFY(dk && dk->shader && dk->shaderActive.present() && dk->shaderActive.value == 0);
        dk = doc->findContainer(QStringLiteral("full"));
        QVERIFY(dk && dk->shader && dk->shaderActive.present() && dk->shaderActive.value == 1);
    }

    // SHADER*ACTIVE 0 draws the frame unmasked, also after save + load; a file whose shader
    // container has no 0336 (older writers) draws the mask.
    void active()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        QString c;
        const QString sc = fullFrame(s, &c);
        s.mask(c, Mask{});
        QCOMPARE(alphaAt(frame(s, sc).image, 100, 180), 0);
        s.run(c + QStringLiteral("*SHADER*ACTIVE SET 0"));
        QCOMPARE(alphaAt(frame(s, sc).image, 100, 180), 255);
        const auto item = s.save(sc, QStringLiteral("inactive"));
        QVERIFY(item);
        const QString l = s.load(*item);
        QCOMPARE(alphaAt(frame(s, l).image, 100, 180), 255);
        s.run(s.named(l, QStringLiteral("full")) + QStringLiteral("*SHADER*ACTIVE SET 1"));
        QCOMPARE(alphaAt(frame(s, l).image, 100, 180), 0);
        // The stored document drawn directly (the reference-frame path), with and without 0336.
        s.run(c + QStringLiteral("*SHADER*ACTIVE SET 1"));
        const auto on = s.save(sc, QStringLiteral("on"));
        QVERIFY(on);
        auto drawDoc = [&](const codec::AssetItem &it, bool dropFlag) {
            codec::Element root = dataOf(it);
            if (dropFlag) {
                codec::Element *k = const_cast<codec::Element *>(containerNamed(&root, QStringLiteral("full")));
                k->removeChild(k->childIndex(0x0336));
            }
            codec::Element stream;
            for (const codec::Element &e : root.children)
                stream.appendChild(e);
            auto doc = codec::SceneDocument::decode(codec::ElementStream::serialize(stream), it.referenceIds());
            if (!doc)
                return -1;
            render::AssetLibrary lib;
            render::EvalOptions eo;
            eo.animate = false;
            const render::EvaluatedScene e = render::SceneEvaluator::evaluate(*doc, &lib, eo);
            render::RenderOptions ro;
            ro.size = QSize(W, H);
            ro.keepAlpha = true;
            return alphaAt(m_renderer->render(e, ro).image.convertToFormat(QImage::Format_RGBA8888), 100, 180);
        };
        QCOMPARE(drawDoc(*on, false), 0);
        QCOMPARE(drawDoc(*on, true), 0);
        QCOMPARE(drawDoc(*item, false), 255);
    }

    // PSH§2.7: in a V4 scene the shader is stored and answered but draws nothing.
    void v4NoEffect()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = s.newScene(true);
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        const Frame before = frame(s, sc);
        Mask m;
        m.gradientWidth = 30;
        m.rotation = 45;
        s.mask(c, m);
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*GradientWidth GET")), QStringLiteral("30"));
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*ACTIVE GET")), QStringLiteral("1"));
        const Frame after = frame(s, sc);
        QVERIFY(before.ok && after.ok);
        QVERIFY(before.image == after.image);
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
    TstSoftMask test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_softmask.moc"
