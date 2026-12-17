// Scene background, render sequence and camera aspect as measured (render/render-sequence.md
// RQ§2, §3): the frame's fill and key per render sequence in V3 and V4 scenes (the spec's tables),
// the additive key, the Key built-in's ALPHA in V4, the FULLSCREEN side effect on the background
// alpha, the camera aspect's projection, its stored fields and the
// icon's size. Scenes made by commands; no recorded data; frames at 640 × 360 of the default
// camera, read as the icon stores them (fill + key, 0 0 0 0 where the key is 0).
#include "MaskTestUtil.h"

#include "native/Persistence.h"

#include <QGuiApplication>

using namespace obc;
using masks::Session;

namespace {

using Rgba = std::array<int, 4>;

Rgba probe(const QImage &img, double x, double y)
{
    const QRgb p = img.pixel(int(std::lround(320 + 0.8683 * x - 0.5)), int(std::lround(180 - 0.8683 * y - 0.5)));
    if (qAlpha(p) == 0)
        return {0, 0, 0, 0};
    return {qRed(p), qGreen(p), qBlue(p), qAlpha(p)};
}

// The probe scene: opaque red, half green, opaque blue + Key, half blue + Key, opaque yellow +
// Key ALPHA 50, and two half rectangles over each other (red, green in front) without Key.
QString probeScene(Session &s, bool v4)
{
    const QString sc = s.newScene(v4);
    masks::colourRect(s, sc, v4, QStringLiteral("r"), 100, 100, -225, 0, 0, QColor::fromRgbF(1, 0, 0, 1));
    masks::colourRect(s, sc, v4, QStringLiteral("g"), 100, 100, -75, 0, 0, QColor::fromRgbF(0, 1, 0, 0.5));
    const QString kb = masks::colourRect(s, sc, v4, QStringLiteral("kb"), 100, 100, 75, 0, 0, QColor::fromRgbF(0, 0, 1, 1));
    const QString kh = masks::colourRect(s, sc, v4, QStringLiteral("kh"), 100, 100, 75, -110, 0, QColor::fromRgbF(0, 0, 1, 0.5));
    const QString ky = masks::colourRect(s, sc, v4, QStringLiteral("ky"), 100, 100, 225, 0, 0, QColor::fromRgbF(1, 1, 0, 1));
    masks::colourRect(s, sc, v4, QStringLiteral("n1"), 100, 100, -225, -110, 0, QColor::fromRgbF(1, 0, 0, 0.5));
    masks::colourRect(s, sc, v4, QStringLiteral("n2"), 100, 100, -175, -110, 10, QColor::fromRgbF(0, 1, 0, 0.5));
    for (const QString &k : {kb, kh, ky})
        s.run(k + QStringLiteral("*KEY SET KEY*KEY"));
    s.run(ky + QStringLiteral("*KEY*ALPHA SET 50"));
    s.run(sc + QStringLiteral("*BACKGROUND*COLOR*COLOR SET 0.2 0.3 0.4"));
    return sc;
}

struct Expect {
    const char *mode;
    int bgAlpha; // -1: as the command leaves it
    Rgba empty, red, half, keyBlue, keyHalf, key50;
    int twoHalfKey;
};

} // namespace

