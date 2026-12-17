// Two measured rules of the classic (V3) pipeline, with OBC's own data only (generated images,
// expectations computed from the rules):
//  - LINEAR mapping of a non-square image (specs/render/textures.md RT§2.2, QUESTIONS.md R-T4,
//    measured in specs/plugins/b4g.md PB4G§2.1.1): the tile of a w × h image is 100 × 100·h/w
//    object units, TEXTURE*POSITION moves it by 10 units per unit on both axes, TEXTURE*SCALING
//    scales that tile; the image quad (RP§13) shows the image once by the same rule;
//  - the unlit classic material (specs/render/materials-lighting.md RM§3, measured in
//    specs/plugins/shaders.md PSH§1.1): it shows the stored colour 0603 — c after
//    MATERIAL*COLOR SET c (which also stores ambient 0.2·c, diffuse 0.8·c, specular 0),
//    max(D, 0.2·A) after MATERIAL*DIFFUSE SET (S§9.1) — also after save and load.
// The render checks skip when no QRhi backend can be created.
#include "ShaderFilterTestUtil.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QTemporaryDir>

using namespace obc;
using namespace obc::filtertest;

namespace {

QImage wideImage()
{
    QImage wide(32, 16, QImage::Format_RGBA8888);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 32; ++x)
            wide.setPixelColor(x, y, QColor(8 * x, 16 * y, 128));
    return wide;
}

// st of the object point (x, y) by the item's mapping.
std::array<double, 2> stAt(const render::TextureInfo &t, double x, double y)
{
    return {t.affine[0] * x + t.affine[1] * y + t.affine[2], t.affine[3] * x + t.affine[4] * y + t.affine[5]};
}

bool near(double a, double b, double eps = 1e-9)
{
    return std::abs(a - b) <= eps;
}

QString rgb(QRgb p)
{
    return QStringLiteral("%1 %2 %3 %4").arg(qRed(p)).arg(qGreen(p)).arg(qBlue(p)).arg(qAlpha(p));
}

} // namespace

