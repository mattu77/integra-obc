// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// The on/off switch of function plugins (`FUNCTION*<Name>*ACTIVE`, specs/plugins/README.md §3.5): a
// switched-off plugin no longer runs, what it did last stays, the containers can be edited, and
// switched on again it applies its current parameters. What reacts to events keeps acting. Every
// scene is made here; the repository's plugins come from OBC_PLUGIN_PATH.
#include "native/AssetStore.h"
#include "native/Interpreter.h"
#include "native/Runtime.h"
#include "native/SceneMirror.h"
#include "render/LiveScene.h"

#include <QTest>

#include <cmath>
#include <memory>

using namespace obc;

class TstPluginSwitch : public QObject
{
    Q_OBJECT

    std::shared_ptr<native::MemoryAssetStore> m_store = std::make_shared<native::MemoryAssetStore>();
    native::Interpreter m_in;
    native::ClientContext m_client;
    QString m_scene;
    // A view's own evaluation of the scene, fed with the changed containers as a view is.
    std::unique_ptr<native::SceneMirror> m_view;

    QString run(const QString &command) { return m_in.run(command, m_client).wire(command); }
    static qint64 number(const QString &handle) { return handle.mid(handle.indexOf(u'#') + 1).toLongLong(); }

    void newScene(const QString &engine)
    {
        m_view.reset();
        m_scene = u'#' + run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'#', 1);
        run(m_scene + QStringLiteral("*RENDERENGINE_VERSION SET ") + engine);
    }
    QString add(const QString &where)
    {
        const QString c = run(m_scene + QStringLiteral("*TREE CREATE ") + where);
        run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        return c;
    }
    QString plugin(const QString &c, const QString &name)
    {
        return run(c + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*") + name);
    }
    void openView()
    {
        native::Runtime &rt = m_in.runtime();
        m_view = std::make_unique<native::SceneMirror>(rt.sceneSource(*rt.scene(number(m_scene))));
        m_view->live().settle();
    }
    // The current data of containers reach the view.
    void update(const QStringList &containers)
    {
        m_view->beginDeltas();
        for (const QString &c : containers)
            m_view->applyContainer(number(c), m_in.runtime().container(number(c))->get().el);
        m_view->endDeltas();
        m_view->live().settle();
    }
    const render::LiveNode &node(const QString &c) { return *m_view->node(number(c)); }
    QString at(const QString &c)
    {
        const render::LiveNode &n = node(c);
        return QStringLiteral("%1,%2,%3").arg(std::round(n.position.x)).arg(std::round(n.position.y)).arg(n.active ? 1 : 0);
    }
    QStringList at(const QStringList &l)
    {
        QStringList out;
        for (const QString &c : l)
            out << at(c);
        return out;
    }
    render::Mat4d drawn(const QString &c)
    {
        render::Mat4d m = node(c).localMatrix();
        m_view->live().adjustMatrix(node(c), m);
        return m;
    }
    static bool same(const render::Mat4d &a, const render::Mat4d &b)
    {
        for (size_t i = 0; i < 16; ++i)
            if (std::abs(a.m[i] - b.m[i]) > 1e-3)
                return false;
        return true;
    }

private slots:
    void initTestCase()
    {
        if (qEnvironmentVariableIsEmpty("OBC_PLUGIN_PATH"))
            QSKIP("no plugins (OBC_PLUGIN_PATH)");
        m_store->addFolder(QStringLiteral("/switch"));
        m_in.setAssetStore(m_store);
    }

    void grid_data()
    {
        QTest::addColumn<QString>("engine");
        QTest::newRow("Modern") << QStringLiteral("V4");
        QTest::newRow("Legacy") << QStringLiteral("V3");
    }
    void grid()
    {
        QFETCH(QString, engine);
        newScene(engine);
        const QString g = add(QStringLiteral("TOP"));
        QStringList k;
        for (int i = 0; i < 4; ++i)
            k << add(QStringLiteral("DOWN ") + g);
        QVERIFY(!plugin(g, QStringLiteral("Grid")).startsWith(QLatin1String("ERROR")));
        const QString f = g + QStringLiteral("*FUNCTION*Grid*");
        for (const char *p : {"num_col SET 2", "num_row SET 2", "col_offset SET 100", "row_offset SET 50"})
            QVERIFY2(!run(f + QLatin1String(p)).startsWith(QLatin1String("ERROR")), p);
        openView();
        const QStringList arranged = at(k);
        QVERIFY(QSet<QString>(arranged.cbegin(), arranged.cend()).size() == 4);

        const QStringList all = QStringList{g} + k;
        run(f + QStringLiteral("ACTIVE SET 0"));
        update(all);
        QCOMPARE(at(k), arranged); // stays as arranged
        run(f + QStringLiteral("col_offset SET 300"));
        update(all);
        QCOMPARE(at(k), arranged); // parameters wait
        run(k[1] + QStringLiteral("*TRANSFORMATION*POSITION SET 7 8 0"));
        update(all);
        QCOMPARE(at(k[1]), QStringLiteral("7,8,") + arranged[1].section(u',', 2)); // a child can be moved
        QCOMPARE(at(k[2]), arranged[2]);

        // The scene written and read again, and a rebuilt view, look the same.
        const QStringList off = at(k);
        const QString extra = add(QStringLiteral("DOWN ") + g);
        openView();
        QCOMPARE(at(k), off);
        QCOMPARE(at(extra), QStringLiteral("0,0,1")); // not arranged
        run(extra + QStringLiteral(" DELETE"));
        const QString uuid = run(QStringLiteral("SCENE SAVE_AS \"%1\" \"/switch/grid%2\"").arg(m_scene, engine));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));

        run(f + QStringLiteral("ACTIVE SET 1"));
        openView();
        QVERIFY(at(k) != off); // on again: the current parameters, the moved child too
        QVERIFY(at(k[1]) != off[1]);
    }

    // The scale Maxsize gave stays; a scale set while it is off holds.
    void maxsize()
    {
        newScene(QStringLiteral("V3"));
        const QString c = add(QStringLiteral("TOP"));
        plugin(c, QStringLiteral("Maxsize"));
        run(c + QStringLiteral("*FUNCTION*Maxsize*WIDTH_X SET 50"));
        openView();
        const render::Vec3d fitted = node(c).scaling;
        QVERIFY(std::abs(fitted.x - 1) > 1e-3 || std::abs(fitted.y - 1) > 1e-3);
        run(c + QStringLiteral("*FUNCTION*Maxsize*ACTIVE SET 0"));
        update({c});
        QVERIFY(std::abs(node(c).scaling.x - fitted.x) < 1e-5);
        run(c + QStringLiteral("*TRANSFORMATION*SCALING SET 3 3 3"));
        update({c});
        QCOMPARE(node(c).scaling.x, 3.0);
        run(c + QStringLiteral("*FUNCTION*Maxsize*ACTIVE SET 1"));
        update({c});
        QVERIFY(std::abs(node(c).scaling.x - fitted.x) < 1e-5);
    }

    // The container effects act while drawing: the matrix of the last run stays, through an edit of
    // the container and through a rebuild of the view (a container added elsewhere).
    void containerEffect()
    {
        newScene(QStringLiteral("V3"));
        const QString g = add(QStringLiteral("TOP"));
        QStringList k;
        for (int i = 0; i < 3; ++i) {
            k << add(QStringLiteral("DOWN ") + g);
            run(k.last() + QStringLiteral("*TRANSFORMATION*POSITION*X SET %1").arg(i * 150));
        }
        plugin(g, QStringLiteral("CFxArrange"));
        const QString f = g + QStringLiteral("*FUNCTION*CFxArrange*");
        run(f + QStringLiteral("scale SET 50"));
        openView();
        const QStringList all = QStringList{g} + k;
        const render::Mat4d on = drawn(k[2]);
        QVERIFY(!same(on, node(k[2]).localMatrix()));
        run(f + QStringLiteral("ACTIVE SET 0"));
        update(all);
        QVERIFY(same(drawn(k[2]), on));
        run(f + QStringLiteral("offset SET 25"));
        run(f + QStringLiteral("scale SET 10"));
        run(g + QStringLiteral("*NAME SET renamed"));
        update(all);
        QVERIFY(same(drawn(k[2]), on));
        add(QStringLiteral("TOP"));
        openView();
        QVERIFY(same(drawn(k[2]), on));
        m_view->addAssets({}); // the plugin host made anew
        m_view->live().settle();
        QVERIFY(same(drawn(k[2]), on));
        run(f + QStringLiteral("ACTIVE SET 1"));
        update(all);
        QVERIFY(!same(drawn(k[2]), on));
    }

    // Text effects: the characters keep the effect, also those of an edited text.
    void textEffect()
    {
        newScene(QStringLiteral("V3"));
        const QString t = run(m_scene + QStringLiteral("*TREE CREATE TOP"));
        run(t + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        run(t + QStringLiteral("*GEOM*TEXT SET abcd"));
        plugin(t, QStringLiteral("TFxScale"));
        openView(); // as loaded; an effect on a text without its font starts with the first change
        run(t + QStringLiteral("*FUNCTION*TFxScale*progress SET 50"));
        update({t});
        auto scales = [&] {
            QList<double> l;
            for (const render::CharFx &c : node(t).geometry.charFx)
                l << c.scale[1];
            return l;
        };
        const QList<double> on = scales();
        QVERIFY(std::any_of(on.cbegin(), on.cend(), [](double s) { return std::abs(s - 1) > 1e-3; }));
        run(t + QStringLiteral("*FUNCTION*TFxScale*ACTIVE SET 0"));
        run(t + QStringLiteral("*FUNCTION*TFxScale*progress SET 100"));
        update({t});
        QCOMPARE(scales(), on);
        openView(); // a rebuilt view
        QCOMPARE(scales(), on);
        run(t + QStringLiteral("*GEOM*TEXT SET abcde"));
        update({t});
        QVERIFY(scales().size() >= 5);
        QCOMPARE(scales().first(4), on.first(4));
        run(t + QStringLiteral("*FUNCTION*TFxScale*ACTIVE SET 1"));
        update({t});
        QVERIFY(scales() != on);
    }

    // A plugin that reacts to its input is not stopped by the switch.
    void control()
    {
        newScene(QStringLiteral("V3"));
        const QString t = run(m_scene + QStringLiteral("*TREE CREATE TOP"));
        run(t + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        plugin(t, QStringLiteral("ControlText"));
        run(t + QStringLiteral("*FUNCTION*ControlText*ACTIVE SET 0"));
        run(t + QStringLiteral("*FUNCTION*ControlText*input SET while off"));
        QCOMPARE(run(t + QStringLiteral("*GEOM*TEXT GET")).trimmed(), QStringLiteral("while off"));
    }

    void argument()
    {
        newScene(QStringLiteral("V4"));
        const QString c = add(QStringLiteral("TOP"));
        plugin(c, QStringLiteral("Grid"));
        run(m_scene + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*DataPool"));
        const QList<std::pair<QString, QString>> cases{{"0", "0"}, {"1", "1"}, {"2", "0"}, {"true", "1"}, {"abc", "0"}, {"ON", "1"}};
        for (const QString &f : {c + QStringLiteral("*FUNCTION*Grid*ACTIVE"), m_scene + QStringLiteral("*FUNCTION*DataPool*ACTIVE")}) {
            QCOMPARE(run(f + QStringLiteral(" GET")), QStringLiteral("1"));
            for (const auto &[in, out] : cases) {
                QCOMPARE(run(f + QStringLiteral(" SET ") + in), QString());
                QCOMPARE(run(f + QStringLiteral(" GET")), out);
            }
        }
    }
};

QTEST_MAIN(TstPluginSwitch)
#include "tst_plugin_switch.moc"
