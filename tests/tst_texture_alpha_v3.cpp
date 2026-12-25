// A classic texture's alpha in V3 scenes (render/textures.md RT§2.5, §2.5.1; materials-lighting.md
// §5): an RGBA image whose left half is transparent, drawn on a Rectangle in front of an opaque
// red one, shows the red through that half and nothing of it through the other — without a
// material, with an unlit and a lit classic material of alpha 1, under every environment (DECAL
// keeps the material's alpha, REPLACE takes the texel's), as the image quad, with texture
// position / scaling, and for an image with only a few transparent texels. Without the backdrop
// the frame's key follows the texel alpha. Scenes made by commands; no recorded data.
#include "MaskTestUtil.h"

#include <QGuiApplication>

using namespace obc;
using masks::Session;

namespace {

// 64 × 64, green; the left half alpha 0 (or, `corner`, only the 8 × 8 texels at the top left).
QImage halfImage(bool corner = false)
{
    QImage img(64, 64, QImage::Format_RGBA8888);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            const bool clear = corner ? x < 8 && y < 8 : x < 32;
            const uchar px[4] = {0, 255, 0, uchar(clear ? 0 : 255)};
            std::memcpy(img.scanLine(y) + 4 * x, px, 4);
        }
    return img;
}

struct Variant {
    const char *name;
    int material;            // 0 none, 1 unlit white, 2 lit (default material)
    const char *environment; // nullptr: the default (MODULATE)
    bool quad = false;       // the image quad (no geometry)
    bool transform = false;  // TEXTURE*POSITION / SCALING
    bool clearHalf = true;   // the left half shows the backdrop
    bool vertexTransform = false; // the transform with VERTEX mapping (texture space, position 10 = a tile)
};

static const Variant kVariants[] = {
    {"no material", 0, nullptr},
    {"unlit material", 1, nullptr},
    {"lit material", 2, nullptr},
    {"unlit BLEND", 1, "BLEND"},
    {"unlit ADD", 1, "ADD"},
    {"unlit ADD_SIGNED", 1, "ADD_SIGNED"},
    {"unlit REPLACE", 1, "REPLACE"},
    {"unlit INTERPOLATE", 1, "INTERPOLATE"},
    {"unlit DECAL", 1, "DECAL", false, false, false},
    {"image quad", 0, nullptr, true},
    {"image quad, unlit", 1, nullptr, true},
    {"texture position", 0, nullptr, false, true},
    {"texture position, VERTEX", 0, nullptr, false, true, true, true},
};
} // namespace

