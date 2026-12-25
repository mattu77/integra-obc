// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// Transition Logic on the native interpreter (specs/plugins/transition-logic.md TL§6.6 items 1, 2):
// GOTO_TRIO, the push-button animation channels and their keys, ABI 1.21's OBC_EVENT_ADDED, and the
// Toggle plugin (structure on add, object loading and the cache, switching, continue, the default
// keys, saving without the loaded objects). Every scene is made here through the command language;
// a private in-memory store, the repository's plugins from OBC_PLUGIN_PATH.
#include "native/AssetStore.h"
#include "native/Interpreter.h"

#include <QRegularExpression>
#include <QTest>

#include <memory>

using namespace obc;

namespace {
const QString Folder = QStringLiteral("/tl-test");
}

class TstTransitionLogic : public QObject
{
    Q_OBJECT

    std::shared_ptr<native::MemoryAssetStore> m_store = std::make_shared<native::MemoryAssetStore>();
    native::Interpreter m_in;
    native::ClientContext m_client;
    QString m_scene;

    QString run(const QString &command) { return m_in.run(command, m_client).wire(command); }

    // The directors `{#h path name}` of the scene by name path.
    QHash<QString, QString> directors(const QString &scene)
    {
        QHash<QString, QString> out;
        static const QRegularExpression row(QStringLiteral("\\{(#\\d+) (\\S+) ([^}]*)\\}"));
        auto it = row.globalMatch(run(scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS")));
        while (it.hasNext()) {
            const auto m = it.next();
            out.insert(m.captured(3), m.captured(1));
        }
        return out;
    }
    // The tree rows `{path handle name …}`: path → "#handle name".
    QHash<QString, QPair<QString, QString>> tree(const QString &scene)
    {
        QHash<QString, QPair<QString, QString>> out;
        static const QRegularExpression row(QStringLiteral("\\{(\\S+) (\\d+) ([^ }]+)"));
        auto it = row.globalMatch(run(scene + QStringLiteral("*TREE GET")));
        while (it.hasNext()) {
            const auto m = it.next();
            out.insert(m.captured(1), {u'#' + m.captured(2), m.captured(3)});
        }
        return out;
    }
    QStringList names(const QString &scene)
    {
        QStringList out;
        static const QRegularExpression row(QStringLiteral("\\{(\\S+) (\\d+) ([^ }]+)"));
        auto it = row.globalMatch(run(scene + QStringLiteral("*TREE GET")));
        while (it.hasNext()) {
            const auto m = it.next();
            out << m.captured(1) + u' ' + m.captured(3);
        }
        return out;
    }
    // Lets the directors run for `ms`, firing the passed keys as the logic tick does.
    int play(int ms)
    {
        int n = m_in.runDirectorActions(m_client);
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            QTest::qWait(10);
            n += m_in.runDirectorActions(m_client);
        }
        return n;
    }
    double timeOf(const QString &director) { return run(director + QStringLiteral(" GET_STATUS")).section(u' ', 2).toDouble(); }

    // An object scene in the store: a container `box` moved by director `obj` from x 0 (0 s) to
    // `x` (0.4 s), a stop `s1` at 0.2 s; `cancel`: a ControlObject asking for no continues.
    QString objectScene(const QString &name, double x, bool cancel = false)
    {
        const QString s = run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        const QString box = run(QStringLiteral("SCENE*%1*TREE CREATE TOP").arg(s));
        run(box + QStringLiteral("*NAME SET box"));
        run(QStringLiteral("SCENE*%1*STAGE ADD obj").arg(s));
        const QString ch = run(box + QStringLiteral("*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION obj"));
        run(ch + QStringLiteral(" ADD_VALUE 0 0 0 0"));
        run(ch + QStringLiteral(" ADD_VALUE 0.4 %1 0 0").arg(x));
        run(directors(QStringLiteral("SCENE*") + s).value(QStringLiteral("obj")) + QStringLiteral("*EVENT ADD_AT_TIME 0.2 s1 STOP"));
        if (cancel) {
            run(box + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlObject"));
            run(box + QStringLiteral("*FUNCTION*ControlObject*cancel_continues SET 1"));
        }
        const QString uuid = run(QStringLiteral("SCENE SAVE_AS \"SCENE*%1\" \"%2/%3\"").arg(s, Folder, name));
        run(QStringLiteral("SCENE*%1 CLOSE").arg(s));
        return uuid;
    }
    // A master scene with a Toggle layer `lay`.
    QString master()
    {
        const QString s = QStringLiteral("SCENE*") + run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        const QString lay = run(s + QStringLiteral("*TREE CREATE TOP"));
        run(lay + QStringLiteral("*NAME SET lay"));
        [&] { QCOMPARE(run(lay + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Toggle")), QString()); }();
        return s;
    }
    QString boxOf(const QString &container)
    {
        static const QRegularExpression row(QStringLiteral("\\{\\S+ (\\d+) box"));
        const auto m = row.match(run(container + QStringLiteral("*GEOM*TREE GET")));
        return m.hasMatch() ? u'#' + m.captured(1) : QString();
    }
    double xOf(const QString &container) { return run(container + QStringLiteral("*TRANSFORMATION*POSITION*X GET")).toDouble(); }

private slots:
    void initTestCase()
    {
        if (qEnvironmentVariableIsEmpty("OBC_PLUGIN_PATH"))
            QSKIP("OBC_PLUGIN_PATH is not set");
        m_store->addFolder(Folder);
        m_in.setAssetStore(m_store);
        QVERIFY(objectScene(QStringLiteral("obj1"), 100).startsWith(u'<'));
        QVERIFY(objectScene(QStringLiteral("obj2"), -100).startsWith(u'<'));
        QVERIFY(objectScene(QStringLiteral("held"), 50, true).startsWith(u'<'));
    }

    // TL§1.4: the first adjacent pair A, B plays forward from A; else B, A in reverse from A.
    void gotoTrio()
    {
        const QString s = QStringLiteral("SCENE*") + run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        run(s + QStringLiteral("*STAGE ADD lay"));
        const QString d = directors(s).value(QStringLiteral("lay"));
        QVERIFY(!d.isEmpty());
        const QList<QPair<double, QString>> stops{{0, QStringLiteral("O")}, {0.1, QStringLiteral("A")}, {0.2, QStringLiteral("O")},
                                                 {0.3, QStringLiteral("B")}, {0.4, QStringLiteral("A")}};
        for (const auto &[t, n] : stops)
            QVERIFY(run(d + QStringLiteral("*EVENT ADD_AT_TIME %1 %2 STOP").arg(t).arg(n)).startsWith(u'#'));
        struct Case {
            const char *a, *b;
            double end;
        };
        // O→A forward from 0; A→B: no A, B pair, B, A at 0.3 / 0.4 plays back from 0.4 to 0.3;
        // O→B forward from 0.2; B→O back from 0.3 to 0.2.
        for (const Case &c : {Case{"$O", "$A", 0.1}, Case{"$A", "$B", 0.3}, Case{"$O", "$B", 0.3}, Case{"$B", "$O", 0.2}}) {
            QCOMPARE(run(d + QStringLiteral(" GOTO_TRIO %1 %2").arg(QLatin1String(c.a), QLatin1String(c.b))), QString());
            QTest::qWait(250);
            QVERIFY2(std::abs(timeOf(d) - c.end) < 1e-6, qPrintable(QStringLiteral("%1 %2: %3").arg(QLatin1String(c.a), QLatin1String(c.b)).arg(timeOf(d))));
        }
        QCOMPARE(run(d + QStringLiteral(" GOTO_TRIO $X $A")), QStringLiteral("ERROR <%1 GOTO_TRIO $X $A > : Event $X not found in director").arg(d));
        QVERIFY(run(d + QStringLiteral(" GOTO_TRIO $A $A")).endsWith(QLatin1String("Could not find a valid section for the GOTO request")));
        // Without `$`: from 0 to the next stop.
        run(d + QStringLiteral(" SHOW 0.35"));
        QCOMPARE(run(d + QStringLiteral(" GOTO_TRIO A B")), QString());
        QTest::qWait(250);
        QCOMPARE(timeOf(d), 0.1);
        // A tag counts as an event of the pair but does not stop the run.
        run(s + QStringLiteral("*STAGE ADD tags"));
        const QString t = directors(s).value(QStringLiteral("tags"));
        run(t + QStringLiteral("*EVENT ADD_AT_TIME 0 O STOP"));
        run(t + QStringLiteral("*EVENT ADD_AT_TIME 0.05 x TAG"));
        run(t + QStringLiteral("*EVENT ADD_AT_TIME 0.1 A STOP"));
        QVERIFY(run(t + QStringLiteral(" GOTO_TRIO $O $A")).endsWith(QLatin1String("Could not find a valid section for the GOTO request")));
        QCOMPARE(run(t + QStringLiteral(" GOTO_TRIO $O $x")), QString());
        QTest::qWait(250);
        QCOMPARE(timeOf(t), 0.1);
        run(s + QStringLiteral(" CLOSE"));
    }

    // TL§1.2: the structure on add; nothing again on a second add; the name prefix.
    void toggleStructure()
    {
        const QString s = master();
        QCOMPARE(names(s), (QStringList{QStringLiteral("1 lay"), QStringLiteral("1/1 lay,A"), QStringLiteral("1/1/1 current"),
                                        QStringLiteral("1/2 lay,B"), QStringLiteral("1/2/1 other")}));
        QStringList dirs = directors(s).keys();
        dirs.sort();
        QCOMPARE(dirs, (QStringList{QStringLiteral("lay,AO"), QStringLiteral("lay,AX"), QStringLiteral("lay,BO"), QStringLiteral("lay,BX")}));
        const auto t = tree(s);
        QCOMPARE(run(t.value(QStringLiteral("1/1")).first + QStringLiteral("*ALPHA*ALPHA GET")), QStringLiteral("0"));
        QCOMPARE(run(t.value(QStringLiteral("1/2")).first + QStringLiteral("*TRANSFORMATION*POSITION*Z GET")).toDouble(), -0.2);
        QCOMPARE(run(t.value(QStringLiteral("1")).first + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Toggle")), QString());
        QCOMPARE(names(s).size(), 5);
        QCOMPARE(directors(s).size(), 4);
        // A long path: the last 19 characters of the comma-joined names.
        const QString parent = run(s + QStringLiteral("*TREE CREATE TOP"));
        run(parent + QStringLiteral("*NAME SET a_long_group_name"));
        const QString child = run(s + QStringLiteral("*TREE CREATE RIGHT ") + parent);
        run(child + QStringLiteral("*NAME SET layer2"));
        QCOMPARE(run(child + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Toggle")), QString());
        const QString prefix = QStringLiteral("a_long_group_name,layer2").right(19);
        QVERIFY2(directors(s).contains(prefix + QStringLiteral(",AX")), qPrintable(directors(s).keys().join(u' ')));
        QVERIFY(names(s).contains(QStringLiteral("1/1/1 ") + prefix + QStringLiteral(",A")));
        run(s + QStringLiteral(" CLOSE"));
    }

    // TL§1.6, §2: object, the cache, switch, continue, out; the copies are not saved.
    void toggleObjects()
    {
        const QString s = master();
        const QString lay = tree(s).value(QStringLiteral("1")).first;
        const QString T = lay + QStringLiteral("*FUNCTION*Toggle*");
        QCOMPARE(run(T + QStringLiteral("object SET SCENE*tl-test/obj1")), QString());
        auto t = tree(s);
        QCOMPARE(t.value(QStringLiteral("1/2/2")).second, QStringLiteral("other"));
        QCOMPARE(t.value(QStringLiteral("1/2/1")).second, QStringLiteral("inactive"));
        QCOMPARE(t.value(QStringLiteral("1/1/2")).second, QStringLiteral("noname")); // the copy on A
        QCOMPARE(run(t.value(QStringLiteral("1/2/2")).first + QStringLiteral("*OBC_TL_OBJECT GET")), QStringLiteral("SCENE*tl-test/obj1"));
        QCOMPARE(run(t.value(QStringLiteral("1/1/2")).first + QStringLiteral("*ACTIVE GET")), QStringLiteral("0"));
        auto d = directors(s);
        QVERIFY(d.contains(QStringLiteral("lay,BO$other$obj")));
        QVERIFY(d.contains(QStringLiteral("ignore$noname$obj")));
        // switch: the names swap, B fades in, the object runs to its stop.
        QCOMPARE(run(T + QStringLiteral("switch INVOKE")), QString());
        play(1150); // the sides fade in 1 s
        t = tree(s);
        QCOMPARE(t.value(QStringLiteral("1/2/2")).second, QStringLiteral("current"));
        QCOMPARE(t.value(QStringLiteral("1/1/1")).second, QStringLiteral("other"));
        QCOMPARE(run(t.value(QStringLiteral("1/2")).first + QStringLiteral("*ALPHA*ALPHA GET")).toDouble(), 100.0);
        const QString box1 = boxOf(t.value(QStringLiteral("1/2/2")).first);
        QVERIFY(!box1.isEmpty());
        QCOMPARE(xOf(box1), 50.0);
        // continue: to the end.
        QCOMPARE(run(T + QStringLiteral("continue INVOKE")), QString());
        play(400);
        QCOMPARE(xOf(box1), 100.0);
        // The same location again: the cached copy on A becomes `other`, nothing is loaded.
        const int before = names(s).size();
        QCOMPARE(run(T + QStringLiteral("object SET SCENE*tl-test/obj1")), QString());
        t = tree(s);
        QCOMPARE(names(s).size(), before);
        QCOMPARE(t.value(QStringLiteral("1/1/2")).second, QStringLiteral("other"));
        QCOMPARE(t.value(QStringLiteral("1/1/1")).second, QStringLiteral("inactive"));
        QVERIFY(directors(s).contains(QStringLiteral("lay,AO$other$obj")));
        // A missing object changes nothing.
        QCOMPARE(run(T + QStringLiteral("object SET SCENE*tl-test/missing")), QString());
        QCOMPARE(tree(s).value(QStringLiteral("1/1/2")).second, QStringLiteral("other"));
        // A second object, then switch_preview (no animation).
        QCOMPARE(run(T + QStringLiteral("object SET SCENE*tl-test/obj2")), QString());
        QCOMPARE(run(T + QStringLiteral("sitch_no_anim INVOKE")), QString());
        t = tree(s);
        QStringList current;
        for (auto it = t.cbegin(); it != t.cend(); ++it)
            if (it.value().second == QLatin1String("current"))
                current << run(it.value().first + QStringLiteral("*OBC_TL_OBJECT GET"));
        QCOMPARE(current, QStringList{QStringLiteral("SCENE*tl-test/obj2")});
        QCOMPARE(run(t.value(QStringLiteral("1/1")).first + QStringLiteral("*ALPHA*ALPHA GET")).toDouble(), 100.0);
        QCOMPARE(run(t.value(QStringLiteral("1/2")).first + QStringLiteral("*ALPHA*ALPHA GET")).toDouble(), 0.0);
        // Save: the loaded containers and their directors are not stored.
        const QString uuid = run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/master\"").arg(s, Folder));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        const QString m = QStringLiteral("SCENE*") + run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QCOMPARE(names(m).size(), 5);
        for (const QString &n : directors(m).keys())
            QVERIFY2(!n.contains(u'$'), qPrintable(n));
        // delete_inactive keeps the shown objects' containers; delete_cached removes every one.
        QCOMPARE(run(T + QStringLiteral("delete_inactive INVOKE")), QString());
        QStringList shown;
        t = tree(s);
        for (auto it = t.cbegin(); it != t.cend(); ++it)
            if (it.value().second == QLatin1String("current") || it.value().second == QLatin1String("other"))
                shown << run(it.value().first + QStringLiteral("*OBC_TL_OBJECT GET"));
        shown.sort();
        QCOMPARE(shown, (QStringList{QStringLiteral("SCENE*tl-test/obj1"), QStringLiteral("SCENE*tl-test/obj2")}));
        QCOMPARE(run(T + QStringLiteral("delete_cached INVOKE")), QString());
        QCOMPARE(names(s), (QStringList{QStringLiteral("1 lay"), QStringLiteral("1/1 lay,A"), QStringLiteral("1/1/1 current"),
                                        QStringLiteral("1/2 lay,B"), QStringLiteral("1/2/1 other")}));
        run(m + QStringLiteral(" CLOSE"));
        run(s + QStringLiteral(" CLOSE"));
    }

    // TL§1.7: an object whose ControlObject asks for no continues ignores continue.
    void cancelContinues()
    {
        const QString s = master();
        const QString T = tree(s).value(QStringLiteral("1")).first + QStringLiteral("*FUNCTION*Toggle*");
        QCOMPARE(run(T + QStringLiteral("object SET SCENE*tl-test/held")), QString());
        QCOMPARE(run(T + QStringLiteral("switch INVOKE")), QString());
        play(400);
        const QString box = boxOf(tree(s).value(QStringLiteral("1/2/2")).first);
        QVERIFY(!box.isEmpty());
        QCOMPARE(xOf(box), 25.0);
        // ControlObject*in on the loaded copy answers (not a crash).
        run(box + QStringLiteral("*FUNCTION*ControlObject*in GET"));
        QCOMPARE(run(T + QStringLiteral("continue INVOKE")), QString());
        play(400);
        QCOMPARE(xOf(box), 25.0);
        run(s + QStringLiteral(" CLOSE"));
    }

    // TL§1.5: default_keyframes, the keys' classes and directions; keys press the buttons only when
    // a run passes them in their direction; delete_default_keyframes; save and load.
    void buttonKeys()
    {
        const QString s = master();
        const QString lay = tree(s).value(QStringLiteral("1")).first;
        const QString T = lay + QStringLiteral("*FUNCTION*Toggle*");
        // Without a layer director nothing is made.
        QCOMPARE(run(T + QStringLiteral("default_keyframes INVOKE")), QString());
        QVERIFY(run(T + QStringLiteral("ANIMATION*CHANNEL*$lay$out GET_SPLINE_INFO")).startsWith(QLatin1String("ERROR")));
        run(s + QStringLiteral("*STAGE ADD lay"));
        const QString d = directors(s).value(QStringLiteral("lay"));
        run(d + QStringLiteral("*EVENT ADD_AT_TIME 0 O STOP"));
        run(d + QStringLiteral("*EVENT ADD_AT_TIME 0.2 A STOP"));
        QCOMPARE(run(T + QStringLiteral("default_keyframes INVOKE")), QString());
        const QString out = T + QStringLiteral("ANIMATION*CHANNEL*$lay$out");
        const QString in = T + QStringLiteral("ANIMATION*CHANNEL*$lay$switch_in");
        QCOMPARE(run(T + QStringLiteral("ANIMATION*CHANNEL*$lay$switch GET_SPLINE_INFO")), QStringLiteral("0 1"));
        QCOMPARE(run(out + QStringLiteral("*KEYN*0*DATA GET")), QStringLiteral("KEYFRAME CVKeyframePushButton {} 0.02000000000000 NORMAL"));
        QCOMPARE(run(out + QStringLiteral("*KEYN*1*DATA GET")), QStringLiteral("KEYFRAME CVKeyframePushButton {} 0.18000000000000 REVERSE"));
        QCOMPARE(run(in + QStringLiteral("*KEYN*0*DATA GET")), QStringLiteral("KEYFRAME CVKeyframePushButton {} 0.02000000000000 REVERSE"));
        QCOMPARE(run(in + QStringLiteral("*KEYN*1*DATA GET")), QStringLiteral("KEYFRAME CVKeyframePushButton {} 0.18000000000000 NORMAL"));
        QVERIFY(run(s + QStringLiteral("*STAGE GET ALL")).contains(QLatin1String("CVChannelPushButton")));
        // Forward from O: `out` at 0.02 and `switch_in` at 0.18, once each.
        QCOMPARE(run(d + QStringLiteral(" GOTO_TRIO $O $A")), QString());
        QCOMPARE(play(400), 2);
        QCOMPARE(tree(s).value(QStringLiteral("1/2/1")).second, QStringLiteral("current")); // switch_in pressed
        QCOMPARE(play(50), 0);
        // A jump passes nothing.
        run(d + QStringLiteral(" SHOW 0"));
        QCOMPARE(play(50), 0);
        // Back from A: the REVERSE keys.
        run(d + QStringLiteral(" SHOW 0.2"));
        QCOMPARE(run(d + QStringLiteral(" GOTO_TRIO $A $O")), QString());
        QCOMPARE(play(400), 2);
        // Not idempotent: a second default_keyframes adds the keys again.
        QCOMPARE(run(T + QStringLiteral("default_keyframes INVOKE")), QString());
        QVERIFY(run(out + QStringLiteral("*KEYN*3*DATA GET")).startsWith(QLatin1String("KEYFRAME")));
        // Save and load: the channels, classes and directions come back.
        const QString uuid = run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/keys\"").arg(s, Folder));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        const QString m = QStringLiteral("SCENE*") + run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        const QString lay2 = tree(m).value(QStringLiteral("1")).first;
        const QString out2 = lay2 + QStringLiteral("*FUNCTION*Toggle*ANIMATION*CHANNEL*$lay$out");
        QCOMPARE(run(out2 + QStringLiteral("*KEYN*0*DATA GET")), QStringLiteral("KEYFRAME CVKeyframePushButton {} 0.02000000000000 NORMAL"));
        QCOMPARE(run(out2 + QStringLiteral("*KEYN*3*DIRECTION GET")), QStringLiteral("REVERSE"));
        run(m + QStringLiteral(" CLOSE"));
        // delete_default_keyframes: the keys go, the channels stay.
        QCOMPARE(run(T + QStringLiteral("delete_default_keyframes INVOKE")), QString());
        QVERIFY(run(out + QStringLiteral("*KEYN*0*DATA GET")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(run(out + QStringLiteral(" GET_SPLINE_INFO")), QStringLiteral("0 1"));
        run(s + QStringLiteral(" CLOSE"));
    }

    // state_control_only: Toggle ignores every command.
    void stateControlOnly()
    {
        const QString s = master();
        const QString T = tree(s).value(QStringLiteral("1")).first + QStringLiteral("*FUNCTION*Toggle*");
        QCOMPARE(run(T + QStringLiteral("state_control_only SET 1")), QString());
        QCOMPARE(run(T + QStringLiteral("object SET SCENE*tl-test/obj1")), QString());
        QCOMPARE(run(T + QStringLiteral("switch INVOKE")), QString());
        QCOMPARE(names(s).size(), 5);
        QCOMPARE(tree(s).value(QStringLiteral("1/1/1")).second, QStringLiteral("current"));
        run(s + QStringLiteral(" CLOSE"));
    }
};

QTEST_MAIN(TstTransitionLogic)
#include "tst_transition_logic.moc"
