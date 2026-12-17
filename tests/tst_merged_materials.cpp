// Each pipeline draws only its own materials inside merged geometry too (render/materials-lighting.md
// ML§5a, §5a.1): a group of a Cube with a classic unlit green material and a Cube with an unlit
// V4 Phong (blue), merged with GEOM MERGE 0 0 — a V4 scene draws the classic one white (the
// default V4 material) and the V4 one blue; a V3 scene draws the classic one green and the V4
// one white. Scenes made here; no recorded data.
#include "MaskTestUtil.h"

#include <QGuiApplication>

using namespace obc;
using masks::Session;

class TstMergedMaterials : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    // Colours at the classic and the V4 cube (x = −100 and 100).
    std::pair<QRgb, QRgb> draw(bool v4, bool merge)
    {
        Session s;
        const QString sc = s.newScene(v4);
        const QString g = s.container(sc, QStringLiteral("g"));
        const QString b = s.container(sc, QStringLiteral("b"), g);
        s.run(b + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Cube"));
        s.run(b + QStringLiteral("*TRANSFORMATION*POSITION SET -100 0 0"));
        s.run(b + QStringLiteral("*MATERIAL CREATE"));
        s.run(b + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
        s.run(b + QStringLiteral("*MATERIAL*COLOR SET 0 1 0"));
        const QString c = s.run(sc + QStringLiteral("*TREE CREATE BOTTOM ") + b);
        s.run(c + QStringLiteral("*NAME SET c"));
        s.run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Cube"));
        s.run(c + QStringLiteral("*TRANSFORMATION*POSITION SET 100 0 0"));
        s.run(c + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
        s.run(c + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
        s.run(c + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 0 0 1 1"));
        if (merge)
            [&] { QCOMPARE(s.run(g + QStringLiteral("*GEOM MERGE 0 0")), QString()); }();
        const QImage f = masks::draw(*m_renderer, s, sc).image;
        auto at = [&](double x) { return f.pixel(int(std::lround(320 + 0.8683 * x - 0.5)), 180); };
        return {at(-100), at(100)};
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
    }

    void pipelines_data()
    {
        QTest::addColumn<bool>("v4");
        QTest::addColumn<bool>("merge");
        QTest::newRow("V4") << true << false;
        QTest::newRow("V4 merged") << true << true;
        QTest::newRow("V3") << false << false;
        QTest::newRow("V3 merged") << false << true;
    }
    void pipelines()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        QFETCH(bool, merge);
        const auto [classic, modern] = draw(v4, merge);
        if (QTest::currentTestFailed())
            return;
        const QRgb white = qRgba(255, 255, 255, 255);
        QCOMPARE(classic, v4 ? white : qRgba(0, 255, 0, 255));
        QCOMPARE(modern, v4 ? qRgba(0, 0, 255, 255) : white);
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstMergedMaterials t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_merged_materials.moc"
