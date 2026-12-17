// Mask Source / Mask Target and the V4 Masking built-in as measured (specs/render/masks.md RK):
// frames of V3 and V4 scenes made by commands against the rule of the layers evaluated here
// (a target is drawn where every plain layer of it is uncovered and every inverted one covered),
// what a source covers (never drawn, no depth test, back faces, the alpha threshold, texture
// alpha), inheritance and nesting, the layer budget, the stored layer word, the edge against the
// same shape drawn as an ordinary object, the scene editor's view, the Masking weights, the
// commands and the stored form with its round trip, and the cost of a frame. Uses only OBC's own
// data (the expectations are the rule's, not recorded frames); the render checks skip when no
// QRhi backend can be created.
#include "MaskTestUtil.h"

#include "render/AssetLibrary.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QTemporaryDir>

using namespace obc;
using namespace obc::masks;

namespace {

const QColor kRed(255, 0, 0), kGreen(0, 255, 0), kBlue(0, 0, 255);
constexpr QRgb Red = 0xFFFF0000, Green = 0xFF00FF00, Blue = 0xFF0000FF, None = 0;

// A target `t` (300 × 200, red) on layer 1 and a source `s` (100 × 100, green) on layer 1 after
// it, both at the origin.
struct Basic {
    Session s;
    bool v4 = false;
    QString sc, t, src;

    explicit Basic(bool v4_, double sw = 100, double sh = 100) : v4(v4_)
    {
        sc = s.newScene(v4);
        t = colourRect(s, sc, v4, QStringLiteral("t"), 300, 200, 0, 0, 0, kRed);
        s.run(t + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        src = colourRect(s, sc, v4, QStringLiteral("s"), sw, sh, 0, 0, 0, kGreen, QStringLiteral("BOTTOM ") + t);
        s.run(src + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
    }
    QString run(const QString &c) { return s.run(c); }
    QString rect(const QString &name, double w, double h, double x, double y, double z, const QColor &c, const QString &place)
    {
        return colourRect(s, sc, v4, name, w, h, x, y, z, c, place);
    }
};

QRgb at(const Frame &f, double x, double y)
{
    return f.image.pixel(pixelOf(x, y, f.image.size()));
}

QByteArray rgba(QRgb p)
{
    return QByteArray::number(qRed(p)) + ' ' + QByteArray::number(qGreen(p)) + ' ' + QByteArray::number(qBlue(p)) + ' ' + QByteArray::number(qAlpha(p));
}

int maxDiff(QRgb a, QRgb b)
{
    return std::max({std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b)), std::abs(qAlpha(a) - qAlpha(b))});
}

} // namespace

#define PIXEL(frame, x, y, want) QVERIFY2(at(frame, x, y) == QRgb(want), (QByteArray(#frame " at " #x ", " #y ": ") + rgba(at(frame, x, y))).constData())

