// TextBG with the PARENT target and empty targets as measured (specs/plugins/text-functions.md
// PTX§3.1): the parent's own geometry box in its own space (no subtree, no scaling, no
// position), the image quad of a container without geometry, a group parent (nothing written),
// the empty classic text (0.005 / 2·(L + R) wide, the line's height), Hide On Empty, PREV with
// no target, SCALE mode, the direction axes; PTX§3.2: the background's own SCALING / CENTER,
// margin changes reaching the interpreter mirror and a view mirror (the editor's path, also
// past the live gate of a text target), the plugin's own parameter writes stored, the panel's
// SHOW flags; RX§1.5: TextBG without the live gate in a scene last written by Viz 3.x, a Noggi
// background fitted by its drawn box (hAlignment / vAlignment). Scenes made by commands on a memory store, the
// plugin's results read from the interpreter's scene mirror after its function pass. No
// recorded data; the classic text uses the free DejaVu Sans (skipped without it).
#include "SoftMaskTestUtil.h"

#include "pluginhost/InstanceRecord.h"
#include "codec/VdbFile.h"

#include <QFile>
#include <QGuiApplication>
#include <QRegularExpression>

using namespace obc;
using softmask::Session;

namespace {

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

struct Result {
    double width = 0, height = 0;
    render::Vec3d position, scaling;
    bool active = true;
    bool found = false;
};

double geometryNumber(const render::LiveNode &n, const char *name)
{
    const auto &inst = n.geometry.instance;
    if (!inst)
        return std::numeric_limits<double>::quiet_NaN();
    const int i = inst->pluginClass().paramIndex(QString::fromLatin1(name));
    return i >= 0 ? inst->numberAt(i) : std::numeric_limits<double>::quiet_NaN();
}

// The scene's function pass, then the background `name` as the plugin left it.
Result settle(Session &s, const QString &scene, const QString &name = QStringLiteral("bg"))
{
    render::LiveScene &live = s.mirror(scene).live();
    live.settle();
    Result r;
    const render::LiveNode *n = live.findByName(name);
    if (!n)
        return r;
    r.found = true;
    r.width = geometryNumber(*n, "width");
    r.height = geometryNumber(*n, "height");
    r.position = n->position;
    r.scaling = n->scaling;
    r.active = n->active;
    return r;
}

// The box the scene mirror measures for the container `name` (its own geometry).
render::BoundingBox ownBox(Session &s, const QString &scene, const QString &name)
{
    render::LiveScene &live = s.mirror(scene).live();
    const render::LiveNode *n = live.findByName(name);
    return n ? live.geometryBox(*n) : render::BoundingBox{};
}

// A background `bg` (Rectangle 100 × 100 at (x, y, 1)) as the first child of `parent`, TextBG
// with target `which`, direction XY, lock off, the four int margins L R U B.
QString background(Session &s, const QString &scene, const QString &parent, int which = 1, double x = 0, double y = 0, int L = 1, int R = 1,
                   int U = 1, int B = 1)
{
    const QString bg = s.run(scene + QStringLiteral("*TREE CREATE DOWN ") + parent);
    s.run(bg + QStringLiteral("*NAME SET bg"));
    s.run(bg + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
    s.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 1").arg(bg).arg(x).arg(y));
    s.run(bg + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*TextBG"));
    const QString f = bg + QStringLiteral("*FUNCTION*TextBG*");
    s.run(f + QStringLiteral("m_iWhichTextContainer SET %1").arg(which));
    s.run(f + QStringLiteral("m_iDirection SET 2"));
    s.run(f + QStringLiteral("m_bLockMargins SET 0"));
    s.run(f + QStringLiteral("m_iLeftMargin SET %1").arg(L));
    s.run(f + QStringLiteral("m_iRightMargin SET %1").arg(R));
    s.run(f + QStringLiteral("m_iTopMargin SET %1").arg(U));
    s.run(f + QStringLiteral("m_iBottomMargin SET %1").arg(B));
    return bg;
}

void near(double a, double b, const char *what, double tol = 1e-4)
{
    QVERIFY2(std::abs(a - b) <= tol, qPrintable(QStringLiteral("%1: %2, want %3").arg(QLatin1String(what)).arg(a, 0, 'g', 9).arg(b, 0, 'g', 9)));
}

} // namespace

class TstTextBGParent : public QObject
{
    Q_OBJECT

private slots:
    // PTX§3.1: a Rectangle parent — its own box, whatever its children, scaling and position.
    void rectangleParent_data()
    {
        QTest::addColumn<QString>("variant");
        for (const char *v : {"solo", "second_child", "second_child_first", "parent_scaled", "parent_moved", "bg_offset", "v4"})
            QTest::newRow(v) << QString::fromLatin1(v);
    }
    void rectangleParent()
    {
        QFETCH(QString, variant);
        Session s;
        const QString sc = s.newScene(variant == QLatin1String("v4"));
        const QString p = s.rect(sc, QStringLiteral("p"), 100, 125);
        if (variant == QLatin1String("second_child_first"))
            s.rect(sc, QStringLiteral("c2"), 20, 20, 150, 40, 2, p);
        const bool offset = variant == QLatin1String("bg_offset");
        background(s, sc, p, 1, offset ? 30 : 0, offset ? 20 : 0);
        if (variant == QLatin1String("second_child")) {
            const QString c2 = s.run(sc + QStringLiteral("*TREE CREATE BOTTOM ") + s.named(sc, QStringLiteral("bg")));
            s.run(c2 + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
            s.run(c2 + QStringLiteral("*TRANSFORMATION*POSITION SET 150 40 2"));
            s.run(c2 + QStringLiteral("*TRANSFORMATION*SCALING SET 5 5 5"));
        }
        if (variant == QLatin1String("parent_scaled"))
            s.run(p + QStringLiteral("*TRANSFORMATION*SCALING SET 2 0.5 1"));
        if (variant == QLatin1String("parent_moved"))
            s.run(p + QStringLiteral("*TRANSFORMATION*POSITION SET 60 -30 0"));
        const Result r = settle(s, sc);
        QVERIFY(r.found);
        near(r.width, 104, "width");
        near(r.height, 129, "height");
        near(r.position.x, 0, "x");
        near(r.position.y, 0, "y");
        near(r.position.z, 1, "z (left alone)");
        QVERIFY(r.active);
        // The parent resized: the next pass follows.
        s.run(p + QStringLiteral("*GEOM*width SET 160"));
        s.run(p + QStringLiteral("*GEOM*height SET 60"));
        const Result again = settle(s, sc);
        near(again.width, 164, "width after the resize");
        near(again.height, 64, "height after the resize");
    }

    // PTX§3 formulas with the parent's box: unequal margins, one axis, SCALE mode.
    void marginsAxesScale()
    {
        {
            Session s;
            const QString sc = s.newScene();
            const QString p = s.rect(sc, QStringLiteral("p"), 100, 125);
            background(s, sc, p, 1, 0, 0, 5, 18, 11, 7);
            const Result r = settle(s, sc);
            near(r.width, 146, "width");
            near(r.height, 161, "height");
            near(r.position.x, 13, "x");
            near(r.position.y, 4, "y");
        }
        for (int dir : {0, 1}) {
            Session s;
            const QString sc = s.newScene();
            const QString p = s.rect(sc, QStringLiteral("p"), 100, 125);
            const QString bg = background(s, sc, p, 1, 30, 20);
            s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_iDirection SET %1").arg(dir));
            const Result r = settle(s, sc);
            near(r.width, dir == 0 ? 104 : 100, "width");
            near(r.height, dir == 0 ? 100 : 129, "height");
            near(r.position.x, dir == 0 ? 0 : 30, "x");
            near(r.position.y, dir == 0 ? 20 : 0, "y");
        }
        {
            Session s;
            const QString sc = s.newScene();
            const QString p = s.rect(sc, QStringLiteral("p"), 100, 125);
            const QString bg = background(s, sc, p);
            s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_iSizeParam SET 1"));
            const Result r = settle(s, sc);
            near(r.width, 100, "geometry width (left alone)");
            near(r.height, 100, "geometry height (left alone)");
            near(r.scaling.x, 1.04, "scaling x", 1e-6);
            near(r.scaling.y, 1.29, "scaling y", 1e-6);
        }
    }

    // The image quad of a container without geometry is its box (64 × 48 → 100 × 75).
    void imageParent()
    {
        Session s;
        QImage img(64, 48, QImage::Format_RGBA8888);
        img.fill(Qt::red);
        const QString id = s.addImage(QStringLiteral("tbg_img"), img);
        QVERIFY(!id.isEmpty());
        const QString sc = s.newScene();
        const QString p = s.container(sc, QStringLiteral("p"));
        s.run(p + QStringLiteral("*IMAGE SET ") + id);
        background(s, sc, p);
        const render::BoundingBox own = ownBox(s, sc, QStringLiteral("p"));
        QVERIFY(own.valid);
        near(own.max[0] - own.min[0], 100, "image quad width");
        near(own.max[1] - own.min[1], 75, "image quad height");
        const Result r = settle(s, sc);
        near(r.width, 104, "width");
        near(r.height, 79, "height");
        near(r.position.x, 0, "x");
        near(r.position.y, 0, "y");
    }

    // A parent with neither geometry nor image: nothing is written (size, position, ACTIVE).
    void groupParent_data()
    {
        QTest::addColumn<int>("hide");
        QTest::addColumn<int>("keep");
        QTest::addColumn<bool>("child");
        for (int h : {0, 1})
            for (int k : {0, 1})
                for (bool c : {false, true})
                    QTest::addRow("h%dk%d%s", h, k, c ? "_c2" : "") << h << k << c;
    }
    void groupParent()
    {
        QFETCH(int, hide);
        QFETCH(int, keep);
        QFETCH(bool, child);
        Session s;
        const QString sc = s.newScene();
        const QString p = s.container(sc, QStringLiteral("p"));
        const QString bg = background(s, sc, p, 1, 30, 20);
        s.run(bg + QStringLiteral("*GEOM*width SET 100"));
        s.run(bg + QStringLiteral("*GEOM*height SET 100"));
        s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_bHideOnEmpty SET %1").arg(hide));
        s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_bKeepMargins SET %1").arg(keep));
        if (child) {
            const QString c2 = s.run(sc + QStringLiteral("*TREE CREATE BOTTOM ") + bg);
            s.run(c2 + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        }
        const Result r = settle(s, sc);
        near(r.width, 100, "width");
        near(r.height, 100, "height");
        near(r.position.x, 30, "x");
        near(r.position.y, 20, "y");
        QVERIFY(r.active);
    }

    // An empty classic text parent: width 0.005 or 2·(L + R), the line's height, Hide On Empty;
    // a text of one space is not empty; the text set again restores everything.
    void emptyTextParent()
    {
        const QString ttf = dejaVuPath();
        if (ttf.isEmpty())
            QSKIP("DejaVuSans.ttf not found (set OBC_DEJAVU_SANS)");
        for (int hide : {0, 1})
            for (int keep : {0, 1}) {
                Session s;
                const QString imported = s.run(QStringLiteral("FONT IMPORT \"/f\" tbg_dv \"%1\"").arg(ttf));
                QVERIFY2(!imported.startsWith(QLatin1String("ERROR")), qPrintable(imported));
                const auto font = s.store->idOf(QStringLiteral("/f/tbg_dv"));
                QVERIFY(font);
                const QString sc = s.newScene();
                const QString p = s.container(sc, QStringLiteral("p"));
                s.run(p + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
                s.run(p + QStringLiteral("*GEOM*FONT SET ") + font->toEngineString(true));
                s.run(p + QStringLiteral("*GEOM*TEXT SET HH"));
                const QString bg = background(s, sc, p);
                s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_bHideOnEmpty SET %1").arg(hide));
                s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_bKeepMargins SET %1").arg(keep));
                const QString row = QStringLiteral("hide %1 keep %2").arg(hide).arg(keep);

                // "HH": the text's own box, Keep Margins changes nothing.
                const render::BoundingBox hh = ownBox(s, sc, QStringLiteral("p"));
                QVERIFY2(hh.valid && hh.max[0] - hh.min[0] > 10, qPrintable(row));
                Result r = settle(s, sc);
                near(r.width, hh.max[0] - hh.min[0] + 4, "HH width");
                near(r.height, hh.max[1] - hh.min[1] + 4, "HH height");
                near(r.position.x, (hh.min[0] + hh.max[0]) / 2, "HH x");
                near(r.position.y, (hh.min[1] + hh.max[1]) / 2, "HH y");
                QVERIFY2(r.active, qPrintable(row));

                // Emptied: a box of width 0 and the line's height.
                s.run(p + QStringLiteral("*GEOM*TEXT SET "));
                const render::BoundingBox e = ownBox(s, sc, QStringLiteral("p"));
                QVERIFY2(e.valid, qPrintable(row + QStringLiteral(": an empty text keeps a box")));
                near(e.max[0] - e.min[0], 0, "empty text box width");
                near(e.max[1] - e.min[1], hh.max[1] - hh.min[1], "empty text box height");
                r = settle(s, sc);
                near(r.width, keep ? 4 : 0.005, "empty width");
                near(r.height, hh.max[1] - hh.min[1] + 4, "empty height");
                near(r.position.x, (e.min[0] + e.max[0]) / 2, "empty x");
                near(r.position.y, (e.min[1] + e.max[1]) / 2, "empty y");
                QVERIFY2(r.active == !hide, qPrintable(row));

                // One space is not empty.
                s.run(p + QStringLiteral("*GEOM*TEXT SET \" \""));
                const render::BoundingBox sp = ownBox(s, sc, QStringLiteral("p"));
                r = settle(s, sc);
                QVERIFY2(r.active, qPrintable(row + QStringLiteral(": a space")));
                if (sp.valid && sp.max[0] > sp.min[0])
                    near(r.width, sp.max[0] - sp.min[0] + 4, "space width");

                // Set again: shown and sized again.
                s.run(p + QStringLiteral("*GEOM*TEXT SET HH"));
                r = settle(s, sc);
                QVERIFY2(r.active, qPrintable(row + QStringLiteral(": text back")));
                near(r.width, hh.max[0] - hh.min[0] + 4, "width back");
            }
    }

    // PREV with no previous sibling: width 0.005 (Keep Margins 0) or 2·(L + R), height 2·(B + U),
    // still active with Hide On Empty (no target is not an empty text).
    void noTarget()
    {
        for (int keep : {0, 1}) {
            Session s;
            const QString sc = s.newScene();
            const QString p = s.rect(sc, QStringLiteral("p"), 100, 125);
            const QString bg = background(s, sc, p, 0, 0, 0, 10, 10, 10, 10);
            s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_bKeepMargins SET %1").arg(keep));
            const Result r = settle(s, sc);
            near(r.width, keep ? 40 : 0.005, "width");
            near(r.height, 40, "height");
            QVERIFY(r.active);
        }
    }

    // PTX§3.2 checklist 4 [V `u_case_b20`, `u_case_l30`]: a margin SET re-runs the plugin; the
    // size and position follow at once, frame after frame, also after several changes.
    void liveMarginUpdate()
    {
        Session s;
        const QString sc = s.newScene();
        const QString p = s.rect(sc, QStringLiteral("p"), 100, 125);
        const QString bg = background(s, sc, p, 1, 0, 0, 10, 10, 10, 10);
        Result r = settle(s, sc);
        near(r.width, 140, "width");
        near(r.height, 165, "height");
        const QString f = bg + QStringLiteral("*FUNCTION*TextBG*");
        s.run(f + QStringLiteral("m_iBottomMargin SET 20"));
        r = settle(s, sc);
        near(r.height, 185, "height after B 20");
        near(r.position.y, -10, "y after B 20");
        r = settle(s, sc);
        near(r.height, 185, "height, next frame");
        s.run(f + QStringLiteral("m_iLeftMargin SET 30"));
        r = settle(s, sc);
        near(r.width, 180, "width after L 30");
        near(r.position.x, -20, "x after L 30");
        near(r.height, 185, "height kept");
        // High Precision: the float set drives it.
        s.run(f + QStringLiteral("m_bHighPrecision SET 1"));
        s.run(f + QStringLiteral("m_fTopMargin SET 2.5"));
        r = settle(s, sc);
        near(r.height, 125 + 2 * (20 + 2.5), "height after HP U 2.5");
        // The background's own scaling changed: followed too.
        s.run(bg + QStringLiteral("*TRANSFORMATION*SCALING SET 2 0.5 1"));
        r = settle(s, sc);
        near(r.width, 180 / 2.0, "width / S.x");
        near(r.height, (125 + 2 * (20 + 2.5)) / 0.5, "height / S.y");
        // Replacing the geometry stops the updates [V PTX§3].
        s.run(bg + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        r = settle(s, sc);
        const double w = r.width;
        s.run(f + QStringLiteral("m_iLeftMargin SET 50"));
        r = settle(s, sc);
        near(r.width, w, "no update after the geometry was replaced");
    }

    // The same with a classic text as the parent (the subtitle case): a text target makes the
    // live gate compare the plugin's reads with the scene as loaded, so a margin change must
    // count as a changed input even when the node is re-read (a new instance).
    void liveMarginUpdateTextParent()
    {
        const QString ttf = dejaVuPath();
        if (ttf.isEmpty())
            QSKIP("DejaVuSans.ttf not found (set OBC_DEJAVU_SANS)");
        Session s;
        const QString imported = s.run(QStringLiteral("FONT IMPORT \"/f\" tbg_dv \"%1\"").arg(ttf));
        QVERIFY2(!imported.startsWith(QLatin1String("ERROR")), qPrintable(imported));
        const auto font = s.store->idOf(QStringLiteral("/f/tbg_dv"));
        QVERIFY(font);
        const QString sc = s.newScene();
        const QString p = s.container(sc, QStringLiteral("p"));
        s.run(p + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        s.run(p + QStringLiteral("*GEOM*FONT SET ") + font->toEngineString(true));
        s.run(p + QStringLiteral("*GEOM*TEXT SET HH"));
        s.run(p + QStringLiteral("*TRANSFORMATION*SCALING SET 0.31 0.31 0.31"));
        const QString bg = background(s, sc, p, 1, 0, 0, 12, 12, 0, 7);
        s.run(bg + QStringLiteral("*TRANSFORMATION*SCALING SET 0.73 1.15 1"));
        s.run(bg + QStringLiteral("*TRANSFORMATION*CENTER SET 0 -36.098 0"));
        const render::BoundingBox hh = ownBox(s, sc, QStringLiteral("p"));
        QVERIFY(hh.valid);
        const double tw = hh.max[0] - hh.min[0], th = hh.max[1] - hh.min[1], tcx = (hh.min[0] + hh.max[0]) / 2,
                     tcy = (hh.min[1] + hh.max[1]) / 2;
        Result r = settle(s, sc);
        near(r.width, (tw + 48) / 0.73, "width");
        near(r.height, (th + 14) / 1.15, "height");
        near(r.position.x, tcx, "x");
        near(r.position.y, tcy - 7 - 36.098, "y");
        const QString f = bg + QStringLiteral("*FUNCTION*TextBG*");
        s.run(f + QStringLiteral("m_iBottomMargin SET 20"));
        r = settle(s, sc);
        near(r.height, (th + 40) / 1.15, "height after B 20");
        near(r.position.y, tcy - 20 - 36.098, "y after B 20");
        s.run(f + QStringLiteral("m_iLeftMargin SET 30"));
        r = settle(s, sc);
        near(r.width, (tw + 84) / 0.73, "width after L 30");
        near(r.position.x, tcx - 18, "x after L 30");
        // Back to the values the scene had: the plugin's result follows again.
        s.run(f + QStringLiteral("m_iLeftMargin SET 12"));
        s.run(f + QStringLiteral("m_iBottomMargin SET 7"));
        r = settle(s, sc);
        near(r.width, (tw + 48) / 0.73, "width back");
        near(r.height, (th + 14) / 1.15, "height back");
    }

    // The editor's path: the Renderer's view mirror gets the changed container as a whole
    // (ViewDelta::Container, the node re-read, a new TextBG instance). With a text target the
    // live gate compares the plugin's reads with the scene as loaded; a scene whose stored
    // values are already the plugin's result (as the engine saves it) is gated at first, and
    // a margin change must still reach the drawn background.
    void viewMarginUpdateStoredResult()
    {
        const QString ttf = dejaVuPath();
        if (ttf.isEmpty())
            QSKIP("DejaVuSans.ttf not found (set OBC_DEJAVU_SANS)");
        Session s;
        const QString imported = s.run(QStringLiteral("FONT IMPORT \"/f\" tbg_dv \"%1\"").arg(ttf));
        QVERIFY2(!imported.startsWith(QLatin1String("ERROR")), qPrintable(imported));
        const auto font = s.store->idOf(QStringLiteral("/f/tbg_dv"));
        QVERIFY(font);
        const QString sc = s.newScene();
        const QString p = s.container(sc, QStringLiteral("p"));
        s.run(p + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        s.run(p + QStringLiteral("*GEOM*FONT SET ") + font->toEngineString(true));
        s.run(p + QStringLiteral("*GEOM*TEXT SET HH"));
        const QString bg = background(s, sc, p, 1, 0, 0, 12, 12, 0, 7);
        s.run(bg + QStringLiteral("*TRANSFORMATION*SCALING SET 0.73 1.15 1"));
        s.run(bg + QStringLiteral("*TRANSFORMATION*CENTER SET 0 -36.098 0"));
        const render::BoundingBox hh = ownBox(s, sc, QStringLiteral("p"));
        QVERIFY(hh.valid);
        const double th = hh.max[1] - hh.min[1], tcy = (hh.min[1] + hh.max[1]) / 2;
        // The plugin's result stored, as a scene saved by the engine holds it.
        const Result first = settle(s, sc);
        s.run(bg + QStringLiteral("*GEOM*width SET %1").arg(first.width, 0, 'g', 17));
        s.run(bg + QStringLiteral("*GEOM*height SET %1").arg(first.height, 0, 'g', 17));
        s.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 %4").arg(bg).arg(first.position.x, 0, 'g', 17).arg(first.position.y, 0, 'g', 17).arg(first.position.z, 0, 'g', 17));

        // A view mirror built from the scene as it is now (a Renderer view after the load).
        native::Runtime &rt = s.in.runtime();
        native::Scene *scene = s.scene(sc);
        QVERIFY(scene);
        native::SceneMirror view(rt.sceneSource(*scene));
        render::LiveScene &live = view.live();
        auto bgResult = [&] {
            live.settle();
            Result r;
            if (const render::LiveNode *n = live.findByName(QStringLiteral("bg"))) {
                r.found = true;
                r.width = geometryNumber(*n, "width");
                r.height = geometryNumber(*n, "height");
                r.position = n->position;
            }
            return r;
        };
        Result r = bgResult();
        QVERIFY(r.found);
        near(r.height, (th + 14) / 1.15, "height as loaded");
        auto sendContainer = [&] {
            native::Container *c = rt.container(bg.mid(1).toLongLong());
            QVERIFY(c);
            native::ViewDelta d;
            d.kind = native::ViewDelta::Container;
            d.scene = scene->handle;
            d.container = c->handle;
            d.element = std::make_shared<const codec::Element>(c->get().el);
            d.references = scene->references;
            d.assets = scene->assets;
            view.beginDeltas();
            view.apply(d);
            view.endDeltas();
        };
        s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_iBottomMargin SET 20"));
        sendContainer();
        r = bgResult();
        near(r.height, (th + 40) / 1.15, "view height after B 20");
        near(r.position.y, tcy - 20 - 36.098, "view y after B 20");
        s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_iBottomMargin SET 7"));
        sendContainer();
        r = bgResult();
        near(r.height, (th + 14) / 1.15, "view height back at B 7");
    }

    // PTX§3.2: the background's own SCALING S and CENTER c (as GET answers it). W/H: size / S,
    // position = T.centre + margin difference + c; SCALE: position = … + S_new·c; S and c
    // are not written; PREV / OTHER the same way.
    void ownScalingCenter()
    {
        struct Case {
            const char *name;
            int which, sizeParam;
            double sx, sy, cx, cy;
            double w, h, x, y, outSx, outSy;
        };
        const Case cases[] = {
            {"parent_s2", 1, 0, 2, 0.5, 0, 0, 70, 330, 0, 0, 2, 0.5},
            {"parent_c", 1, 0, 1, 1, 20, -10, 140, 165, 20, -10, 1, 1},
            {"parent_combo", 1, 0, 0.73, 1.15, 0, 36.098, 140 / 0.73, 165 / 1.15, 0, 36.098, 0.73, 1.15},
            {"parent_combo2", 1, 0, 2, 0.5, 20, -10, 70, 330, 20, -10, 2, 0.5},
            {"parent_scale_combo", 1, 1, 0.73, 1.15, 0, 36.098, 100, 100, 0, 36.098 * 1.65, 1.4, 1.65},
            {"parent_scale_c", 1, 1, 2, 0.5, 20, -10, 100, 100, 28, -16.5, 1.4, 1.65},
            {"prev_combo2", 0, 0, 2, 0.5, 20, -10, 70, 330, 60, 0, 2, 0.5},
            {"other_combo2", 3, 0, 2, 0.5, 20, -10, 70, 330, 60, 0, 2, 0.5},
            {"prev_scale_combo2", 0, 1, 2, 0.5, 20, -10, 100, 100, 68, -6.5, 1.4, 1.65},
        };
        for (const Case &c : cases) {
            Session s;
            const QString sc = s.newScene();
            QString bg;
            if (c.which == 1) {
                const QString p = s.rect(sc, QStringLiteral("p"), 100, 125);
                bg = background(s, sc, p, 1, 0, 0, 10, 10, 10, 10);
            } else {
                const QString g = s.container(sc, QStringLiteral("g"));
                const QString t = s.rect(sc, QStringLiteral("t"), 100, 125, 40, 10, 0, g);
                bg = s.run(sc + QStringLiteral("*TREE CREATE BOTTOM ") + t);
                s.run(bg + QStringLiteral("*NAME SET bg"));
                s.run(bg + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
                s.run(bg + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*TextBG"));
                const QString f = bg + QStringLiteral("*FUNCTION*TextBG*");
                s.run(f + QStringLiteral("m_iWhichTextContainer SET %1").arg(c.which));
                s.run(f + QStringLiteral("m_bLockMargins SET 0"));
                if (c.which == 3)
                    s.run(f + QStringLiteral("m_pszContainer SET ") + t);
            }
            s.run(QStringLiteral("%1*TRANSFORMATION*SCALING SET %2 %3 1").arg(bg).arg(c.sx).arg(c.sy));
            s.run(QStringLiteral("%1*TRANSFORMATION*CENTER SET %2 %3 0").arg(bg).arg(c.cx).arg(c.cy));
            s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_iSizeParam SET %1").arg(c.sizeParam));
            const Result r = settle(s, sc);
            QVERIFY2(r.found, c.name);
            const QByteArray n = c.name;
            near(r.width, c.w, (n + " width").constData());
            near(r.height, c.h, (n + " height").constData());
            near(r.position.x, c.x, (n + " x").constData());
            near(r.position.y, c.y, (n + " y").constData());
            near(r.scaling.x, c.outSx, (n + " scaling x").constData(), 1e-6);
            near(r.scaling.y, c.outSy, (n + " scaling y").constData(), 1e-6);
        }
    }

    // The plugin's own parameter writes are stored like a SET (they survive the re-read of the
    // container): Lock Margins copies left ↔ right and top ↔ bottom; switching High Precision
    // on copies the ints into the floats, off truncates the floats into the ints [V PTX§3];
    // setting High Precision to the value it has changes nothing (PTX§3.2 `u_case` [V]).
    void companionWritesStored()
    {
        Session s;
        const QString sc = s.newScene();
        const QString p = s.rect(sc, QStringLiteral("p"), 100, 125);
        const QString bg = background(s, sc, p, 1, 0, 0, 12, 12, 0, 7);
        const QString f = bg + QStringLiteral("*FUNCTION*TextBG*");
        auto get = [&](const char *name) { return s.run(f + QLatin1String(name) + QStringLiteral(" GET")).toDouble(); };
        s.run(f + QStringLiteral("m_bHighPrecision SET 0"));
        QCOMPARE(get("m_iLeftMargin"), 12.0);
        QCOMPARE(get("m_iBottomMargin"), 7.0);
        s.run(f + QStringLiteral("m_bHighPrecision SET 1"));
        QCOMPARE(get("m_fLeftMargin"), 12.0);
        QCOMPARE(get("m_fBottomMargin"), 7.0);
        QCOMPARE(get("m_fTopMargin"), 0.0);
        s.run(f + QStringLiteral("m_fLeftMargin SET 2.5"));
        s.run(f + QStringLiteral("m_fBottomMargin SET 1.5"));
        s.run(f + QStringLiteral("m_bHighPrecision SET 0"));
        QCOMPARE(get("m_iLeftMargin"), 2.0);
        QCOMPARE(get("m_iBottomMargin"), 1.0);
        s.run(f + QStringLiteral("m_bLockMargins SET 1"));
        s.run(f + QStringLiteral("m_iLeftMargin SET 3"));
        QCOMPARE(get("m_iRightMargin"), 3.0);
        QCOMPARE(get("m_iBottomMargin"), 1.0);
        const Result r = settle(s, sc);
        near(r.width, 100 + 2 * 6, "width with the locked pair");
    }

    // PTX§3.2 GUI table: `DATA GET_WITH_ESCAPED_CHARS` reports SHOW 0 (ENABLED stays 1) for the
    // fields that do not apply, and follows a SET at once.
    void panelVisibility()
    {
        static const QStringList names{QStringLiteral("m_iSizeParam"),     QStringLiteral("m_iWhichTextContainer"), QStringLiteral("m_pszContainer"),
                                       QStringLiteral("m_iDirection"),     QStringLiteral("m_bHideOnEmpty"),        QStringLiteral("m_bKeepMargins"),
                                       QStringLiteral("m_bHighPrecision"), QStringLiteral("m_iRightMargin"),        QStringLiteral("m_iLeftMargin"),
                                       QStringLiteral("m_iBottomMargin"),  QStringLiteral("m_iTopMargin"),          QStringLiteral("m_fRightMargin"),
                                       QStringLiteral("m_fLeftMargin"),    QStringLiteral("m_fBottomMargin"),       QStringLiteral("m_fTopMargin"),
                                       QStringLiteral("m_bLockMargins"),   QStringLiteral("m_bEnableSubstring"),    QStringLiteral("m_iFirstChar"),
                                       QStringLiteral("m_iLastChar")};
        Session s;
        const QString sc = s.newScene();
        const QString p = s.container(sc, QStringLiteral("p"));
        s.run(p + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        s.run(p + QStringLiteral("*GEOM*TEXT SET HH"));
        const QString bg = s.container(sc, QStringLiteral("bg"), p);
        s.run(bg + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        s.run(bg + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*TextBG"));
        const QString rect = s.run(sc + QStringLiteral("*TREE CREATE BOTTOM ") + bg);
        s.run(rect + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        const QString f = bg + QStringLiteral("*FUNCTION*TextBG*");
        auto hidden = [&] {
            static const QRegularExpression re(QStringLiteral("\\{ (\"[^\"]*\"|\\S+) (\\d) (\\d) (\\d) \\}"));
            QStringList out;
            int i = 0;
            for (auto it = re.globalMatch(s.run(f + QStringLiteral("DATA GET_WITH_ESCAPED_CHARS"))); it.hasNext(); ++i) {
                const auto m = it.next();
                if (m.captured(2) != QLatin1String("1"))
                    out << QStringLiteral("greyed:") + names.value(i);
                if (m.captured(3) == QLatin1String("0"))
                    out << names.value(i);
            }
            return out.join(u' ');
        };
        // Defaults (PREV, no previous container): one int set, no container, no Keep Margins, no substring.
        QCOMPARE(hidden(), QStringLiteral("m_pszContainer m_bKeepMargins m_fRightMargin m_fLeftMargin m_fBottomMargin m_fTopMargin "
                                          "m_bEnableSubstring m_iFirstChar m_iLastChar"));
        s.run(f + QStringLiteral("m_bHighPrecision SET 1"));
        QCOMPARE(hidden(), QStringLiteral("m_pszContainer m_bKeepMargins m_iRightMargin m_iLeftMargin m_iBottomMargin m_iTopMargin "
                                          "m_bEnableSubstring m_iFirstChar m_iLastChar"));
        s.run(f + QStringLiteral("m_iDirection SET 0"));
        QCOMPARE(hidden(), QStringLiteral("m_pszContainer m_bKeepMargins m_iRightMargin m_iLeftMargin m_iBottomMargin m_iTopMargin "
                                          "m_fBottomMargin m_fTopMargin m_bEnableSubstring m_iFirstChar m_iLastChar"));
        s.run(f + QStringLiteral("m_bHighPrecision SET 0"));
        s.run(f + QStringLiteral("m_iDirection SET 1"));
        s.run(f + QStringLiteral("m_bHideOnEmpty SET 0"));
        QCOMPARE(hidden(), QStringLiteral("m_pszContainer m_iRightMargin m_iLeftMargin m_fRightMargin m_fLeftMargin m_fBottomMargin m_fTopMargin "
                                          "m_bEnableSubstring m_iFirstChar m_iLastChar"));
        s.run(f + QStringLiteral("m_iDirection SET 2"));
        s.run(f + QStringLiteral("m_bHideOnEmpty SET 1"));
        // PARENT = the text: Enable Substring shown, First / Last only when it is on.
        s.run(f + QStringLiteral("m_iWhichTextContainer SET 1"));
        QCOMPARE(hidden(), QStringLiteral("m_pszContainer m_bKeepMargins m_fRightMargin m_fLeftMargin m_fBottomMargin m_fTopMargin "
                                          "m_iFirstChar m_iLastChar"));
        s.run(f + QStringLiteral("m_bEnableSubstring SET 1"));
        QCOMPARE(hidden(), QStringLiteral("m_pszContainer m_bKeepMargins m_fRightMargin m_fLeftMargin m_fBottomMargin m_fTopMargin"));
        // NEXT = a Rectangle: no substring fields even with the value 1; OTHER: the container slot.
        s.run(f + QStringLiteral("m_iWhichTextContainer SET 2"));
        QCOMPARE(hidden(), QStringLiteral("m_pszContainer m_bKeepMargins m_fRightMargin m_fLeftMargin m_fBottomMargin m_fTopMargin "
                                          "m_bEnableSubstring m_iFirstChar m_iLastChar"));
        s.run(f + QStringLiteral("m_iWhichTextContainer SET 3"));
        s.run(f + QStringLiteral("m_pszContainer SET ") + p);
        QCOMPARE(hidden(), QStringLiteral("m_bKeepMargins m_fRightMargin m_fLeftMargin m_fBottomMargin m_fTopMargin"));
    }

    // RX§1.5.7 item 3: a scene last written by Viz 3.x stores TextBG results fitted to that
    // version's text box; 5.x re-runs TextBG when it draws, so OBC lets TextBG write from the
    // first evaluation there (no live gate). The user's subtitle case with DejaVu Sans for the
    // store font: CENTER / BOTTOM, L −8.2, K 3.5, the background's own S (0.73, 1.15) and
    // c (0, −36.098), margins 12 / 12 / 7 / 0, the stale 3.14 values stored. A 5.x writer, an
    // OBC-made scene and a 3.x scene whose font is missing keep the gate (the stored values).
    void vizThreeSceneRewritesTextBG_data()
    {
        QTest::addColumn<QByteArray>("notes"); // newest first, '|' between notes; empty: as OBC saved it
        QTest::addColumn<bool>("dropFont");
        QTest::addColumn<bool>("rewritten");
        QTest::newRow("viz_3_14_archive") << QByteArray("app=obc_editor;ver=0.1.16;archive=/x/1712.via|app=viz;ver=3.14.2.91637") << false << true;
        QTest::newRow("viz_3_14_then_obc") << QByteArray("app=obc;ver=0.1.17|app=viz;ver=3.14.2.91637") << false << true;
        QTest::newRow("viz_5_3") << QByteArray("app=viz;ver=5.3.0.60024|app=viz;ver=3.14.2.91637") << false << false;
        QTest::newRow("obc_only") << QByteArray() << false << false;
        QTest::newRow("viz_3_14_font_missing") << QByteArray("app=viz;ver=3.14.2.91637") << true << false;
    }
    void vizThreeSceneRewritesTextBG()
    {
        QFETCH(QByteArray, notes);
        QFETCH(bool, dropFont);
        QFETCH(bool, rewritten);
        const QString ttf = dejaVuPath();
        if (ttf.isEmpty())
            QSKIP("DejaVuSans.ttf not found (set OBC_DEJAVU_SANS)");
        Session s;
        const QString imported = s.run(QStringLiteral("FONT IMPORT \"/f\" tbg_dv \"%1\"").arg(ttf));
        QVERIFY2(!imported.startsWith(QLatin1String("ERROR")), qPrintable(imported));
        const auto font = s.store->idOf(QStringLiteral("/f/tbg_dv"));
        QVERIFY(font);
        const QString sc = s.newScene();
        const QString p = s.container(sc, QStringLiteral("p"));
        s.run(p + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        s.run(p + QStringLiteral("*GEOM*FONT SET ") + font->toEngineString(true));
        s.run(p + QStringLiteral("*GEOM*TEXT SET Co Pan robi w ambasadzie?"));
        s.run(p + QStringLiteral("*GEOM*ORIENTATION SET CENTER"));
        s.run(p + QStringLiteral("*GEOM*VERTICAL_ORIENTATION SET BOTTOM"));
        s.run(p + QStringLiteral("*GEOM*LINE_SPACING SET -8.2"));
        s.run(p + QStringLiteral("*GEOM*KERNING SET 3.5"));
        s.run(p + QStringLiteral("*TRANSFORMATION*SCALING SET 0.31 0.31 0.31"));
        const QString bg = background(s, sc, p, 1, 0, 0, 12, 12, 0, 7);
        s.run(bg + QStringLiteral("*TRANSFORMATION*SCALING SET 0.73 1.15 1"));
        s.run(bg + QStringLiteral("*TRANSFORMATION*CENTER SET 0 -36.098 0"));
        // The values Viz 3.14 stored (classic_text_vbox.json, user_subtitle_case).
        s.run(bg + QStringLiteral("*GEOM*width SET 1357.8423"));
        s.run(bg + QStringLiteral("*GEOM*height SET 66.134262"));
        s.run(bg + QStringLiteral("*TRANSFORMATION*POSITION SET -2.775 -8.79406 0"));
        auto item = s.save(sc, QStringLiteral("tbg_v314"));
        QVERIFY(item);
        if (!notes.isEmpty()) {
            codec::AssetUnit *vu = item->unit("VERSION");
            QVERIFY(vu);
            auto v = codec::VersionUnit::parse(vu->bytes);
            QVERIFY(v);
            v->notes.clear();
            for (const QByteArray &n : notes.split('|')) {
                codec::VersionUnit::Note note;
                note.time = 1765000000;
                note.text = n;
                v->notes.append(note);
            }
            vu->bytes = v->serialize();
            s.store->put(*item, softmask::kFolder);
        }
        if (dropFont) {
            // The scene names a font the store does not have: a system-font stand-in (RX§1.3).
            for (codec::AssetItem::Reference &r : item->references)
                if (r.id == *font)
                    r.id = codec::AssetId::createRandom();
            s.store->put(*item, softmask::kFolder);
        }
        const QString loaded = s.load(*item);
        QVERIFY2(loaded.startsWith(u'#'), qPrintable(loaded));
        render::LiveScene &live = s.mirror(loaded).live();
        const render::LiveNode *text = live.findByName(QStringLiteral("p"));
        QVERIFY(text);
        QCOMPARE(live.textStandIn(*text), dropFont);
        QCOMPARE(live.document().vizVersion.startsWith(QLatin1String("3.")), !notes.isEmpty() && !notes.startsWith("app=viz;ver=5"));
        const render::BoundingBox t = live.geometryBox(*text);
        QVERIFY(t.valid);
        const double tw = t.max[0] - t.min[0], th = t.max[1] - t.min[1], tcx = (t.min[0] + t.max[0]) / 2, tcy = (t.min[1] + t.max[1]) / 2;
        for (int frame = 0; frame < 2; ++frame) {
            const Result r = settle(s, loaded);
            QVERIFY(r.found);
            if (rewritten) {
                // PTX§3.2 on OBC's box: with DIN2014-Regular-_ (y −10.0375 … 41.575) this is
                // height 57.0543 and y −27.3293 (RX§1.5.4 point 4).
                near(r.width, (tw + 48) / 0.73, "width");
                near(r.height, (th + 14) / 1.15, "height");
                near(r.position.x, tcx, "x");
                near(r.position.y, tcy - 7 - 36.098, "y");
            } else {
                near(r.width, 1357.8423, "stored width");
                near(r.height, 66.134262, "stored height");
                near(r.position.x, -2.775, "stored x");
                near(r.position.y, -8.79406, "stored y");
            }
        }
    }

    // RX§1.5.6: TextBG fits a Noggi background by its drawn box. hAlignment 0 (x ∈ [0, w]) and
    // vAlignment 2 (y ∈ [−h, 0]): x = T.left − 2·L, y = T.top + 2·U at S 1, c 0 [S]; with own
    // S and c the drawn centre keeps PTX§3.2's c·(1 − S) offset [I]; SCALE mode likewise.
    void alignedNoggiBackground()
    {
        struct Case {
            const char *name;
            int hAlign, vAlign, sizeParam;
            double sx, sy, cx, cy;
        };
        const Case cases[] = {
            {"h0_v2", 0, 2, 0, 1, 1, 0, 0},
            {"h2_v0", 2, 0, 0, 1, 1, 0, 0},
            {"h1_v1", 1, 1, 0, 1, 1, 0, 0},
            {"h0_v2_combo", 0, 2, 0, 2, 0.5, 20, -10},
            {"h0_v2_scale", 0, 2, 1, 1, 1, 0, 0},
            {"h0_v2_scale_combo", 0, 2, 1, 2, 0.5, 20, -10},
        };
        for (const Case &c : cases) {
            Session s;
            const QString sc = s.newScene();
            const QString p = s.rect(sc, QStringLiteral("p"), 100, 125); // T: x −50 … 50, y −62.5 … 62.5
            const QString bg = background(s, sc, p, 1, 0, 0, 10, 10, 10, 10);
            s.run(bg + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Noggi"));
            s.run(bg + QStringLiteral("*GEOM*hAlignment SET %1").arg(c.hAlign));
            s.run(bg + QStringLiteral("*GEOM*vAlignment SET %1").arg(c.vAlign));
            s.run(bg + QStringLiteral("*GEOM*stretch SET 0")); // no shear: the drawn box is w × h
            s.run(QStringLiteral("%1*TRANSFORMATION*SCALING SET %2 %3 1").arg(bg).arg(c.sx).arg(c.sy));
            s.run(QStringLiteral("%1*TRANSFORMATION*CENTER SET %2 %3 0").arg(bg).arg(c.cx).arg(c.cy));
            s.run(bg + QStringLiteral("*FUNCTION*TextBG*m_iSizeParam SET %1").arg(c.sizeParam));
            const Result r = settle(s, sc);
            QVERIFY2(r.found, c.name);
            const QByteArray n = c.name;
            if (c.sizeParam == 0 && c.sx == 1 && c.sy == 1) {
                near(r.width, 140, (n + " width").constData());
                near(r.height, 165, (n + " height").constData());
                const double x = c.hAlign == 0 ? -70 : c.hAlign == 2 ? 70 : 0, y = c.vAlign == 2 ? 82.5 : c.vAlign == 0 ? -82.5 : 0;
                near(r.position.x, x, (n + " x").constData());
                near(r.position.y, y, (n + " y").constData());
            }
            // The drawn box: position + S·(v − c) over the Noggi's own box.
            render::LiveScene &live = s.mirror(sc).live();
            const render::LiveNode *b = live.findByName(QStringLiteral("bg"));
            QVERIFY(b);
            const render::BoundingBox own = live.geometryBox(*b);
            QVERIFY2(own.valid, c.name);
            const double S[2] = {r.scaling.x, r.scaling.y}, C[2] = {c.cx, c.cy}, P[2] = {r.position.x, r.position.y};
            const double size[2] = {140, 165};
            for (int k = 0; k < 2; ++k) {
                const double a = P[k] + S[k] * (own.min[k] - C[k]), z = P[k] + S[k] * (own.max[k] - C[k]);
                near(std::abs(z - a), size[k], (n + " drawn size " + char('x' + k)).constData());
                // W/H keeps the original's c·(1 − S) offset; SCALE centres the drawn box.
                const double centre = c.sizeParam == 1 ? 0 : C[k] * (1 - (k ? c.sy : c.sx));
                near((a + z) / 2, centre, (n + " drawn centre " + char('x' + k)).constData());
            }
        }
    }

    // A background hidden by the user whose target is not a text (NEXT = a Rectangle) stays
    // hidden with Hide On Empty: the plugin writes ACTIVE only for a text target.
    void hiddenWithNonTextTarget()
    {
        Session s;
        const QString sc = s.newScene();
        const QString p = s.rect(sc, QStringLiteral("p"), 100, 125);
        const QString bg = background(s, sc, p, 2);
        const QString next = s.run(sc + QStringLiteral("*TREE CREATE BOTTOM ") + bg);
        s.run(next + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        s.run(bg + QStringLiteral("*ACTIVE SET 0"));
        const Result r = settle(s, sc);
        QVERIFY(r.found);
        QVERIFY(!r.active);
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstTextBGParent t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_textbg_parent.moc"
