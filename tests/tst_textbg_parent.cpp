// TextBG with the PARENT target and empty targets as measured (specs/plugins/text-functions.md
// PTX§3.1): the parent's own geometry box in its own space (no subtree, no scaling, no
// position), the image quad of a container without geometry, a group parent (nothing written),
// the empty classic text (0.005 / 2·(L + R) wide, the line's height), Hide On Empty, PREV with
// no target, SCALE mode, the direction axes. Scenes made by commands on a memory store, the
// plugin's results read from the interpreter's scene mirror after its function pass. No
// recorded data; the classic text uses the free DejaVu Sans (skipped without it).
#include "SoftMaskTestUtil.h"

#include "pluginhost/InstanceRecord.h"

#include <QFile>
#include <QGuiApplication>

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
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstTextBGParent t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_textbg_parent.moc"
