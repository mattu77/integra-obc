// OBC Control's project model and command sequences (specs/control/README.md CT§10
// tst_control_model; C1 types): the project JSON round trip with unknown fields kept
// (CT§9), groups and delays, the engines/channels settings (CT§7, in a private
// XDG_CONFIG_HOME) and each C1 type's commands per verb (CT§4). The canvas layout
// (CT§9 `layout`, notes C1.2): round trip, migration of files without cells, moves,
// overlap refusal, resizing, groups growing for their children. The top-level action
// holding a group member (what On Air runs, notes C1.4). Notes C2.1: the tile-field
// choice (default and explicit), the title size, sceneDefaults and the new types
// (Scene Out, Cleanup Renderer) through the JSON round trip. Notes C3b: linked actions
// (round trip on two tabs and in a group, copies that disagree on load, propagation of
// the shared part only, unlink, a delete leaving one copy).
#include "ActionCommands.h"
#include "LivePreview.h"
#include "TileFields.h"
#include "TemplateFields.h"
#include "ControlLayout.h"
#include "ControlProject.h"
#include "EngineSetup.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

using namespace obc::control;

namespace obc::control {
char *toString(const GridRect &r)
{
    return QTest::toString(QStringLiteral("{%1, %2, %3 x %4}").arg(r.col).arg(r.row).arg(r.cols).arg(r.rows));
}
} // namespace obc::control

class TstControlModel : public QObject
{
    Q_OBJECT

    QTemporaryDir m_config;

private slots:
    void initTestCase()
    {
        QVERIFY(m_config.isValid());
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
    }