class TstMasks : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    Frame draw(Basic &b, const DrawOptions &o = {}) { return masks::draw(*m_renderer, b.s, b.sc, o); }
    static void engines()
    {
        QTest::addColumn<bool>("v4");
        QTest::newRow("V3") << false;
        QTest::newRow("V4") << true;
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

    // --- the rule ---------------------------------------------------------------------------

    // RK§1.2: two sources, S1 covering x in (−100, 20) and S2 covering (−20, 100), every
    // combination of their layers, the target's layers and the inverted layers of a small set:
    // the target at "none", "S1 only", "both", "S2 only" is drawn iff (C ∩ T) == (I ∩ T).
    void layerRule_data() { engines(); }
    void layerRule()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Session s;
        const QString sc = s.newScene(v4);
        const QString t = colourRect(s, sc, v4, QStringLiteral("t"), 300, 200, 0, 0, 0, kRed);
        s.run(t + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        const QString s1 = colourRect(s, sc, v4, QStringLiteral("s1"), 120, 100, -40, 0, 0, kGreen, QStringLiteral("BOTTOM ") + t);
        const QString s2 = colourRect(s, sc, v4, QStringLiteral("s2"), 120, 100, 40, 0, 0, kBlue, QStringLiteral("BOTTOM ") + s1);
        s.run(s1 + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        s.run(s2 + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        const QStringList sources{QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3"), QStringLiteral("1 2")};
        const QStringList targets{QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("1 2"), QStringLiteral("3"), QStringLiteral("1 3"),
                                  QStringLiteral("2 3"), QStringLiteral("1 2 3"), QStringLiteral("4"), QString()};
        const QStringList inverts{QString(), QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3"), QStringLiteral("1 2"), QStringLiteral("2 3")};
        int frames = 0;
        for (const QString &a : sources)
            for (const QString &b : sources)
                for (const QString &tl : targets)
                    for (const QString &inv : inverts) {
                        s.run(s1 + QStringLiteral("*MASK_SOURCE*LAYER SET ") + a);
                        s.run(s2 + QStringLiteral("*MASK_SOURCE*LAYER SET ") + b);
                        s.run(t + QStringLiteral("*MASK_TARGET*LAYER SET ") + tl);
                        s.run(sc + QStringLiteral("*MASK_INVERT SET ") + inv);
                        const Frame f = masks::draw(*m_renderer, s, sc);
                        ++frames;
                        const unsigned A = layerBits(a), B = layerBits(b), T = layerBits(tl), I = layerBits(inv);
                        const struct {
                            double x;
                            unsigned covered;
                        } spots[] = {{-125, 0}, {-60, A}, {0, A | B}, {60, B}};
                        for (const auto &p : spots) {
                            const QRgb want = visible(p.covered, T, I) ? Red : None;
                            if (at(f, p.x, 0) != want)
                                QFAIL(qPrintable(QStringLiteral("S1 %1, S2 %2, target %3, invert %4 at x = %5: %6")
                                                     .arg(a, b, tl, inv)
                                                     .arg(p.x)
                                                     .arg(QLatin1String(rgba(at(f, p.x, 0))))));
                        }
                        // Outside the target nothing is drawn: the sources never are.
                        PIXEL(f, 0, 130, None);
                    }
        qInfo("%d frames", frames);
    }

    // --- what a source covers ---------------------------------------------------------------

    // RK§1.3: never drawn, whatever FORCE_VISIBLE says; neither depth nor the place in the tree
    // matters; ordinary containers are not affected; a hidden source masks nothing and one with
    // ACTIVE 0 is an ordinary object again.
    void sourceOrderAndDepth_data() { engines(); }
    void sourceOrderAndDepth()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Basic b(v4);
        Frame f = draw(b);
        QVERIFY(f.scene.maskTargets);
        PIXEL(f, 0, 0, None);
        PIXEL(f, -100, 0, Red);
        PIXEL(f, 100, 60, Red);
        PIXEL(f, -200, 0, None);
        b.run(b.src + QStringLiteral("*MASK_SOURCE*FORCE_VISIBLE SET 1"));
        QCOMPARE(draw(b).image, f.image);
        b.run(b.src + QStringLiteral("*MASK_SOURCE*FORCE_VISIBLE SET 0"));
        // Behind the target (hidden by it) and in front of it: the projected size, no depth test.
        for (double z : {-200.0, 200.0}) {
            b.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET 0 0 %2").arg(b.src).arg(z));
            const Frame g = draw(b);
            const double half = 50 * 499.4 / (499.4 - z); // units at z = 0
            PIXEL(g, 0, 0, None);
            QVERIFY2(at(g, half - 3, 0) == None && at(g, half + 3, 0) == Red, qPrintable(QString::number(z)));
            QVERIFY2(at(g, 0, half - 3) == None && at(g, 0, half + 3) == Red, qPrintable(QString::number(z)));
        }
        // An opaque ordinary object between the source (behind) and the target: drawn in full,
        // and the target is still cut around it.
        b.run(b.src + QStringLiteral("*TRANSFORMATION*POSITION SET 0 0 -200"));
        const QString o = b.rect(QStringLiteral("o"), 30, 30, 0, 0, -100, kBlue, QStringLiteral("BOTTOM ") + b.t);
        Frame g = draw(b);
        PIXEL(g, 0, 0, Blue);
        PIXEL(g, 25, 0, None);
        // An ordinary object in front of everything, over the hole and over the target.
        b.run(o + QStringLiteral("*TRANSFORMATION*POSITION SET 40 0 50"));
        b.run(b.src + QStringLiteral("*TRANSFORMATION*POSITION SET 0 0 0"));
        g = draw(b);
        PIXEL(g, 36, 0, Blue);
        PIXEL(g, 0, 0, None);
        b.run(o + QStringLiteral("*ACTIVE SET 0"));
        // The source before the target in the tree, and in another sub-tree.
        Session s2;
        const QString sc = s2.newScene(v4);
        const QString grp = masks::container(s2, sc, QStringLiteral("g"));
        const QString src = colourRect(s2, sc, v4, QStringLiteral("s"), 100, 100, 0, 0, 0, kGreen, QStringLiteral("DOWN ") + grp);
        s2.run(src + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        const QString grp2 = masks::container(s2, sc, QStringLiteral("g2"), QStringLiteral("BOTTOM ") + grp);
        const QString t = colourRect(s2, sc, v4, QStringLiteral("t"), 300, 200, 0, 0, 0, kRed, QStringLiteral("DOWN ") + grp2);
        s2.run(t + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        const QString bg = colourRect(s2, sc, v4, QStringLiteral("bg"), 60, 60, 0, 0, -50, kBlue, QStringLiteral("BOTTOM ") + grp2);
        g = masks::draw(*m_renderer, s2, sc);
        PIXEL(g, 0, 0, Blue); // the object behind shows through the hole, unchanged
        PIXEL(g, 40, 0, None);
        PIXEL(g, -100, 0, Red);
        Q_UNUSED(bg);
        // Hidden: no mask. MASK_SOURCE*ACTIVE 0: an ordinary object.
        b.run(b.src + QStringLiteral("*ACTIVE SET 0"));
        PIXEL(draw(b), 0, 0, Red);
        b.run(b.src + QStringLiteral("*ACTIVE SET 1"));
        b.run(b.src + QStringLiteral("*MASK_SOURCE*ACTIVE SET 0"));
        g = draw(b);
        PIXEL(g, 0, 0, Green);
        PIXEL(g, -100, 0, Red);
    }

    // RK§1.3: back faces mask (an ordinary rectangle turned away is not drawn), a rectangle
    // through the target's plane cuts its whole projection.
    void backFaces_data() { engines(); }
    void backFaces()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Basic b(v4, 120, 120);
        b.run(b.src + QStringLiteral("*TRANSFORMATION*ROTATION SET 0 180 0"));
        Frame f = draw(b);
        PIXEL(f, 0, 0, None);
        PIXEL(f, 50, 50, None);
        PIXEL(f, -50, -50, None);
        PIXEL(f, 70, 0, Red);
        b.run(b.src + QStringLiteral("*MASK_SOURCE*ACTIVE SET 0"));
        PIXEL(draw(b), 0, 0, Red); // culled as an ordinary object
        b.run(b.src + QStringLiteral("*MASK_SOURCE*ACTIVE SET 1"));
        b.run(b.src + QStringLiteral("*TRANSFORMATION*ROTATION SET 0 60 0"));
        f = draw(b);
        PIXEL(f, -20, 0, None); // the half behind the target's plane
        PIXEL(f, 20, 0, None);  // the half in front of it
        PIXEL(f, 45, 0, Red);
    }

    // RK§1.3: the mask is binary; a source fragment masks when its final alpha (material ×
    // Alpha built-ins of the container and its ancestors × texture) reaches the threshold —
    // 0.0022 in V3, anything above 0 in V4.
    void sourceAlpha_data() { engines(); }
    void sourceAlpha()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Basic b(v4);
        const Frame full = draw(b);
        auto masksAt = [&](const char *what, bool want) {
            const Frame f = draw(b);
            const bool hole = at(f, 0, 0) == None;
            if (hole != want)
                return QTest::qFail(qPrintable(QStringLiteral("%1: %2 [%3]").arg(QLatin1String(what), QLatin1String(rgba(at(f, 0, 0))), b.run(b.src + (v4 ? QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR GET") : QStringLiteral("*MATERIAL*ALPHA GET"))))), __FILE__, __LINE__), false;
            if (want && f.image != full.image) // never partial: the hole of alpha 1
                return QTest::qFail(qPrintable(QStringLiteral("%1: not the full hole").arg(QLatin1String(what))), __FILE__, __LINE__), false;
            return true;
        };
        // Material alpha.
        const struct {
            double alpha;
            bool v3, v4;
        } material[] = {{0.5, true, true},     {0.01, true, true},     {0.0025, true, true}, {0.0022, true, true}, {0.00215, false, true},
                        {0.002, false, true},  {0.0005, false, true},  {1e-6, false, true},  {0, false, false}};
        for (const auto &m : material) {
            setAlpha(b.s, b.src, v4, kGreen, m.alpha);
            if (!masksAt(qPrintable(QStringLiteral("material alpha %1").arg(m.alpha)), v4 ? m.v4 : m.v3))
                return;
        }
        // The Alpha built-in of the container: alone, and as a product with the material alpha.
        setAlpha(b.s, b.src, v4, kGreen, 1);
        b.run(b.src + QStringLiteral("*ALPHA SET ALPHA*ALPHA"));
        const struct {
            double material, percent;
            bool v3, v4;
        } builtin[] = {{1, 50, true, true},  {1, 0.3, true, true},  {1, 0.2, false, true}, {1, 0.05, false, true}, {1, 0, false, false},
                       {0.1, 3, true, true}, {0.1, 2, false, true}, {0.1, 0, false, false}};
        for (const auto &m : builtin) {
            setAlpha(b.s, b.src, v4, kGreen, m.material);
            b.run(QStringLiteral("%1*ALPHA*ALPHA SET %2").arg(b.src).arg(m.percent));
            if (!masksAt(qPrintable(QStringLiteral("material %1 x Alpha %2 %").arg(m.material).arg(m.percent)), v4 ? m.v4 : m.v3))
                return;
        }
        // The Alpha built-in of an ancestor.
        Session s;
        const QString sc = s.newScene(v4);
        const QString t = colourRect(s, sc, v4, QStringLiteral("t"), 300, 200, 0, 0, 0, kRed);
        s.run(t + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        const QString g = masks::container(s, sc, QStringLiteral("g"), QStringLiteral("BOTTOM ") + t);
        s.run(g + QStringLiteral("*ALPHA SET ALPHA*ALPHA"));
        const QString src = colourRect(s, sc, v4, QStringLiteral("s"), 100, 100, 0, 0, 0, kGreen, QStringLiteral("DOWN ") + g);
        s.run(src + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        s.run(g + QStringLiteral("*ALPHA*ALPHA SET 50"));
        QCOMPARE(masks::draw(*m_renderer, s, sc).image, full.image);
        s.run(g + QStringLiteral("*ALPHA*ALPHA SET 0"));
        PIXEL(masks::draw(*m_renderer, s, sc), 0, 0, Red);
    }

    // RK§1.3: texture alpha. A classic source with an alpha-ramp texture (tiled over the
    // rectangle) and a material alpha m: a pixel of it masks iff ramp × m reaches 0.0022, the
    // ramp being read from our own frame of the same rectangle drawn as an ordinary object;
    // texels of alpha 0 never mask.
    void sourceTextureAlpha()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = s.newScene(false);
        const QString t = colourRect(s, sc, false, QStringLiteral("t"), 500, 300, 0, 0, 0, kRed);
        s.run(t + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        const QString src = colourRect(s, sc, false, QStringLiteral("s"), 400, 240, 0, 0, 0, Qt::white, QStringLiteral("BOTTOM ") + t);
        s.run(src + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        // Alpha 0 over the first quarter and in the last column, then 1 … 190.
        QImage ramp(256, 4, QImage::Format_RGBA8888);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 256; ++x)
                ramp.setPixelColor(x, y, QColor(255, 255, 255, x < 64 || x >= 255 ? 0 : x - 64));
        s.run(src + QStringLiteral("*IMAGE SET ") + s.addImage(QStringLiteral("ramp"), ramp));
        s.run(src + QStringLiteral("*TEXTURE*QUALITY SET LINEAR"));
        // The texture's alpha per pixel: the rectangle alone, as an ordinary object.
        s.run(t + QStringLiteral("*ACTIVE SET 0"));
        s.run(src + QStringLiteral("*MASK_SOURCE*ACTIVE SET 0"));
        const QImage plain = masks::draw(*m_renderer, s, sc).image;
        s.run(t + QStringLiteral("*ACTIVE SET 1"));
        s.run(src + QStringLiteral("*MASK_SOURCE*ACTIVE SET 1"));
        const int x0 = pixelOf(-200, 0).x() + 2, x1 = pixelOf(200, 0).x() - 2, y = H / 2;
        int zeros = 0;
        for (int x = x0; x <= x1; ++x)
            zeros += qAlpha(plain.pixel(x, y)) == 0;
        QVERIFY(zeros > 20);
        for (double m : {1.0, 0.5, 0.01, 0.005, 0.003, 0.0022, 0.002}) {
            s.run(QStringLiteral("%1*MATERIAL*ALPHA SET %2").arg(src).arg(m * 100, 0, 'g', 9));
            const QImage f = masks::draw(*m_renderer, s, sc).image;
            const double want = 0.0022 / m; // the texture alpha where the product is the threshold
            int holes = 0, kept = 0;
            for (int x = x0; x <= x1; ++x) {
                const int a = qAlpha(plain.pixel(x, y));
                // Not beside a step of the ramp (the tile's seam), not within the 8-bit frame's
                // uncertainty of the threshold.
                if (std::abs(a - qAlpha(plain.pixel(x - 1, y))) > 4 || std::abs(a - qAlpha(plain.pixel(x + 1, y))) > 4)
                    continue;
                if (a != 0 && std::abs(a / 255.0 - want) < 1.5 / 255)
                    continue;
                const bool masksHere = a != 0 && a / 255.0 >= want;
                const QRgb got = f.pixel(x, y);
                if (got != (masksHere ? QRgb(None) : QRgb(Red)))
                    QFAIL(qPrintable(QStringLiteral("material %1, x = %2, texture alpha %3: %4").arg(m).arg(x).arg(a / 255.0).arg(QLatin1String(rgba(got)))));
                (masksHere ? holes : kept) += 1;
            }
            QVERIFY2(kept >= zeros - 8, "texels of alpha 0 never mask");
            QVERIFY2((holes > 0) == (want <= 185.0 / 255), qPrintable(QStringLiteral("material %1: %2 cut pixels").arg(m).arg(holes)));
        }
    }

    // --- inheritance and nesting ------------------------------------------------------------

    // RK§1.4, sources: INHERITED 1 makes the sub-containers mask geometry (also one with a Mask
    // Target or an inactive source of its own); INHERITED 0 — V3: the container's own geometry
    // masks, the children are ordinary; V4: the source is no source at all. Nested sources add
    // their layers.
    void sourceInheritance_data() { engines(); }
    void sourceInheritance()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Basic b(v4, 60, 60);
        b.run(b.src + QStringLiteral("*TRANSFORMATION*POSITION SET -80 0 0"));
        const QString kid = b.rect(QStringLiteral("kid"), 60, 60, 160, 0, 0, kBlue, QStringLiteral("DOWN ") + b.src); // at x = 80
        Frame f = draw(b);
        PIXEL(f, -80, 0, None);
        PIXEL(f, 80, 0, None);
        PIXEL(f, 0, 0, Red);
        // The child with a Mask Target, or with an inactive source of its own: still mask geometry.
        b.run(kid + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        QCOMPARE(draw(b).image, f.image);
        b.run(kid + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        b.run(kid + QStringLiteral("*MASK_SOURCE*LAYER SET 2"));
        b.run(kid + QStringLiteral("*MASK_SOURCE*ACTIVE SET 0"));
        QCOMPARE(draw(b).image, f.image);
        // Nested sources add up: the child covers layers 1 and 2, the parent layer 1 only.
        b.run(kid + QStringLiteral("*MASK_SOURCE*ACTIVE SET 1"));
        QCOMPARE(draw(b).image, f.image);
        b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET 2"));
        Frame g = draw(b);
        PIXEL(g, -80, 0, Red);
        PIXEL(g, 80, 0, None);
        // The child's INHERITED 0 under the inherited parent: V3 — still a source on both layers;
        // V4 — an ordinary object.
        b.run(kid + QStringLiteral("*MASK_SOURCE*INHERITED SET 0"));
        g = draw(b);
        PIXEL(g, 80, 0, v4 ? Blue : None);
        b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET 1"));
        g = draw(b);
        PIXEL(g, -80, 0, None);
        PIXEL(g, 80, 0, v4 ? Blue : None);
        b.run(kid + QStringLiteral("*MASK_SOURCE DELETE"));
        // The parent's INHERITED 0.
        b.run(b.src + QStringLiteral("*MASK_SOURCE*INHERITED SET 0"));
        g = draw(b);
        PIXEL(g, -80, 0, v4 ? Green : None);
        PIXEL(g, 80, 0, Blue);
        PIXEL(g, 0, 0, Red);
        b.run(b.src + QStringLiteral("*MASK_SOURCE*INHERITED SET 1"));
        QCOMPARE(draw(b).image, f.image);
        // A source group without geometry: its children mask while it inherits.
        Session s;
        const QString sc = s.newScene(v4);
        const QString t = colourRect(s, sc, v4, QStringLiteral("t"), 300, 200, 0, 0, 0, kRed);
        s.run(t + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        const QString grp = masks::container(s, sc, QStringLiteral("g"), QStringLiteral("BOTTOM ") + t);
        s.run(grp + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        colourRect(s, sc, v4, QStringLiteral("k"), 60, 60, 0, 0, 0, kGreen, QStringLiteral("DOWN ") + grp);
        PIXEL(masks::draw(*m_renderer, s, sc), 0, 0, None);
        s.run(grp + QStringLiteral("*MASK_SOURCE*INHERITED SET 0"));
        PIXEL(masks::draw(*m_renderer, s, sc), 0, 0, Green);
    }

    // RK§1.4, targets: the whole subtree is cut; nested targets add their layers; an inactive
    // child target keeps the parent's layers, an inactive parent contributes nothing; a source
    // under a target is a source.
    void targetInheritance_data() { engines(); }
    void targetInheritance()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Session s;
        const QString sc = s.newScene(v4);
        const QString grp = masks::container(s, sc, QStringLiteral("g"));
        s.run(grp + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        const QString sub = masks::container(s, sc, QStringLiteral("sub"), QStringLiteral("DOWN ") + grp);
        const QString t = colourRect(s, sc, v4, QStringLiteral("t"), 300, 200, 0, 0, 0, kRed, QStringLiteral("DOWN ") + sub);
        const QString s1 = colourRect(s, sc, v4, QStringLiteral("s1"), 60, 60, -80, 0, 0, kGreen, QStringLiteral("BOTTOM ") + grp);
        const QString s2 = colourRect(s, sc, v4, QStringLiteral("s2"), 60, 60, 80, 0, 0, kGreen, QStringLiteral("BOTTOM ") + s1);
        s.run(s1 + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        s.run(s2 + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        s.run(s2 + QStringLiteral("*MASK_SOURCE*LAYER SET 2"));
        auto frame = [&] { return masks::draw(*m_renderer, s, sc); };
        Frame f = frame(); // the grandchild of the target on layer 1
        PIXEL(f, -80, 0, None);
        PIXEL(f, 80, 0, Red);
        s.run(t + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        s.run(t + QStringLiteral("*MASK_TARGET*LAYER SET 2"));
        f = frame(); // layers 1 and 2
        PIXEL(f, -80, 0, None);
        PIXEL(f, 80, 0, None);
        PIXEL(f, 0, 0, Red);
        s.run(t + QStringLiteral("*MASK_TARGET*ACTIVE SET 0"));
        f = frame(); // the parent's layer stays
        PIXEL(f, -80, 0, None);
        PIXEL(f, 80, 0, Red);
        s.run(t + QStringLiteral("*MASK_TARGET*ACTIVE SET 1"));
        s.run(grp + QStringLiteral("*MASK_TARGET*ACTIVE SET 0"));
        f = frame(); // the child's layer only
        PIXEL(f, -80, 0, Red);
        PIXEL(f, 80, 0, None);
        // With an inverted layer among them: AND over the target's layers.
        s.run(grp + QStringLiteral("*MASK_TARGET*ACTIVE SET 1"));
        s.run(sc + QStringLiteral("*MASK_INVERT SET 2"));
        f = frame();
        PIXEL(f, -80, 0, None);
        PIXEL(f, 0, 0, None);
        PIXEL(f, 80, 0, Red);
        s.run(sc + QStringLiteral("*MASK_INVERT SET"));
        // A source under the target cuts its parent and is not drawn.
        const QString in = colourRect(s, sc, v4, QStringLiteral("in"), 40, 40, 0, 60, 0, kBlue, QStringLiteral("DOWN ") + t);
        s.run(in + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        f = frame();
        PIXEL(f, 0, 60, None);
        PIXEL(f, 0, 0, Red);
    }

    // RK§1.6: outside the cut the target is drawn as without masks (half transparent, over an
    // object behind); inside nothing of it is written; two targets, each cut by its own layers.
    void targetSide_data() { engines(); }
    void targetSide()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Basic b(v4);
        setAlpha(b.s, b.t, v4, kRed, 0.5);
        const QString bg = b.rect(QStringLiteral("bg"), 200, 60, 0, 0, -50, kBlue, QStringLiteral("BOTTOM ") + b.src);
        Frame f = draw(b);
        b.run(b.src + QStringLiteral("*ACTIVE SET 0"));
        const Frame ref = draw(b);
        b.run(b.t + QStringLiteral("*ACTIVE SET 0"));
        const Frame behind = draw(b);
        QCOMPARE(at(f, 0, 0), at(behind, 0, 0)); // the object behind, unchanged
        QCOMPARE(at(f, 0, 0), QRgb(Blue));
        QCOMPARE(at(f, -80, 0), at(ref, -80, 0)); // the half-transparent target over it
        QCOMPARE(at(f, -100, 70), at(ref, -100, 70));
        QVERIFY2(std::abs(qAlpha(at(f, -100, 70)) - 127) <= 1, rgba(at(f, -100, 70)).constData()); // half transparent beside the object behind
        QCOMPARE(at(f, 0, 45), QRgb(None)); // cut, nothing behind
        b.run(b.t + QStringLiteral("*ACTIVE SET 1"));
        b.run(b.src + QStringLiteral("*ACTIVE SET 1"));
        b.run(bg + QStringLiteral("*ACTIVE SET 0"));
        setAlpha(b.s, b.t, v4, kRed, 1);
        // A second target on layer 2 over the first; a second source on layer 2.
        const QString t2 = b.rect(QStringLiteral("t2"), 300, 60, 0, 0, 10, kBlue, QStringLiteral("BOTTOM ") + b.src);
        b.run(t2 + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        b.run(t2 + QStringLiteral("*MASK_TARGET*LAYER SET 2"));
        const QString s2 = b.rect(QStringLiteral("s2"), 60, 200, 100, 0, 0, kGreen, QStringLiteral("BOTTOM ") + t2);
        b.run(s2 + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        b.run(s2 + QStringLiteral("*MASK_SOURCE*LAYER SET 2"));
        f = draw(b);
        PIXEL(f, 0, 0, Blue);   // layer 1 covered: the blue target is not on it
        PIXEL(f, 0, 45, None);  // the red one is cut
        PIXEL(f, 98, 0, Red);   // layer 2 covered: blue cut, red behind it shows
        PIXEL(f, 98, 60, Red);
        PIXEL(f, -100, 0, Blue);
    }

    // --- layers -----------------------------------------------------------------------------

    // RK§1.5: V3 with ENABLE_SHADOWS 1 has six layers (7 and 8 are dead for sources, targets and
    // MASK_INVERT; the shadow type does not matter); V4 always has all eight.
    void layerBudget_data() { engines(); }
    void layerBudget()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Basic b(v4);
        for (int shadows : {1, 0}) {
            b.run(QStringLiteral("%1*ENABLE_SHADOWS SET %2").arg(b.sc).arg(shadows));
            QCOMPARE(b.run(b.sc + QStringLiteral("*NUMBER_OF_MASK_BITS GET")), shadows ? QStringLiteral("6") : QStringLiteral("8"));
            const bool dead = !v4 && shadows;
            for (int layer : {7, 8}) {
                const QString l = QString::number(layer);
                b.run(b.sc + QStringLiteral("*MASK_INVERT SET"));
                b.run(b.src + QStringLiteral("*MASK_SOURCE*LAYER SET ") + l);
                b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET ") + l);
                Frame f = draw(b);
                PIXEL(f, 0, 0, dead ? Red : None);
                PIXEL(f, -100, 0, Red);
                PIXEL(f, -200, 0, None); // the source is hidden either way
                // Inverted.
                b.run(b.sc + QStringLiteral("*MASK_INVERT SET ") + l);
                f = draw(b);
                PIXEL(f, 0, 0, Red);
                PIXEL(f, -100, 0, dead ? Red : None);
                // The target on 1 and the layer, the layer inverted, the source on 1: as a target
                // on 1 when the layer is dead; invisible otherwise (the layer is never covered).
                b.run(b.src + QStringLiteral("*MASK_SOURCE*LAYER SET 1"));
                b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET 1 ") + l);
                f = draw(b);
                PIXEL(f, 0, 0, None);
                PIXEL(f, -100, 0, dead ? Red : None);
            }
            b.run(b.sc + QStringLiteral("*MASK_INVERT SET"));
            b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET 1"));
        }
        b.run(b.sc + QStringLiteral("*ENABLE_SHADOWS SET 1"));
        b.run(b.sc + QStringLiteral("*SHADOW_TYPE SET SHADOWMAP"));
        QCOMPARE(b.run(b.sc + QStringLiteral("*NUMBER_OF_MASK_BITS GET")), QStringLiteral("6"));
        b.run(b.src + QStringLiteral("*MASK_SOURCE*LAYER SET 7"));
        b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET 7"));
        PIXEL(draw(b), 0, 0, v4 ? None : Red);
    }

    // RK§1.3, §1.5: a source whose stored layer word is 0 is an ordinary object; one whose word
    // holds only bits that are no layer (bit 8, bit 31) is hidden and masks nothing; such bits
    // shared by a source and a target do not make them interact.
    void storedLayerWord_data() { engines(); }
    void storedLayerWord()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Basic b(v4);
        b.run(b.src + QStringLiteral("*MASK_SOURCE*LAYER SET"));
        Frame f = draw(b);
        PIXEL(f, 0, 0, Green);
        PIXEL(f, -100, 0, Red);
        for (const char *l : {"0", "9"}) {
            b.run(b.src + QStringLiteral("*MASK_SOURCE*LAYER SET ") + QLatin1String(l));
            b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET ") + QLatin1String(l));
            f = draw(b);
            PIXEL(f, 0, 0, Red);
            b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET 1"));
            PIXEL(draw(b), 0, 0, Red);
            // Not drawn outside the target either.
            b.run(b.src + QStringLiteral("*TRANSFORMATION*POSITION SET 190 0 0"));
            PIXEL(draw(b), 220, 0, None);
            b.run(b.src + QStringLiteral("*TRANSFORMATION*POSITION SET 0 0 0"));
        }
        // 33 wraps to layer 1.
        b.run(b.src + QStringLiteral("*MASK_SOURCE*LAYER SET 33"));
        PIXEL(draw(b), 0, 0, None);
        // A target without a usable layer is never masked, inverted layers or not.
        b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET"));
        b.run(b.sc + QStringLiteral("*MASK_INVERT SET 1 2 3"));
        f = draw(b);
        PIXEL(f, 0, 0, Red);
        PIXEL(f, -100, 0, Red);
    }

    // --- edges ------------------------------------------------------------------------------

    // RK§1.7: the mask is taken per sample. With 4 samples per pixel the hole edge is the exact
    // complement of the edge of the same rectangle drawn as an ordinary object, at every
    // sub-pixel offset; with one sample it is binary.
    void edges_data() { engines(); }
    void edges()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Basic b(v4);
        DrawOptions one, four;
        four.samples = 4;
        QSet<int> levels;
        int worst = 0, pixels = 0;
        for (int step = 0; step <= 22; ++step) {
            const double d = step * 0.05 / 0.8683; // 0.05 px
            b.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %2 0").arg(b.src).arg(d, 0, 'g', 12));
            b.run(b.src + QStringLiteral("*MASK_SOURCE*ACTIVE SET 1"));
            b.run(b.t + QStringLiteral("*ACTIVE SET 1"));
            const Frame mask = draw(b, four), single = draw(b, one);
            // The same rectangle as an ordinary object: over the target, and alone.
            b.run(b.src + QStringLiteral("*MASK_SOURCE*ACTIVE SET 0"));
            const Frame plain = draw(b, four);
            b.run(b.t + QStringLiteral("*ACTIVE SET 0"));
            const Frame alone = draw(b, four);
            const QPoint c = pixelOf(d, d), l = pixelOf(d - 50, d), u = pixelOf(d, d + 50);
            for (int k = -2; k <= 2; ++k)
                for (const QPoint &p : {QPoint(l.x() + k, c.y()), QPoint(c.x(), u.y() + k)}) {
                    const int a = qAlpha(mask.image.pixel(p));
                    // The hole is what the ordinary rectangle covers, sample for sample.
                    const int cover = qAlpha(alone.image.pixel(p));
                    worst = std::max(worst, std::abs(a - (255 - cover)));
                    if (!v4) {
                        // Classic values blend linearly: the remaining red and the green over it.
                        const QRgb q = plain.image.pixel(p);
                        worst = std::max({worst, std::abs(a - qRed(q)), std::abs(a + qGreen(q) - 255)});
                    }
                    levels.insert(a);
                    ++pixels;
                    const int s = qAlpha(single.image.pixel(p));
                    QVERIFY2(s == 0 || s == 255, "one sample per pixel: a binary edge");
                }
        }
        qInfo("%d edge pixels, %d alpha levels, largest difference to the ordinary edge %d", pixels, int(levels.size()), worst);
        QVERIFY2(worst <= 1, qPrintable(QString::number(worst)));
        QVERIFY2(levels.size() >= 4 && levels.size() <= 5 + 2, qPrintable(QString::number(levels.size()))); // 0 … 4 of 4 samples
    }

    // --- the scene editor's view ------------------------------------------------------------

    // RK§5: a scene editor's view draws a source as well while its container is selected or its
    // Force Visible is on (with its sub-containers when it inherits); the mask stays; the output
    // never shows it.
    void editorView_data() { engines(); }
    void editorView()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Basic b(v4, 60, 60);
        b.run(b.src + QStringLiteral("*TRANSFORMATION*POSITION SET 140 0 0")); // half over the target's edge
        const QString kid = b.rect(QStringLiteral("kid"), 40, 40, -240, 0, 0, kBlue, QStringLiteral("DOWN ") + b.src); // at x = -100
        const Frame out = draw(b);
        PIXEL(out, 130, 0, None);
        PIXEL(out, 160, 0, None);
        PIXEL(out, -100, 0, None);
        DrawOptions ed;
        ed.editor = true;
        QCOMPARE(draw(b, ed).image, out.image); // not selected, not forced
        ed.selected = {b.src};
        Frame f = draw(b, ed);
        PIXEL(f, 130, 0, Green);
        PIXEL(f, 160, 0, Green);
        PIXEL(f, -100, 0, Blue); // its mask geometry below it
        PIXEL(f, 0, 0, Red);
        ed.selected = {kid};
        f = draw(b, ed);
        PIXEL(f, -100, 0, Blue);
        PIXEL(f, 160, 0, None);
        ed.selected = {b.t};
        QCOMPARE(draw(b, ed).image, out.image);
        b.run(b.src + QStringLiteral("*MASK_SOURCE*FORCE_VISIBLE SET 1"));
        f = draw(b, ed);
        PIXEL(f, 160, 0, Green);
        PIXEL(f, -100, 0, Blue);
        QCOMPARE(draw(b).image, out.image); // never on the output
    }

    // --- Masking (V4) -----------------------------------------------------------------------

    // RK§7: the weights are the amounts applied — x = mix(c, tonemap(c), TONEMAP) with tone
    // mapping on, out = mix(x, x^(1/2.2), GAMMA) with gamma correction on, each clamped to
    // [0, 1]; a container without the built-in is (1, 1), so the fresh 0 / 0 switches both off.
    // Subtree, the nearest active built-in wins; blended items are not masked; nothing in V3.
    void masking()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        const double lin[3] = {0.5, 0.25, 0.75};
        Session s;
        const QString sc = s.newScene(true);
        const QString g = masks::container(s, sc, QStringLiteral("g"));
        const QColor colour = QColor::fromRgbF(0.5f, 0.25f, 0.75f);
        const QString k = colourRect(s, sc, true, QStringLiteral("k"), 100, 100, 0, 0, 0, colour, QStringLiteral("DOWN ") + g);
        const QString r = colourRect(s, sc, true, QStringLiteral("r"), 100, 100, 150, 0, 0, colour, QStringLiteral("BOTTOM ") + g);
        auto frame = [&] { return masks::draw(*m_renderer, s, sc); };
        auto settings = [&](int tonemapping, int gamma) {
            s.run(QStringLiteral("%1*GLOBALS*TONEMAPPING SET %2").arg(sc).arg(tonemapping));
            s.run(QStringLiteral("%1*GLOBALS*GAMMA_CORRECTION SET %2").arg(sc).arg(gamma));
        };
        // Our own frames without the built-in: the linear colour, the tone-mapped one, both encoded.
        settings(0, 0);
        const QRgb linear = at(frame(), 0, 0);
        QVERIFY2(maxDiff(linear, qRgba(128, 64, 191, 255)) <= 1, rgba(linear).constData());
        settings(1, 0);
        const QRgb mapped = at(frame(), 0, 0);
        QVERIFY2(qRed(mapped) < qRed(linear), rgba(mapped).constData());
        double tm[3] = {qRed(mapped) / 255.0, qGreen(mapped) / 255.0, qBlue(mapped) / 255.0};
        settings(1, 1);
        const QRgb mappedEncoded = at(frame(), 0, 0);
        settings(0, 1);
        const QRgb encoded = at(frame(), 0, 0);
        QVERIFY(!frame().scene.masking);

        s.run(k + QStringLiteral("*MASKING_PLUGIN CREATE"));
        int worst = 0, frames = 0;
        for (int tonemapping : {0, 1})
            for (int gamma : {0, 1}) {
                settings(tonemapping, gamma);
                for (double t : {0.0, 1.0, 0.5, 2.0, -1.0})
                    for (double w : {0.0, 1.0, 0.5, 2.0, -1.0}) {
                        s.run(QStringLiteral("%1*MASKING_PLUGIN*TONEMAP SET %2").arg(k).arg(t));
                        s.run(QStringLiteral("%1*MASKING_PLUGIN*GAMMA SET %2").arg(k).arg(w));
                        const Frame f = frame();
                        ++frames;
                        QVERIFY(f.scene.masking);
                        const double tc = std::clamp(t, 0.0, 1.0), wc = std::clamp(w, 0.0, 1.0);
                        int want[3];
                        for (int i = 0; i < 3; ++i) {
                            const double x = tonemapping ? lin[i] + (tm[i] - lin[i]) * tc : lin[i];
                            double e = std::pow(x, 1 / 2.2);
                            if (tonemapping && tc == 1) // our own encoded frame of the tone-mapped colour
                                e = (i == 0 ? qRed(mappedEncoded) : i == 1 ? qGreen(mappedEncoded) : qBlue(mappedEncoded)) / 255.0;
                            want[i] = int(std::lround(255 * (gamma ? x + (e - x) * wc : x)));
                        }
                        const QRgb got = at(f, 0, 0);
                        const int d = maxDiff(got, qRgba(want[0], want[1], want[2], 255));
                        worst = std::max(worst, d);
                        QVERIFY2(d <= 1, qPrintable(QStringLiteral("TONEMAPPING %1 GAMMA_CORRECTION %2, TONEMAP %3 GAMMA %4: %5, expected %6 %7 %8")
                                                        .arg(tonemapping).arg(gamma).arg(t).arg(w).arg(QLatin1String(rgba(got)))
                                                        .arg(want[0]).arg(want[1]).arg(want[2])));
                        // The container beside it is not masked.
                        const QRgb other = at(f, 150, 0);
                        const QRgb plain = tonemapping ? (gamma ? mappedEncoded : mapped) : (gamma ? encoded : linear);
                        QVERIFY2(other == plain, rgba(other).constData());
                    }
            }
        qInfo("%d Masking frames, largest difference to the law %d", frames, worst);

        // The fresh built-in: 0 / 0, tone mapping and gamma correction off for the container.
        Session s2;
        const QString sc2 = s2.newScene(true);
        const QString g2 = masks::container(s2, sc2, QStringLiteral("g"));
        const QString k2 = colourRect(s2, sc2, true, QStringLiteral("k"), 100, 100, 0, 0, 0, colour, QStringLiteral("DOWN ") + g2);
        const QString r2 = colourRect(s2, sc2, true, QStringLiteral("r"), 100, 100, 150, 0, 0, colour, QStringLiteral("BOTTOM ") + g2);
        auto frame2 = [&] { return masks::draw(*m_renderer, s2, sc2); };
        PIXEL(frame2(), 0, 0, encoded);
        s2.run(k2 + QStringLiteral("*MASKING_PLUGIN CREATE"));
        QCOMPARE(s2.run(k2 + QStringLiteral("*MASKING_PLUGIN*TONEMAP GET")), QStringLiteral("0"));
        QCOMPARE(s2.run(k2 + QStringLiteral("*MASKING_PLUGIN*GAMMA GET")), QStringLiteral("0"));
        Frame f = frame2();
        PIXEL(f, 0, 0, linear);
        PIXEL(f, 150, 0, encoded);
        s2.run(k2 + QStringLiteral("*MASKING_PLUGIN*ACTIVE SET 0"));
        PIXEL(frame2(), 0, 0, encoded);
        QVERIFY(!frame2().scene.masking);
        // On the parent group: the child is masked; the child's own active built-in replaces it.
        s2.run(g2 + QStringLiteral("*MASKING_PLUGIN CREATE"));
        PIXEL(frame2(), 0, 0, linear);
        s2.run(k2 + QStringLiteral("*MASKING_PLUGIN*ACTIVE SET 1"));
        s2.run(k2 + QStringLiteral("*MASKING_PLUGIN*GAMMA SET 1"));
        PIXEL(frame2(), 0, 0, encoded);
        s2.run(k2 + QStringLiteral("*MASKING_PLUGIN*ACTIVE SET 0"));
        PIXEL(frame2(), 0, 0, linear);
        s2.run(g2 + QStringLiteral("*MASKING_PLUGIN*ACTIVE SET 0"));
        PIXEL(frame2(), 0, 0, encoded);
        // A blended item is not masked: it is drawn as without the built-in.
        s2.run(g2 + QStringLiteral("*MASKING_PLUGIN*ACTIVE SET 1"));
        setAlpha(s2, k2, true, colour, 0.5);
        const QRgb masked = at(frame2(), 0, 0);
        s2.run(g2 + QStringLiteral("*MASKING_PLUGIN*ACTIVE SET 0"));
        QCOMPARE(masked, at(frame2(), 0, 0));
        QVERIFY(std::abs(qAlpha(masked) - 127) <= 1);
        Q_UNUSED(r2);
        Q_UNUSED(r);

        // A V3 scene: accepted, stored, no effect.
        Session s3;
        const QString sc3 = s3.newScene(false);
        const QString k3 = colourRect(s3, sc3, false, QStringLiteral("k"), 100, 100, 0, 0, 0, colour);
        const Frame before = masks::draw(*m_renderer, s3, sc3);
        QCOMPARE(s3.run(k3 + QStringLiteral("*MASKING_PLUGIN CREATE")), QString());
        s3.run(k3 + QStringLiteral("*MASKING_PLUGIN*GAMMA SET 0.5"));
        QCOMPARE(s3.run(k3 + QStringLiteral("*MASKING_PLUGIN*GAMMA GET")), QStringLiteral("0.5"));
        const Frame after = masks::draw(*m_renderer, s3, sc3);
        QCOMPARE(after.image, before.image);
        QVERIFY(!after.scene.masking);
    }

    // --- commands and the stored form -------------------------------------------------------

    // RK§2: the add form ignores its argument (the location decides); the replies of an absent
    // built-in; the BOOL class; layer numbers above 8; the empty set; OBJECT_TYPE.
    void commands_data() { engines(); }
    void commands()
    {
        QFETCH(bool, v4);
        Session s;
        const QString sc = s.newScene(v4);
        const QString c = colourRect(s, sc, v4, QStringLiteral("c"), 100, 100, 0, 0, 0, kGreen);
        auto word = [&](const char *kind) {
            const auto item = s.save(sc, QStringLiteral("w"));
            if (!item)
                return qint64(-1);
            const codec::Element root = softmask::dataOf(*item);
            const codec::Element *k = softmask::containerNamed(&root, QStringLiteral("c"));
            const bool source = qstrcmp(kind, "MASK_SOURCE") == 0;
            const codec::Element *e = native::el::path(k, {quint16(source ? 0x0304 : 0x0306), quint16(source ? 0x0261 : 0x0262), 0x0260});
            return e ? qint64(native::el::getU32(e, 0)) : qint64(-1);
        };
        for (const char *kind : {"MASK_SOURCE", "MASK_TARGET"}) {
            const QString K = QLatin1String(kind), L = c + u'*' + K;
            const QString other = c + (K == QLatin1String("MASK_SOURCE") ? QStringLiteral("*MASK_TARGET") : QStringLiteral("*MASK_SOURCE"));
            s.run(L + QStringLiteral(" DELETE"));
            s.run(other + QStringLiteral(" DELETE"));
            // Absent.
            QCOMPARE(s.run(L + QStringLiteral(" GET")), QString());
            QCOMPARE(s.run(L + QStringLiteral("*ACTIVE GET")), QStringLiteral("0"));
            QCOMPARE(s.run(L + QStringLiteral("*ACTIVE SET 1")), QString());
            QCOMPARE(s.run(L + QStringLiteral(" GET")), QString()); // nothing was created
            QCOMPARE(s.run(L + QStringLiteral("*ACTIVE GET")), QStringLiteral("0"));
            QStringList props{QStringLiteral("LAYER GET"), QStringLiteral("LAYER SET 2")};
            if (K == QLatin1String("MASK_SOURCE"))
                props << QStringLiteral("INHERITED GET") << QStringLiteral("FORCE_VISIBLE SET 1");
            for (const QString &p : std::as_const(props)) {
                const QString cmd = L + u'*' + p;
                QCOMPARE(s.run(cmd), QStringLiteral("ERROR <%1 > :  at location <%2>").arg(cmd, K));
            }
            QCOMPARE(s.run(L + QStringLiteral(" GET")), QString());
            // The add form: whatever the argument says.
            const QStringList forms{QStringLiteral(" SET %1*%1").arg(K), QStringLiteral(" SET %1*NOPE").arg(K), QStringLiteral(" SET abc"), QStringLiteral(" SET"),
                                    K == QLatin1String("MASK_SOURCE") ? QStringLiteral(" SET MASK_TARGET*MASK_TARGET") : QStringLiteral(" SET MASK_SOURCE*MASK_SOURCE")};
            for (const QString &form : forms) {
                s.run(L + QStringLiteral(" DELETE"));
                QCOMPARE(s.run(L + form), QString());
                QCOMPARE(s.run(L + QStringLiteral(" GET")), L);
                QCOMPARE(s.run(other + QStringLiteral(" GET")), QString());
                QCOMPARE(s.run(L + QStringLiteral("*ACTIVE GET")), QStringLiteral("1"));
                QCOMPARE(s.run(L + QStringLiteral("*LAYER GET")), QStringLiteral("1"));
                QCOMPARE(s.run(L + QStringLiteral("*OBJECT_TYPE GET")), K);
            }
            QVERIFY(s.run(c + QStringLiteral("*DATA_EX GET 0")).contains(QStringLiteral("{%1 %1 %2}").arg(K, L)));
            // The other kind's add form replaces it, and back.
            QCOMPARE(s.run(other + QStringLiteral(" SET")), QString());
            QCOMPARE(s.run(L + QStringLiteral(" GET")), QString());
            QCOMPARE(s.run(L + QStringLiteral(" SET")), QString());
            QCOMPARE(s.run(other + QStringLiteral(" GET")), QString());
            // BOOL class: 1, ON, TRUE are true; everything else is false; never an error.
            QStringList bools{QStringLiteral("ACTIVE")};
            if (K == QLatin1String("MASK_SOURCE"))
                bools << QStringLiteral("INHERITED") << QStringLiteral("FORCE_VISIBLE");
            for (const QString &p : std::as_const(bools))
                for (const auto &[text, value] : {std::pair<const char *, const char *>{"1", "1"}, {"0", "0"}, {"ON", "1"}, {"OFF", "0"}, {"TRUE", "1"},
                                                  {"2", "0"}, {"1", "1"}, {"-1", "0"}, {"TRUE", "1"}, {"abc", "0"}, {"3", "0"}}) {
                    QCOMPARE(s.run(QStringLiteral("%1*%2 SET %3").arg(L, p, QLatin1String(text))), QString());
                    QCOMPARE(s.run(QStringLiteral("%1*%2 GET").arg(L, p)), QLatin1String(value));
                }
            s.run(L + QStringLiteral("*ACTIVE SET 1"));
            // Layer numbers: n is bit (n − 1) mod 32; GET lists bits 0 … 7.
            const struct {
                const char *set, *get;
                quint32 stored;
            } layers[] = {{"1", "1", 0x1},          {"1 3 8", "1 3 8", 0x85}, {"8 1", "1 8", 0x81}, {"3 3", "3", 0x4},     {"0", "", 0x80000000u},
                          {"9", "", 0x100},         {"33", "1", 0x1},         {"40", "8", 0x80},    {"1 9", "1", 0x101},   {"", "", 0},
                          {"2,5", "2", 0x2},        {"1.5", "1", 0x1},        {"2 5", "2 5", 0x12}};
            for (const auto &l : layers) {
                QCOMPARE(s.run(L + QStringLiteral("*LAYER SET ") + QLatin1String(l.set)).trimmed(), QString());
                QCOMPARE(s.run(L + QStringLiteral("*LAYER GET")), QLatin1String(l.get));
                QCOMPARE(word(kind), qint64(l.stored));
            }
        }
        // MASK_INVERT parses the same way; NUMBER_OF_MASK_BITS is read only.
        s.run(sc + QStringLiteral("*MASK_INVERT SET 9 0 1"));
        QCOMPARE(s.run(sc + QStringLiteral("*MASK_INVERT GET")), QStringLiteral("1"));
        s.run(sc + QStringLiteral("*MASK_INVERT SET 33"));
        QCOMPARE(s.run(sc + QStringLiteral("*GLOBALS*MASK_INVERT GET")), QStringLiteral("1"));
        s.run(sc + QStringLiteral("*MASK_INVERT SET"));
        QCOMPARE(s.run(sc + QStringLiteral("*MASK_INVERT GET")), QString());
        const QString bits = sc + QStringLiteral("*NUMBER_OF_MASK_BITS SET 8");
        QCOMPARE(s.run(bits), QStringLiteral("ERROR <%1 > : invalid command SET").arg(bits));
    }

    // RK§4: the stored form (flag, object, the three fields, their order) and its round trip
    // through SAVE_AS, LOAD and SAVE_AS again, byte for byte.
    void storedForm_data() { engines(); }
    void storedForm()
    {
        QFETCH(bool, v4);
        using namespace native::el;
        Basic b(v4);
        const QString child = b.rect(QStringLiteral("kid"), 10, 10, 0, 0, 0, kBlue, QStringLiteral("DOWN ") + b.src);
        b.run(b.src + QStringLiteral("*MASK_SOURCE*LAYER SET 1 3 8"));
        b.run(b.src + QStringLiteral("*MASK_SOURCE*INHERITED SET 0"));
        b.run(b.src + QStringLiteral("*MASK_SOURCE*FORCE_VISIBLE SET 1"));
        b.run(b.t + QStringLiteral("*MASK_TARGET*LAYER SET 2 5"));
        b.run(b.t + QStringLiteral("*MASK_TARGET*ACTIVE SET 0"));
        b.run(child + QStringLiteral("*MASK_SOURCE SET"));
        b.run(child + QStringLiteral("*MASK_SOURCE*LAYER SET 9"));
        b.run(b.sc + QStringLiteral("*MASK_INVERT SET 2 5"));
        const auto first = b.s.save(b.sc, QStringLiteral("first"));
        QVERIFY(first);
        const codec::Element root = softmask::dataOf(*first);
        const codec::Element *src = softmask::containerNamed(&root, QStringLiteral("s")), *tgt = softmask::containerNamed(&root, QStringLiteral("t"));
        QVERIFY(src && tgt);
        QCOMPARE(getU8(kid(src, 0x0305), 9), quint8(1));
        QCOMPARE(getU32(path(src, {0x0304, 0x0261, 0x0260}), 0), 0x85u);
        QCOMPARE(getU32(path(src, {0x0304, 0x0261, 0x0263}), 9), 0u);
        QCOMPARE(getU32(path(src, {0x0304, 0x0261, 0x0264}), 9), 1u);
        QCOMPARE(getU8(kid(src, 0x0307), 9), quint8(0));
        QVERIFY(!kid(src, 0x0306));
        QVERIFY(src->childIndex(0x0305) + 1 == src->childIndex(0x0304) && src->childIndex(0x0304) + 1 == src->childIndex(0x0307));
        QCOMPARE(getU8(kid(tgt, 0x0305), 9), quint8(0));
        QVERIFY(!kid(tgt, 0x0304));
        QCOMPARE(getU8(kid(tgt, 0x0307), 9), quint8(0)); // ACTIVE 0: the flag only, the object stays
        QCOMPARE(getU32(path(tgt, {0x0306, 0x0262, 0x0260}), 0), 0x12u);
        QCOMPARE(getU32(path(tgt, {0x0306, 0x0262, 0x0263}), 9), 1u);
        QCOMPARE(getU32(path(tgt, {0x0306, 0x0262, 0x0264}), 9), 0u);
        QVERIFY(tgt->childIndex(0x0307) + 1 == tgt->childIndex(0x0306));
        QCOMPARE(getU32(path(softmask::containerNamed(&root, QStringLiteral("kid")), {0x0304, 0x0261, 0x0260}), 0), 0x100u);
        // LOAD + SAVE_AS: the same Data bytes; the read-backs.
        const QString l = b.s.load(*first);
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const auto again = b.s.save(l, QStringLiteral("again"));
        QVERIFY(again);
        QCOMPARE(again->unit("Data")->decoded().raw, first->unit("Data")->decoded().raw);
        const QString ls = b.s.named(l, QStringLiteral("s")), lt = b.s.named(l, QStringLiteral("t"));
        QCOMPARE(b.run(ls + QStringLiteral("*MASK_SOURCE*LAYER GET")), QStringLiteral("1 3 8"));
        QCOMPARE(b.run(ls + QStringLiteral("*MASK_SOURCE*INHERITED GET")), QStringLiteral("0"));
        QCOMPARE(b.run(ls + QStringLiteral("*MASK_SOURCE*FORCE_VISIBLE GET")), QStringLiteral("1"));
        QCOMPARE(b.run(lt + QStringLiteral("*MASK_TARGET*LAYER GET")), QStringLiteral("2 5"));
        QCOMPARE(b.run(lt + QStringLiteral("*MASK_TARGET*ACTIVE GET")), QStringLiteral("0"));
        QCOMPARE(b.run(l + QStringLiteral("*MASK_INVERT GET")), QStringLiteral("2 5"));
        // decode → encode of the codec, byte for byte.
        const QByteArray data = first->unit("Data")->decoded().raw;
        auto doc = codec::SceneDocument::decode(data, first->referenceIds());
        QVERIFY(doc);
        QCOMPARE(doc->encode(), data);
    }

    // --- cost -------------------------------------------------------------------------------

    // A scene without masks does no mask work; the cost of a frame at 1920 × 1080 with masks
    // (two sources, three targets) against the same scene without, 8 samples per pixel.
    void frameCost_data() { engines(); }
    void frameCost()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Session s;
        const QString sc = s.newScene(v4);
        QStringList targets, sources;
        QString last;
        for (int i = 0; i < 3; ++i) {
            last = colourRect(s, sc, v4, QStringLiteral("t%1").arg(i), 300, 200, -100 + 100 * i, 0, -10.0 * i, i == 1 ? kBlue : kRed,
                              last.isEmpty() ? QString() : QStringLiteral("BOTTOM ") + last);
            targets << last;
        }
        for (int i = 0; i < 2; ++i) {
            last = colourRect(s, sc, v4, QStringLiteral("s%1").arg(i), 100, 100, -60 + 120 * i, 0, 0, kGreen, QStringLiteral("BOTTOM ") + last);
            sources << last;
        }
        DrawOptions o;
        o.size = QSize(1920, 1080);
        o.samples = 8;
        o.readback = false;
        auto cost = [&](const char *what) {
            const render::EvaluatedScene e = evaluate(s, sc, o);
            render::RenderOptions ro;
            ro.size = o.size;
            ro.samples = o.samples;
            ro.keepAlpha = true;
            ro.readback = false;
            m_renderer->render(e, ro); // resources
            m_renderer->render(e, ro);
            QList<double> gpu, frame, cpu;
            for (int i = 0; i < 40; ++i) {
                const render::RenderResult r = m_renderer->render(e, ro);
                gpu << r.gpuMs;
                frame << r.frameMs;
                cpu << r.cpuMs;
            }
            std::sort(gpu.begin(), gpu.end());
            std::sort(frame.begin(), frame.end());
            std::sort(cpu.begin(), cpu.end());
            qInfo("%s %-14s 1920x1080, 8 samples: gpu %.3f ms, record %.3f ms, frame %.3f ms (medians of 40)", v4 ? "V4" : "V3", what, gpu[20], cpu[20], frame[20]);
            return e;
        };
        const render::EvaluatedScene plain = cost("without masks");
        QVERIFY(!plain.maskTargets && !plain.masking);
        for (const render::DrawItem &i : plain.items)
            QVERIFY(!i.maskSource && !i.maskTarget);
        for (const QString &t : std::as_const(targets))
            s.run(t + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        for (const QString &c : std::as_const(sources))
            s.run(c + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        const render::EvaluatedScene masked = cost("with masks");
        QVERIFY(masked.maskTargets);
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
    // A Vulkan instance needs a platform with one; nothing is shown.
    if (qEnvironmentVariable("OBC_RHI") == QLatin1String("vulkan") && !qEnvironmentVariableIsEmpty("DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "xcb");
    QGuiApplication app(argc, argv);
    TstMasks test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_masks.moc"
