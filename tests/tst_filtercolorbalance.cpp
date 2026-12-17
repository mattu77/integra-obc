// The classic FilterColorBalance shader plugin as measured (specs/plugins/shaders.md PSH§1):
// frames of classic (V3) scenes drawn at 640 × 360 against the law of PSH§1.2 evaluated here on
// the CPU — the texture sample filtered (contrast → hue → saturation → brightness), multiplied by
// the lit / material colour, clamped once; white without a texture and for a classic text; the
// texture alpha on the contrast translation; the hidden Mode; alpha untouched — then descendants
// and the nearest-active-shader rule, the commands of PSH§1.5 and the stored form of PSH§1.6 with
// its byte-exact round trip. Uses only OBC's own data (generated textures, the expectations are
// the law's); the render checks skip when no QRhi backend can be created.
#include "ShaderFilterTestUtil.h"

#include "render/AssetLibrary.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QTemporaryDir>

Q_DECLARE_METATYPE(obc::filtertest::Balance)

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

void grab(const QImage &image, const char *name)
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
    out.save(dir + u'/' + QLatin1String(name) + QStringLiteral(".png"));
}

} // namespace

class TstFilterColorBalance : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;
    int m_worst = 0;

    Drawn drawn(Session &s, const QString &scene) { return drawScene(*m_renderer, s, scene); }
    Frame frame(Session &s, const QString &scene) { return drawScene(*m_renderer, s, scene).frame; }

    // The frame against clamp(colour · f(texture sample)) · alpha at every pixel of the textured
    // item; `colourOf`: the colour without texture at a pixel (null: opaque white).
    Diff compare(const Drawn &d, const Balance &p, const std::function<Rgba(int, int)> &colourOf = {})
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
                const auto st = map.st(x, y);
                if (tex.onBorder(st[0], st[1])) {
                    ++out.skipped;
                    continue;
                }
                const Rgba want = balanceFrame(p, tex.at(st[0], st[1]), colourOf ? colourOf(x, y) : Rgba{1, 1, 1, 1});
                for (int ch = 0; ch < 4; ++ch) {
                    // Against the rounded value, as the measurement was; an exact half may round either way.
                    const double w = want[size_t(ch)];
                    const int levels = int(std::ceil(std::abs(row[4 * x + ch] - w) - 0.5 - 1e-6));
                    if (levels > out.max) {
                        out.max = levels;
                        out.where = QStringLiteral("(%1, %2) channel %3: %4, law %5").arg(x).arg(y).arg(ch).arg(row[4 * x + ch]).arg(w, 0, 'f', 2);
                    }
                }
                ++out.compared;
            }
        }
        m_worst = std::max(m_worst, out.max);
        return out;
    }
    // A scene with the generated image on a rectangle that covers the frame, named "full".
    QString textured(Session &s, QString *c, bool alpha = false, const char *quality = "PIXEL")
    {
        const QString sc = s.newScene();
        const QString image = s.addImage(alpha ? QStringLiteral("ix_rgba") : QStringLiteral("ix_rgb"), testImage(alpha));
        *c = texturedRect(s, sc, QStringLiteral("full"), image, 8, 6, quality);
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

    // The CPU law itself against the facts of PSH§1.2 that need no frame.
    void lawFacts()
    {
        auto near = [](const std::array<double, 3> &a, double r, double g, double b) {
            return std::abs(a[0] - r) < 1e-9 && std::abs(a[1] - g) < 1e-9 && std::abs(a[2] - b) < 1e-9;
        };
        const Rgba x{0.2, 0.5, 0.9, 1};
        Balance p;
        QVERIFY(near(balanceF(p, x), 0.2, 0.5, 0.9));
        p.hue = 120; // (r, g, b) → (b, r, g)
        QVERIFY(near(balanceF(p, x), 0.9, 0.2, 0.5));
        p.hue = 240;
        QVERIFY(near(balanceF(p, x), 0.5, 0.9, 0.2));
        p.hue = 360;
        QVERIFY(near(balanceF(p, x), 0.2, 0.5, 0.9));
        p.hue = 180; // 2 · mean − x
        const double mean = (0.2 + 0.5 + 0.9) / 3;
        QVERIFY(near(balanceF(p, x), 2 * mean - 0.2, 2 * mean - 0.5, 2 * mean - 0.9));
        p = {};
        p.contrast = 0; // uniform 0.5
        QVERIFY(near(balanceF(p, x), 0.5, 0.5, 0.5));
        p.contrast = -100; // the negative
        QVERIFY(near(balanceF(p, x), 0.8, 0.5, 0.1));
        p = {};
        p.saturation = 0;
        const double L = 0.3086 * 0.2 + 0.6094 * 0.5 + 0.0820 * 0.9;
        QVERIFY(near(balanceF(p, x), L, L, L));
        p.saturation = -100; // through the grey axis
        QVERIFY(near(balanceF(p, x), 2 * L - 0.2, 2 * L - 0.5, 2 * L - 0.9));
        p = {};
        p.brightness = 200;
        p.contrast = 50; // contrast before brightness: white → 1.5, not 1.25
        QVERIFY(near(balanceF(p, {1, 1, 1, 1}), 1.5, 1.5, 1.5));
        // White (no texture): Saturation and Hue do nothing, one gain B · (1 + C) / 2.
        p = {};
        p.saturation = -250;
        p.hue = 77;
        QVERIFY(near(balanceF(p, {1, 1, 1, 1}), 1, 1, 1));
        p.brightness = 150;
        p.contrast = 40;
        QVERIFY(near(balanceF(p, {1, 1, 1, 1}), 1.05, 1.05, 1.05));
        // The contrast translation is scaled by the texture's alpha.
        p = {};
        p.contrast = 0;
        QVERIFY(near(balanceF(p, {0.2, 0.5, 0.9, 0.25}), 0.125, 0.125, 0.125));
        // Mode 1: the matrix transposed, no translation.
        p = {};
        p.mode = 1;
        p.contrast = 50;
        QVERIFY(near(balanceF(p, x), 0.1, 0.25, 0.45));
        p = {};
        p.mode = 1;
        p.saturation = 0;
        const double sum = 0.2 + 0.5 + 0.9;
        QVERIFY(near(balanceF(p, x), 0.3086 * sum, 0.6094 * sum, 0.0820 * sum));
        p = {};
        p.mode = 1;
        p.hue = 120; // the other way round
        QVERIFY(near(balanceF(p, x), 0.5, 0.9, 0.2));
    }

    // PSH§1.2: every parameter on the generated image, unfiltered (each frame pixel shows one
    // texel colour): the frame is round(255 · clamp(f(texel))) within 1 level.
    void law_data()
    {
        QTest::addColumn<Balance>("balance");
        auto row = [](const Balance &b) {
            QTest::newRow(qPrintable(QStringLiteral("%1 / %2 / %3 / %4 mode %5").arg(b.brightness).arg(b.contrast).arg(b.saturation).arg(b.hue).arg(b.mode))) << b;
        };
        row({});
        for (double b : {0.0, 25.0, 50.0, 76.0, 150.0, 416.4, 1000.0})
            row({b, 100, 100, 0, 0});
        for (double c : {-1000.0, -200.0, -100.0, -50.0, 0.0, 50.0, 83.7, 150.0, 200.0, 400.0, 1000.0})
            row({100, c, 100, 0, 0});
        for (double s : {-1000.0, -100.0, -50.0, 0.0, 30.0, 60.0, 120.0, 200.0, 400.0, 1000.0})
            row({100, 100, s, 0, 0});
        for (double h : {10.0, 19.0, 45.0, 60.0, 90.0, 120.0, 180.0, 240.0, 270.0, 300.0, 350.0, 360.0})
            row({100, 100, 100, h, 0});
        // Pairs that separate the orders and the clamps.
        row({200, 50, 100, 0, 0});
        row({50, 200, 100, 0, 0});
        row({200, 100, 0, 0, 0});
        row({100, 200, 0, 0, 0});
        row({100, 200, 100, 90, 0});
        row({100, 100, 0, 90, 0});
        row({100, 100, 200, 45, 0});
        row({100, 100, -100, 180, 0});
        row({150, 150, 150, 30, 0});
        row({300, 30, 30, 300, 0});
        // The users' settings (PSH§1.2).
        row({76, 100, 100, 19, 0});
        row({416.4, 83.7, 100, 0, 0});
        row({416.4, 83.7, 60, 10, 0});
        row({416.4, 83.7, 120, 19, 0});
        row({416.4, 83.7, 0, 0, 0});
        row({76, 100, 120, 19, 0});
        row({76, 100, 0, 19, 0});
        row({76, 100, 60, 19, 0});
        row({76, 83.7, 60, 19, 0});
        row({100, 100, 60, 10, 0});
        // Mode 1.
        row({100, 100, 100, 0, 1});
        row({50, 100, 100, 0, 1});
        row({100, 50, 100, 0, 1});
        row({100, 0, 100, 0, 1});
        row({100, -100, 100, 0, 1});
        row({100, 200, 100, 0, 1});
        row({100, 100, 0, 0, 1});
        row({100, 100, 100, 90, 1});
        row({100, 150, 50, 45, 1});
        row({200, 0, 100, 0, 1});
        row({100, 100, 200, 30, 1});
        row({76, 83.7, 60, 19, 1});
    }
    void law()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(Balance, balance);
        Session s;
        QString c;
        const QString sc = textured(s, &c);
        setBalance(s, c, balance);
        const Drawn d = drawn(s, sc);
        QVERIFY(d.frame.ok);
        QVERIFY2(d.frame.approximations.isEmpty(), qPrintable(d.frame.approximations.join(u'\n')));
        const Diff diff = compare(d, balance);
        QVERIFY2(diff.compared > 200000, qPrintable(QString::number(diff.compared)));
        QVERIFY2(diff.max <= 1, qPrintable(diff.where));
        if (balance.brightness == 76 && balance.hue == 19 && balance.saturation == 100 && balance.contrast == 100)
            grab(d.frame.image, "colourbalance_76_100_100_19");
        if (balance.saturation == 0 && balance.brightness == 100 && balance.contrast == 100 && balance.hue == 0)
            grab(d.frame.image, balance.mode ? "colourbalance_saturation0_mode1" : "colourbalance_saturation0");
        if (balance.mode == 1 && balance.brightness == 76)
            grab(d.frame.image, "colourbalance_76_83.7_60_19_mode1");
        if (balance.mode == 0 && balance.brightness == 100 && balance.contrast == 100 && balance.saturation == 100 && balance.hue == 0)
            grab(d.frame.image, "colourbalance_defaults");
    }

    // PSH§1.2 "Without texture": the sample is white — Saturation and Hue do nothing at all, and
    // Brightness and Contrast are one gain B · (1 + C) / 2 on the material colour, clamped.
    void untextured()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = s.newScene();
        const QString g = s.container(sc, QStringLiteral("g"));
        const int colours[8][3] = {{0, 0, 0}, {64, 64, 64}, {128, 128, 128}, {255, 255, 255}, {255, 0, 0}, {0, 128, 255}, {200, 100, 50}, {30, 220, 140}};
        // Eight 60 × 60 patches in a row; their centres in the frame.
        QList<QPoint> centres;
        for (int i = 0; i < 8; ++i) {
            const double x = -280 + 80 * i;
            const QString k = s.rect(sc, QStringLiteral("p%1").arg(i), 60, 60, x, 0, 0, g);
            unlitMaterial(s, k, colours[i][0] / 255.0, colours[i][1] / 255.0, colours[i][2] / 255.0);
            const render::CameraParams cam = *s.mirror(sc).camera(1);
            const auto p = render::CameraParams::ndcToPixel(cam.projectNdc({x, 0, 0}), W, H);
            centres << QPoint(int(p[0]), int(p[1]));
        }
        const Frame base = frame(s, sc);
        QVERIFY(base.ok);
        for (int i = 0; i < 8; ++i) {
            const QRgb px = base.image.pixel(centres[i]);
            QVERIFY2(std::abs(qRed(px) - colours[i][0]) <= 1 && std::abs(qGreen(px) - colours[i][1]) <= 1 && std::abs(qBlue(px) - colours[i][2]) <= 1 && qAlpha(px) == 255,
                     qPrintable(QStringLiteral("patch %1: %2").arg(i).arg(px, 0, 16)));
        }
        // Saturation and Hue: the identical frame.
        for (const Balance &b : {Balance{100, 100, -1000, 0, 0}, Balance{100, 100, 0, 0, 0}, Balance{100, 100, 400, 0, 0}, Balance{100, 100, 100, 90, 0},
                                 Balance{100, 100, 100, 180, 0}, Balance{100, 100, 30, 300, 0}}) {
            setBalance(s, g, b);
            const Frame f = frame(s, sc);
            int worst = 0;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const QRgb a = f.image.pixel(x, y), e = base.image.pixel(x, y);
                    worst = std::max({worst, std::abs(qRed(a) - qRed(e)), std::abs(qGreen(a) - qGreen(e)), std::abs(qBlue(a) - qBlue(e)), std::abs(qAlpha(a) - qAlpha(e))});
                }
            // The matrix leaves white unchanged up to float rounding (a level only on an exact half).
            QVERIFY2(worst <= 1, qPrintable(QStringLiteral("saturation %1 hue %2: %3 levels").arg(b.saturation).arg(b.hue).arg(worst)));
            QVERIFY(f.approximations.isEmpty());
        }
        // One gain on the colour; black stays black at every contrast.
        for (const Balance &b : {Balance{50, 100, 100, 0, 0}, Balance{200, 100, 100, 0, 0}, Balance{416.4, 100, 100, 0, 0}, Balance{100, 0, 100, 0, 0},
                                 Balance{100, -100, 100, 0, 0}, Balance{100, 200, 100, 0, 0}, Balance{100, 50, 100, 0, 0}, Balance{200, 50, 100, 0, 0},
                                 Balance{416.4, 83.7, 60, 10, 0}, Balance{1000, -90, 100, 0, 0}, Balance{30, 1000, 100, 0, 0}}) {
            setBalance(s, g, b);
            const Frame f = frame(s, sc);
            const double gain = b.brightness / 100 * (1 + b.contrast / 100) / 2;
            for (int i = 0; i < 8; ++i) {
                const QRgb px = f.image.pixel(centres[i]);
                const int got[3] = {qRed(px), qGreen(px), qBlue(px)};
                for (int ch = 0; ch < 3; ++ch) {
                    const double want = std::clamp(colours[i][ch] / 255.0 * gain, 0.0, 1.0) * 255.0;
                    QVERIFY2(std::abs(got[ch] - want) <= 1.0 + 1e-6, qPrintable(QStringLiteral("B %1 C %2 patch %3 channel %4: %5, law %6")
                                                                                   .arg(b.brightness).arg(b.contrast).arg(i).arg(ch).arg(got[ch]).arg(want)));
                }
                QCOMPARE(qAlpha(px), 255);
            }
        }
    }

    // PSH§1.2 "Texture alpha": Mode 0 multiplies the contrast translation by the texture's alpha;
    // the output alpha is the input alpha in every mode.
    void alphaTexture()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        QString c;
        const QString sc = textured(s, &c, true);
        const Frame base = frame(s, sc);
        QVERIFY(base.ok);
        for (const Balance &b : {Balance{}, Balance{100, 50, 100, 0, 0}, Balance{100, 0, 100, 0, 0}, Balance{100, -100, 100, 0, 0}, Balance{200, 100, 100, 0, 0},
                                 Balance{100, 200, 100, 0, 0}, Balance{100, 100, 0, 0, 0}, Balance{100, 100, 100, 120, 0}, Balance{76, 83.7, 60, 19, 0},
                                 Balance{100, 100, 100, 0, 1}, Balance{100, 50, 100, 0, 1}, Balance{100, 0, 100, 0, 1}, Balance{100, 200, 100, 0, 1},
                                 Balance{100, -100, 100, 0, 1}}) {
            setBalance(s, c, b);
            const Drawn d = drawn(s, sc);
            const Diff diff = compare(d, b);
            QVERIFY2(diff.compared > 200000 && diff.max <= 1,
                     qPrintable(QStringLiteral("B %1 C %2 S %3 H %4 mode %5: %6").arg(b.brightness).arg(b.contrast).arg(b.saturation).arg(b.hue).arg(b.mode).arg(diff.where)));
            for (int y = 0; y < H; y += 3)
                for (int x = 0; x < W; x += 3)
                    QCOMPARE(qAlpha(d.frame.image.pixel(x, y)), qAlpha(base.image.pixel(x, y)));
        }
    }

    // PSH§1.2 "Operand", §1.4: the lit / material colour multiplies the filtered sample —
    // clamp(k · f(tex)), not f(k · tex) —; the material alpha does not enter the translation.
    void colourFactor()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        const QList<Balance> cases{Balance{100, 50, 100, 0, 0}, Balance{100, 0, 100, 0, 0}, Balance{100, 100, 0, 0, 0}, Balance{100, 100, 100, 120, 0},
                                   Balance{200, 100, 100, 0, 0}, Balance{76, 83.7, 60, 19, 0}, Balance{416.4, 83.7, 100, 0, 0}};
        // Unlit colour 1 0.5 0.25, then with MATERIAL*ALPHA 50.
        {
            Session s;
            QString c;
            const QString sc = textured(s, &c);
            unlitMaterial(s, c, 1, 0.5, 0.25);
            for (const double alpha : {1.0, 0.5}) {
                if (alpha != 1.0)
                    s.run(c + QStringLiteral("*MATERIAL*ALPHA SET 50"));
                for (const Balance &b : cases) {
                    setBalance(s, c, b);
                    const Drawn d = drawn(s, sc);
                    const Diff diff = compare(d, b, [&](int, int) { return Rgba{1, 0.5, 0.25, alpha}; });
                    QVERIFY2(diff.compared > 200000 && diff.max <= 1, qPrintable(QStringLiteral("unlit, alpha %1, B %2 C %3 S %4 H %5: %6")
                                                                                     .arg(alpha).arg(b.brightness).arg(b.contrast).arg(b.saturation).arg(b.hue).arg(diff.where)));
                    QVERIFY(d.frame.approximations.isEmpty());
                    // Not the filter of the final colour: f(k · tex) differs by many levels.
                    if (b.saturation == 0 && alpha == 1.0) {
                        const render::DrawItem *item = texturedItem(d.scene);
                        const TexelMap map = texelMap(*item, d.scene.camera);
                        const Lookup tex = lookupOf(*item);
                        int far = 0;
                        for (int y = 5; y < H; y += 10)
                            for (int x = 5; x < W; x += 10) {
                                const auto st = map.st(x, y);
                                Rgba t = tex.at(st[0], st[1]);
                                t[1] *= 0.5;
                                t[2] *= 0.25;
                                const Rgba wrong = balanceFrame(b, t);
                                far = std::max(far, int(std::abs(qGreen(d.frame.image.pixel(x, y)) - wrong[1])));
                            }
                        QVERIFY2(far > 25, qPrintable(QString::number(far)));
                    }
                }
            }
        }
        // A lit material: the colour without texture is the lit colour, read from the same
        // rectangle drawn without its image (8-bit, so the product is known to 2 levels at gain 2).
        {
            Session s, plain;
            QString c;
            const QString sc = textured(s, &c);
            const QString sp = plain.newScene();
            const QString cp = plain.rect(sp, QStringLiteral("full"), 100, 100);
            plain.run(cp + QStringLiteral("*TRANSFORMATION*SCALING SET 8 6 1"));
            for (Session *x : {&s, &plain}) {
                const QString k = x == &s ? c : cp;
                x->run(k + QStringLiteral("*MATERIAL CREATE"));
                x->run(k + QStringLiteral("*MATERIAL*DIFFUSE SET 1 0.5 0.25"));
                x->run(k + QStringLiteral("*MATERIAL*AMBIENT SET 0.3 0.3 0.3"));
            }
            const Frame lit = frame(plain, sp);
            QVERIFY(lit.ok);
            const QRgb mid = lit.image.pixel(320, 180);
            QVERIFY2(qRed(mid) > qGreen(mid) + 20 && qGreen(mid) > qBlue(mid) + 10 && qRed(mid) < 250, qPrintable(QString::number(mid, 16)));
            for (const Balance &b : {Balance{100, 50, 100, 0, 0}, Balance{100, 100, 100, 120, 0}, Balance{200, 100, 100, 0, 0}, Balance{100, 100, 0, 0, 0}}) {
                setBalance(s, c, b);
                const Drawn d = drawn(s, sc);
                const Diff diff = compare(d, b, [&](int x, int y) {
                    const QRgb k = lit.image.pixel(x, y);
                    return Rgba{qRed(k) / 255.0, qGreen(k) / 255.0, qBlue(k) / 255.0, 1};
                });
                QVERIFY2(diff.compared > 200000 && diff.max <= 2, qPrintable(QStringLiteral("lit, B %1 C %2 S %3 H %4: %5")
                                                                                 .arg(b.brightness).arg(b.contrast).arg(b.saturation).arg(b.hue).arg(diff.where)));
            }
        }
    }

    // PSH§1.2 "Texture filter": the law is applied to the filtered sample (bilinear magnification).
    void filteredTexture()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        for (const char *quality : {"LINEAR", "MIPMAP"}) {
            Session s;
            QString c;
            const QString sc = textured(s, &c, false, quality);
            for (const Balance &b : {Balance{100, 50, 100, 45, 0}, Balance{76, 83.7, 60, 19, 0}}) {
                setBalance(s, c, b);
                const Drawn d = drawn(s, sc);
                const Diff diff = compare(d, b);
                // The card's bilinear weights have 8 fractional bits: one more level where
                // neighbouring texels differ by the full range (the image's wrap border and blocks).
                QVERIFY2(diff.compared > 200000 && diff.max <= 2, qPrintable(QLatin1String(quality) + QStringLiteral(": ") + diff.where));
            }
        }
    }

    // PSH§1.4: the container's drawing and all its descendants; siblings untouched; the nearest
    // ACTIVE shader wins (no product), also one of another class; an inactive one inherits.
    void hierarchy()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = s.newScene();
        const QString g = s.container(sc, QStringLiteral("g"));
        auto patch = [&](const QString &name, double x, int grey, const QString &parent) {
            const QString k = s.rect(sc, name, 60, 60, x, 0, 0, parent);
            unlitMaterial(s, k, grey / 255.0, grey / 255.0, grey / 255.0);
            return k;
        };
        const render::CameraParams cam = *s.mirror(sc).camera(1);
        auto at = [&](const Frame &f, double x) {
            const auto p = render::CameraParams::ndcToPixel(cam.projectNdc({x, 0, 0}), W, H);
            return qRed(f.image.pixel(int(p[0]), int(p[1])));
        };
        const QString a = patch(QStringLiteral("a"), -200, 128, g);    // plain child
        const QString k = patch(QStringLiteral("k"), -100, 128, g);    // child with its own shader
        const QString m = patch(QStringLiteral("m"), 100, 255, g);     // child with a SoftMask (in its opaque half)
        const QString deep = patch(QStringLiteral("deep"), 300, 200, k); // grandchild under k, at x = 200 in the scene
        const QString sib = patch(QStringLiteral("sib"), 0, 128, {});  // sibling of g
        Q_UNUSED(a);
        Q_UNUSED(deep);
        auto near = [](int got, double want) { return std::abs(got - want) <= 1.0; };
        Frame f = frame(s, sc);
        QVERIFY(near(at(f, -200), 128) && near(at(f, -100), 128) && near(at(f, 100), 255) && near(at(f, 200), 200) && near(at(f, 0), 128));
        // The shader on the group: every descendant × 0.5, the sibling unchanged.
        setBalance(s, g, {50, 100, 100, 0, 0});
        f = frame(s, sc);
        QVERIFY(near(at(f, -200), 64) && near(at(f, -100), 64) && near(at(f, 100), 127.5) && near(at(f, 200), 100));
        QCOMPARE(at(f, 0), 128);
        QVERIFY(f.approximations.isEmpty());
        // k's own active shader replaces the inherited one (× 2, not × 1) — for its subtree too.
        setBalance(s, k, {200, 100, 100, 0, 0});
        f = frame(s, sc);
        QVERIFY2(near(at(f, -100), 255) && near(at(f, 200), 255), qPrintable(QStringLiteral("%1 %2").arg(at(f, -100)).arg(at(f, 200))));
        QVERIFY(near(at(f, -200), 64));
        // Inactive: inherits the group's.
        s.run(k + QStringLiteral("*SHADER*ACTIVE SET 0"));
        f = frame(s, sc);
        QVERIFY(near(at(f, -100), 64) && near(at(f, 200), 100));
        // An active shader of another class replaces the inherited colour balance too.
        s.run(m + QStringLiteral("*SHADER SET BUILT_IN*SHADER*SoftMask"));
        f = frame(s, sc);
        QCOMPARE(at(f, 100), 255);
        s.run(m + QStringLiteral("*SHADER*ACTIVE SET 0"));
        f = frame(s, sc);
        QVERIFY(near(at(f, 100), 127.5));
        // The group's shader inactive, k's active: only k's subtree changes.
        s.run(g + QStringLiteral("*SHADER*ACTIVE SET 0"));
        s.run(k + QStringLiteral("*SHADER*ACTIVE SET 1"));
        f = frame(s, sc);
        QVERIFY(near(at(f, -200), 128) && near(at(f, -100), 255) && near(at(f, 200), 255) && near(at(f, 100), 255) && near(at(f, 0), 128));
        // The only shader inactive: the frame without shader.
        s.run(k + QStringLiteral("*SHADER*ACTIVE SET 0"));
        const Frame off = frame(s, sc);
        s.run(k + QStringLiteral("*SHADER DELETE"));
        s.run(g + QStringLiteral("*SHADER DELETE"));
        s.run(m + QStringLiteral("*SHADER DELETE"));
        QVERIFY(off.image == frame(s, sc).image);
    }

    // PSH§1.4 "Classic text": as without texture — the glyphs only supply coverage.
    void classicText()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        const QString ttf = dejaVuPath();
        if (ttf.isEmpty())
            QSKIP("DejaVuSans.ttf not found (set OBC_DEJAVU_SANS)");
        Session s;
        const QString imported = s.run(QStringLiteral("FONT IMPORT \"/f\" cb_dv \"%1\"").arg(ttf));
        QVERIFY2(!imported.startsWith(QLatin1String("ERROR")), qPrintable(imported));
        const auto font = s.store->idOf(QStringLiteral("/f/cb_dv"));
        QVERIFY(font);
        const QString sc = s.newScene();
        const QString t = s.container(sc, QStringLiteral("t"));
        s.run(t + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        s.run(t + QStringLiteral("*GEOM*FONT SET ") + font->toEngineString(true));
        s.run(t + QStringLiteral("*GEOM*TEXT SET HHHH"));
        s.run(t + QStringLiteral("*TRANSFORMATION*POSITION SET -150 -30 0"));
        s.run(t + QStringLiteral("*TRANSFORMATION*SCALING SET 3 3 1"));
        unlitMaterial(s, t, 1, 0.5, 0.25);
        const Frame base = frame(s, sc);
        QVERIFY(base.ok);
        int solid = 0, edge = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int a = qAlpha(base.image.pixel(x, y));
                solid += a == 255;
                edge += a > 0 && a < 255;
            }
        QVERIFY2(solid > 500, qPrintable(QStringLiteral("%1 solid, %2 edge pixels").arg(solid).arg(edge)));
        struct Case { Balance b; double gain; };
        const Case cases[] = {{{}, 1},
                              {{50, 100, 100, 0, 0}, 0.5},
                              {{100, 0, 100, 0, 0}, 0.5},
                              {{100, -100, 100, 0, 0}, 0},
                              {{100, 50, 100, 0, 0}, 0.75},
                              {{100, 100, 100, 120, 0}, 1},
                              {{100, 100, 0, 0, 0}, 1},
                              {{200, 100, 100, 0, 0}, 2}};
        QImage half;
        for (const Case &k : cases) {
            setBalance(s, t, k.b);
            const Frame f = frame(s, sc);
            QVERIFY(f.ok);
            QVERIFY2(f.approximations.isEmpty(), qPrintable(f.approximations.join(u'\n')));
            int worst = 0;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const QRgb b = base.image.pixel(x, y), p = f.image.pixel(x, y);
                    QCOMPARE(qAlpha(p), qAlpha(b)); // the coverage is untouched
                    const double a = qAlpha(b) / 255.0;
                    const double colour[3] = {1, 0.5, 0.25};
                    const int got[3] = {qRed(p), qGreen(p), qBlue(p)};
                    for (int ch = 0; ch < 3; ++ch) {
                        const double want = std::clamp(colour[ch] * k.gain, 0.0, 1.0) * a * 255.0;
                        worst = std::max(worst, int(std::ceil(std::abs(got[ch] - want) - 0.5 - 1e-6)));
                    }
                }
            QVERIFY2(worst <= 1, qPrintable(QStringLiteral("B %1 C %2 S %3 H %4: %5 levels").arg(k.b.brightness).arg(k.b.contrast).arg(k.b.saturation).arg(k.b.hue).arg(worst)));
            // Brightness 50 and Contrast 0 give the identical frame.
            if (k.b.brightness == 50)
                half = f.image;
            if (k.b.contrast == 0)
                QVERIFY(f.image == half);
        }
    }

    // PSH§1.5: the commands, their clamps and replies.
    void commands()
    {
        Session s;
        const QString sc = s.newScene();
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        const QString S = c + QStringLiteral("*SHADER");
        QCOMPARE(s.run(S + QStringLiteral(" SET BUILT_IN*SHADER*FilterColorBalance")), QString());
        QCOMPARE(s.run(S + QStringLiteral(" GET")), S + QStringLiteral("*FilterColorBalance"));
        QCOMPARE(s.run(S + QStringLiteral("*ACTIVE GET")), QStringLiteral("1"));
        const QString defaults = QStringLiteral("{ 100.000000 1 1 1 }  { 100.000000 1 1 1 }  { 100.000000 1 1 1 }  { 0.000000 1 1 1 }  { {} 1}");
        QCOMPARE(s.run(S + QStringLiteral("*DATA GET_WITH_ESCAPED_CHARS")).trimmed(), defaults);
        QCOMPARE(s.run(S + QStringLiteral("*DATA GET")).trimmed(), defaults);
        QCOMPARE(s.run(S + QStringLiteral("*Mode GET")), QStringLiteral("0"));
        struct SetGet { const char *name, *set, *get; };
        const SetGet table[] = {
            {"Brightness", "-5", "0"},      {"Brightness", "1001", "1000"},   {"Brightness", "5000", "1000"}, {"Brightness", "416.4", "416.4"},
            {"Brightness", "1e2", "100"},   {"Brightness", "12,5", "12"},     {"Brightness", "", "100"},      {"Contrast", "-1001", "-1000"},
            {"Contrast", "-5000", "-1000"}, {"Contrast", "1001", "1000"},     {"Contrast", "83.7", "83.7"},   {"Contrast", "", "100"},
            {"Saturation", "-1001", "-1000"}, {"Saturation", "1001", "1000"}, {"Saturation", "60", "60"},     {"Saturation", "", "100"},
            {"Hue", "-1", "0"},             {"Hue", "-10", "0"},              {"Hue", "361", "360"},          {"Hue", "720", "360"},
            {"Hue", "19.5", "19.5"},        {"Hue", "", "0"},                 {"Mode", "1", "1"},             {"Mode", "2", "1"},
            {"Mode", "-1", "0"},            {"Mode", "5", "1"},               {"Mode", "", "0"},              {"Mode", "1.5", "1"},
        };
        for (const SetGet &t : table) {
            const QString p = S + u'*' + QLatin1String(t.name);
            QVERIFY2(s.run(p + QStringLiteral(" SET ") + QLatin1String(t.set)).isEmpty(), t.name);
            QVERIFY2(s.run(p + QStringLiteral(" GET")) == QLatin1String(t.get),
                     qPrintable(QStringLiteral("%1 SET %2 → %3").arg(QLatin1String(t.name), QLatin1String(t.set), s.run(p + QStringLiteral(" GET")))));
        }
        // Text: an error, the value kept.
        for (const char *name : {"Brightness", "Mode"}) {
            const QString p = S + u'*' + QLatin1String(name);
            const QString before = s.run(p + QStringLiteral(" GET"));
            QCOMPARE(s.run(p + QStringLiteral(" SET abc")), QStringLiteral("ERROR <%1 SET abc > : internal error").arg(p));
            QCOMPARE(s.run(p + QStringLiteral(" GET")), before);
        }
        // Mode is answered but listed nowhere: not in DATA, not in the descriptor.
        QCOMPARE(s.run(S + QStringLiteral("*Mode GET")), QStringLiteral("1"));
        QCOMPARE(s.run(S + QStringLiteral("*DATA*Mode GET")), QStringLiteral("1"));
        s.run(S + QStringLiteral("*Brightness SET 76"));
        QCOMPARE(s.run(S + QStringLiteral("*DATA*Brightness GET")), QStringLiteral("76"));
        QCOMPARE(s.run(S + QStringLiteral("*FilterColorBalance*Brightness GET")), QStringLiteral("76"));
        QCOMPARE(s.run(S + QStringLiteral("*DATA GET_WITH_ESCAPED_CHARS")).trimmed(),
                 QStringLiteral("{ 76.000000 1 1 1 }  { 100.000000 1 1 1 }  { 100.000000 1 1 1 }  { 0.000000 1 1 1 }  { {} 1}"));
        const QString d = s.run(QStringLiteral("BUILT_IN*SHADER*FilterColorBalance*PARAMETER GET_WITH_ESCAPED_CHARS"));
        QVERIFY2(d.startsWith(QStringLiteral("{ \"Brightness\" \"Brightness\" FLOAT 100.000000 0.000000 1000.000000 } { \"Contrast\" \"Contrast\" FLOAT 100.000000 -1000.000000 1000.000000 } "
                                             "{ \"Saturation\" \"Saturation\" FLOAT 100.000000 -1000.000000 1000.000000 } { \"Hue\" \"Hue\" FLOAT 0.000000 0.000000 360.000000 } { \"info\" \"\" INFO ")),
                 qPrintable(d));
        QVERIFY(!d.contains(QLatin1String("Mode")) && !d.contains(QLatin1String("uMatrix")));
        // What is no property.
        for (const char *name : {"Nope", "info", "uTextureColor", "uMatrix0", "FilterColorBalance"})
            QCOMPARE(s.run(S + u'*' + QLatin1String(name) + QStringLiteral(" GET")), QStringLiteral("ERROR <%1*%2 GET > : invalid command GET").arg(S, QLatin1String(name)));
        // A second SHADER SET replaces the first: the defaults again.
        QCOMPARE(s.run(S + QStringLiteral(" SET BUILT_IN*SHADER*FilterColorBalance")), QString());
        QCOMPARE(s.run(S + QStringLiteral("*Brightness GET")), QStringLiteral("100"));
        QCOMPARE(s.run(S + QStringLiteral("*Mode GET")), QStringLiteral("0"));
    }

    // PSH§1.6: 0336 directly before 0335, the parameter block in the measured order with the
    // hidden Mode (kind 5, 062D) and the uniforms, and the same bytes after load + save.
    void storedForm()
    {
        using namespace native::el;
        using softmask::containerNamed;
        using softmask::dataOf;
        Session s;
        const QString sc = s.newScene();
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        const QString fresh = s.rect(sc, QStringLiteral("fresh"), 10, 10);
        setBalance(s, c, {76, 83.7, 60, 19, 1});
        setBalance(s, fresh, {});
        s.run(fresh + QStringLiteral("*SHADER*ACTIVE SET 0"));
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
        QCOMPARE(getString(kid(inst, 0x0623)), QStringLiteral("FilterColorBalance"));
        QCOMPARE(kid(inst, 0x0621)->payload(), QByteArray(1, '\1'));
        struct P { const char *name; quint32 kind; quint16 value; };
        const P order[] = {{"Brightness", 1, 0x062A}, {"Contrast", 1, 0x062A}, {"Saturation", 1, 0x062A}, {"Hue", 1, 0x062A}, {"Mode", 5, 0x062D},
                           {"uMatrix0", 21, 0}, {"uMatrix1", 21, 0}, {"uMatrix2", 21, 0}, {"uMatrix3", 21, 0}, {"uTextureColor", 21, 0}, {"info", 10, 0}};
        auto valuesOf = [&](const codec::Element *block, QHash<QString, QByteArray> *values) {
            size_t i = 0;
            for (const P &p : order) {
                if (i + 1 >= block->children.size() || block->children[i].id != 0x062E || getString(&block->children[i]) != QLatin1String(p.name)
                    || block->children[i + 1].id != 0x0631 || getU32(&block->children[i + 1]) != p.kind)
                    return false;
                i += 2;
                if (p.value) {
                    if (i >= block->children.size() || block->children[i].id != p.value)
                        return false;
                    values->insert(QLatin1String(p.name), block->children[i].payload());
                    ++i;
                }
            }
            return i == block->children.size();
        };
        QHash<QString, QByteArray> values;
        QVERIFY(valuesOf(kid(inst, 0x0624), &values));
        QCOMPARE(values.value(QStringLiteral("Brightness")), QByteArray::fromHex("00009842")); // 76
        QCOMPARE(values.value(QStringLiteral("Contrast")), QByteArray::fromHex("6666A742"));   // 83.7
        QCOMPARE(values.value(QStringLiteral("Saturation")), QByteArray::fromHex("00007042")); // 60
        QCOMPARE(values.value(QStringLiteral("Hue")), QByteArray::fromHex("00009841"));        // 19
        QCOMPARE(values.value(QStringLiteral("Mode")), QByteArray::fromHex("01000000"));
        // A new instance at its defaults, inactive: 0336 [00], Mode 0.
        const codec::Element *kf = containerNamed(&root, QStringLiteral("fresh"));
        QVERIFY(kf && kid(kf, 0x0336));
        QCOMPARE(kid(kf, 0x0336)->payload(), QByteArray(1, '\0'));
        QHash<QString, QByteArray> fv;
        QVERIFY(valuesOf(kid(kid(kid(kf, 0x0335), 0x0A80), 0x0624), &fv));
        QCOMPARE(fv.value(QStringLiteral("Brightness")), QByteArray::fromHex("0000C842")); // 100
        QCOMPARE(fv.value(QStringLiteral("Hue")), QByteArray::fromHex("00000000"));
        QCOMPARE(fv.value(QStringLiteral("Mode")), QByteArray::fromHex("00000000"));

        // Loaded and saved again: the same container bytes; the values answer (the stored f32).
        const QString l = s.load(*item);
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString lc = s.named(l, QStringLiteral("full"));
        QCOMPARE(s.run(lc + QStringLiteral("*SHADER*Brightness GET")), QStringLiteral("76"));
        QCOMPARE(s.run(lc + QStringLiteral("*SHADER*Mode GET")), QStringLiteral("1"));
        QCOMPARE(s.run(lc + QStringLiteral("*SHADER*ACTIVE GET")), QStringLiteral("1"));
        QCOMPARE(s.run(s.named(l, QStringLiteral("fresh")) + QStringLiteral("*SHADER*ACTIVE GET")), QStringLiteral("0"));
        QVERIFY(s.run(lc + QStringLiteral("*SHADER*DATA GET_WITH_ESCAPED_CHARS")).startsWith(QStringLiteral("{ 76.000000 1 1 1 }  { 83.699997 1 1 1 }  { 60.000000 1 1 1 }  { 19.000000 1 1 1 }")));
        const auto again = s.save(l, QStringLiteral("again"));
        QVERIFY(again);
        const codec::Element r2 = dataOf(*again);
        for (const char *name : {"full", "fresh"}) {
            const codec::Element *a = containerNamed(&root, QLatin1String(name)), *b = containerNamed(&r2, QLatin1String(name));
            QVERIFY(a && b);
            QVERIFY2(codec::ElementStream::serialize(*a) == codec::ElementStream::serialize(*b), name);
        }
        // The decoded document round-trips byte for byte.
        const QByteArray data = item->unit("Data")->decoded().raw;
        auto doc = codec::SceneDocument::decode(data, item->referenceIds());
        QVERIFY(doc);
        QVERIFY(doc->encode() == data);
        // The loaded scene draws as the one it was saved from (Mode 1 included).
        if (m_renderer) {
            const Frame a = frame(s, sc), b = frame(s, l);
            QVERIFY(a.ok && b.ok && a.image == b.image);
        }
    }

    // A stored block without a Mode entry (an older writer): Mode 0 (FCB-Q1 [I]), drawn, and
    // saved back unchanged.
    void storedWithoutMode()
    {
        using namespace native::el;
        using softmask::containerNamed;
        using softmask::dataOf;
        Session s;
        QString c;
        const QString sc = s.newScene();
        const QString image = s.addImage(QStringLiteral("ix_rgb"), testImage());
        c = texturedRect(s, sc, QStringLiteral("full"), image, 8, 6);
        setBalance(s, c, {100, 50, 100, 0, 0});
        auto item = s.save(sc, QStringLiteral("old"));
        QVERIFY(item);
        // Drop Mode and the four matrix uniforms from the stored block.
        codec::Element root = dataOf(*item);
        codec::Element *block = const_cast<codec::Element *>(kid(kid(kid(containerNamed(&root, QStringLiteral("full")), 0x0335), 0x0A80), 0x0624));
        QVERIFY(block);
        for (int i = 0; i < int(block->children.size());) {
            const QString n = block->children[size_t(i)].id == 0x062E ? getString(&block->children[size_t(i)]) : QString();
            if (n == QLatin1String("Mode") || n.startsWith(QLatin1String("uMatrix"))) {
                block->removeChild(i);
                while (i < int(block->children.size()) && block->children[size_t(i)].id != 0x062E)
                    block->removeChild(i);
            } else {
                ++i;
            }
        }
        codec::Element stream;
        for (const codec::Element &e : root.children)
            stream.appendChild(e);
        const QByteArray data = codec::ElementStream::serialize(stream);
        auto doc = codec::SceneDocument::decode(data, item->referenceIds());
        QVERIFY(doc);
        QVERIFY(doc->encode() == data);
        const codec::SceneContainer *k = doc->findContainer(QStringLiteral("full"));
        QVERIFY(k && k->shader && k->shader->params.size() == 6);
        if (!m_renderer)
            return;
        render::AssetLibrary lib;
        render::EvalOptions eo;
        eo.animate = false;
        render::LiveOptions lo;
        render::LiveScene live(*doc, &lib, lo);
        const render::LiveNode *n = live.findByName(QStringLiteral("full"));
        QVERIFY(n && n->shader);
        QCOMPARE(n->shader->number(QStringLiteral("Mode")), 0.0);
        const auto stage = live.shaderStage(*n);
        QVERIFY(stage);
        // Contrast 50 in Mode 0: the matrix 0.5 · I and the translation 0.25.
        QCOMPARE(stage->uniforms[0], 0.5f);
        QCOMPARE(stage->uniforms[3], 0.25f);
    }

    // PSH§1.4: in a V4 scene the shader is stored and answered but draws nothing.
    void v4NoEffect()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = s.newScene(true);
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        const Frame before = frame(s, sc);
        setBalance(s, c, {50, 200, 0, 90, 0});
        QCOMPARE(s.run(c + QStringLiteral("*SHADER*Contrast GET")), QStringLiteral("200"));
        const Frame after = frame(s, sc);
        QVERIFY(before.ok && after.ok);
        QVERIFY(before.image == after.image);
    }

    // The stage's uniform rows (what the plugin hands over): the 3 × 3 matrix with the
    // translation in the fourth column; Mode 1 the transposed matrix without translation.
    void uniforms()
    {
        Session s;
        const QString sc = s.newScene();
        const QString c = s.rect(sc, QStringLiteral("full"), 1600, 900);
        for (const Balance &b : {Balance{}, Balance{76, 83.7, 60, 19, 0}, Balance{416.4, 83.7, 120, 19, 1}, Balance{100, -100, 0, 270, 0}}) {
            setBalance(s, c, b);
            render::LiveScene &live = s.mirror(sc).live();
            const render::LiveNode *n = live.findByName(QStringLiteral("full"));
            QVERIFY(n && n->shader);
            const auto stage = live.shaderStage(*n);
            QVERIFY(stage && stage->stageClass && stage->stageClass->name == QLatin1String("FilterColorBalance"));
            QVERIFY(!live.shaderGuessed(*n));
            const Rgba probes[] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {0.3, 0.6, 0.9, 0.5}, {0, 0, 0, 1}, {0, 0, 0, 0}};
            for (const Rgba &x : probes) {
                const std::array<double, 3> want = balanceF(b, x);
                for (int i = 0; i < 3; ++i) {
                    double got = 0;
                    for (int j = 0; j < 4; ++j)
                        got += double(stage->uniforms[size_t(4 * i + j)]) * x[size_t(j)];
                    QVERIFY2(std::abs(got - want[size_t(i)]) < 2e-5, qPrintable(QStringLiteral("%1 against %2").arg(got).arg(want[size_t(i)])));
                }
            }
        }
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
    TstFilterColorBalance test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_filtercolorbalance.moc"
