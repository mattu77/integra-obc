// A Noggi with width or height 0, or radii larger than its size (render/geometry-plugins.md
// RP§1.2): the size grows to hold the radii (W = max(width, b0 + b1, b2 + b3), H = max(height,
// b0 + b3, b1 + b2)), a zero-length edge emits its point once, a zero size without radii builds
// nothing. Expectations from the law, V3 and V4 alike; no recorded data.
#include "NoggiZeroSizeTestUtil.h"

#include <QGuiApplication>

using namespace obc;
using namespace obc::noggizero;

namespace {

QMap<QString, double> radii(double b0, double b1, double b2, double b3, QMap<QString, double> more = {})
{
    more.insert(QStringLiteral("bevel_0"), b0);
    more.insert(QStringLiteral("bevel_1"), b1);
    more.insert(QStringLiteral("bevel_2"), b2);
    more.insert(QStringLiteral("bevel_3"), b3);
    if (!more.contains(QStringLiteral("stretch")))
        more.insert(QStringLiteral("stretch"), 0);
    return more;
}

} // namespace

class TstNoggiZeroSize : public QObject
{
    Q_OBJECT

private slots:
    void shapes_data()
    {
        QTest::addColumn<bool>("v4");
        QTest::addColumn<QVariantMap>("params");
        QTest::addColumn<QList<double>>("box"); // x0 x1 y0 y1; empty: nothing built
        QTest::addColumn<int>("vertices");
        auto row = [](const char *name, const QMap<QString, double> &p, QList<double> box, int vertices) {
            QVariantMap m;
            for (auto it = p.cbegin(); it != p.cend(); ++it)
                m.insert(it.key(), it.value());
            for (const bool v4 : {false, true})
                QTest::newRow(qPrintable(QString::fromLatin1(name) + (v4 ? QStringLiteral(" V4") : QStringLiteral(" V3")))) << v4 << m << box << vertices;
        };
        // 4 corners × 12 arc points, fan centre and closing point: 50; each zero-length edge one less.
        row("reference", radii(20, 20, 20, 20), {-50, 50, -50, 50}, 50);
        row("stadium (width 0)", radii(20, 20, 20, 20, {{QStringLiteral("width"), 0}}), {-20, 20, -50, 50}, 48);
        row("stadium (height 0)", radii(20, 20, 20, 20, {{QStringLiteral("height"), 0}}), {-50, 50, -20, 20}, 48);
        row("circle", radii(20, 20, 20, 20, {{QStringLiteral("width"), 0}, {QStringLiteral("height"), 0}}), {-20, 20, -20, 20}, 46);
        row("circle, 3 edge points", radii(20, 20, 20, 20, {{QStringLiteral("width"), 0}, {QStringLiteral("height"), 0}, {QStringLiteral("noEdgePoints"), 3}}),
            {-20, 20, -20, 20}, 18);
        row("radii larger than the height", radii(60, 60, 60, 60, {{QStringLiteral("width"), 0}}), {-60, 60, -60, 60}, 46);
        // b1 = 0: one corner point, which is also b0's last arc point on the top edge.
        row("unequal radii", radii(30, 0, 10, 20, {{QStringLiteral("width"), 0}}), {-15, 15, -50, 50}, 37);
        row("negative width", radii(20, 20, 20, 20, {{QStringLiteral("width"), -30}}), {-20, 20, -50, 50}, 48);
        row("left / bottom", radii(20, 20, 20, 20, {{QStringLiteral("width"), 0}, {QStringLiteral("hAlignment"), 0}, {QStringLiteral("vAlignment"), 0}}),
            {0, 40, 0, 100}, 48);
        row("thin", radii(0, 0, 0, 0, {{QStringLiteral("width"), 1}}), {-0.5, 0.5, -50, 50}, 6);
        row("nothing (width 0)", radii(0, 0, 0, 0, {{QStringLiteral("width"), 0}}), {}, 0);
        row("nothing (both 0)", radii(0, 0, 0, 0, {{QStringLiteral("width"), 0}, {QStringLiteral("height"), 0}}), {}, 0);
        // The band around the stadium: 2 · (points − zero edges + 1).
        row("outline", radii(20, 20, 20, 20, {{QStringLiteral("width"), 0}, {QStringLiteral("geomType"), 1}, {QStringLiteral("outlineWidth"), 3}}),
            {-23, 23, -53.0077, 53.0077}, 94);
    }

    void shapes()
    {
        QFETCH(bool, v4);
        QFETCH(QVariantMap, params);
        QFETCH(QList<double>, box);
        QFETCH(int, vertices);
        QMap<QString, double> p;
        for (auto it = params.cbegin(); it != params.cend(); ++it)
            p.insert(it.key(), it.value().toDouble());
        Session s;
        QString k;
        const QString sc = noggiScene(s, v4, p, 1, &k);
        const Built b = built(s, sc);
        QCOMPARE(b.vertices, vertices);
        if (box.isEmpty()) {
            QVERIFY(!b.box.valid);
            const QStringList got = s.run(k + QStringLiteral("*BOUNDING_BOX GET")).split(u' ', Qt::SkipEmptyParts);
            QCOMPARE(got.size(), 9);
            for (const QString &v : got)
                QCOMPARE(v.toDouble(), 0.0);
            return;
        }
        QCOMPARE(b.primitives, 1);
        QVERIFY(b.box.valid);
        const double got[4] = {b.box.min[0], b.box.max[0], b.box.min[1], b.box.max[1]};
        for (int i = 0; i < 4; ++i)
            QVERIFY2(std::abs(got[i] - box[i]) < 1e-3, qPrintable(QStringLiteral("side %1: %2, want %3").arg(i).arg(got[i]).arg(box[i])));
    }

    // Nothing of a zero-size Noggi without radii reaches the frame; a stadium does.
    void drawn()
    {
        QString e;
        auto renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!renderer)
            QSKIP("no QRhi backend");
        for (const bool v4 : {false, true}) {
            Session s;
            const QString none = noggiScene(s, v4, radii(0, 0, 0, 0, {{QStringLiteral("width"), 0}}));
            QVERIFY(noggicrop::frameBox(masks::draw(*renderer, s, none).image).isEmpty());
            const QString stadium = noggiScene(s, v4, radii(20, 20, 20, 20, {{QStringLiteral("width"), 0}}));
            masks::DrawOptions o;
            o.samples = 4;
            const QList<double> fb = noggicrop::frameBox(masks::draw(*renderer, s, stadium, o).image);
            QCOMPARE(fb.size(), 4);
            QVERIFY2(std::abs(fb[0] + 20) < 0.6 && std::abs(fb[1] - 20) < 0.6 && std::abs(fb[2] + 50) < 0.6 && std::abs(fb[3] - 50) < 0.6,
                     qPrintable(QStringLiteral("%1 %2 %3 %4").arg(fb[0]).arg(fb[1]).arg(fb[2]).arg(fb[3])));
        }
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstNoggiZeroSize t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_noggi_zero_size.moc"