class TstClassicTileUnlit : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    render::EvaluatedScene evaluated(Session &s, const QString &scene)
    {
        render::EvalOptions eo;
        eo.animate = false;
        eo.camera = s.scene(scene)->currentCamera;
        return render::SceneEvaluator::evaluate(s.mirror(scene).live(), eo);
    }
    // The stored classic material of the container named `name` in a saved scene.
    static std::optional<codec::SceneMaterial> storedMaterial(const codec::AssetItem &item, const QString &name)
    {
        const codec::AssetUnit *u = item.unit("Data");
        if (!u)
            return std::nullopt;
        auto doc = codec::SceneDocument::decode(u->decoded().raw, item.referenceIds());
        if (!doc)
            return std::nullopt;
        for (const codec::SceneContainer &k : doc->containers)
            if (codec::fieldText(k.name) == name && k.material)
                return *k.material;
        return std::nullopt;
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frame checks skipped", qPrintable(e));
    }

    // RT§2.2 / R-T4: the tile is 100 × 100·h/w object units, whatever the texture's scaling and
    // position; a square image keeps 100 × 100.
    void tileOfNonSquareImage()
    {
        const struct {
            QSize size;
            double tileY;
        } images[] = {{{64, 48}, 75}, {{32, 16}, 50}, {{16, 64}, 400}, {{48, 48}, 100}};
        for (const auto &im : images) {
            Session s;
            const QString sc = s.newScene();
            QImage picture(im.size, QImage::Format_RGBA8888);
            picture.fill(Qt::gray);
            const QString c = texturedRect(s, sc, QStringLiteral("t"), s.addImage(QStringLiteral("p"), picture), 3, 3);
            {
                const render::EvaluatedScene e = evaluated(s, sc);
                const render::DrawItem *item = texturedItem(e);
                QVERIFY(item);
                const render::TextureInfo &t = *item->texture;
                QVERIFY(t.linearMapping);
                // The tile's corners are one image apart; the object centre is the image centre.
                const auto a = stAt(t, -50, -im.tileY / 2), b = stAt(t, 50, im.tileY / 2), mid = stAt(t, 0, 0);
                QVERIFY2(near(std::abs(b[0] - a[0]), 1) && near(std::abs(b[1] - a[1]), 1), qPrintable(QStringLiteral("%1 × %2").arg(im.size.width()).arg(im.size.height())));
                QVERIFY(near(mid[0], 0.5) && near(mid[1], 0.5));
                QVERIFY(e.approximations.filter(QStringLiteral("R-T4")).isEmpty());
            }
            // TEXTURE*SCALING scales the tile (PB4G§2.1.2: SCALING 2 2 doubles the 100 × 75 tile).
            s.run(c + QStringLiteral("*TEXTURE*SCALING SET 2 0.5 1"));
            {
                const render::EvaluatedScene e = evaluated(s, sc);
                const render::TextureInfo &t = *texturedItem(e)->texture;
                const auto a = stAt(t, -100, -im.tileY / 4), b = stAt(t, 100, im.tileY / 4);
                QVERIFY(near(std::abs(b[0] - a[0]), 1) && near(std::abs(b[1] - a[1]), 1));
            }
            // TEXTURE*POSITION: 10 object units per unit on both axes, not scaled by h/w
            // (PB4G§2.1.1: 5 48.75 → half a 100-unit tile, 6.5 tiles of 75).
            s.run(c + QStringLiteral("*TEXTURE*SCALING SET 1 1 1"));
            s.run(c + QStringLiteral("*TEXTURE*POSITION SET 1.5 -2.5 0"));
            {
                const render::EvaluatedScene e = evaluated(s, sc);
                const render::TextureInfo &t = *texturedItem(e)->texture;
                const auto moved = stAt(t, 15, -25);
                QVERIFY2(near(moved[0], 0.5) && near(moved[1], 0.5), qPrintable(QStringLiteral("%1 %2").arg(moved[0]).arg(moved[1])));
            }
            // Rotation with a non-square image is not measured: reported.
            s.run(c + QStringLiteral("*TEXTURE*ROTATION SET 0 0 30"));
            QCOMPARE(evaluated(s, sc).approximations.filter(QStringLiteral("R-T4")).isEmpty(), im.size.width() == im.size.height());
        }
    }

    // The projection replaces the coordinates of any geometry (RT§2.2); VERTEX mapping keeps the
    // geometry's own coordinates.
    void otherGeometryAndVertexMapping()
    {
        Session s;
        const QString sc = s.newScene();
        const QString image = s.addImage(QStringLiteral("wide"), wideImage());
        const QString c = s.container(sc, QStringLiteral("ball"));
        s.run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Sphere"));
        s.run(c + QStringLiteral("*IMAGE SET ") + image);
        {
            const render::EvaluatedScene e = evaluated(s, sc);
            const render::DrawItem *item = texturedItem(e);
            QVERIFY(item);
            const auto a = stAt(*item->texture, -50, -25), b = stAt(*item->texture, 50, 25);
            QVERIFY(near(std::abs(b[0] - a[0]), 1) && near(std::abs(b[1] - a[1]), 1));
        }
        s.run(c + QStringLiteral("*TEXTURE*MAPPING SET VERTEX"));
        {
            const render::EvaluatedScene e = evaluated(s, sc);
            const render::DrawItem *item = texturedItem(e);
            QVERIFY(item);
            QVERIFY(!item->texture->linearMapping);
            const std::array<double, 6> identity{1, 0, 0, 0, 1, 0};
            QCOMPARE(item->texture->affine, identity);
        }
    }

    // RP§13: the image quad (100 × 100·h/w) shows the image exactly once by the same rule, and
    // its texture position moves the image like on any geometry.
    void imageQuad()
    {
        Session s;
        const QString sc = s.newScene();
        const QString c = s.container(sc, QStringLiteral("quad"));
        s.run(c + QStringLiteral("*IMAGE SET ") + s.addImage(QStringLiteral("wide"), wideImage()));
        {
            const render::EvaluatedScene e = evaluated(s, sc);
            const render::DrawItem *item = texturedItem(e);
            QVERIFY(item);
            const render::BoundingBox box = item->mesh->bounds();
            QVERIFY(near(box.max[0], 50, 1e-6) && near(box.max[1], 25, 1e-6));
            const auto a = stAt(*item->texture, box.min[0], box.min[1]), b = stAt(*item->texture, box.max[0], box.max[1]);
            QVERIFY(near(std::min(a[0], b[0]), 0, 1e-6) && near(std::max(a[0], b[0]), 1, 1e-6));
            QVERIFY(near(std::min(a[1], b[1]), 0, 1e-6) && near(std::max(a[1], b[1]), 1, 1e-6));
        }
        s.run(c + QStringLiteral("*TEXTURE*POSITION SET 0 1 0"));
        const render::EvaluatedScene e = evaluated(s, sc);
        const auto moved = stAt(*texturedItem(e)->texture, 0, 10);
        QVERIFY(near(moved[0], 0.5) && near(moved[1], 0.5));
    }

    // The scene of PB4G§2.1.1 drawn: the wrap corner of the 100 × 75 tiles at the frame centre.
    void wrapCornerFrame()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = s.newScene();
        const QString c = texturedRect(s, sc, QStringLiteral("full"), s.addImage(QStringLiteral("ix_rgb"), testImage()), 20.6048, 15.4536);
        s.run(c + QStringLiteral("*TEXTURE*POSITION SET 5 48.75 0"));
        const Frame f = drawScene(*m_renderer, s, sc).frame;
        QVERIFY(f.ok);
        QVERIFY(f.approximations.isEmpty());
        // Around the corner: the image's bottom-right texel (r = 4·63, g = 5·47, b = (3·63 + 2·47)
        // mod 256) | its blue bottom-left block, over its top-right texel | its red top-left block.
        QCOMPARE(rgb(f.image.pixel(316, 176)), QStringLiteral("252 235 27 255"));
        QCOMPARE(rgb(f.image.pixel(324, 176)), QStringLiteral("0 0 255 255"));
        QCOMPARE(rgb(f.image.pixel(316, 184)), QStringLiteral("252 0 189 255"));
        QCOMPARE(rgb(f.image.pixel(324, 184)), QStringLiteral("255 0 0 255"));
        // One texel is 28 × 21 px (the tile 1792 × 1008 px = 100 × 75 units): square in object units.
        QCOMPARE(qRed(f.image.pixel(320 - 27, 176)), 252);
        QCOMPARE(qRed(f.image.pixel(320 - 30, 176)), 248);
        QCOMPARE(qGreen(f.image.pixel(316, 180 - 20)), 235);
        QCOMPARE(qGreen(f.image.pixel(316, 180 - 23)), 230);
    }

    // S§9.1, native M-01 / M-02: what the commands store.
    void storedColour()
    {
        Session s;
        const QString sc = s.newScene();
        const QString a = s.rect(sc, QStringLiteral("a"), 100, 100), b = s.rect(sc, QStringLiteral("b"), 100, 100), d = s.rect(sc, QStringLiteral("d"), 100, 100);
        for (const QString &k : {a, b, d})
            s.run(k + QStringLiteral("*MATERIAL CREATE"));
        QCOMPARE(s.run(a + QStringLiteral("*MATERIAL*COLOR GET")), QStringLiteral("0.800000 0.800000 0.800000 1.000000"));
        // COLOR SET c: the colour, ambient 0.2·c, diffuse 0.8·c, specular 0 (V:05).
        QCOMPARE(s.run(a + QStringLiteral("*MATERIAL*COLOR SET 0.1 0.2 0.3")), QString());
        QCOMPARE(s.run(a + QStringLiteral("*MATERIAL*COLOR GET")), QStringLiteral("0.100000 0.200000 0.300000 1.000000"));
        QCOMPARE(s.run(a + QStringLiteral("*MATERIAL*DATA GET")),
                 QStringLiteral("0.020000 0.040000 0.060000 0.080000 0.160000 0.240000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 20.000000 100.000000 1"));
        // DIFFUSE SET: the colour becomes max(D, 0.2·A) (obc_r1_m3_calib: 1 0 0 → 1 0.04 0.04).
        s.run(b + QStringLiteral("*MATERIAL*DIFFUSE SET 1 0 0"));
        QCOMPARE(s.run(b + QStringLiteral("*MATERIAL*COLOR GET")), QStringLiteral("1.000000 0.040000 0.040000 1.000000"));
        s.run(d + QStringLiteral("*MATERIAL*DIFFUSE SET 0.25 0.25 0.25"));
        QCOMPARE(s.run(d + QStringLiteral("*MATERIAL*COLOR GET")), QStringLiteral("0.250000 0.250000 0.250000 1.000000"));
        QCOMPARE(s.run(d + QStringLiteral("*MATERIAL*DATA GET")).section(u' ', 0, 5), QStringLiteral("0.200000 0.200000 0.200000 0.250000 0.250000 0.250000"));

        const auto item = s.save(sc, QStringLiteral("stored"));
        QVERIFY(item);
        const auto ma = storedMaterial(*item, QStringLiteral("a")), mb = storedMaterial(*item, QStringLiteral("b")), md = storedMaterial(*item, QStringLiteral("d"));
        QVERIFY(ma && mb && md);
        QCOMPARE(ma->color.value, (codec::Vec4{0.1f, 0.2f, 0.3f, 1}));
        QCOMPARE(ma->ambient.value, (codec::Vec4{0.2f * 0.1f, 0.2f * 0.2f, 0.2f * 0.3f, 1}));
        QCOMPARE(ma->diffuse.value, (codec::Vec4{0.8f * 0.1f, 0.8f * 0.2f, 0.8f * 0.3f, 1}));
        QCOMPARE(ma->specular.value, (codec::Vec4{0, 0, 0, 1}));
        QCOMPARE(mb->color.value, (codec::Vec4{1, 0.2f * 0.2f, 0.2f * 0.2f, 1}));
        QCOMPARE(mb->diffuse.value, (codec::Vec4{1, 0, 0, 1}));
        QCOMPARE(md->color.value, (codec::Vec4{0.25f, 0.25f, 0.25f, 1}));
    }

    // RM§3: an unlit material shows its stored colour.
    void unlitFrames()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        // PSH§1.1: MATERIAL*ENLIGHTED 0 and MATERIAL*COLOR = k / 255 show k, black included.
        const int colours[][3] = {{0, 0, 0}, {16, 16, 16}, {128, 128, 128}, {255, 255, 255}, {255, 0, 0}, {0, 0, 128}, {255, 128, 64}, {10, 200, 180}, {205, 90, 90}};
        for (const auto &k : colours) {
            Session s;
            const QString sc = s.newScene();
            const QString c = s.rect(sc, QStringLiteral("r"), 100, 100);
            unlitMaterial(s, c, k[0] / 255.0, k[1] / 255.0, k[2] / 255.0);
            Frame f = drawScene(*m_renderer, s, sc).frame;
            QVERIFY(f.ok);
            const QString want = QStringLiteral("%1 %2 %3 255").arg(k[0]).arg(k[1]).arg(k[2]);
            QCOMPARE(rgb(f.image.pixel(320, 180)), want);
            // The same after save and load.
            const auto item = s.save(sc, QStringLiteral("unlit"));
            QVERIFY(item);
            Session l;
            l.store->put(*item, softmask::kFolder);
            const QString loaded = l.load(*item);
            QVERIFY2(loaded.startsWith(u'#'), qPrintable(loaded));
            f = drawScene(*m_renderer, l, loaded).frame;
            QCOMPARE(rgb(f.image.pixel(320, 180)), want);
            // Lit, the colour is the light model's again (ambient 0.2·c, diffuse 0.8·c).
            s.run(c + QStringLiteral("*MATERIAL*ENLIGHTED SET 1"));
            f = drawScene(*m_renderer, s, sc).frame;
            QVERIFY(qRed(f.image.pixel(320, 180)) <= k[0] && (k[0] < 30 || qRed(f.image.pixel(320, 180)) < k[0] - 5));
        }
        // After DIFFUSE SET with the default ambient: max(D, 0.2 · 0.2) (m3_calib: black is 10).
        const struct {
            const char *diffuse;
            const char *want;
        } set[] = {{"0 0 0", "10 10 10 255"}, {"0.25 0.25 0.25", "64 64 64 255"}, {"1 0 0", "255 10 10 255"}, {"1 1 1", "255 255 255 255"}};
        for (const auto &d : set) {
            Session s;
            const QString sc = s.newScene();
            const QString c = s.rect(sc, QStringLiteral("r"), 100, 100);
            s.run(c + QStringLiteral("*MATERIAL CREATE"));
            s.run(c + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
            s.run(c + QStringLiteral("*MATERIAL*DIFFUSE SET ") + QLatin1String(d.diffuse));
            const Frame f = drawScene(*m_renderer, s, sc).frame;
            QVERIFY(f.ok);
            QCOMPARE(rgb(f.image.pixel(320, 180)), QLatin1String(d.want));
        }
        // A fresh material, unlit: its colour 0.8.
        Session s;
        const QString sc = s.newScene();
        const QString c = s.rect(sc, QStringLiteral("r"), 100, 100);
        s.run(c + QStringLiteral("*MATERIAL CREATE"));
        s.run(c + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
        const Frame f = drawScene(*m_renderer, s, sc).frame;
        QCOMPARE(rgb(f.image.pixel(320, 180)), QStringLiteral("204 204 204 255"));
    }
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
    TstClassicTileUnlit test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_classic_tile_unlit.moc"
