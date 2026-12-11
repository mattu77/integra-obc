// OBC Control's execution against fake engines (specs/control/README.md CT§10
// tst_control_exec): the command sequences of Command, Scene Loader, Director and
// Action Group per verb, ERROR replies, delays, queueing per engine, two engines in
// a channel, the Preview channel, tile states and reconnects; the Director editor's
// reads (SceneQueries: parsing, the engine asked, the sequence). C2: Visibility (On,
// Off, TOGGLE reading ACTIVE first, DUAL), Transformation, Text (V4 / classic by the
// geometry's OBJECT_TYPE), Image, Alpha, Omo and Camera per verb, their ERROR
// replies, the container paths, a toggle never interleaved with another action;
// the Pick tree read. Notes C2.1: Scene Out (one layer, all layers) and Cleanup
// Renderer (the command list, layer owners cleared); the live edits (debounced, to
// Preview or else Program, the scene check, the defaults read first, nothing for
// the types that are never shown) and Reset to scene values.
#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "LivePreview.h"
#include "FakeEngine.h"
#include "SceneQueries.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTest>

using namespace obc::control;

namespace {
struct Result {
    bool done = false;
    bool ok = false;
    QString error;
};

quint16 freePort()
{
    QTcpServer s;
    s.listen(QHostAddress::LocalHost, 0);
    return s.serverPort();
}
} // namespace

class TstControlExec : public QObject
{
    Q_OBJECT

    FakeEngine *m_a = nullptr;
    FakeEngine *m_b = nullptr;
    EnginePool *m_pool = nullptr;
    ControlExecutor *m_exec = nullptr;

    EngineSetup setup(bool twoInProgram, bool preview)
    {
        EngineSetup s;
        s.engines << EngineDef{QStringLiteral("a"), QStringLiteral("A"), QStringLiteral("127.0.0.1"), m_a->port(), true}
                  << EngineDef{QStringLiteral("b"), QStringLiteral("B"), QStringLiteral("127.0.0.1"), m_b->port(), true};
        QStringList pgm{QStringLiteral("a")};
        if (twoInProgram)
            pgm << QStringLiteral("b");
        s.channels << ChannelDef{QStringLiteral("PGM"), ChannelRole::Program, pgm};
        if (preview)
            s.channels << ChannelDef{QStringLiteral("PVW"), ChannelRole::Preview, {QStringLiteral("b")}};
        s.channels << ChannelDef{QStringLiteral("Other"), ChannelRole::None, {QStringLiteral("b")}};
        return s;
    }

    bool waitConnected()
    {
        return QTest::qWaitFor([this] {
            for (EngineConnection *c : m_pool->connections())
                if (c->def().enabled && c->state() != EngineConnection::State::Connected)
                    return false;
            return true;
        }, 5000);
    }

    Result run(const Action &a, Verb v, int timeoutMs = 5000)
    {
        auto r = std::make_shared<Result>();
        m_exec->trigger(a, v, [r](bool ok, const QString &error) {
            r->done = true;
            r->ok = ok;
            r->error = error;
        });
        (void)QTest::qWaitFor([r] { return r->done; }, timeoutMs);
        return *r;
    }

    static QStringList sent(const FakeEngine *e) { return e->receivedNormalized(); }

private slots:
    void init()
    {
        m_a = new FakeEngine(this);
        m_b = new FakeEngine(this);
        QVERIFY(m_a->listen());
        QVERIFY(m_b->listen());
        m_a->setAnswerUnknownWithEmpty(true);
        m_b->setAnswerUnknownWithEmpty(true);
        m_pool = new EnginePool(this);
        m_pool->setTimings(200, 3000);
        m_exec = new ControlExecutor(m_pool, this);
        m_pool->apply(setup(false, true));
        QVERIFY(waitConnected());
    }

    void cleanup()
    {
        delete m_exec;
        delete m_pool;
        delete m_a;
        delete m_b;
    }