class TstTextureAlphaV3 : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    // The front object; returns its location.
    QString front(Session &s, const QString &sc, const Variant &v, const QString &image)
    {
        const QString k = masks::container(s, sc, QStringLiteral("front"));
        if (!v.quad) {
            s.run(k + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
            s.run(k + QStringLiteral("*GEOM*width SET 100"));
            s.run(k + QStringLiteral("*GEOM*height SET 100"));
        }
        if (v.material >= 1) {
            s.run(k + QStringLiteral("*MATERIAL CREATE"));
            if (v.material == 1) {
                s.run(k + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
                s.run(k + QStringLiteral("*MATERIAL*COLOR SET 1 1 1"));
            }
        }
        s.run(k + QStringLiteral("*IMAGE SET ") + image);
        if (!v.quad)
            s.run(k + QStringLiteral("*TEXTURE*MAPPING SET ") + (v.transform && !v.vertexTransform ? QStringLiteral("LINEAR") : QStringLiteral("VERTEX")));
        if (v.transform) {
            // LINEAR, 100-unit tile moved by half a tile and scaled 1: the clear half on the right.
            s.run(k + QStringLiteral("*TEXTURE*POSITION SET 5 0"));
            s.run(k + QStringLiteral("*TEXTURE*SCALING SET 1 1"));
        }
        if (v.environment)
            s.run(k + QStringLiteral("*TEXTURE*ENVIRONMENT SET ") + QLatin1String(v.environment));
        return k;
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
    }

    void alpha_data()
    {
        QTest::addColumn<int>("index");
        for (int i = 0; i < int(std::size(kVariants)); ++i)
            QTest::newRow(kVariants[i].name) << i;
    }
    void alpha()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(int, index);
        const Variant &v = kVariants[index];
        for (bool backdrop : {true, false}) {
            Session s;
            const QString image = s.addImage(QStringLiteral("half"), halfImage());
            const QString sc = s.newScene(false);
            if (backdrop)
                masks::colourRect(s, sc, false, QStringLiteral("back"), 300, 300, 0, 0, -20, QColor(255, 0, 0));
            front(s, sc, v, image);
            masks::DrawOptions o;
            const QImage f = masks::draw(*m_renderer, s, sc, o).image;
            // The front object spans x −50 … 50 (the image quad 100 wide as well); the clear half
            // is the left one (the right one with the texture moved by half a tile).
            const double clearX = v.transform ? 25 : -25, solidX = -clearX;
            const QRgb clear = f.pixel(masks::pixelOf(clearX, 0)), solid = f.pixel(masks::pixelOf(solidX, 0));
            const QString what = QStringLiteral("%1 (%2): clear %3 %4 %5 %6, solid %7 %8 %9 %10")
                                     .arg(QLatin1String(v.name), backdrop ? QStringLiteral("backdrop") : QStringLiteral("alone"))
                                     .arg(qRed(clear)).arg(qGreen(clear)).arg(qBlue(clear)).arg(qAlpha(clear))
                                     .arg(qRed(solid)).arg(qGreen(solid)).arg(qBlue(solid)).arg(qAlpha(solid));
            if (backdrop) {
                auto backdropShows = [](QRgb p) { return qRed(p) > 240 && qGreen(p) < 15 && qBlue(p) < 15; };
                // DECAL keeps the material's alpha: the clear half is the white material, opaque.
                QVERIFY2(backdropShows(clear) == v.clearHalf, qPrintable(what));
                QVERIFY2(!backdropShows(solid), qPrintable(what));
            } else {
                QVERIFY2(qAlpha(clear) == (v.clearHalf ? 0 : 255), qPrintable(what));
                QVERIFY2(qAlpha(solid) == 255, qPrintable(what));
            }
        }
    }

    // The texture's position / scaling / rotation applies with the generated mappings too
    // (user request 2026-12-25): moving the texture changes what SPHERE, SPHERIC and CYLINDRIC show.
    void generatedMappingTransform()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        for (const char *mapping : {"SPHERE", "SPHERIC", "CYLINDRIC"}) {
            QImage frames[2];
            for (int moved = 0; moved < 2; ++moved) {
                Session s;
                const QString image = s.addImage(QStringLiteral("half"), halfImage());
                const QString sc = s.newScene(false);
                const QString k = masks::container(s, sc, QStringLiteral("front"));
                s.run(k + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
                s.run(k + QStringLiteral("*GEOM*width SET 100"));
                s.run(k + QStringLiteral("*GEOM*height SET 100"));
                s.run(k + QStringLiteral("*IMAGE SET ") + image);
                s.run(k + QStringLiteral("*TEXTURE*MAPPING SET ") + QLatin1String(mapping));
                if (moved) {
                    s.run(k + QStringLiteral("*TEXTURE*POSITION SET 3 2"));
                    s.run(k + QStringLiteral("*TEXTURE*ROTATION SET 0 0 30"));
                }
                masks::DrawOptions o;
                frames[moved] = masks::draw(*m_renderer, s, sc, o).image;
            }
            QVERIFY2(frames[0] != frames[1], mapping);
        }
    }

    // A few transparent texels are enough to draw the object blended (the image's alpha is
    // found whatever share of it is below 255).
    void partialAlpha()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString image = s.addImage(QStringLiteral("corner"), halfImage(true));
        const QString sc = s.newScene(false);
        masks::colourRect(s, sc, false, QStringLiteral("back"), 300, 300, 0, 0, -20, QColor(255, 0, 0));
        front(s, sc, Variant{"corner", 1, nullptr}, image);
        const QImage f = masks::draw(*m_renderer, s, sc).image;
        const QRgb corner = f.pixel(masks::pixelOf(-50 + 100 * 4.0 / 64, 50 - 100 * 4.0 / 64));
        const QRgb solid = f.pixel(masks::pixelOf(10, -10));
        QVERIFY2(qRed(corner) > 240 && qGreen(corner) < 15, qPrintable(QStringLiteral("%1 %2").arg(qRed(corner)).arg(qGreen(corner))));
        QVERIFY2(qGreen(solid) > 240 && qRed(solid) < 15, qPrintable(QStringLiteral("%1 %2").arg(qRed(solid)).arg(qGreen(solid))));
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstTextureAlphaV3 t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_texture_alpha_v3.moc"
