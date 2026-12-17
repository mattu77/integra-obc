// The Noggi crop against alignment and stretch as measured (render/geometry-plugins.md RP§1.1):
// the crop box in object units, applied to the centred, sheared shape and moved with the
// alignment; the box of the result and of its pixels (640 × 360, default camera), an inverted
// box draws nothing. The cases are the spec's table; scenes made by commands, no recorded data.
#include "NoggiCropTestUtil.h"

#include <QGuiApplication>

using namespace obc;
using namespace obc::noggicrop;

class TstNoggiCrop : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frame checks skipped", qPrintable(e));
    }

    void table_data()
    {
        QTest::addColumn<double>("stretch");
        QTest::addColumn<int>("h");
        QTest::addColumn<int>("v");
        QTest::addColumn<QList<double>>("crop");
        QTest::addColumn<QList<double>>("box"); // x0 x1 y0 y1
        const QList<double> c1{-30, 40, -20, 45}, c2{-110, 95, -30, 60};
        QTest::newRow("center_middle") << 0.0 << 1 << 1 << c1 << QList<double>{-30, 40, -20, 40};
        QTest::newRow("left_middle") << 0.0 << 0 << 1 << c1 << QList<double>{70, 140, -20, 40};
        QTest::newRow("right_middle") << 0.0 << 2 << 1 << c1 << QList<double>{-130, -60, -20, 40};
        QTest::newRow("center_bottom") << 0.0 << 1 << 0 << c1 << QList<double>{-30, 40, 20, 80};
        QTest::newRow("center_top") << 0.0 << 1 << 2 << c1 << QList<double>{-30, 40, -60, 0};
        QTest::newRow("left_bottom") << 0.0 << 0 << 0 << c1 << QList<double>{70, 140, 20, 80};
        QTest::newRow("right_top") << 0.0 << 2 << 2 << c1 << QList<double>{-130, -60, -60, 0};
        QTest::newRow("st20_left_bottom") << 20.0 << 0 << 0 << c1 << QList<double>{78, 148, 20, 80};
        QTest::newRow("st20_left_top") << 20.0 << 0 << 2 << c1 << QList<double>{62, 132, -60, 0};
        QTest::newRow("st20_right_bottom") << 20.0 << 2 << 0 << c1 << QList<double>{-122, -52, 20, 80};
        QTest::newRow("st20_slant_center") << 20.0 << 1 << 1 << c2 << QList<double>{-106, 95, -30, 40};
        QTest::newRow("st20_slant_left_bottom") << 20.0 << 0 << 0 << c2 << QList<double>{2, 203, 10, 80};
        QTest::newRow("st20_slant_right_top") << 20.0 << 2 << 2 << c2 << QList<double>{-214, -13, -70, 0};
        QTest::newRow("beyond_left_middle") << 0.0 << 0 << 1 << QList<double>{-30, 150, -20, 45} << QList<double>{70, 200, -20, 40};
    }
    void table()
    {
        QFETCH(double, stretch);
        QFETCH(int, h);
        QFETCH(int, v);
        QFETCH(QList<double>, crop);
        QFETCH(QList<double>, box);
        for (bool v4 : {false, true}) {
            Session s;
            Params p;
            p.width = 200;
            p.height = 80;
            p.bevel[0] = p.bevel[1] = p.bevel[2] = p.bevel[3] = 0;
            p.stretch = stretch;
            p.hAlignment = h;
            p.vAlignment = v;
            p.doCrop = true;
            p.cropLeft = crop[0];
            p.cropRight = crop[1];
            p.cropBottom = crop[2];
            p.cropTop = crop[3];
            const QString sc = noggiScene(s, v4, p);
            const render::BoundingBox b = noggiBox(s, sc);
            QVERIFY(b.valid);
            const double got[4] = {b.min[0], b.max[0], b.min[1], b.max[1]};
            for (int i = 0; i < 4; ++i)
                QVERIFY2(std::abs(got[i] - box[i]) < 1e-3, qPrintable(QStringLiteral("%1 side %2: %3, want %4").arg(v4 ? "V4" : "V3").arg(i).arg(got[i]).arg(box[i])));
            if (!m_renderer)
                continue;
            masks::DrawOptions o;
            o.samples = 4;
            const QList<double> f = frameBox(masks::draw(*m_renderer, s, sc, o).image);
            QCOMPARE(f.size(), 4);
            for (int i = 0; i < 4; ++i)
                QVERIFY2(std::abs(f[i] - box[i]) < 0.6, qPrintable(QStringLiteral("%1 frame side %2: %3, want %4").arg(v4 ? "V4" : "V3").arg(i).arg(f[i]).arg(box[i])));
        }
    }

    // Units, not percent: crop ±50 leaves a 100-wide piece whatever the width.
    void units()
    {
        for (double w : {100.0, 200.0, 300.0})
            for (int h : {0, 1, 2}) {
                Session s;
                Params p;
                p.width = w;
                p.height = 80;
                p.bevel[0] = p.bevel[1] = p.bevel[2] = p.bevel[3] = 0;
                p.stretch = 0;
                p.hAlignment = h;
                p.doCrop = true;
                const render::BoundingBox b = noggiBox(s, noggiScene(s, false, p));
                const double x0 = h == 0 ? w / 2 - 50 : h == 1 ? -50 : -w / 2 - 50;
                QVERIFY(std::abs(b.min[0] - x0) < 1e-3 && std::abs(b.max[0] - (x0 + 100)) < 1e-3);
            }
    }

    // The defaults (bevel 10, stretch 10), Left / Bottom: 74 … 144; an inverted box: nothing.
    void defaultsAndInverted()
    {
        {
            Session s;
            Params p;
            p.width = 200;
            p.height = 80;
            p.hAlignment = 0;
            p.vAlignment = 0;
            p.doCrop = true;
            p.cropLeft = -30;
            p.cropRight = 40;
            p.cropBottom = -20;
            p.cropTop = 45;
            const render::BoundingBox b = noggiBox(s, noggiScene(s, false, p));
            QVERIFY(std::abs(b.min[0] - 74) < 1e-3 && std::abs(b.max[0] - 144) < 1e-3);
            QVERIFY(std::abs(b.min[1] - 20) < 1e-3 && std::abs(b.max[1] - 80) < 1e-3);
        }
        Session s;
        Params p;
        p.width = 200;
        p.height = 80;
        p.doCrop = true;
        p.cropLeft = 40;
        p.cropRight = -30;
        const QString sc = noggiScene(s, false, p);
        QVERIFY(!noggiBox(s, sc).valid);
        if (m_renderer)
            QVERIFY(frameBox(masks::draw(*m_renderer, s, sc).image).isEmpty());
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstNoggiCrop t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_noggi_crop.moc"