    void commandList()
    {
        Action a = Action::create(ActionType::Command);
        a.setStr("commands", QStringLiteral("MAIN VERSION\nSCENE*x GET\nRENDERER GET_OBJECT"));
        m_a->addReply(QStringLiteral("SCENE*x GET"), QStringLiteral("ERROR <SCENE*x GET > : could not load scene"));
        QSignalSpy logged(m_exec, &ControlExecutor::logged);
        const Result r = run(a, Verb::Execute);
        QVERIFY(r.done);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("could not load scene")), qPrintable(r.error));
        // ERROR stops the list (CT§4 Command); real ids, never -1 (CT§1.2).
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N MAIN VERSION"), QStringLiteral("N SCENE*x GET")}));
        for (const QString &line : m_a->received())
            QVERIFY(!line.startsWith(QLatin1String("-1")));
        QCOMPARE(logged.size(), 2);
        const LogEntry e = logged.at(1).at(0).value<LogEntry>();
        QCOMPARE(e.engine, QStringLiteral("A"));
        QCOMPARE(e.command, QStringLiteral("SCENE*x GET"));
        QVERIFY(e.error);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Error);
        QVERIFY(m_exec->state(a.id).error.contains(QLatin1String("could not load scene")));
        QVERIFY(sent(m_b).isEmpty());

        // Success clears the error.
        m_a->clearReceived();
        a.setStr("commands", QStringLiteral("MAIN VERSION"));
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
    }

    void sceneLoaderVerbs()
    {
        Action a = Action::create(ActionType::SceneLoader, QStringLiteral("Lower"));
        a.setStr("scene", QStringLiteral("ctl/lower"));
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::OnAir);
        QVERIFY(run(a, Verb::Continue).ok);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::OnAir);
        QVERIFY(run(a, Verb::Out).ok);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*ctl/lower"),
                                         QStringLiteral("N RENDERER*MAIN_LAYER*STAGE START"),
                                         QStringLiteral("N RENDERER*MAIN_LAYER*STAGE CONTINUE"),
                                         QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT \"NULL\"")}));
        // Unsupported verbs send nothing.
        m_a->clearReceived();
        const Result u = run(a, Verb::Update);
        QVERIFY(!u.ok);
        QVERIFY(sent(m_a).isEmpty());

        // A failed take leaves the error state; SET_OBJECT's error stops before START.
        m_a->setReply(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*ctl/lower"),
                      QStringLiteral("ERROR <RENDERER*MAIN_LAYER SET_OBJECT SCENE*ctl/lower > : could not load scene"));
        m_a->clearReceived();
        QVERIFY(!run(a, Verb::Execute).ok);
        QCOMPARE(sent(m_a).size(), 1);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Error);
    }

    // Another take on the same layer and channel takes the layer over (CT§3 "on air").
    void layerOwnership()
    {
        Action one = Action::create(ActionType::SceneLoader, QStringLiteral("One"));
        one.setStr("scene", QStringLiteral("f/one"));
        Action two = one.duplicate();
        two.setStr("scene", QStringLiteral("f/two"));
        Action front = one.duplicate();
        front.setStr("layer", QStringLiteral("FRONT_LAYER"));
        QVERIFY(run(one, Verb::Execute).ok);
        QVERIFY(run(front, Verb::Execute).ok);
        QCOMPARE(m_exec->state(one.id).kind, StateKind::OnAir);
        QSignalSpy changed(m_exec, &ControlExecutor::stateChanged);
        QVERIFY(run(two, Verb::Execute).ok);
        QCOMPARE(m_exec->state(two.id).kind, StateKind::OnAir);
        QCOMPARE(m_exec->state(one.id).kind, StateKind::Idle);
        QCOMPARE(m_exec->state(front.id).kind, StateKind::OnAir);
        bool oneNotified = false;
        for (const auto &args : changed)
            oneNotified |= args.at(0).toString() == one.id;
        QVERIFY(oneNotified);
        // Out of another action on that layer clears it too.
        QVERIFY(run(one, Verb::Out).ok);
        QCOMPARE(m_exec->state(two.id).kind, StateKind::Idle);
    }

    // Notes C2.1: Scene Out and Cleanup Renderer.
    void sceneOutAndCleanup()
    {
        Action take = Action::create(ActionType::SceneLoader);
        take.setStr("scene", QStringLiteral("f/a"));
        Action front = take.duplicate();
        front.setStr("layer", QStringLiteral("FRONT_LAYER"));
        QVERIFY(run(take, Verb::Execute).ok);
        QVERIFY(run(front, Verb::Execute).ok);
        Action out = Action::create(ActionType::SceneOut);
        QVERIFY(supports(out, Verb::Execute) && !supports(out, Verb::Continue) && !supports(out, Verb::Out) && !supports(out, Verb::Update));
        m_a->clearReceived();
        QVERIFY(run(out, Verb::Execute).ok);
        QCOMPARE(sent(m_a), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT \"NULL\"")});
        QCOMPARE(m_exec->state(take.id).kind, StateKind::Idle);
        QCOMPARE(m_exec->state(front.id).kind, StateKind::OnAir);
        QCOMPARE(m_exec->state(out.id).kind, StateKind::Idle);
        out.setFlag("allLayers", true);
        m_a->clearReceived();
        QVERIFY(run(out, Verb::Execute).ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N RENDERER*FRONT_LAYER SET_OBJECT \"NULL\""),
                                         QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT \"NULL\""),
                                         QStringLiteral("N RENDERER*BACK_LAYER SET_OBJECT \"NULL\"")}));
        QCOMPARE(m_exec->state(front.id).kind, StateKind::Idle);

        QVERIFY(run(take, Verb::Execute).ok);
        Action clean = Action::create(ActionType::Cleanup);
        QVERIFY(supports(clean, Verb::Execute) && !supports(clean, Verb::Continue) && !supports(clean, Verb::Out));
        m_a->clearReceived();
        QVERIFY(run(clean, Verb::Execute).ok);
        const QStringList expected{QStringLiteral("N RENDERER*FRONT_LAYER SET_OBJECT \"NULL\""), QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT \"NULL\""),
                                   QStringLiteral("N RENDERER*BACK_LAYER SET_OBJECT \"NULL\""), QStringLiteral("N SCENE CLEANUP"),
                                   QStringLiteral("N GEOM CLEANUP"), QStringLiteral("N MATERIAL CLEANUP"), QStringLiteral("N IMAGE CLEANUP"),
                                   QStringLiteral("N FONT CLEANUP"), QStringLiteral("N SCENE CACHE_CLEANUP")};
        QCOMPARE(sent(m_a), expected);
        for (const QString &c : sent(m_a))
            QVERIFY2(!c.contains(QLatin1String("POOLS")) && !c.contains(QLatin1String("MAIN EXIT")), qPrintable(c));
        QCOMPARE(m_exec->state(take.id).kind, StateKind::Idle);
        // Preview: the Preview channel's engine only.
        m_a->clearReceived();
        m_b->clearReceived();
        QVERIFY(run(clean, Verb::Preview).ok);
        QVERIFY(sent(m_a).isEmpty());
        QCOMPARE(sent(m_b), expected);
    }

    // Notes C2.1: live edits go to Preview (else Program), debounced, after reading the
    // values they change; Reset puts the read values back.
    void liveEdits()
    {
        LivePreview live(m_pool);
        live.setDelay(150);
        QSignalSpy defaults(&live, &LivePreview::defaultsRead);
        QSignalSpy finished(&live, &LivePreview::done);
        QCOMPARE(live.channel(), QStringLiteral("PVW"));
        Action a = Action::create(ActionType::Alpha);
        setContainerNames(a, {QStringLiteral("G"), QStringLiteral("Logo")});
        const QString c = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$G$Logo");
        m_b->setReply(c + QStringLiteral("*ALPHA*ALPHA GET"), QStringLiteral("80"));
        // Three quick edits: one send, the last value, after the values were read.
        Action b1 = a, b2 = a, b3 = a;
        b1.setNumber("alpha", 10);
        b2.setNumber("alpha", 20);
        b3.setNumber("alpha", 30);
        live.edited(a, b1);
        QTest::qWait(40);
        live.edited(b1, b2);
        QTest::qWait(40);
        live.edited(b2, b3);
        QTest::qWait(60);
        QVERIFY(sent(m_b).isEmpty()); // still waiting for the debounce
        QVERIFY(finished.wait(3000));
        QCOMPARE(sent(m_b), (QStringList{QStringLiteral("N ") + c + QStringLiteral("*ALPHA*ALPHA GET"), QStringLiteral("N ") + c + QStringLiteral("*ALPHA*ALPHA SET 30")}));
        QVERIFY(sent(m_a).isEmpty());
        QCOMPARE(defaults.size(), 1);
        QJsonObject d = defaults.at(0).at(1).toJsonObject();
        QCOMPARE(d.value(QStringLiteral("alpha")).toDouble(), 80.0);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle); // no tile state
        // With the defaults stored: no second read. Reset sends them back.
        b3.data.insert(QStringLiteral("sceneDefaults"), d);
        Action b4 = b3;
        b4.setNumber("alpha", 50);
        m_b->clearReceived();
        live.edited(b3, b4);
        QVERIFY(finished.wait(3000));
        QCOMPARE(sent(m_b), QStringList{QStringLiteral("N ") + c + QStringLiteral("*ALPHA*ALPHA SET 50")});
        Action reset = b4;
        QVERIFY(applySceneDefaults(reset));
        QCOMPARE(reset.number("alpha"), 80.0);
        m_b->clearReceived();
        live.edited(b4, reset);
        QVERIFY(finished.wait(3000));
        QCOMPARE(sent(m_b), QStringList{QStringLiteral("N ") + c + QStringLiteral("*ALPHA*ALPHA SET 80")});
        // A name change sends nothing; a new container only reads its values.
        Action renamed = reset;
        renamed.name = QStringLiteral("Other name");
        m_b->clearReceived();
        live.edited(reset, renamed);
        QTest::qWait(400);
        QVERIFY(sent(m_b).isEmpty());
        Action moved = renamed;
        setContainerNames(moved, {QStringLiteral("Other")});
        live.edited(renamed, moved);
        QVERIFY(finished.wait(3000));
        QCOMPARE(sent(m_b), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$Other*ALPHA*ALPHA GET")});

        // Never live: a Scene Loader, a Director, Cleanup, Visibility Toggle.
        m_b->clearReceived();
        for (ActionType t : {ActionType::SceneLoader, ActionType::Director, ActionType::Cleanup, ActionType::SceneOut, ActionType::Command}) {
            Action x = Action::create(t);
            Action y = x;
            y.setStr("scene", QStringLiteral("f/x"));
            y.setStr("op", QStringLiteral("STOP"));
            y.setStr("layer", QStringLiteral("BACK_LAYER"));
            live.edited(x, y);
        }
        Action vis = Action::create(ActionType::Visibility);
        setContainerNames(vis, {QStringLiteral("V")});
        vis.data.insert(QStringLiteral("sceneDefaults"), QJsonObject{{QStringLiteral("target"), liveTarget(vis)}, {QStringLiteral("active"), true}});
        Action tog = vis;
        tog.setStr("mode", QStringLiteral("toggle"));
        live.edited(vis, tog);
        QTest::qWait(400);
        QVERIFY2(sent(m_b).isEmpty(), qPrintable(sent(m_b).join(u',')));
        // Visibility Off: Execute's command.
        Action off = vis;
        off.setStr("mode", QStringLiteral("off"));
        live.edited(vis, off);
        QVERIFY(finished.wait(3000));
        QCOMPARE(sent(m_b), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$V*ACTIVE SET 0")});

        // A template: only when its scene is on the layer; Update's commands; no load.
        Action t = Action::create(ActionType::Template);
        t.setStr("scene", QStringLiteral("f/lower"));
        setContainerNames(t, {QStringLiteral("G")}, "controlObject");
        TemplateField f;
        f.id = QStringLiteral("name");
        f.type = QStringLiteral("text");
        setTemplateFields(t, {f});
        Action t2 = t;
        setTemplateValue(t2, QStringLiteral("name"), QStringLiteral("Anna"));
        m_b->clearReceived();
        QSignalSpy status(&live, &LivePreview::status);
        live.edited(t, t2);
        QVERIFY(finished.wait(3000));
        QCOMPARE(sent(m_b), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER GET_OBJECT_LOCATION_PATH")});
        QVERIFY2(status.last().at(1).toString().contains(QLatin1String("load the scene")), qPrintable(status.last().at(1).toString()));
        m_b->setReply(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT_LOCATION_PATH"), QStringLiteral("SCENE*f/lower"));
        m_b->clearReceived();
        Action t3 = t2;
        setTemplateValue(t3, QStringLiteral("name"), QStringLiteral("Bob"));
        live.edited(t2, t3);
        QVERIFY(finished.wait(3000));
        const QString co = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$G*FUNCTION*ControlObject");
        QCOMPARE(sent(m_b), (QStringList{QStringLiteral("N RENDERER*MAIN_LAYER GET_OBJECT_LOCATION_PATH"),
                                         QStringLiteral("N ") + co + QStringLiteral("*in SET ON name SET Bob"), QStringLiteral("N ") + co + QStringLiteral("*error GET")}));
        QCOMPARE(status.last().at(1).toString(), QString());

        // Without a Preview channel: Program. Turned off: nothing.
        m_pool->apply(setup(false, false));
        QVERIFY(waitConnected());
        QCOMPARE(live.channel(), QStringLiteral("PGM"));
        m_a->clearReceived();
        m_b->clearReceived();
        Action b5 = reset;
        b5.setNumber("alpha", 5);
        live.edited(reset, b5);
        QVERIFY(finished.wait(3000));
        QCOMPARE(sent(m_a), QStringList{QStringLiteral("N ") + c + QStringLiteral("*ALPHA*ALPHA SET 5")});
        QVERIFY(sent(m_b).isEmpty());
        live.setEnabled(false);
        m_a->clearReceived();
        live.edited(b5, reset);
        QTest::qWait(400);
        QVERIFY(sent(m_a).isEmpty());
    }

    // Notes C2.1: the values read for Reset (GET forms and parsing).
    void sceneValueReads()
    {
        Action tr = Action::create(ActionType::Transformation);
        setContainerNames(tr, {QStringLiteral("P")});
        const QString c = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$P");
        QCOMPARE(sceneValueQuery(tr), (QStringList{c + QStringLiteral("*TRANSFORMATION*POSITION GET"), c + QStringLiteral("*TRANSFORMATION*ROTATION GET"),
                                                   c + QStringLiteral("*TRANSFORMATION*SCALING GET")}));
        QJsonObject d;
        QStringList next;
        QVERIFY(sceneValueReply(tr, c + QStringLiteral("*TRANSFORMATION*SCALING GET"), QStringLiteral("2.000000 2.000000 2.000000"), &d, &next));
        QCOMPARE(d.value(QStringLiteral("scaling")).toArray(), (QJsonArray{2, 2, 2}));
        Action text = Action::create(ActionType::Text);
        setContainerNames(text, {QStringLiteral("T")});
        const QString t = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$T");
        QCOMPARE(sceneValueQuery(text), QStringList{t + QStringLiteral("*GEOM*OBJECT_TYPE GET")});
        QVERIFY(!sceneValueReply(text, t + QStringLiteral("*GEOM*OBJECT_TYPE GET"), QStringLiteral("GEOM_TEXT"), &d, &next));
        QCOMPARE(next, QStringList{t + QStringLiteral("*GEOM*TEXT GET")});
        QVERIFY(sceneValueReply(text, next.first(), QStringLiteral("Classic\n"), &d, &next));
        QCOMPARE(d.value(QStringLiteral("text")).toString(), QStringLiteral("Classic"));
        Action cam = Action::create(ActionType::Camera);
        QCOMPARE(sceneValueQuery(cam), QStringList{QStringLiteral("RENDERER*MAIN_LAYER*CURRENT_CAMERA GET")});
        QVERIFY(sceneValueQuery(Action::create(ActionType::Template)).isEmpty());
        QVERIFY(sceneValueQuery(Action::create(ActionType::Director)).isEmpty());
    }

    void directorVerbs()
    {
        Action a = Action::create(ActionType::Director);
        a.setStr("director", QStringLiteral("In"));
        a.setStr("op", QStringLiteral("START REVERSE"));
        QVERIFY(run(a, Verb::Execute).ok);
        QVERIFY(run(a, Verb::Continue).ok);
        a.setStr("director", QString());
        a.setStr("op", QStringLiteral("SHOW"));
        a.setNumber("time", 2);
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*STAGE*DIRECTOR*In START REVERSE"),
                                         QStringLiteral("N RENDERER*MAIN_LAYER*STAGE*DIRECTOR*In CONTINUE"),
                                         QStringLiteral("N RENDERER*MAIN_LAYER*STAGE SHOW 2")}));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle); // a director owns no layer
        QVERIFY(!run(a, Verb::Out).ok);
    }

    // CT§2: children in order, each child's delay from the previous child's start.
    void groupDelays()
    {
        Action g = Action::create(ActionType::Group);
        g.delayMs = 100;
        Action c1 = Action::create(ActionType::Command);
        c1.setStr("commands", QStringLiteral("ONE"));
        Action c2 = c1.duplicate();
        c2.setStr("commands", QStringLiteral("TWO"));
        c2.delayMs = 200;
        Action c3 = c1.duplicate();
        c3.setStr("commands", QStringLiteral("THREE"));
        c3.delayMs = 200;
        g.children << c1 << c2 << c3;
        QHash<QString, qint64> at;
        QElapsedTimer t;
        connect(m_a, &FakeEngine::requestReceived, this, [&](const QString &line) { at.insert(line.section(u' ', 1), t.elapsed()); });
        t.start();
        QVERIFY(run(g, Verb::Execute).ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N ONE"), QStringLiteral("N TWO"), QStringLiteral("N THREE")}));
        QVERIFY2(at.value(QStringLiteral("ONE")) >= 95, qPrintable(QString::number(at.value(QStringLiteral("ONE")))));
        QVERIFY(at.value(QStringLiteral("TWO")) >= at.value(QStringLiteral("ONE")) + 190);
        QVERIFY2(at.value(QStringLiteral("THREE")) >= 495, qPrintable(QString::number(at.value(QStringLiteral("THREE")))));
        QVERIFY(at.value(QStringLiteral("THREE")) < 1500);
        // Continue / Out have no delays; Continue only goes to children that support it.
        m_a->clearReceived();
        Action d = Action::create(ActionType::Director);
        d.delayMs = 5000;
        Action s = Action::create(ActionType::SceneLoader);
        s.setStr("scene", QStringLiteral("x/y"));
        s.setStr("layer", QStringLiteral("FRONT_LAYER"));
        g.children = {c1, d, s};
        t.restart();
        QVERIFY(run(g, Verb::Continue).ok);
        QVERIFY(t.elapsed() < 2000);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*STAGE CONTINUE"), QStringLiteral("N RENDERER*FRONT_LAYER*STAGE CONTINUE")}));
        // A group take puts the group on air (its scene loader's layer), Out takes it off.
        g.children = {s};
        QVERIFY(run(g, Verb::Execute).ok);
        QCOMPARE(m_exec->state(g.id).kind, StateKind::OnAir);
        QVERIFY(run(g, Verb::Out).ok);
        QCOMPARE(m_exec->state(g.id).kind, StateKind::Idle);
    }

    void groupChildError()
    {
        Action g = Action::create(ActionType::Group);
        Action ok = Action::create(ActionType::Command);
        ok.setStr("commands", QStringLiteral("GOOD"));
        Action bad = Action::create(ActionType::SceneLoader); // no scene
        g.children << bad << ok;
        const Result r = run(g, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QLatin1String("no scene")));
        QCOMPARE(sent(m_a), QStringList{QStringLiteral("N GOOD")}); // the others still run
        QCOMPARE(m_exec->state(g.id).kind, StateKind::Error);
    }

    // CT§3: commands of one action in sequence; actions fired quickly queue per engine.
    void queueing()
    {
        m_a->delayReplies(QStringLiteral("SLOW1"), 300);
        Action x = Action::create(ActionType::Command);
        x.setStr("commands", QStringLiteral("SLOW1\nX2\nX3"));
        Action y = Action::create(ActionType::Command);
        y.setStr("commands", QStringLiteral("Y1\nY2"));
        auto rx = std::make_shared<Result>(), ry = std::make_shared<Result>();
        m_exec->trigger(x, Verb::Execute, [rx](bool ok, const QString &) { rx->done = true; rx->ok = ok; });
        m_exec->trigger(y, Verb::Execute, [ry](bool ok, const QString &) { ry->done = true; ry->ok = ok; });
        QTRY_VERIFY_WITH_TIMEOUT(m_exec->state(x.id).kind == StateKind::Sending || rx->done, 1000);
        QCOMPARE(m_exec->state(y.id).kind, StateKind::Sending);
        QVERIFY(QTest::qWaitFor([&] { return rx->done && ry->done; }, 5000));
        QVERIFY(rx->ok && ry->ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N SLOW1"), QStringLiteral("N X2"), QStringLiteral("N X3"), QStringLiteral("N Y1"),
                                         QStringLiteral("N Y2")}));
        // Every request id is new.
        QSet<QString> ids;
        for (const QString &line : m_a->received())
            ids.insert(line.section(u' ', 0, 0));
        QCOMPARE(ids.size(), 5);
    }

    void broadcastsSkipped()
    {
        m_a->addReply(QStringLiteral("MAIN VERSION"), QStringLiteral("Version: 5.3.0.0"), {QStringLiteral("COMMAND X"), QStringLiteral("INFORMATION Y")});
        Action a = Action::create(ActionType::Command);
        a.setStr("commands", QStringLiteral("MAIN VERSION"));
        QSignalSpy logged(m_exec, &ControlExecutor::logged);
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(logged.size(), 1);
        QCOMPARE(logged.at(0).at(0).value<LogEntry>().reply, QStringLiteral("Version: 5.3.0.0"));
    }

    void twoEnginesInChannel()
    {
        m_pool->apply(setup(true, true));
        QVERIFY(waitConnected());
        Action a = Action::create(ActionType::SceneLoader);
        a.setStr("scene", QStringLiteral("f/s"));
        QVERIFY(run(a, Verb::Execute).ok);
        const QStringList expected{QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*f/s"), QStringLiteral("N RENDERER*MAIN_LAYER*STAGE START")};
        QCOMPARE(sent(m_a), expected);
        QCOMPARE(sent(m_b), expected);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::OnAir);
        // One engine fails: the action fails, naming it.
        m_b->setReply(QStringLiteral("RENDERER*MAIN_LAYER*STAGE START"), QStringLiteral("ERROR <RENDERER*MAIN_LAYER*STAGE START > :  at location <MAIN_LAYER>"));
        const Result r = run(a, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.startsWith(QLatin1String("B: ERROR")), qPrintable(r.error));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Error);
    }

    void previewAndChannels()
    {
        Action a = Action::create(ActionType::SceneLoader);
        a.setStr("scene", QStringLiteral("f/s"));
        QVERIFY(run(a, Verb::Preview).ok);
        QVERIFY(sent(m_a).isEmpty());
        QCOMPARE(sent(m_b).size(), 2);
        QCOMPARE(m_exec->state(a.id, QStringLiteral("PVW")).kind, StateKind::OnAir);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
        // A channel override.
        m_b->clearReceived();
        a.channel = QStringLiteral("Other");
        QVERIFY(run(a, Verb::Out).ok);
        QCOMPARE(sent(m_b), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT \"NULL\"")});
        a.channel = QStringLiteral("Missing");
        QVERIFY(!run(a, Verb::Execute).ok);
        // A group child's override; Preview sends every child to the Preview channel.
        Action g = Action::create(ActionType::Group);
        Action c1 = Action::create(ActionType::Command);
        c1.setStr("commands", QStringLiteral("TO_A"));
        Action c2 = c1.duplicate();
        c2.setStr("commands", QStringLiteral("TO_B"));
        c2.channel = QStringLiteral("Other");
        g.children << c1 << c2;
        m_a->clearReceived();
        m_b->clearReceived();
        QVERIFY(run(g, Verb::Execute).ok);
        QCOMPARE(sent(m_a), QStringList{QStringLiteral("N TO_A")});
        QCOMPARE(sent(m_b), QStringList{QStringLiteral("N TO_B")});
        m_b->clearReceived();
        QVERIFY(run(g, Verb::Preview).ok);
        QCOMPARE(sent(m_b), (QStringList{QStringLiteral("N TO_A"), QStringLiteral("N TO_B")}));
        // No Preview channel: Preview is refused.
        m_pool->apply(setup(false, false));
        QVERIFY(!run(a, Verb::Preview).ok);
    }

    void disabledAndUnreachable()
    {
        EngineSetup s = setup(false, false);
        s.engines[0].enabled = false;
        m_pool->apply(s);
        QCOMPARE(m_pool->connection(QStringLiteral("a"))->state(), EngineConnection::State::Disabled);
        Action a = Action::create(ActionType::Command);
        a.setStr("commands", QStringLiteral("MAIN VERSION"));
        Result r = run(a, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("no enabled renderer")), qPrintable(r.error));

        // An engine that is not there: unreachable, errors at once, connects when it appears.
        const quint16 port = freePort();
        s = setup(false, false);
        s.engines[0].port = port;
        m_pool->apply(s);
        EngineConnection *c = m_pool->connection(QStringLiteral("a"));
        QTRY_COMPARE_WITH_TIMEOUT(c->state(), EngineConnection::State::Unreachable, 3000);
        r = run(a, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("not connected")), qPrintable(r.error));
        FakeEngine late;
        late.setAnswerUnknownWithEmpty(true);
        QVERIFY(late.listen(port));
        QTRY_COMPARE_WITH_TIMEOUT(c->state(), EngineConnection::State::Connected, 3000);
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(late.receivedNormalized(), QStringList{QStringLiteral("N MAIN VERSION")});
        // The engine goes away mid-job: the job fails, the connection retries.
        late.holdReplies(QStringLiteral("HANG"));
        a.setStr("commands", QStringLiteral("HANG"));
        auto rr = std::make_shared<Result>();
        m_exec->trigger(a, Verb::Execute, [rr](bool ok, const QString &e) { rr->done = true; rr->ok = ok; rr->error = e; });
        QTRY_COMPARE_WITH_TIMEOUT(late.receivedNormalized().size(), 2, 2000);
        late.dropClients();
        QTRY_VERIFY_WITH_TIMEOUT(rr->done, 3000);
        QVERIFY(!rr->ok);
        QTRY_COMPARE_WITH_TIMEOUT(c->state(), EngineConnection::State::Connected, 3000);
    }

    void replyTimeout()
    {
        m_pool->setTimings(200, 300);
        m_a->holdReplies(QStringLiteral("NEVER"));
        Action a = Action::create(ActionType::Command);
        a.setStr("commands", QStringLiteral("NEVER\nAFTER"));
        const Result r = run(a, Verb::Execute);
        QVERIFY(r.done);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QLatin1String("no reply")));
        // The connection goes on with the next job.
        a.setStr("commands", QStringLiteral("NEXT"));
        QVERIFY(run(a, Verb::Execute).ok);
    }

    void executeDelay()
    {
        Action a = Action::create(ActionType::Command);
        a.setStr("commands", QStringLiteral("LATER"));
        a.delayMs = 300;
        QElapsedTimer t;
        t.start();
        auto r = std::make_shared<Result>();
        m_exec->trigger(a, Verb::Execute, [r](bool ok, const QString &) { r->done = true; r->ok = ok; });
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Sending);
        QVERIFY(QTest::qWaitFor([r] { return r->done; }, 3000));
        QVERIFY(t.elapsed() >= 290);
    }

    // A§2.1 / A§7 reply forms as the Director editor reads them.
    // C2 container actions (CT§4): `<C>` = RENDERER*<L>*TREE*$a$b.
    static Action onContainer(ActionType t, const QStringList &names, const QString &layer = QStringLiteral("MAIN_LAYER"))
    {
        Action a = Action::create(t);
        setContainerNames(a, names);
        a.setStr("layer", layer);
        return a;
    }

    void containerPaths()
    {
        QCOMPARE(parseContainerPath(QStringLiteral("$Group$Title")), (QStringList{QStringLiteral("Group"), QStringLiteral("Title")}));
        QCOMPARE(parseContainerPath(QStringLiteral("Group/Title")), (QStringList{QStringLiteral("Group"), QStringLiteral("Title")}));
        QCOMPARE(parseContainerPath(QStringLiteral(" $Group*$Title ")), (QStringList{QStringLiteral("Group"), QStringLiteral("Title")}));
        QCOMPARE(parseContainerPath(QStringLiteral("TREE*$A")), QStringList{QStringLiteral("A")});
        QVERIFY(parseContainerPath(QStringLiteral("  ")).isEmpty());
        QCOMPARE(containerPathText({QStringLiteral("a"), QStringLiteral("b")}), QStringLiteral("$a$b"));
        QCOMPARE(containerLocation(QStringLiteral("FRONT_LAYER"), {QStringLiteral("a"), QStringLiteral("b")}), QStringLiteral("RENDERER*FRONT_LAYER*TREE*$a$b"));
        // JSON: a list of names.
        Action a = onContainer(ActionType::Alpha, {QStringLiteral("G"), QStringLiteral("Logo")});
        QCOMPARE(containerNames(Action::fromJson(a.toJson())), (QStringList{QStringLiteral("G"), QStringLiteral("Logo")}));
        // No container / a name the path cannot address: nothing is sent.
        QString why;
        QVERIFY(commandsFor(onContainer(ActionType::Alpha, {}), Verb::Execute, &why).isEmpty());
        QCOMPARE(why, QStringLiteral("no container"));
        QVERIFY(commandsFor(onContainer(ActionType::Alpha, {QStringLiteral("a b")}), Verb::Execute, &why).isEmpty());
        QVERIFY(why.contains(QLatin1String("cannot be addressed")));
        QCOMPARE(imagePath(QStringLiteral("/f/img")), QStringLiteral("IMAGE*f/img"));
        QCOMPARE(imagePath(QStringLiteral("IMAGE*/f/img")), QStringLiteral("IMAGE*f/img"));
        QCOMPARE(imagePath(QStringLiteral("<AB-CD>")), QStringLiteral("<AB-CD>"));
        QVERIFY(imagePath(QString()).isEmpty());
        // Which verbs each type has (CT§4 table).
        const auto verbs = [](const Action &x) {
            QString out;
            for (Verb v : {Verb::Execute, Verb::Continue, Verb::Update, Verb::Out})
                out += supports(x, v) ? u'1' : u'0';
            return out;
        };
        QCOMPARE(verbs(Action::create(ActionType::Visibility)), QStringLiteral("1000"));
        Action dual = Action::create(ActionType::Visibility);
        dual.setStr("mode", QStringLiteral("dual"));
        QCOMPARE(verbs(dual), QStringLiteral("1100"));
        for (ActionType t : {ActionType::Transformation, ActionType::Text, ActionType::Image, ActionType::Alpha, ActionType::Omo})
            QCOMPARE(verbs(Action::create(t)), QStringLiteral("1010"));
        QCOMPARE(verbs(Action::create(ActionType::Camera)), QStringLiteral("1000"));
        QCOMPARE(verbs(Action::create(ActionType::Template)), QStringLiteral("1111"));
        // Every type round-trips by its word.
        for (ActionType t : actionTypes()) {
            QCOMPARE(typeFromWord(typeWord(t)), t);
            QCOMPARE(Action::fromJson(Action::create(t).toJson()).kind(), t);
        }
    }

    void visibilityVerbs()
    {
        const QString C = QStringLiteral("RENDERER*FRONT_LAYER*TREE*$Group$Logo");
        Action a = onContainer(ActionType::Visibility, {QStringLiteral("Group"), QStringLiteral("Logo")}, QStringLiteral("FRONT_LAYER"));
        QVERIFY(run(a, Verb::Execute).ok);
        a.setStr("mode", QStringLiteral("off"));
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N ") + C + QStringLiteral("*ACTIVE SET 1"), QStringLiteral("N ") + C + QStringLiteral("*ACTIVE SET 0")}));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle); // no layer owned
        QVERIFY(!run(a, Verb::Continue).ok);
        QVERIFY(!run(a, Verb::Out).ok);
        // TOGGLE reads ACTIVE first and sets the other state.
        a.setStr("mode", QStringLiteral("toggle"));
        m_a->clearReceived();
        m_a->setReply(C + QStringLiteral("*ACTIVE GET"), QStringLiteral("1"));
        QVERIFY(run(a, Verb::Execute).ok);
        m_a->setReply(C + QStringLiteral("*ACTIVE GET"), QStringLiteral("0"));
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N ") + C + QStringLiteral("*ACTIVE GET"), QStringLiteral("N ") + C + QStringLiteral("*ACTIVE SET 0"),
                                         QStringLiteral("N ") + C + QStringLiteral("*ACTIVE GET"), QStringLiteral("N ") + C + QStringLiteral("*ACTIVE SET 1")}));
        // An unreadable state fails without a SET; an ERROR (no such container) too.
        m_a->clearReceived();
        m_a->setReply(C + QStringLiteral("*ACTIVE GET"), QStringLiteral("maybe"));
        Result r = run(a, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("maybe")), qPrintable(r.error));
        m_a->setReply(C + QStringLiteral("*ACTIVE GET"), QStringLiteral("ERROR <%1*ACTIVE GET > : invalid location").arg(C));
        r = run(a, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QLatin1String("invalid location")));
        QCOMPARE(sent(m_a).size(), 2);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Error);
        // DUAL: Execute = on, Continue = off.
        a.setStr("mode", QStringLiteral("dual"));
        m_a->clearReceived();
        QVERIFY(run(a, Verb::Execute).ok);
        QVERIFY(run(a, Verb::Continue).ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N ") + C + QStringLiteral("*ACTIVE SET 1"), QStringLiteral("N ") + C + QStringLiteral("*ACTIVE SET 0")}));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
    }

    // The toggle's GET and SET are one job: another action fired meanwhile waits.
    void toggleNotInterleaved()
    {
        const QString C = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$T");
        Action t = onContainer(ActionType::Visibility, {QStringLiteral("T")});
        t.setStr("mode", QStringLiteral("toggle"));
        m_a->setReply(C + QStringLiteral("*ACTIVE GET"), QStringLiteral("0"));
        m_a->delayReplies(C + QStringLiteral("*ACTIVE GET"), 150);
        Action cmd = Action::create(ActionType::Command);
        cmd.setStr("commands", QStringLiteral("MAIN VERSION"));
        auto r1 = std::make_shared<Result>(), r2 = std::make_shared<Result>();
        m_exec->trigger(t, Verb::Execute, [r1](bool ok, const QString &) { r1->done = true; r1->ok = ok; });
        m_exec->trigger(cmd, Verb::Execute, [r2](bool ok, const QString &) { r2->done = true; r2->ok = ok; });
        QVERIFY(QTest::qWaitFor([&] { return r1->done && r2->done; }, 5000));
        QVERIFY(r1->ok && r2->ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N ") + C + QStringLiteral("*ACTIVE GET"), QStringLiteral("N ") + C + QStringLiteral("*ACTIVE SET 1"),
                                         QStringLiteral("N MAIN VERSION")}));
    }

    void transformationVerbs()
    {
        const QString C = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Box");
        Action a = onContainer(ActionType::Transformation, {QStringLiteral("Box")});
        a.data.insert(QStringLiteral("position"), QJsonArray{1, -2.5, 3});
        a.data.insert(QStringLiteral("rotation"), QJsonArray{0, 90, 0});
        a.data.insert(QStringLiteral("scaling"), QJsonArray{2, 2, 1});
        QVERIFY(run(a, Verb::Execute).ok); // position only (the default)
        a.setFlag("useRotation", true);
        a.setFlag("useScaling", true);
        QVERIFY(run(a, Verb::Update).ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N ") + C + QStringLiteral("*TRANSFORMATION*POSITION SET 1 -2.5 3"),
                                         QStringLiteral("N ") + C + QStringLiteral("*TRANSFORMATION*POSITION SET 1 -2.5 3"),
                                         QStringLiteral("N ") + C + QStringLiteral("*TRANSFORMATION*ROTATION SET 0 90 0"),
                                         QStringLiteral("N ") + C + QStringLiteral("*TRANSFORMATION*SCALING SET 2 2 1")}));
        a.setFlag("usePosition", false);
        a.setFlag("useRotation", false);
        a.setFlag("useScaling", false);
        m_a->clearReceived();
        QVERIFY(!run(a, Verb::Execute).ok);
        QVERIFY(sent(m_a).isEmpty());
        QVERIFY(!run(a, Verb::Continue).ok);
    }

    void textVerbs()
    {
        const QString C = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Lower$Name");
        Action a = onContainer(ActionType::Text, {QStringLiteral("Lower"), QStringLiteral("Name")});
        a.setStr("text", QStringLiteral("Zażółć \"x\" {y}"));
        // V4 text (FusionText): GEOM*UTF8_TEXT, verbatim.
        m_a->setReply(C + QStringLiteral("*GEOM*OBJECT_TYPE GET"), QStringLiteral("FusionText"));
        QVERIFY(run(a, Verb::Execute).ok);
        // Classic text: GEOM*TEXT.
        m_a->setReply(C + QStringLiteral("*GEOM*OBJECT_TYPE GET"), QStringLiteral("GEOM_TEXT"));
        a.setStr("text", QStringLiteral("two\nlines"));
        QVERIFY(run(a, Verb::Update).ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N ") + C + QStringLiteral("*GEOM*OBJECT_TYPE GET"),
                                         QStringLiteral("N ") + C + QStringLiteral("*GEOM*UTF8_TEXT SET Zażółć \"x\" {y}"),
                                         QStringLiteral("N ") + C + QStringLiteral("*GEOM*OBJECT_TYPE GET"),
                                         QStringLiteral("N ") + C + QStringLiteral("*GEOM*TEXT SET two\nlines")}));
        // Empty text: a bare SET (clears).
        m_a->clearReceived();
        a.setStr("text", QString());
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(sent(m_a).last(), QStringLiteral("N ") + C + QStringLiteral("*GEOM*TEXT SET"));
        // No geometry: nothing is set; the renderer's ERROR on the SET is the error.
        m_a->clearReceived();
        m_a->setReply(C + QStringLiteral("*GEOM*OBJECT_TYPE GET"), QString());
        Result r = run(a, Verb::Execute);
        QVERIFY(!r.ok);
        QCOMPARE(sent(m_a).size(), 1);
        m_a->setReply(C + QStringLiteral("*GEOM*OBJECT_TYPE GET"), QStringLiteral("FusionText"));
        a.setStr("text", QStringLiteral("x"));
        m_a->setReply(C + QStringLiteral("*GEOM*UTF8_TEXT SET x"), QStringLiteral("ERROR <%1*GEOM*UTF8_TEXT SET x > : invalid command SET").arg(C));
        r = run(a, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QLatin1String("invalid command SET")));
    }

    void imageAlphaOmoCamera()
    {
        Action img = onContainer(ActionType::Image, {QStringLiteral("Pic")});
        img.setStr("image", QStringLiteral("/show/flags/pl"));
        Action alpha = onContainer(ActionType::Alpha, {QStringLiteral("Logo")});
        alpha.setNumber("alpha", 40.5);
        Action omo = onContainer(ActionType::Omo, {QStringLiteral("Switch")});
        omo.setNumber("value", 3);
        Action cam = Action::create(ActionType::Camera);
        cam.setStr("layer", QStringLiteral("BACK_LAYER"));
        cam.setNumber("camera", 4);
        QVERIFY(run(img, Verb::Execute).ok);
        QVERIFY(run(img, Verb::Update).ok);
        QVERIFY(run(alpha, Verb::Execute).ok);
        QVERIFY(run(omo, Verb::Update).ok);
        QVERIFY(run(cam, Verb::Execute).ok);
        QCOMPARE(sent(m_a), (QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$Pic*TEXTURE*IMAGE SET IMAGE*show/flags/pl"),
                                         QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$Pic*TEXTURE*IMAGE SET IMAGE*show/flags/pl"),
                                         QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$Logo*ALPHA*ALPHA SET 40.5"),
                                         QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$Switch*FUNCTION*Omo*vis_con SET 3"),
                                         QStringLiteral("N RENDERER*BACK_LAYER*CURRENT_CAMERA SET 4")}));
        for (const Action &x : {img, alpha, omo, cam}) {
            QCOMPARE(m_exec->state(x.id).kind, StateKind::Idle);
            QVERIFY(!run(x, Verb::Out).ok);
            QVERIFY(!run(x, Verb::Continue).ok);
        }
        QVERIFY(!run(cam, Verb::Update).ok);
        // No alpha function on the container: the renderer's error is shown, nothing added.
        m_a->clearReceived();
        m_a->setReply(QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Logo*ALPHA*ALPHA SET 40.5"),
                      QStringLiteral("ERROR <RENDERER*MAIN_LAYER*TREE*$Logo*ALPHA*ALPHA SET 40.5 > :  at location <ALPHA>"));
        Result r = run(alpha, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("at location <ALPHA>")), qPrintable(r.error));
        QCOMPARE(sent(m_a).size(), 1);
        QCOMPARE(m_exec->state(alpha.id).kind, StateKind::Error);
        // An image without a path, a camera out of range: nothing is sent.
        img.setStr("image", QString());
        cam.setNumber("camera", 17);
        m_a->clearReceived();
        QVERIFY(!run(img, Verb::Execute).ok);
        QVERIFY(!run(cam, Verb::Execute).ok);
        QVERIFY(sent(m_a).isEmpty());
        // Preview sends the same to the Preview channel; a group's Update reaches its children.
        cam.setNumber("camera", 2);
        QVERIFY(run(cam, Verb::Preview).ok);
        QCOMPARE(sent(m_b), QStringList{QStringLiteral("N RENDERER*BACK_LAYER*CURRENT_CAMERA SET 2")});
        Action g = Action::create(ActionType::Group);
        g.children << omo << cam;
        QVERIFY(supports(g, Verb::Update));
        QVERIFY(run(g, Verb::Update).ok);
        QCOMPARE(sent(m_a), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$Switch*FUNCTION*Omo*vis_con SET 3")});
    }

    // Two engines in the channel: the toggle reads each engine's own state.
    void toggleTwoEngines()
    {
        m_pool->apply(setup(true, false));
        QVERIFY(waitConnected());
        const QString C = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$T");
        m_a->setReply(C + QStringLiteral("*ACTIVE GET"), QStringLiteral("1"));
        m_b->setReply(C + QStringLiteral("*ACTIVE GET"), QStringLiteral("0"));
        Action t = onContainer(ActionType::Visibility, {QStringLiteral("T")});
        t.setStr("mode", QStringLiteral("toggle"));
        QVERIFY(run(t, Verb::Execute).ok);
        QCOMPARE(sent(m_a).last(), QStringLiteral("N ") + C + QStringLiteral("*ACTIVE SET 0"));
        QCOMPARE(sent(m_b).last(), QStringLiteral("N ") + C + QStringLiteral("*ACTIVE SET 1"));
    }

    // Pick… (CT§6): the tree of a scene loaded into memory, or of the scene on the layer.
    void treeRead()
    {
        m_b->setReply(QStringLiteral("SCENE LOAD SCENE*show/lower"), QStringLiteral("#5"));
        m_b->setReply(QStringLiteral("#5*TREE GET_EX 1 1 0 1"), QStringLiteral(" {1 6 Group 1 0 {1 0 #6*TRANSFORMATION}} {1/1 7 Title -1 0 {1 0 #7*TRANSFORMATION GEOM*#8}}"));
        m_b->setReply(QStringLiteral("RENDERER*FRONT_LAYER*TREE GET_EX 1 1 0 1"), QStringLiteral("ERROR <RENDERER*FRONT_LAYER*TREE GET_EX 1 1 0 1 > :  at location <FRONT_LAYER>"));
        auto read = [this](const QString &scene, const QString &layer) {
            auto out = std::make_shared<SceneTree>();
            auto done = std::make_shared<bool>(false);
            readTree(m_pool, scene, layer, this, [out, done](const SceneTree &t) {
                *out = t;
                *done = true;
            });
            (void)QTest::qWaitFor([done] { return *done; }, 5000);
            return *out;
        };
        SceneTree t = read(QStringLiteral("show/lower"), QStringLiteral("MAIN_LAYER"));
        QVERIFY2(t.ok, qPrintable(t.error));
        QCOMPARE(t.engine, QStringLiteral("B")); // the Preview engine
        QCOMPARE(t.nodes.size(), 2);
        QCOMPARE(t.nodes[1].names, (QStringList{QStringLiteral("Group"), QStringLiteral("Title")}));
        QCOMPARE(sent(m_b), (QStringList{QStringLiteral("N SCENE LOAD SCENE*show/lower"), QStringLiteral("N #5*TREE GET_EX 1 1 0 1")}));
        QVERIFY(m_a->received().isEmpty());
        t = read(QString(), QStringLiteral("FRONT_LAYER"));
        QVERIFY(!t.ok);
        QVERIFY(t.error.contains(QLatin1String("at location")));
        QCOMPARE(t.source, QStringLiteral("RENDERER*FRONT_LAYER"));
    }

    void sceneQueryParsing()
    {
        const QList<DirectorInfo> d = parseAllDirectors(QStringLiteral("{#33052 0 Default} {#33054 1 Alpha} {#33157 1/0 Alpha$Sub} "));
        QCOMPARE(d.size(), 3);
        QCOMPARE(d[0].handle, QStringLiteral("#33052"));
        QCOMPARE(d[0].name, QStringLiteral("Default"));
        QCOMPARE(d[1].path, QStringLiteral("1"));
        QCOMPARE(d[2].name, QStringLiteral("$Alpha$Sub"));
        QCOMPARE(d[2].depth, 1);
        QVERIFY(parseAllDirectors(QStringLiteral("")).isEmpty());
        QCOMPARE(parseEventCount(QStringLiteral("{33764 1.00000000000000 0 33765 2.00000000000000 1 }")), 2);
        QCOMPARE(parseEventCount(QStringLiteral("{} ")), 0);
        QString name, type;
        QVERIFY(parseEventKey(QStringLiteral("KEYFRAME CKeyframeEvent {pause2} 4.40000009536743  PAUSE   NORMAL   0.5"), &name, &type));
        QCOMPARE(name, QStringLiteral("pause2"));
        QCOMPARE(type, QStringLiteral("PAUSE"));
        QVERIFY(!parseEventKey(QStringLiteral("ERROR"), &name, &type));
    }

    // The engine asked: Preview's first connected engine, else Program's; the reads.
    void sceneQueryEngine()
    {
        QCOMPARE(queryEngine(m_pool)->def().id, QStringLiteral("b")); // PVW = b
        m_pool->apply(setup(false, false));
        QVERIFY(waitConnected());
        QCOMPARE(queryEngine(m_pool)->def().id, QStringLiteral("a"));
        m_pool->apply(setup(false, true));
        QVERIFY(waitConnected());
        m_b->setReply(QStringLiteral("SCENE LOAD SCENE*show/lower"), QStringLiteral("#77"));
        m_b->setReply(QStringLiteral("#77*STAGE GET_ALL_DIRECTORS"), QStringLiteral("{#10 0 Default} {#11 1 Alpha} {#12 1/0 Alpha$Sub} "));
        m_b->setReply(QStringLiteral("#11*EVENT GET"), QStringLiteral("{5 0.50000000000000 0 6 1.00000000000000 1 7 2.00000000000000 3 }"));
        m_b->setReply(QStringLiteral("#11*EVENT_CHANNEL*KEYN*0*DATA GET"), QStringLiteral("KEYFRAME CKeyframeEvent {s1} 0.5  STOP   NORMAL   0"));
        m_b->setReply(QStringLiteral("#11*EVENT_CHANNEL*KEYN*1*DATA GET"), QStringLiteral("KEYFRAME CKeyframeEvent {t1} 1  TAG   NORMAL   0"));
        m_b->setReply(QStringLiteral("#11*EVENT_CHANNEL*KEYN*2*DATA GET"), QStringLiteral("KEYFRAME CKeyframeEvent {p1} 2  PAUSE   NORMAL   0.5"));
        auto read = [this](const QString &scene, const QString &layer) {
            auto out = std::make_shared<DirectorList>();
            auto done = std::make_shared<bool>(false);
            readDirectors(m_pool, scene, layer, this, [out, done](const DirectorList &l) {
                *out = l;
                *done = true;
            });
            (void)QTest::qWaitFor([done] { return *done; }, 5000);
            return *out;
        };
        DirectorList l = read(QStringLiteral("/show/lower"), QStringLiteral("FRONT_LAYER"));
        QVERIFY2(l.ok, qPrintable(l.error));
        QCOMPARE(l.engine, QStringLiteral("B"));
        QCOMPARE(l.directors.size(), 3);
        QCOMPARE(l.directors[1].stops, QStringList{QStringLiteral("s1")});
        QCOMPARE(l.directors[1].tags, QStringList{QStringLiteral("t1")});
        QVERIFY(m_a->received().isEmpty());
        const QStringList sentB = sent(m_b);
        QCOMPARE(sentB.mid(0, 2), (QStringList{QStringLiteral("N SCENE LOAD SCENE*show/lower"), QStringLiteral("N #77*STAGE GET_ALL_DIRECTORS")}));
        QVERIFY(sentB.contains(QStringLiteral("N #12*EVENT GET")));
        for (const QString &c : sentB)
            QVERIFY2(!c.contains(QLatin1String("SET_OBJECT")), qPrintable(c)); // never on a layer
        // No scene: the stage of the layer's scene.
        m_b->clearReceived();
        m_b->setReply(QStringLiteral("RENDERER*FRONT_LAYER*STAGE GET_ALL_DIRECTORS"), QStringLiteral("ERROR RENDERER*FRONT_LAYER*STAGE GET_ALL_DIRECTORS :  at location <FRONT_LAYER>"));
        l = read(QString(), QStringLiteral("FRONT_LAYER"));
        QVERIFY(!l.ok);
        QVERIFY2(l.error.contains(QLatin1String("at location")), qPrintable(l.error));
        QCOMPARE(sent(m_b), QStringList{QStringLiteral("N RENDERER*FRONT_LAYER*STAGE GET_ALL_DIRECTORS")});
        // Nothing connected.
        EngineSetup none = setup(false, true);
        for (EngineDef &e : none.engines)
            e.enabled = false;
        m_pool->apply(none);
        QString why;
        QVERIFY(!queryEngine(m_pool, &why));
        QVERIFY(why.contains(QLatin1String("connected")));
        l = read(QStringLiteral("show/lower"), QString());
        QVERIFY(!l.ok);
    }
};

QTEST_GUILESS_MAIN(TstControlExec)
#include "tst_control_exec.moc"