class TstRenderSequence : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    QImage frame(Session &s, const QString &sc)
    {
        masks::DrawOptions o;
        o.samples = 4;
        return masks::draw(*m_renderer, s, sc, o).image;
    }
    void check(bool v4, const Expect &e)
    {
        Session s;
        const QString sc = probeScene(s, v4);
        s.run(sc + QStringLiteral("*BACKGROUND*ALPHA SET ") + QLatin1String(e.mode));
        if (e.bgAlpha >= 0)
            s.run(sc + QStringLiteral("*BACKGROUND*COLOR*ALPHA SET %1").arg(e.bgAlpha));
        const QImage img = frame(s, sc);
        const int tol = v4 ? 2 : 1;
        auto same = [&](const char *what, const Rgba &got, const Rgba &want) {
            for (int k = 0; k < 4; ++k)
                QVERIFY2(std::abs(got[size_t(k)] - want[size_t(k)]) <= tol,
                         qPrintable(QStringLiteral("%1 %2 %3 bgA %4 %5: %6 %7 %8 %9, want %10 %11 %12 %13")
                                        .arg(v4 ? "V4" : "V3", QLatin1String(e.mode)).arg(e.bgAlpha).arg(QLatin1String(what), QString())
                                        .arg(got[0]).arg(got[1]).arg(got[2]).arg(got[3]).arg(want[0]).arg(want[1]).arg(want[2]).arg(want[3])));
        };
        same("empty", probe(img, 0, 110), e.empty);
        same("opaque red", probe(img, -225, 0), e.red);
        same("half green", probe(img, -75, 0), e.half);
        same("opaque blue + Key", probe(img, 75, 0), e.keyBlue);
        same("half blue + Key", probe(img, 75, -110), e.keyHalf);
        same("opaque yellow + Key 50", probe(img, 225, 0), e.key50);
        if (e.twoHalfKey >= 0)
            QVERIFY2(std::abs(probe(img, -200, -110)[3] - e.twoHalfKey) <= tol,
                     qPrintable(QStringLiteral("two halves: key %1, want %2").arg(probe(img, -200, -110)[3]).arg(e.twoHalfKey)));
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frame checks skipped", qPrintable(e));
    }

    // RQ§2.1: V3 — the key adds up, KEY*ALPHA changes nothing, the four non-automatic modes draw
    // the same picture for the same background alpha.
    void v3()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        const Rgba zero{0, 0, 0, 0};
        check(false, {"AUTO_KEY", -1, zero, {255, 0, 0, 255}, {0, 127, 0, 127}, {0, 0, 255, 255}, {0, 0, 127, 127}, {255, 255, 0, 255}, 254});
        check(false, {"AUTO_KEY", 100, zero, {255, 0, 0, 255}, {0, 127, 0, 127}, {0, 0, 255, 255}, {0, 0, 127, 127}, {255, 255, 0, 255}, 254});
        for (const char *m : {"OVERLAY", "VIRTUAL", "BACKGROUND_IMAGE"}) {
            check(false, {m, -1, zero, zero, zero, {0, 0, 255, 255}, {26, 38, 178, 127}, {255, 255, 0, 255}, 0});
            check(false, {m, 50, {51, 76, 102, 127}, {255, 0, 0, 127}, {26, 165, 51, 127}, {0, 0, 255, 255}, {26, 38, 178, 254}, {255, 255, 0, 255}, 127});
            check(false, {m, 100, {51, 76, 102, 255}, {255, 0, 0, 255}, {26, 165, 51, 255}, {0, 0, 255, 255}, {26, 38, 178, 255}, {255, 255, 0, 255}, 255});
        }
        check(false, {"FULLSCREEN", -1, {51, 76, 102, 255}, {255, 0, 0, 255}, {26, 165, 51, 255}, {0, 0, 255, 255}, {26, 38, 178, 255}, {255, 255, 0, 255}, 255});
        check(false, {"FULLSCREEN", 0, zero, zero, zero, {0, 0, 255, 255}, {26, 38, 178, 127}, {255, 255, 0, 255}, 0});
    }

    // RQ§2.2: V4 — the background alpha is ignored, FULLSCREEN keys everything, KEY*ALPHA works.
    void v4()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        const Rgba zero{0, 0, 0, 0};
        check(true, {"AUTO_KEY", -1, zero, {255, 0, 0, 255}, {0, 186, 0, 127}, {0, 0, 255, 255}, {0, 0, 186, 127}, {255, 255, 0, 127}, 191});
        for (const char *m : {"OVERLAY", "VIRTUAL", "BACKGROUND_IMAGE"})
            for (int a : {-1, 50, 100})
                check(true, {m, a, zero, zero, zero, {0, 0, 255, 255}, {89, 108, 217, 127}, {255, 255, 0, 127}, 0});
        for (int a : {-1, 50, 0})
            check(true, {"FULLSCREEN", a, {123, 147, 168, 255}, {255, 0, 0, 255}, {90, 210, 123, 255}, {0, 0, 255, 255}, {89, 108, 217, 255}, {255, 255, 0, 255}, 255});
    }

    // RQ§2 / S§13.1: FULLSCREEN sets BACKGROUND*COLOR*ALPHA to 100, another mode back to 0.
    void fullscreenSideEffect()
    {
        Session s;
        const QString sc = s.newScene();
        QCOMPARE(s.run(sc + QStringLiteral("*BACKGROUND*ALPHA GET")), QStringLiteral("AUTO_KEY"));
        s.run(sc + QStringLiteral("*BACKGROUND*ALPHA SET FULLSCREEN"));
        QCOMPARE(s.run(sc + QStringLiteral("*BACKGROUND*COLOR*ALPHA GET")), QStringLiteral("100"));
        s.run(sc + QStringLiteral("*BACKGROUND*ALPHA SET OVERLAY"));
        QCOMPARE(s.run(sc + QStringLiteral("*BACKGROUND*COLOR*ALPHA GET")), QStringLiteral("0"));
        s.run(sc + QStringLiteral("*BACKGROUND*ALPHA SET BACKGROUND_IMAGE"));
        QCOMPARE(s.run(sc + QStringLiteral("*BACKGROUND*ALPHA GET")), QStringLiteral("BACKGROUND_IMAGE"));
    }

    // RQ§3: the frustum aspect A stretched over the frame, ASPECT_16X9_VERTICAL's field of view,
    // the stored fields and the icon's size.
    void cameraAspect_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<double>("user");
        QTest::addColumn<double>("aspect");
        QTest::addColumn<bool>("cut");
        QTest::addColumn<int>("iconWidth");
        QTest::addColumn<QByteArray>("hfov");
        QTest::newRow("config") << "ASPECT_CONFIG" << 0.0 << 16.0 / 9 << false << 640 << QByteArray::fromHex("fe77914200003442");
        QTest::newRow("4x3") << "ASPECT_4X3" << 0.0 << 4.0 / 3 << false << 480 << QByteArray::fromHex("234a674200003442");
        QTest::newRow("16x9_h") << "ASPECT_16X9_HORIZONTAL" << 0.0 << 16.0 / 9 << false << 640 << QByteArray::fromHex("fd77914200003442");
        QTest::newRow("16x9_v") << "ASPECT_16X9_VERTICAL" << 0.0 << 16.0 / 9 << true << 640 << QByteArray::fromHex("0000000000003442");
        QTest::newRow("user_1") << "ASPECT_USER" << 1.0 << 1.0 << false << 360 << QByteArray::fromHex("0000344200003442");
        QTest::newRow("user_2") << "ASPECT_USER" << 2.0 << 2.0 << false << 720 << QByteArray::fromHex("9d8e9e4200003442");
        QTest::newRow("format") << "ASPECT_FORMAT" << 0.0 << 16.0 / 9 << false << 640 << QByteArray::fromHex("fd77914200003442");
    }
    void cameraAspect()
    {
        QFETCH(QString, mode);
        QFETCH(double, user);
        QFETCH(double, aspect);
        QFETCH(bool, cut);
        QFETCH(int, iconWidth);
        QFETCH(QByteArray, hfov);
        Session s;
        const QString sc = s.newScene();
        masks::colourRect(s, sc, false, QStringLiteral("g"), 100, 100, 0, 0, 0, QColor::fromRgbF(0, 1, 0, 1));
        s.run(sc + QStringLiteral("*CAMERA_ASPECT SET ") + mode);
        if (user > 0)
            s.run(sc + QStringLiteral("*USER_ASPECT SET %1").arg(user));
        QCOMPARE(s.run(sc + QStringLiteral("*CAMERA_ASPECT GET")), mode);
        const render::EvaluatedScene e = masks::evaluate(s, sc);
        QVERIFY(std::abs(e.camera.aspect - aspect) < 1e-6);
        QVERIFY(std::abs(e.camera.fovy - (cut ? 2 * std::atan(std::tan(M_PI / 8) * 0.75) * 180 / M_PI : 45.0)) < 1e-6);
        // Stored: 06B4 the mode, 0278 the derived horizontal value of camera 1.
        const auto item = s.save(sc, QStringLiteral("asp"));
        QVERIFY(item);
        const codec::Element data = softmask::dataOf(*item);
        const codec::Element *g = native::el::path(data.child(0x0690), {0x06B0, 0x06B0});
        QVERIFY(g && g->child(0x06B4));
        const QStringList names{QStringLiteral("ASPECT_CONFIG"), QStringLiteral("ASPECT_4X3"), QStringLiteral("ASPECT_16X9_HORIZONTAL"),
                                QStringLiteral("ASPECT_16X9_VERTICAL"), QStringLiteral("ASPECT_USER"), QStringLiteral("ASPECT_FORMAT")};
        QCOMPARE(qFromLittleEndian<quint32>(g->child(0x06B4)->payload().constData()), quint32(names.indexOf(mode)));
        const codec::Element *cam = native::el::path(data.child(0x0690), {0x06A9, 0x0270});
        QVERIFY(cam && cam->child(0x0278));
        QCOMPARE(cam->child(0x0278)->payload().toHex(), hfov.toHex());
        // The icon: round(360·A) × 360, the frame fitted.
        const QImage icon = native::persist::transparentSceneIcon(QImage(640, 360, QImage::Format_RGBA8888), native::persist::sceneIconAspect(*s.scene(sc)));
        QCOMPARE(icon.size(), QSize(iconWidth, 360));
        if (!m_renderer)
            return;
        // The 100-unit square: 260.5 px high in 1080 lines, 260.5·(16/9)/A wide (RQ§3).
        masks::DrawOptions o;
        o.size = QSize(1920, 1080);
        const QImage f = masks::draw(*m_renderer, s, sc, o).image;
        int x0 = INT_MAX, x1 = -1, y0 = INT_MAX, y1 = -1;
        for (int y = 0; y < f.height(); y += 1)
            for (int x = 0; x < f.width(); ++x)
                if (qGreen(f.pixel(x, y)) > 127)
                    x0 = std::min(x0, x), x1 = std::max(x1, x + 1), y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
        const double h = 260.5 * (cut ? 4.0 / 3 : 1), w = h * (16.0 / 9) / aspect;
        QVERIFY2(std::abs((y1 - y0) - h) <= 2 && std::abs((x1 - x0) - std::min(w, 1920.0)) <= 2,
                 qPrintable(QStringLiteral("square %1 × %2, want %3 × %4").arg(x1 - x0).arg(y1 - y0).arg(w).arg(h)));
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstRenderSequence t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_render_sequence.moc"