    void roundTrip()
    {
        Project p = Project::createDefault();
        p.tabs[0].name = QStringLiteral("Show");
        Action take = Action::create(ActionType::SceneLoader, QStringLiteral("Lower third"));
        take.setStr("scene", QStringLiteral("ctl/lower"));
        take.delayMs = 250;
        take.shortcut = QStringLiteral("Ctrl+1");
        take.tooltip = QStringLiteral("the lower third");
        take.channel = QStringLiteral("Second");
        Action group = Action::create(ActionType::Group, QStringLiteral("Open"));
        Action cmd = Action::create(ActionType::Command);
        cmd.setStr("commands", QStringLiteral("MAIN VERSION\nRENDERER GET_OBJECT"));
        cmd.delayMs = 100;
        Action inner = Action::create(ActionType::Group, QStringLiteral("Inner"));
        inner.children << Action::create(ActionType::Director);
        group.children << cmd << inner;
        p.tabs[0].actions << take << group;
        p.tabs.append(Tab{QStringLiteral("Empty"), {}, {}});

        Project q;
        QString error;
        QVERIFY2(q.fromJson(p.toJson(), &error), qPrintable(error));
        QCOMPARE(q.toJson(), p.toJson());
        QCOMPARE(q.tabs.size(), 2);
        const Action &t = q.tabs[0].actions[0];
        QCOMPARE(t.kind(), ActionType::SceneLoader);
        QCOMPARE(t.str("scene"), QStringLiteral("ctl/lower"));
        QCOMPARE(t.delayMs, 250);
        QCOMPARE(t.shortcut, QStringLiteral("Ctrl+1"));
        QCOMPARE(t.channel, QStringLiteral("Second"));
        const Action &g = q.tabs[0].actions[1];
        QCOMPARE(g.children.size(), 2);
        QCOMPARE(g.children[0].delayMs, 100);
        QCOMPARE(g.children[1].children.size(), 1);
        QCOMPARE(g.children[1].children[0].kind(), ActionType::Director);
        QVERIFY(!g.data.contains(QStringLiteral("children"))); // children live in Action::children
        QVERIFY(q.find(g.children[1].children[0].id));
        QCOMPARE(q.findByName(QStringLiteral("Open"))->id, g.id);
        QCOMPARE(q.allActions().size(), 2);

        // A file on disk.
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("show.obcctl"));
        QVERIFY(p.save(path, &error));
        Project r;
        QVERIFY(r.load(path, &error));
        QCOMPARE(r.toJson(), p.toJson());
    }

    // CT§9: unknown fields survive load and save, at every level; an action of an
    // unknown type (a later version's) round-trips and is not executable.
    void unknownFieldsKept()
    {
        const QByteArray doc = R"({
            "format": "obc-control-project", "version": 3, "future": {"a": 1},
            "settings": {"rest": {"port": 9200}},
            "tabs": [{"name": "T", "layout": "free", "actions": [
                {"id": "a1", "name": "x", "type": "sceneLoader", "colour": "#112233", "delay": 0,
                 "shortcut": "", "tooltip": "", "channel": "", "linkedTo": "a9",
                 "data": {"scene": "f/s", "layer": "FRONT_LAYER", "mode": "load", "keyframe": 7}},
                {"id": "a2", "name": "tpl", "type": "playlist", "data": {"fields": [1, 2]}},
                {"id": "a3", "name": "g", "type": "group", "data": {"children": [
                    {"id": "a4", "name": "c", "type": "command", "data": {"commands": "MAIN VERSION"}, "x": true}
                ], "collapsed": true}}
            ]}]
        })";
        Project p;
        QString error;
        QVERIFY2(p.fromJson(doc, &error), qPrintable(error));
        QCOMPARE(p.fileVersion, 3);
        const QJsonObject o = QJsonDocument::fromJson(p.toJson()).object();
        QCOMPARE(o.value(QStringLiteral("version")).toInt(), 3);
        QCOMPARE(o.value(QStringLiteral("future")).toObject().value(QStringLiteral("a")).toInt(), 1);
        QCOMPARE(o.value(QStringLiteral("settings")).toObject().value(QStringLiteral("rest")).toObject().value(QStringLiteral("port")).toInt(), 9200);
        const QJsonObject tab = o.value(QStringLiteral("tabs")).toArray().at(0).toObject();
        QCOMPARE(tab.value(QStringLiteral("layout")).toString(), QStringLiteral("free"));
        const QJsonArray actions = tab.value(QStringLiteral("actions")).toArray();
        const QJsonObject a1 = actions.at(0).toObject();
        QCOMPARE(a1.value(QStringLiteral("linkedTo")).toString(), QStringLiteral("a9"));
        QCOMPARE(a1.value(QStringLiteral("data")).toObject().value(QStringLiteral("keyframe")).toInt(), 7);
        const QJsonObject a2 = actions.at(1).toObject();
        QCOMPARE(a2.value(QStringLiteral("type")).toString(), QStringLiteral("playlist"));
        QCOMPARE(a2.value(QStringLiteral("data")).toObject().value(QStringLiteral("fields")).toArray().size(), 2);
        const QJsonObject a3 = actions.at(2).toObject();
        QVERIFY(a3.value(QStringLiteral("data")).toObject().value(QStringLiteral("collapsed")).toBool());
        const QJsonObject a4 = a3.value(QStringLiteral("data")).toObject().value(QStringLiteral("children")).toArray().at(0).toObject();
        QVERIFY(a4.value(QStringLiteral("x")).toBool());

        QCOMPARE(p.tabs[0].actions[1].kind(), ActionType::Unknown);
        for (Verb v : {Verb::Execute, Verb::Continue, Verb::Update, Verb::Out, Verb::Preview})
            QVERIFY(!supports(p.tabs[0].actions[1], v));
        // Load → save → load is stable.
        Project q;
        QVERIFY(q.fromJson(p.toJson()));
        QCOMPARE(q.toJson(), p.toJson());
    }

    // CT§9 layout: {col, row, cols, rows} per action (children: in the group's inner grid).
    void layoutRoundTrip()
    {
        const QByteArray doc = R"({
            "format": "obc-control-project", "version": 1,
            "tabs": [{"name": "T", "actions": [
                {"id": "a", "name": "a", "type": "command", "data": {}, "layout": {"col": 4, "row": 2, "cols": 2, "rows": 1, "pinned": true}},
                {"id": "g", "name": "g", "type": "group", "layout": {"col": 0, "row": 0, "cols": 3, "rows": 3}, "data": {"children": [
                    {"id": "c1", "name": "c1", "type": "command", "data": {}, "layout": {"col": 2, "row": 1, "cols": 1, "rows": 1}},
                    {"id": "c2", "name": "c2", "type": "command", "data": {}, "layout": {"col": 0, "row": 0, "cols": 1, "rows": 1}}
                ]}}
            ]}]
        })";
        Project p;
        QVERIFY(p.fromJson(doc));
        // Top level in reading order; children keep their (execution) order.
        QCOMPARE(p.tabs[0].actions[0].id, QStringLiteral("g"));
        QCOMPARE(p.tabs[0].actions[1].layout, (GridRect{4, 2, 2, 1}));
        const Action *g = p.find(QStringLiteral("g"));
        QCOMPARE(g->children[0].id, QStringLiteral("c1"));
        QCOMPARE(g->children[0].layout, (GridRect{2, 1, 1, 1}));
        QCOMPARE(layout::size(*g), QSize(3, 3));
        const QJsonObject o = QJsonDocument::fromJson(p.toJson()).object();
        const QJsonArray actions = o.value(QStringLiteral("tabs")).toArray().at(0).toObject().value(QStringLiteral("actions")).toArray();
        const QJsonObject l = actions.at(1).toObject().value(QStringLiteral("layout")).toObject();
        QCOMPARE(l.value(QStringLiteral("col")).toInt(), 4);
        QCOMPARE(l.value(QStringLiteral("cols")).toInt(), 2);
        QVERIFY(l.value(QStringLiteral("pinned")).toBool()); // unknown keys kept
        const QJsonObject c1 = actions.at(0).toObject().value(QStringLiteral("data")).toObject().value(QStringLiteral("children")).toArray().at(0).toObject();
        QCOMPARE(c1.value(QStringLiteral("layout")).toObject().value(QStringLiteral("col")).toInt(), 2);
        QCOMPARE(o.value(QStringLiteral("version")).toInt(), 1);
        Project q;
        QVERIFY(q.fromJson(p.toJson()));
        QCOMPARE(q.toJson(), p.toJson());
        // Positions are kept; flatten gives the absolute cells (children below the group's own row).
        const QList<layout::Placed> all = layout::flatten(p.tabs[0].actions);
        QCOMPARE(all.size(), 4);
        QCOMPARE(all[1].action->id, QStringLiteral("c1"));
        QCOMPARE(all[1].abs, (GridRect{2, 2, 1, 1}));
        QCOMPARE(all[1].parentId, QStringLiteral("g"));
        QCOMPARE(all[1].depth, 1);
    }

    // A C1 / C1.1 file (no layout): reading-order cells from the old order.
    void layoutMigration()
    {
        Project p = Project::createDefault();
        for (int i = 0; i < 7; ++i)
            p.tabs[0].actions << Action::create(ActionType::Command, QStringLiteral("c%1").arg(i));
        Action g = Action::create(ActionType::Group, QStringLiteral("g"));
        for (int i = 0; i < 4; ++i)
            g.children << Action::create(ActionType::Command, QStringLiteral("k%1").arg(i));
        p.tabs[0].actions.insert(2, g);
        Action last = Action::create(ActionType::Director, QStringLiteral("last"));
        p.tabs[0].actions << last;
        QJsonDocument d = QJsonDocument::fromJson(p.toJson());
        // Strip every layout, as an older version wrote it.
        QJsonObject o = d.object();
        QJsonArray tabs = o.value(QStringLiteral("tabs")).toArray();
        QJsonObject tab = tabs.at(0).toObject();
        QJsonArray actions = tab.value(QStringLiteral("actions")).toArray();
        for (int i = 0; i < actions.size(); ++i) {
            QJsonObject a = actions.at(i).toObject();
            QVERIFY(a.contains(QStringLiteral("layout")));
            a.remove(QStringLiteral("layout"));
            QJsonObject data = a.value(QStringLiteral("data")).toObject();
            QJsonArray kids = data.value(QStringLiteral("children")).toArray();
            for (int k = 0; k < kids.size(); ++k) {
                QJsonObject c = kids.at(k).toObject();
                c.remove(QStringLiteral("layout"));
                kids[k] = c;
            }
            if (!kids.isEmpty())
                data.insert(QStringLiteral("children"), kids);
            a.insert(QStringLiteral("data"), data);
            actions[i] = a;
        }
        tab.insert(QStringLiteral("actions"), actions);
        tabs[0] = tab;
        o.insert(QStringLiteral("tabs"), tabs);
        Project m;
        QVERIFY(m.fromJson(QJsonDocument(o).toJson()));
        const QList<Action> &list = m.tabs[0].actions;
        QVERIFY(layout::valid(list));
        // Old order c0 c1 g c2 … c6 last → six columns, the group (three columns, 4 children) is 3 × 3.
        const auto at = [&m](const QString &name) {
            for (const Action &a : m.tabs[0].actions)
                if (a.name == name)
                    return a.layout;
            return GridRect{-1, -1, 0, 0};
        };
        QCOMPARE(at(QStringLiteral("c0")), (GridRect{0, 0, 1, 1}));
        QCOMPARE(at(QStringLiteral("c1")), (GridRect{1, 0, 1, 1}));
        QCOMPARE(at(QStringLiteral("g")), (GridRect{2, 0, 3, 3}));
        QCOMPARE(at(QStringLiteral("c2")), (GridRect{5, 0, 1, 1}));
        QCOMPARE(at(QStringLiteral("c3")), (GridRect{0, 1, 1, 1}));
        QCOMPARE(at(QStringLiteral("c4")), (GridRect{1, 1, 1, 1}));
        QCOMPARE(at(QStringLiteral("c5")), (GridRect{5, 1, 1, 1}));
        QCOMPARE(at(QStringLiteral("last")), (GridRect{1, 2, 1, 1}));
        const Action *gm = m.findByName(QStringLiteral("g"));
        QCOMPARE(gm->children[0].layout, (GridRect{0, 0, 1, 1}));
        QCOMPARE(gm->children[2].layout, (GridRect{2, 0, 1, 1}));
        QCOMPARE(gm->children[3].layout, (GridRect{0, 1, 1, 1}));
        // Top level in reading order.
        QStringList names;
        for (const Action &a : list)
            names << a.name;
        QCOMPARE(names, (QStringList{"c0", "c1", "g", "c2", "c3", "c4", "c5", "c6", "last"}));
        QCOMPARE(at(QStringLiteral("c6")), (GridRect{0, 2, 1, 1}));
    }

    // Move to any cell; refused on overlap; into / out of groups; resize.
    void layoutMoves()
    {
        const auto cmd = [](const QString &id, GridRect r) {
            Action a = Action::create(ActionType::Command, id);
            a.id = id;
            a.placed = true;
            a.layout = r;
            return a;
        };
        QList<Action> list;
        Action g = Action::create(ActionType::Group, QStringLiteral("g"));
        g.id = QStringLiteral("g");
        g.placed = true;
        g.layout = {0, 1, 2, 2};
        g.children << cmd(QStringLiteral("k"), {0, 0, 1, 1});
        Action h = Action::create(ActionType::Group, QStringLiteral("h"));
        h.id = QStringLiteral("h");
        h.placed = true;
        h.layout = {4, 0, 1, 2};
        list << cmd(QStringLiteral("a"), {0, 0, 1, 1}) << cmd(QStringLiteral("b"), {1, 0, 1, 1}) << g << h;
        list[1].shortcut = QStringLiteral("Ctrl+2");
        QVERIFY(layout::valid(list));

        // Any free cell, far away too.
        QVERIFY(layout::move(list, QStringLiteral("a"), {}, QPoint(7, 5)));
        QCOMPARE(layout::find(list, QStringLiteral("a"))->layout, (GridRect{7, 5, 1, 1}));
        QCOMPARE(list.last().id, QStringLiteral("a")); // reading order
        // Overlap: refused, nothing changes.
        const QList<Action> before = list;
        QVERIFY(!layout::move(list, QStringLiteral("b"), {}, QPoint(0, 1))); // the group's own row
        QVERIFY(!layout::move(list, QStringLiteral("b"), {}, QPoint(4, 1)));
        QVERIFY(!layout::move(list, QStringLiteral("b"), {}, QPoint(-1, 0)));
        QVERIFY(!layout::move(list, QStringLiteral("g"), QStringLiteral("g"), QPoint(0, 0))); // into itself
        QCOMPARE(layout::find(list, QStringLiteral("b"))->layout, (GridRect{1, 0, 1, 1}));
        QCOMPARE(list.size(), before.size());
        // The check alone changes nothing.
        QVERIFY(layout::move(list, QStringLiteral("b"), {}, QPoint(3, 3), false));
        QCOMPARE(layout::find(list, QStringLiteral("b"))->layout.col, 1);

        // Into a group: the free cell of its inner grid; the child loses its key.
        QPoint origin;
        QCOMPARE(layout::containerAt(list, QPoint(1, 2), {}, &origin), QStringLiteral("g"));
        QCOMPARE(origin, QPoint(0, 2));
        QCOMPARE(layout::containerAt(list, QPoint(1, 1), {}), QString()); // the group's own row
        QVERIFY(!layout::move(list, QStringLiteral("b"), QStringLiteral("g"), QPoint(0, 0))); // k is there
        QVERIFY(layout::move(list, QStringLiteral("b"), QStringLiteral("g"), QPoint(1, 0)));
        const Action *gg = layout::find(list, QStringLiteral("g"));
        QCOMPARE(gg->children.size(), 2);
        QCOMPARE(gg->children[1].id, QStringLiteral("b"));
        QVERIFY(gg->children[1].shortcut.isEmpty());
        QString parent;
        QVERIFY(layout::parentOf(list, QStringLiteral("b"), &parent));
        QCOMPARE(parent, QStringLiteral("g"));
        // Within the group the execution order stays.
        QVERIFY(layout::move(list, QStringLiteral("k"), QStringLiteral("g"), QPoint(0, 1)));
        QCOMPARE(layout::find(list, QStringLiteral("g"))->children[0].id, QStringLiteral("k"));
        // A group that the child would make wider must have room: g at 0..1, h at 4.
        QVERIFY(layout::move(list, QStringLiteral("k"), QStringLiteral("g"), QPoint(2, 0)));
        QCOMPARE(layout::size(*layout::find(list, QStringLiteral("g"))), QSize(3, 3));
        // No room to grow (h at column 4): the move is kept, the group keeps its size, k is hidden.
        QVERIFY(layout::move(list, QStringLiteral("k"), QStringLiteral("g"), QPoint(4, 0)));
        QCOMPARE(layout::size(*layout::find(list, QStringLiteral("g"))), QSize(3, 3));
        QCOMPARE(layout::find(list, QStringLiteral("k"))->layout, (GridRect{4, 0, 1, 1}));
        QCOMPARE(layout::hiddenCount(*layout::find(list, QStringLiteral("g"))), 1);
        // Out of the group, then into another one (on h's one inner cell).
        QVERIFY(layout::move(list, QStringLiteral("k"), {}, QPoint(6, 0)));
        QVERIFY(layout::find(list, QStringLiteral("g"))->children.size() == 1);
        QVERIFY(layout::move(list, QStringLiteral("k"), QStringLiteral("h"), QPoint(0, 0)));
        QCOMPARE(layout::rect(*layout::find(list, QStringLiteral("h"))), (GridRect{4, 0, 1, 2}));
        QVERIFY(layout::valid(list));

        // Resize: any size where there is room; a group too, whatever its children (C1.3).
        QVERIFY(layout::resize(list, QStringLiteral("a"), QSize(3, 2)));
        QCOMPARE(layout::find(list, QStringLiteral("a"))->layout, (GridRect{7, 5, 3, 2}));
        QVERIFY(!layout::resize(list, QStringLiteral("g"), QSize(5, 1))); // would cover h
        QVERIFY(layout::resize(list, QStringLiteral("g"), QSize(1, 1)));
        QCOMPARE(layout::size(*layout::find(list, QStringLiteral("g"))), QSize(1, 1));
        QCOMPARE(layout::find(list, QStringLiteral("b"))->layout, (GridRect{1, 0, 1, 1})); // kept, hidden
        QCOMPARE(layout::hiddenCount(*layout::find(list, QStringLiteral("g"))), 1);
        QVERIFY(layout::valid(list));

        // appendToGroup: the first free inner cell, else a new row; the blocks below move down.
        QList<Action> l2;
        Action g2 = Action::create(ActionType::Group, QStringLiteral("g2"));
        g2.id = QStringLiteral("g2");
        g2.placed = true;
        g2.layout = {0, 0, 1, 1};
        l2 << g2 << cmd(QStringLiteral("below"), {0, 1, 1, 1}) << cmd(QStringLiteral("right"), {1, 0, 1, 1});
        QVERIFY(layout::appendToGroup(l2, QStringLiteral("g2"), cmd(QStringLiteral("x"), {5, 5, 1, 1})));
        QCOMPARE(layout::find(l2, QStringLiteral("x"))->layout, (GridRect{0, 0, 1, 1}));
        QCOMPARE(layout::find(l2, QStringLiteral("g2"))->layout, (GridRect{0, 0, 1, 2}));
        QCOMPARE(layout::find(l2, QStringLiteral("below"))->layout, (GridRect{0, 2, 1, 1}));
        QCOMPARE(layout::find(l2, QStringLiteral("right"))->layout, (GridRect{1, 0, 1, 1}));
        QVERIFY(layout::valid(l2));
        // appendTopLevel: the first free cell in reading order.
        layout::appendTopLevel(l2, cmd(QStringLiteral("y"), {9, 9, 1, 1}));
        QCOMPARE(layout::find(l2, QStringLiteral("y"))->layout, (GridRect{2, 0, 1, 1}));
    }

    // Notes C1.3: a group's size is independent of its children (down to 1 × 1); children
    // keep their cells and are hidden where they do not fit; adding keeps a shrunk size.
    void layoutGroupShrink()
    {
        const auto cmd = [](const QString &id, GridRect r) {
            Action a = Action::create(ActionType::Command, id);
            a.id = id;
            a.placed = true;
            a.layout = r;
            return a;
        };
        Action g = Action::create(ActionType::Group, QStringLiteral("g"));
        g.id = QStringLiteral("g");
        g.placed = true;
        g.layout = {0, 0, 3, 3};
        g.children << cmd(QStringLiteral("c1"), {0, 0, 1, 1}) << cmd(QStringLiteral("c2"), {2, 1, 1, 1}) << cmd(QStringLiteral("c3"), {1, 0, 1, 2});
        QList<Action> list;
        list << g << cmd(QStringLiteral("x"), {4, 0, 1, 1});
        QVERIFY(layout::valid(list));
        QVERIFY(layout::showsAll(*layout::find(list, QStringLiteral("g"))));
        QCOMPARE(layout::hiddenCount(*layout::find(list, QStringLiteral("g"))), 0);

        // 1 × 1: only the group's own row; every child keeps its cell and is hidden.
        QVERIFY(layout::resize(list, QStringLiteral("g"), QSize(1, 1)));
        const Action *gg = layout::find(list, QStringLiteral("g"));
        QCOMPARE(layout::rect(*gg), (GridRect{0, 0, 1, 1}));
        QCOMPARE(gg->children.size(), 3);
        QCOMPARE(gg->children[0].layout, (GridRect{0, 0, 1, 1}));
        QCOMPARE(gg->children[1].layout, (GridRect{2, 1, 1, 1}));
        QCOMPARE(gg->children[2].layout, (GridRect{1, 0, 1, 2}));
        QCOMPARE(layout::innerArea(*gg).rows, 0);
        QCOMPARE(layout::hiddenCount(*gg), 3);
        QVERIFY(!layout::showsAll(*gg));
        QCOMPARE(layout::fit(*gg), QSize(3, 3));
        for (const layout::Placed &pl : layout::flatten(list))
            QCOMPARE(pl.shown, pl.parentId.isEmpty());
        // No visible inner cell to drop on; the freed canvas cells take other blocks.
        QCOMPARE(layout::containerAt(list, QPoint(0, 1), {}), QString());
        QVERIFY(layout::move(list, QStringLiteral("x"), {}, QPoint(1, 0), false));
        QVERIFY(layout::move(list, QStringLiteral("x"), {}, QPoint(0, 1), false));
        // tidy() (load, editor edits) keeps the shrunk size.
        layout::tidy(list);
        QCOMPARE(layout::rect(*layout::find(list, QStringLiteral("g"))), (GridRect{0, 0, 1, 1}));

        // 2 × 2: the inner area is 2 × 1; c1 shown, c3 clipped (still shown), c2 hidden.
        QVERIFY(layout::resize(list, QStringLiteral("g"), QSize(2, 2)));
        gg = layout::find(list, QStringLiteral("g"));
        QVERIFY(layout::shows(*gg, gg->children[0]));
        QVERIFY(!layout::shows(*gg, gg->children[1]));
        QVERIFY(layout::shows(*gg, gg->children[2]));
        QCOMPARE(layout::hiddenCount(*gg), 1);
        QPoint origin;
        QCOMPARE(layout::containerAt(list, QPoint(1, 1), {}, &origin), QStringLiteral("g"));
        QCOMPARE(layout::containerAt(list, QPoint(2, 1), {}), QString()); // hidden column
        QCOMPARE(layout::containerAt(list, QPoint(0, 2), {}), QString()); // hidden row

        // Adding to a group that hides children: the first free cell of its columns, the size stays.
        QVERIFY(layout::appendToGroup(list, QStringLiteral("g"), cmd(QStringLiteral("n"), {9, 9, 1, 1})));
        gg = layout::find(list, QStringLiteral("g"));
        QCOMPARE(layout::rect(*gg), (GridRect{0, 0, 2, 2}));
        QCOMPARE(layout::find(list, QStringLiteral("n"))->layout, (GridRect{0, 1, 1, 1}));
        QCOMPARE(gg->children.last().id, QStringLiteral("n")); // execution order: last
        QCOMPARE(layout::hiddenCount(*gg), 2);
        QCOMPARE(layout::find(list, QStringLiteral("x"))->layout, (GridRect{4, 0, 1, 1})); // nothing pushed
        QVERIFY(layout::valid(list));

        // Shown in full again: growing back shows every child at its old cell.
        QVERIFY(layout::resize(list, QStringLiteral("g"), QSize(3, 3)));
        QVERIFY(layout::showsAll(*layout::find(list, QStringLiteral("g"))));
        // A group that shows all its children grows for a new one (and pushes the block below).
        list << cmd(QStringLiteral("below"), {0, 3, 1, 1});
        QVERIFY(layout::appendToGroup(list, QStringLiteral("g"), cmd(QStringLiteral("m"), {9, 9, 1, 1})));
        QCOMPARE(layout::find(list, QStringLiteral("m"))->layout, (GridRect{2, 0, 1, 1})); // a free visible cell
        QCOMPARE(layout::rect(*layout::find(list, QStringLiteral("g"))), (GridRect{0, 0, 3, 3}));
        QVERIFY(layout::appendToGroup(list, QStringLiteral("g"), cmd(QStringLiteral("o"), {9, 9, 1, 1})));
        QCOMPARE(layout::find(list, QStringLiteral("o"))->layout, (GridRect{0, 2, 1, 1})); // a new row
        QCOMPARE(layout::rect(*layout::find(list, QStringLiteral("g"))), (GridRect{0, 0, 3, 4}));
        QCOMPARE(layout::find(list, QStringLiteral("below"))->layout, (GridRect{0, 4, 1, 1}));
        QVERIFY(layout::valid(list));

        // Saved and loaded: a 1 × 1 group with children stays 1 × 1.
        QVERIFY(layout::resize(list, QStringLiteral("g"), QSize(1, 1)));
        Project p = Project::createDefault();
        p.tabs[0].actions = list;
        Project q;
        QVERIFY(q.fromJson(p.toJson()));
        const Action *qg = q.find(QStringLiteral("g"));
        QVERIFY(qg);
        QCOMPARE(layout::rect(*qg), (GridRect{0, 0, 1, 1}));
        QCOMPARE(qg->children.size(), 6);
        QCOMPARE(q.find(QStringLiteral("c2"))->layout, (GridRect{2, 1, 1, 1}));
        QCOMPARE(layout::hiddenCount(*qg), 6);
    }

    // Notes C2.1: tile fields, title size, scene defaults, the new type words.
    void c21RoundTrip()
    {
        Action t = Action::create(ActionType::Template, QStringLiteral("Lower"));
        QList<TemplateField> fields;
        for (const char *id : {"name", "role", "logo", "score"}) {
            TemplateField f;
            f.id = QLatin1String(id);
            f.type = QLatin1String(id) == QLatin1String("score") ? QStringLiteral("integer") : QStringLiteral("text");
            f.description = QLatin1String(id);
            fields << f;
        }
        setTemplateFields(t, fields);
        setTemplateValue(t, QStringLiteral("name"), QStringLiteral("Anna"));
        // Default: the first three fields; no key stored.
        QCOMPARE(tileFields(t).size(), kDefaultTileFields);
        QVERIFY(showsOnTile(t, QStringLiteral("logo")) && !showsOnTile(t, QStringLiteral("score")));
        QVERIFY(!t.data.contains(QStringLiteral("tileFields")));
        // A choice becomes explicit and keeps the field order.
        setShowOnTile(t, QStringLiteral("score"), true);
        setShowOnTile(t, QStringLiteral("role"), false);
        QCOMPARE(t.data.value(QStringLiteral("tileFields")).toArray(),
                 (QJsonArray{QStringLiteral("name"), QStringLiteral("logo"), QStringLiteral("score")}));
        QCOMPARE(fieldValue(t, QStringLiteral("name")), QStringLiteral("Anna"));
        setFieldValue(t, QStringLiteral("score"), QStringLiteral("7"));
        QCOMPARE(templateValues(t).value(QStringLiteral("score")), QStringLiteral("7"));
        t.titleSize = QStringLiteral("large");
        setTemplateDefaults(t, {{QStringLiteral("name"), QStringLiteral("Default")}});
        QVERIFY(hasSceneDefaults(t));

        Action text = Action::create(ActionType::Text);
        QVERIFY(tileFields(text).isEmpty()); // other types: none by default
        setShowOnTile(text, QStringLiteral("text"), true);
        text.titleSize = QStringLiteral("xlarge");
        Action tr = Action::create(ActionType::Transformation);
        tr.setFlag("useScaling", true);
        tr.data.insert(QStringLiteral("tileFields"), QJsonArray{QStringLiteral("position"), QStringLiteral("rotation"), QStringLiteral("scaling")});
        QCOMPARE(tileFields(tr).size(), 2); // the enabled vectors only
        setFieldValue(tr, QStringLiteral("scaling"), QStringLiteral("2 3"));
        QCOMPARE(fieldValue(tr, QStringLiteral("scaling")), QStringLiteral("2 3 1"));
        Action out = Action::create(ActionType::SceneOut);
        out.setFlag("allLayers", true);
        Action clean = Action::create(ActionType::Cleanup);

        Project p = Project::createDefault();
        p.tabs[0].actions << t << text << tr << out << clean;
        QJsonObject withUnknown = QJsonDocument::fromJson(p.toJson()).object();
        Project q;
        QVERIFY(q.fromJson(p.toJson()));
        const Action *t2 = q.find(t.id);
        QCOMPARE(t2->titleSize, QStringLiteral("large"));
        QCOMPARE(tileFields(*t2).size(), 3);
        QVERIFY(showsOnTile(*t2, QStringLiteral("score")));
        QCOMPARE(t2->data.value(QStringLiteral("sceneDefaults")), t.data.value(QStringLiteral("sceneDefaults")));
        QVERIFY(hasSceneDefaults(*t2));
        QCOMPARE(q.find(text.id)->titleSize, QStringLiteral("xlarge"));
        QVERIFY(showsOnTile(*q.find(text.id), QStringLiteral("text")));
        QCOMPARE(q.find(out.id)->kind(), ActionType::SceneOut);
        QVERIFY(q.find(out.id)->flag("allLayers"));
        QCOMPARE(q.find(clean.id)->kind(), ActionType::Cleanup);
        QCOMPARE(q.find(clean.id)->type, QStringLiteral("cleanupRenderer"));
        // A normal title writes no key; an older file without one reads as normal.
        QVERIFY(!QJsonDocument::fromJson(q.toJson()).toJson().contains("\"titleSize\": \"normal\""));
        const QJsonArray acts = withUnknown.value(QStringLiteral("tabs")).toArray().at(0).toObject().value(QStringLiteral("actions")).toArray();
        QCOMPARE(acts.at(0).toObject().value(QStringLiteral("titleSize")).toString(), QStringLiteral("large"));
        QVERIFY(!acts.at(3).toObject().contains(QStringLiteral("titleSize")));
        // Reset restores the template's read values.
        Action r = *t2;
        setTemplateValue(r, QStringLiteral("name"), QStringLiteral("Changed"));
        QVERIFY(applySceneDefaults(r));
        QCOMPARE(templateValues(r).value(QStringLiteral("name")), QStringLiteral("Default"));
        // Defaults read for another ControlObject do not apply.
        setContainerNames(r, {QStringLiteral("Other")}, "controlObject");
        QVERIFY(!hasSceneDefaults(r));
        QVERIFY(!applySceneDefaults(r));
    }

    void rejectsOtherDocuments()
    {
        Project p;
        QString error;
        QVERIFY(!p.fromJson("{\"format\": \"something\"}", &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!p.fromJson("not json", &error));
        QVERIFY(!p.fromJson("[1,2]", &error));
    }

    // Notes C1.4: On Air runs a member's outermost group.
    void topLevelOf()
    {
        Project p = Project::createDefault();
        Action x = Action::create(ActionType::Command, QStringLiteral("X"));
        Action outer = Action::create(ActionType::Group, QStringLiteral("Outer"));
        Action inner = Action::create(ActionType::Group, QStringLiteral("Inner"));
        Action k = Action::create(ActionType::Command, QStringLiteral("K"));
        inner.children << k;
        outer.children << inner;
        p.tabs[0].actions << x << outer;
        p.tabs.append(Tab{QStringLiteral("Two"), {}, {}});
        Action y = Action::create(ActionType::Command, QStringLiteral("Y"));
        p.tabs[1].actions << y;
        QCOMPARE(p.topLevelOf(x.id)->id, x.id);
        QCOMPARE(p.topLevelOf(outer.id)->id, outer.id);
        QCOMPARE(p.topLevelOf(inner.id)->id, outer.id);
        QCOMPARE(p.topLevelOf(k.id)->id, outer.id);
        QCOMPARE(p.topLevelOf(y.id)->id, y.id);
        QVERIFY(!p.topLevelOf(QStringLiteral("nope")));
    }

    void linkedRoundTrip()
    {
        // Notes C3b: copies on two tabs and inside a group share their data and keep
        // their own layout, shortcut, title size and tile fields.
        Project p = Project::createDefault();
        Action t = Action::create(ActionType::Template, QStringLiteral("Lower"));
        t.setStr("scene", QStringLiteral("show/lower"));
        TemplateField f;
        f.id = QStringLiteral("name");
        f.type = QStringLiteral("text");
        setTemplateFields(t, {f});
        setTemplateValue(t, f.id, QStringLiteral("Anna"));
        t.shortcut = QStringLiteral("Ctrl+1");
        Action b = links::makeLinkedCopy(t);
        QVERIFY(!t.link.isEmpty());
        QCOMPARE(b.link, t.link);
        QVERIFY(b.id != t.id);
        QVERIFY(b.shortcut.isEmpty());
        b.layout = GridRect{3, 1, 2, 2};
        b.placed = true;
        b.titleSize = QStringLiteral("large");
        setShowOnTile(b, f.id, false);
        Action c = links::makeLinkedCopy(t);
        Action g = Action::create(ActionType::Group, QStringLiteral("G"));
        g.children << c;
        p.tabs[0].actions << t << g;
        Tab second;
        second.name = QStringLiteral("Two");
        second.actions << b;
        p.tabs << second;
        QCOMPARE(links::otherCount(p, t.id), 2);
        QCOMPARE(links::otherCount(p, c.id), 2);

        const QByteArray json = p.toJson();
        // The file: each copy has its full data and the shared link id.
        const QJsonArray tabs = QJsonDocument::fromJson(json).object().value(QStringLiteral("tabs")).toArray();
        const QJsonObject jb = tabs[1].toObject().value(QStringLiteral("actions")).toArray()[0].toObject();
        QCOMPARE(jb.value(QStringLiteral("link")).toString(), t.link);
        QCOMPARE(jb.value(QStringLiteral("data")).toObject().value(QStringLiteral("scene")).toString(), QStringLiteral("show/lower"));
        Project q;
        QVERIFY(q.fromJson(json));
        const Action *qb = q.find(b.id);
        QVERIFY(qb);
        QCOMPARE(qb->link, t.link);
        QCOMPARE(qb->layout, (GridRect{3, 1, 2, 2}));
        QCOMPARE(qb->titleSize, QStringLiteral("large"));
        QVERIFY(!showsOnTile(*qb, f.id));
        QVERIFY(showsOnTile(*q.find(t.id), f.id));
        QCOMPARE(q.find(t.id)->shortcut, QStringLiteral("Ctrl+1"));
        QCOMPARE(q.find(c.id)->link, t.link);
        QCOMPARE(templateValues(*q.find(c.id)).value(f.id), QStringLiteral("Anna"));
        QCOMPARE(q.toJson(), json);

        // An older reader keeps `link` as an unknown key: a project without links reads
        // as three independent actions with the same data (nothing to test there); a
        // plain duplicate is never linked.
        QVERIFY(q.find(t.id)->duplicate().link.isEmpty());
        // A group cannot be linked.
        QVERIFY(!links::canLink(g));
        QVERIFY(links::canLink(t));
    }

    void linkedDisagreeOnLoad()
    {
        // Copies that differ (a hand-edited file): the first in tab order wins, each copy
        // keeps its own parts; a lone copy and a linked group lose the link.
        Action a = Action::create(ActionType::Command, QStringLiteral("First"));
        a.setStr("commands", QStringLiteral("ONE"));
        Action b = links::makeLinkedCopy(a);
        b.name = QStringLiteral("Second");
        b.setStr("commands", QStringLiteral("TWO"));
        b.delayMs = 500;
        b.colour = QStringLiteral("#ff0000");
        b.shortcut = QStringLiteral("F5");
        Action lone = Action::create(ActionType::Command, QStringLiteral("Lone"));
        lone.link = QStringLiteral("orphan");
        Action grp = Action::create(ActionType::Group, QStringLiteral("Grp"));
        grp.link = QStringLiteral("grouplink");
        Action grp2 = Action::create(ActionType::Group, QStringLiteral("Grp2"));
        grp2.link = QStringLiteral("grouplink");
        Project p = Project::createDefault();
        // b comes first in reading order: it wins.
        b.layout = GridRect{0, 0, 1, 1};
        b.placed = true;
        a.layout = GridRect{1, 0, 1, 1};
        a.placed = true;
        p.tabs[0].actions << a << b << lone << grp << grp2;
        // Written without normalising (toJson does not touch links).
        Project q;
        QVERIFY(q.fromJson(p.toJson()));
        const Action *qa = q.find(a.id);
        QCOMPARE(qa->name, QStringLiteral("Second"));
        QCOMPARE(qa->str("commands"), QStringLiteral("TWO"));
        QCOMPARE(qa->delayMs, 500);
        QCOMPARE(qa->colour, QStringLiteral("#ff0000"));
        QVERIFY(qa->shortcut.isEmpty()); // its own
        QCOMPARE(qa->link, q.find(b.id)->link);
        QVERIFY(q.find(lone.id)->link.isEmpty());
        QVERIFY(q.find(grp.id)->link.isEmpty());
        QVERIFY(q.find(grp2.id)->link.isEmpty());
    }

    void linkedPropagateUnlinkDelete()
    {
        Project p = Project::createDefault();
        Action a = Action::create(ActionType::Alpha, QStringLiteral("Fade"));
        setContainerNames(a, {QStringLiteral("Box")});
        Action b = links::makeLinkedCopy(a);
        Action c = links::makeLinkedCopy(a);
        setShowOnTile(b, QStringLiteral("alpha"), true);
        b.shortcut = QStringLiteral("F6");
        b.layout = GridRect{2, 0, 1, 1};
        b.placed = true;
        Action g = Action::create(ActionType::Group, QStringLiteral("G"));
        g.children << c;
        p.tabs[0].actions << a << b << g;
        // An edit of one copy reaches the others (shared part only).
        Action before = *p.find(a.id);
        Action *pa = p.find(a.id);
        pa->name = QStringLiteral("Fade out");
        pa->setNumber("alpha", 25);
        pa->delayMs = 40;
        pa->channel = QStringLiteral("Other");
        pa->colour = QStringLiteral("#00ff00");
        pa->tooltip = QStringLiteral("tip");
        pa->layout = GridRect{0, 3, 2, 1}; // its own
        QCOMPARE(links::changedShared(before, *pa), QStringList{a.id});
        QCOMPARE(links::changedShared(*pa, *pa), QStringList{});
        const QStringList changed = links::propagate(p, a.id);
        QCOMPARE(QSet<QString>(changed.begin(), changed.end()), (QSet<QString>{b.id, c.id}));
        for (const QString &id : {b.id, c.id}) {
            const Action *x = p.find(id);
            QCOMPARE(x->name, QStringLiteral("Fade out"));
            QCOMPARE(x->number("alpha"), 25.0);
            QCOMPARE(x->delayMs, 40);
            QCOMPARE(x->channel, QStringLiteral("Other"));
            QCOMPARE(x->colour, QStringLiteral("#00ff00"));
            QCOMPARE(x->tooltip, QStringLiteral("tip"));
            QVERIFY(links::sameShared(*x, *p.find(a.id)));
        }
        QCOMPARE(p.find(b.id)->layout, (GridRect{2, 0, 1, 1}));
        QCOMPARE(p.find(b.id)->shortcut, QStringLiteral("F6"));
        QVERIFY(showsOnTile(*p.find(b.id), QStringLiteral("alpha")));
        QVERIFY(!showsOnTile(*p.find(a.id), QStringLiteral("alpha")));
        QVERIFY(links::propagate(p, a.id).isEmpty()); // nothing left to change
        // A tile edit of the copy inside the group reaches the top-level ones.
        setFieldValue(*p.find(c.id), QStringLiteral("alpha"), QStringLiteral("60"));
        links::propagate(p, c.id);
        QCOMPARE(p.find(a.id)->number("alpha"), 60.0);
        QCOMPARE(p.find(b.id)->number("alpha"), 60.0);

        // Unlink one of three: the other two stay linked.
        links::unlink(p, b.id);
        QVERIFY(p.find(b.id)->link.isEmpty());
        QCOMPARE(links::otherCount(p, a.id), 1);
        p.find(b.id)->name = QStringLiteral("Own");
        QVERIFY(links::propagate(p, b.id).isEmpty());
        QCOMPARE(p.find(a.id)->name, QStringLiteral("Fade out"));
        // Delete the group (and the copy in it): the last copy is no longer linked.
        layout::take(p.tabs[0].actions, g.id);
        QVERIFY(links::normalise(p));
        QVERIFY(p.find(a.id)->link.isEmpty());
        QVERIFY(!links::normalise(p));
        // Unlink of two: both independent.
        Action x = Action::create(ActionType::Command, QStringLiteral("X"));
        Action y = links::makeLinkedCopy(x);
        p.tabs[0].actions << x << y;
        links::unlink(p, y.id);
        QVERIFY(p.find(x.id)->link.isEmpty());
        QVERIFY(p.find(y.id)->link.isEmpty());
    }

    void duplicateHasFreshIds()
    {
        Action g = Action::create(ActionType::Group);
        g.children << Action::create(ActionType::Command);
        const Action d = g.duplicate();
        QVERIFY(d.id != g.id);
        QVERIFY(d.children[0].id != g.children[0].id);
        QCOMPARE(d.children[0].type, g.children[0].type);
    }

    void scenePaths()
    {
        QCOMPARE(scenePath(QStringLiteral("ctl/lower")), QStringLiteral("SCENE*ctl/lower"));
        QCOMPARE(scenePath(QStringLiteral("/ctl/lower")), QStringLiteral("SCENE*ctl/lower"));
        QCOMPARE(scenePath(QStringLiteral("SCENE*ctl/lower")), QStringLiteral("SCENE*ctl/lower"));
        QCOMPARE(scenePath(QStringLiteral(" SCENE*/a/b c ")), QStringLiteral("SCENE*a/b c"));
        QCOMPARE(scenePath(QStringLiteral("<0123-AB>")), QStringLiteral("<0123-AB>"));
        QCOMPARE(scenePath(QStringLiteral("#12")), QStringLiteral("#12"));
        QCOMPARE(scenePath(QString()), QString());
        QCOMPARE(quoteArg(QStringLiteral("SCENE*a/b")), QStringLiteral("SCENE*a/b"));
        QCOMPARE(quoteArg(QStringLiteral("SCENE*a/b c")), QStringLiteral("\"SCENE*a/b c\""));
        QCOMPARE(quoteArg(QStringLiteral("a\"b")), QStringLiteral("\"a\\\"b\""));
    }

    void sceneLoaderCommands()
    {
        Action a = Action::create(ActionType::SceneLoader);
        QString error;
        QVERIFY(commandsFor(a, Verb::Execute, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("no scene"));
        a.setStr("scene", QStringLiteral("ctl/lower third"));
        QCOMPARE(commandsFor(a, Verb::Execute), (QStringList{QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT \"SCENE*ctl/lower third\""),
                                                             QStringLiteral("RENDERER*MAIN_LAYER*STAGE START")}));
        QCOMPARE(commandsFor(a, Verb::Preview), commandsFor(a, Verb::Execute));
        a.setFlag("resetStage", true);
        a.setStr("layer", QStringLiteral("FRONT_LAYER"));
        QCOMPARE(commandsFor(a, Verb::Execute), (QStringList{QStringLiteral("RENDERER*FRONT_LAYER SET_OBJECT \"SCENE*ctl/lower third\""),
                                                             QStringLiteral("RENDERER*FRONT_LAYER*STAGE SHOW 0"),
                                                             QStringLiteral("RENDERER*FRONT_LAYER*STAGE START")}));
        a.setStr("mode", QStringLiteral("load"));
        a.setStr("scene", QStringLiteral("SCENE*ctl/x"));
        QCOMPARE(commandsFor(a, Verb::Execute), (QStringList{QStringLiteral("RENDERER*FRONT_LAYER SET_OBJECT SCENE*ctl/x"),
                                                             QStringLiteral("RENDERER*FRONT_LAYER*STAGE SHOW 0")}));
        QCOMPARE(commandsFor(a, Verb::Continue), QStringList{QStringLiteral("RENDERER*FRONT_LAYER*STAGE CONTINUE")});
        QCOMPARE(commandsFor(a, Verb::Out), QStringList{QStringLiteral("RENDERER*FRONT_LAYER SET_OBJECT \"NULL\"")});
        QVERIFY(!supports(a, Verb::Update));
        QVERIFY(commandsFor(a, Verb::Update, &error).isEmpty());
        a.setStr("layer", QStringLiteral("NOT_A_LAYER"));
        QCOMPARE(commandsFor(a, Verb::Out), QStringList{QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT \"NULL\"")});
    }

    void directorCommands()
    {
        Action a = Action::create(ActionType::Director);
        QCOMPARE(commandsFor(a, Verb::Execute), QStringList{QStringLiteral("RENDERER*MAIN_LAYER*STAGE START")});
        QCOMPARE(commandsFor(a, Verb::Continue), QStringList{QStringLiteral("RENDERER*MAIN_LAYER*STAGE CONTINUE")});
        a.setStr("director", QStringLiteral("In"));
        a.setStr("layer", QStringLiteral("BACK_LAYER"));
        const QString d = QStringLiteral("RENDERER*BACK_LAYER*STAGE*DIRECTOR*In");
        for (const QString &op : {QStringLiteral("START"), QStringLiteral("CONTINUE"), QStringLiteral("STOP"), QStringLiteral("START REVERSE"),
                                  QStringLiteral("CONTINUE REVERSE")}) {
            a.setStr("op", op);
            QCOMPARE(commandsFor(a, Verb::Execute), QStringList{d + u' ' + op});
        }
        a.setStr("op", QStringLiteral("SHOW"));
        a.setNumber("time", 1.5);
        QCOMPARE(commandsFor(a, Verb::Execute), QStringList{d + QStringLiteral(" SHOW 1.5")});
        a.setStr("op", QStringLiteral("GOTO"));
        QString error;
        QVERIFY(commandsFor(a, Verb::Execute, &error).isEmpty());
        a.setStr("from", QStringLiteral("$a"));
        a.setStr("to", QStringLiteral("$b"));
        QCOMPARE(commandsFor(a, Verb::Execute), QStringList{d + QStringLiteral(" GOTO $a $b")});
        QCOMPARE(commandsFor(a, Verb::Continue), QStringList{d + QStringLiteral(" CONTINUE")});
        QVERIFY(!supports(a, Verb::Out));
        QVERIFY(!supports(a, Verb::Update));
    }

    void commandCommands()
    {
        Action a = Action::create(ActionType::Command);
        QString error;
        QVERIFY(commandsFor(a, Verb::Execute, &error).isEmpty());
        a.setStr("commands", QStringLiteral("  MAIN VERSION \n\n\tRENDERER*MAIN_LAYER GET_OBJECT\r\n"));
        QCOMPARE(commandsFor(a, Verb::Execute), (QStringList{QStringLiteral("MAIN VERSION"), QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT")}));
        QVERIFY(!supports(a, Verb::Continue));
        QVERIFY(!supports(a, Verb::Out));
    }

    void groupSupports()
    {
        Action g = Action::create(ActionType::Group);
        QVERIFY(!supports(g, Verb::Execute));
        g.children << Action::create(ActionType::Command);
        QVERIFY(supports(g, Verb::Execute));
        QVERIFY(supports(g, Verb::Preview));
        QVERIFY(!supports(g, Verb::Continue));
        QVERIFY(!supports(g, Verb::Out));
        g.children << Action::create(ActionType::Director);
        QVERIFY(supports(g, Verb::Continue));
        QVERIFY(!supports(g, Verb::Out));
        Action inner = Action::create(ActionType::Group);
        inner.children << Action::create(ActionType::SceneLoader);
        g.children << inner;
        QVERIFY(supports(g, Verb::Out));
        QVERIFY(!supports(g, Verb::Update));
    }

    void engineSettings()
    {
        {
            auto s = openSettings();
            QVERIFY(s->fileName().startsWith(m_config.path()) || !s->fileName().contains(u'/'));
            // Nothing stored: one local engine in a Program channel.
            const EngineSetup d = EngineSetup::load(*s);
            QCOMPARE(d.engines.size(), 1);
            QCOMPARE(d.engines[0].port, quint16(6100));
            QVERIFY(d.program());
            QCOMPARE(d.program()->engines, QStringList{d.engines[0].id});
            QVERIFY(!d.preview());
        }
        EngineSetup setup;
        setup.engines << EngineDef{QStringLiteral("e1"), QStringLiteral("A"), QStringLiteral("10.0.0.1"), 6100, true}
                      << EngineDef{QStringLiteral("e2"), QStringLiteral("B"), QStringLiteral("10.0.0.2"), 6101, false};
        setup.channels << ChannelDef{QStringLiteral("PGM"), ChannelRole::Program, {QStringLiteral("e1"), QStringLiteral("e2")}}
                       << ChannelDef{QStringLiteral("PVW"), ChannelRole::Preview, {QStringLiteral("e2"), QStringLiteral("gone")}};
        {
            auto s = openSettings();
            setup.save(*s);
        }
        auto s = openSettings();
        const EngineSetup back = EngineSetup::load(*s);
        QCOMPARE(back.engines, setup.engines);
        QCOMPARE(back.program()->name, QStringLiteral("PGM"));
        QCOMPARE(back.preview()->engines, QStringList{QStringLiteral("e2")}); // the unknown id dropped
        QCOMPARE(back.engine(QStringLiteral("e2"))->enabled, false);
        // The editor's organisation/application, group `control` (CT§7).
        QVERIFY(s->childGroups().contains(QStringLiteral("control")));
    }

    void normalise()
    {
        EngineSetup s;
        s.channels << ChannelDef{QStringLiteral("A"), ChannelRole::Preview, {}} << ChannelDef{QStringLiteral("B"), ChannelRole::Preview, {}}
                   << ChannelDef{QStringLiteral("A"), ChannelRole::None, {}} << ChannelDef{QStringLiteral("C"), ChannelRole::None, {}};
        s.normalise();
        QCOMPARE(s.channels.size(), 3);
        QCOMPARE(s.preview()->name, QStringLiteral("A"));
        QCOMPARE(s.program()->name, QStringLiteral("B")); // the first channel without a role
        EngineSetup empty;
        empty.normalise();
        QCOMPARE(empty.program()->name, QStringLiteral("Program"));
    }
};

QTEST_GUILESS_MAIN(TstControlModel)
#include "tst_control_model.moc"
