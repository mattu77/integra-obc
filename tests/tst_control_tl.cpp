// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// OBC Control's Transition Logic templates against fake renderers (specs/control/README.md
// CT§12.3 tst_control_tl): the sequences of take / continue / update / out (only Viz Engine
// commands), the master loaded once per renderer and reset, the field SETs on the loaded copy
// (never ControlObject*in), the per-renderer layer states (two renderers with their own state, the
// Preview channel with its own), the refusal of a pair of states that are no neighbours before
// anything is sent, a missing `other` object, Initialize Transition Logic, Scene Out forgetting
// the master, Filter Continues (`cancel_continues`: no Continue sent while the layer holds such an
// object, also inside a group); the pure helpers (adjacency, master path, problems, JSON round trip).
#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "FakeEngine.h"
#include "TemplateFields.h"
#include "TlTemplate.h"

#include <QJsonObject>
#include <QTest>

using namespace obc::control;

namespace {
struct Result {
    bool done = false;
    bool ok = false;
    QString error;
};

const QString kTree = QStringLiteral("RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1");
// The master: the Toggle layers `bug` (handle 100) and `lower` (200) with current / other below.
const QString kMasterTree = QStringLiteral(
    " {1 100 bug 1 0 {1 0 #100*TRANSFORMATION #100*FUNCTION*Toggle}} {1/1 101 holder 1 0 {1 0 #101*TRANSFORMATION}}"
    " {1/1/1 102 current 1 0 {1 0 #102*TRANSFORMATION}} {1/1/2 103 other 1 0 {1 0 #103*TRANSFORMATION}}"
    " {2 200 lower 1 0 {1 0 #200*TRANSFORMATION #200*FUNCTION*Toggle}} {2/1 201 holder 1 0 {1 0 #201*TRANSFORMATION}}"
    " {2/1/1 202 current 1 0 {1 0 #202*TRANSFORMATION}} {2/1/2 203 other 1 0 {1 0 #203*TRANSFORMATION}}");
const QString kCopyTree = QStringLiteral(" {1 300 object 1} {1/1 301 txt 1}");

const QString T = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$lower*FUNCTION*Toggle");
const QString D = QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$lower");

QList<tl::Event> lowerEvents()
{
    return {{QStringLiteral("O"), QStringLiteral("STOP"), 0}, {QStringLiteral("A"), QStringLiteral("STOP"), 1}, {QStringLiteral("B"), QStringLiteral("STOP"), 2}};
}

// A TL template for `lower` in `state` with the field `name` (target object/txt).
Action tlTemplate(const QString &scene, const QString &state, const QString &value = QStringLiteral("Anna"))
{
    Action a = Action::create(ActionType::Template, scene);
    a.setStr("scene", QStringLiteral("show/") + scene);
    TemplateField f;
    f.id = QStringLiteral("name");
    f.type = QStringLiteral("text");
    f.description = QStringLiteral("Name");
    f.target = {QStringLiteral("object"), QStringLiteral("txt")};
    f.property = QStringLiteral("GEOM*UTF8_TEXT");
    setTemplateFields(a, {f});
    if (!value.isNull())
        setTemplateValue(a, QStringLiteral("name"), value);
    tl::Info i;
    i.on = true;
    i.layer = QStringLiteral("lower");
    i.state = state;
    i.background = QStringLiteral("master");
    i.master = QStringLiteral("show/master");
    i.layers = {QStringLiteral("bug"), QStringLiteral("lower")};
    i.events = lowerEvents();
    tl::setInfo(a, i);
    return a;
}
} // namespace

class TstControlTl : public QObject
{
    Q_OBJECT

    FakeEngine *m_a = nullptr;
    FakeEngine *m_b = nullptr;
    FakeEngine *m_v = nullptr;
    EnginePool *m_pool = nullptr;
    ControlExecutor *m_exec = nullptr;

    Result run(const Action &a, Verb v)
    {
        auto r = std::make_shared<Result>();
        const auto fn = [r](bool ok, const QString &error) {
            r->done = true;
            r->ok = ok;
            r->error = error;
        };
        m_exec->trigger(a, v, fn);
        (void)QTest::qWaitFor([r] { return r->done; }, 5000);
        return *r;
    }

    static QStringList sent(FakeEngine *e)
    {
        QStringList out;
        for (const QString &l : e->receivedNormalized())
            out << l.mid(2); // drop "N "
        return out;
    }

    static QStringList masterLoad()
    {
        return {QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/master"),
                kTree,
                QStringLiteral("#100*FUNCTION*Toggle*reset INVOKE"),
                QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$bug SHOW $O"),
                QStringLiteral("#200*FUNCTION*Toggle*reset INVOKE"),
                D + QStringLiteral(" SHOW $O")};
    }

private slots:
    void init()
    {
        m_a = new FakeEngine(this);
        m_b = new FakeEngine(this);
        m_v = new FakeEngine(this);
        for (FakeEngine *e : {m_a, m_b, m_v}) {
            QVERIFY(e->listen());
            e->setAnswerUnknownWithEmpty(true);
            e->setReply(kTree, kMasterTree);
            e->setReply(QStringLiteral("#203*SUBSCENE*TREE GET"), kCopyTree);
            e->setReply(QStringLiteral("#202*SUBSCENE*TREE GET"), kCopyTree);
        }
        m_pool = new EnginePool(this);
        m_pool->setTimings(200, 3000);
        m_exec = new ControlExecutor(m_pool, this);
        EngineSetup s;
        s.engines << EngineDef{QStringLiteral("a"), QStringLiteral("A"), QStringLiteral("127.0.0.1"), m_a->port(), true}
                  << EngineDef{QStringLiteral("b"), QStringLiteral("B"), QStringLiteral("127.0.0.1"), m_b->port(), true}
                  << EngineDef{QStringLiteral("v"), QStringLiteral("V"), QStringLiteral("127.0.0.1"), m_v->port(), true};
        s.channels << ChannelDef{QStringLiteral("PGM"), ChannelRole::Program, {QStringLiteral("a"), QStringLiteral("b")}}
                   << ChannelDef{QStringLiteral("PVW"), ChannelRole::Preview, {QStringLiteral("v")}};
        m_pool->apply(s);
        QVERIFY(QTest::qWaitFor([this] {
            for (EngineConnection *c : m_pool->connections())
                if (c->state() != EngineConnection::State::Connected)
                    return false;
            return true;
        }, 5000));
    }

    void cleanup()
    {
        delete m_exec;
        delete m_pool;
        delete m_a;
        delete m_b;
        delete m_v;
    }

    void helpers()
    {
        const QList<tl::Event> ev = lowerEvents();
        QVERIFY(tl::canAnimate(ev, QStringLiteral("O"), QStringLiteral("A")));
        QVERIFY(tl::canAnimate(ev, QStringLiteral("B"), QStringLiteral("A")));
        QVERIFY(!tl::canAnimate(ev, QStringLiteral("O"), QStringLiteral("B")));
        // A tag separates two stops.
        QList<tl::Event> tagged = ev;
        tagged.insert(2, {QStringLiteral("t"), QStringLiteral("TAG"), 1.5});
        QVERIFY(!tl::canAnimate(tagged, QStringLiteral("A"), QStringLiteral("B")));
        QCOMPARE(tl::masterPath(QStringLiteral("show/lower"), {}), QStringLiteral("show/default"));
        QCOMPARE(tl::masterPath(QStringLiteral("show/sub/lower"), QStringLiteral("bg")), QStringLiteral("show/sub/bg"));
        QString err;
        QVERIFY(tl::masterPath(QStringLiteral("lower"), {}, &err).isEmpty());
        QVERIFY(!err.isEmpty());
        QCOMPARE(tl::objectLocation(QStringLiteral("show/lower")), QStringLiteral("SCENE*/show/lower"));

        Action a = tlTemplate(QStringLiteral("lower"), QStringLiteral("A"));
        QVERIFY(tl::isTlTemplate(a));
        QCOMPARE(tl::problems(tl::info(a)), QStringList());
        QCOMPARE(tl::summary(tl::info(a)), QStringLiteral("TL · lower · A"));
        tl::Info bad = tl::info(a);
        bad.state = QStringLiteral("Z");
        QVERIFY(!tl::problems(bad).isEmpty());
        bad = tl::info(a);
        bad.layer = QStringLiteral("nope");
        QVERIFY(!tl::problems(bad).isEmpty());
        // JSON round trip keeps unknown keys.
        QJsonObject o = tl::info(a).toJson();
        o.insert(QStringLiteral("future"), 7);
        const tl::Info back = tl::Info::fromJson(o);
        QCOMPARE(back.toJson(), o);
        QCOMPARE(back.events, lowerEvents());
        // Not runnable as a plain command list; verbs.
        QVERIFY(supports(a, Verb::Execute) && supports(a, Verb::Continue) && supports(a, Verb::Update) && supports(a, Verb::Out));
        tl::clearInfo(a);
        QVERIFY(!tl::isTlTemplate(a));

        // The field SETs on a copy, a missing container.
        Action f = tlTemplate(QStringLiteral("lower"), QStringLiteral("A"), QStringLiteral("Bob"));
        QCOMPARE(tl::fieldSets(f, kCopyTree, &err), QStringList{QStringLiteral("#301*GEOM*UTF8_TEXT SET Bob")});
        err.clear();
        QVERIFY(tl::fieldSets(f, QStringLiteral(" {1 300 object 1}"), &err).isEmpty());
        QVERIFY2(err.contains(QLatin1String("txt")), qPrintable(err));
        QCOMPARE(tl::sideHandle(kMasterTree, QStringLiteral("lower"), QStringLiteral("other")), QStringLiteral("#203"));
        QCOMPARE(tl::sideHandle(kMasterTree, QStringLiteral("bug"), QStringLiteral("current")), QStringLiteral("#102"));
    }

    void takeSequence()
    {
        const Action a = tlTemplate(QStringLiteral("name_a"), QStringLiteral("A"));
        Result r = run(a, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        const QStringList take{T + QStringLiteral("*object SET SCENE*/show/name_a"), kTree, QStringLiteral("#203*SUBSCENE*TREE GET"),
                               QStringLiteral("#301*GEOM*UTF8_TEXT SET Anna"), D + QStringLiteral(" GOTO_TRIO $O $A")};
        QCOMPARE(sent(m_a), masterLoad() + take);
        QCOMPARE(sent(m_b), masterLoad() + take); // both renderers of the channel
        QVERIFY(sent(m_v).isEmpty());
        for (const QString &c : sent(m_a))
            QVERIFY2(!c.contains(QLatin1String("ControlObject")), qPrintable(c));
        QCOMPARE(m_exec->tlMaster(QStringLiteral("a")), QStringLiteral("SCENE*show/master"));
        QCOMPARE(m_exec->tlState(QStringLiteral("a"), QStringLiteral("lower")), QStringLiteral("A"));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::OnAir);
        QCOMPARE(m_exec->tlLayersOnAir(QStringLiteral("PGM")).size(), 1);

        // The next take: the master stays, A → B.
        m_a->clearReceived();
        const Action b = tlTemplate(QStringLiteral("name_b"), QStringLiteral("B"), QStringLiteral("Bob"));
        r = run(b, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(sent(m_a), (QStringList{T + QStringLiteral("*object SET SCENE*/show/name_b"), kTree, QStringLiteral("#203*SUBSCENE*TREE GET"),
                                         QStringLiteral("#301*GEOM*UTF8_TEXT SET Bob"), D + QStringLiteral(" GOTO_TRIO $A $B")}));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle); // the layer has a new owner
        QCOMPARE(m_exec->state(b.id).kind, StateKind::OnAir);

        // The same state again: SHOW + switch.
        m_a->clearReceived();
        r = run(b, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(sent(m_a).mid(sent(m_a).size() - 2), (QStringList{D + QStringLiteral(" SHOW $B"), T + QStringLiteral("*switch INVOKE")}));

        // Continue, Update (on `current`), Out.
        m_a->clearReceived();
        QVERIFY(run(b, Verb::Continue).ok);
        QCOMPARE(sent(m_a), QStringList{T + QStringLiteral("*continue INVOKE")});
        m_a->clearReceived();
        Action b2 = b;
        setTemplateValue(b2, QStringLiteral("name"), QStringLiteral("Live"));
        QVERIFY(run(b2, Verb::Update).ok);
        QCOMPARE(sent(m_a), (QStringList{kTree, QStringLiteral("#202*SUBSCENE*TREE GET"), QStringLiteral("#301*GEOM*UTF8_TEXT SET Live")}));
        m_a->clearReceived();
        QVERIFY(run(b, Verb::Out).ok);
        QCOMPARE(sent(m_a), (QStringList{T + QStringLiteral("*object SET "), D + QStringLiteral(" GOTO_TRIO $B $O")}));
        QCOMPARE(m_exec->tlState(QStringLiteral("a"), QStringLiteral("lower")), QStringLiteral("O"));
        QCOMPARE(m_exec->state(b.id).kind, StateKind::Idle);
        QCOMPARE(m_exec->tlLayersOnAir(QStringLiteral("PGM")).size(), 0);
    }

    void filterContinues()
    {
        // TL§1.7 / CT§12.2: the object scene's ControlObject has cancel_continues = 1.
        Action f = tlTemplate(QStringLiteral("name_f"), QStringLiteral("A"));
        tl::Info i = tl::info(f);
        i.cancelContinues = true;
        tl::setInfo(f, i);
        QVERIFY(run(f, Verb::Execute).ok);
        QVERIFY(m_exec->tlContinuesFiltered(QStringLiteral("PGM"), QStringLiteral("lower")));
        QVERIFY(!m_exec->tlContinueRefusal(f, QStringLiteral("PGM")).isEmpty());
        QVERIFY(m_exec->tlContinueRefusal(f, QStringLiteral("PVW")).isEmpty()); // per channel
        // Another template of the layer: its Continue would continue the filtered object.
        const Action b = tlTemplate(QStringLiteral("name_b"), QStringLiteral("B"));
        m_a->clearReceived();
        Result r = run(b, Verb::Continue);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("Filter Continues")), qPrintable(r.error));
        QVERIFY(sent(m_a).isEmpty());
        QCOMPARE(m_exec->state(f.id).kind, StateKind::OnAir); // nothing changed
        QVERIFY(m_exec->state(b.id).error.isEmpty());         // refused before the state
        // Inside a group: the member is refused, nothing sent.
        Action g = Action::create(ActionType::Group, QStringLiteral("G"));
        Action member = f;
        member.id = QStringLiteral("member");
        g.children << member;
        r = run(g, Verb::Continue);
        QVERIFY(sent(m_a).isEmpty());
        // A take of an unfiltered object: continues go out again.
        QVERIFY(run(b, Verb::Execute).ok);
        QVERIFY(!m_exec->tlContinuesFiltered(QStringLiteral("PGM"), QStringLiteral("lower")));
        m_a->clearReceived();
        QVERIFY(run(f, Verb::Continue).ok);
        QCOMPARE(sent(m_a), QStringList{T + QStringLiteral("*continue INVOKE")});
        // Initialize forgets the filter with the owners.
        QVERIFY(run(f, Verb::Execute).ok);
        Action init = Action::create(ActionType::TlInit, QStringLiteral("Init"));
        init.setStr("scene", QStringLiteral("show/master"));
        QVERIFY(run(init, Verb::Execute).ok);
        QVERIFY(!m_exec->tlContinuesFiltered(QStringLiteral("PGM"), QStringLiteral("lower")));
    }

    void refusals()
    {
        // O → B is no neighbour pair: refused before anything is sent.
        const Action b = tlTemplate(QStringLiteral("name_b"), QStringLiteral("B"));
        Result r = run(b, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("neighbours")), qPrintable(r.error));
        QVERIFY(sent(m_a).isEmpty());
        // Out / Continue before the master is on air.
        r = run(b, Verb::Out);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("not on air")), qPrintable(r.error));
        // An unknown layer.
        Action x = tlTemplate(QStringLiteral("x"), QStringLiteral("A"));
        tl::Info i = tl::info(x);
        i.layer = QStringLiteral("nope");
        tl::setInfo(x, i);
        r = run(x, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY(sent(m_a).isEmpty());
        // A master without `other` below the layer: the take stops (and the master is forgotten).
        m_a->setReply(kTree, QStringLiteral(" {1 200 lower 1 0 {1 0 #200*FUNCTION*Toggle}}"));
        r = run(tlTemplate(QStringLiteral("name_a"), QStringLiteral("A")), Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("other")), qPrintable(r.error));
        QCOMPARE(m_exec->tlMaster(QStringLiteral("a")), QString());
    }

    void statesPerRenderer()
    {
        // Program at A; Preview gets its own take from O.
        const Action a = tlTemplate(QStringLiteral("name_a"), QStringLiteral("A"));
        QVERIFY(run(a, Verb::Execute).ok);
        QVERIFY(run(a, Verb::Preview).ok);
        QVERIFY(sent(m_v).contains(D + QStringLiteral(" GOTO_TRIO $O $A")));
        QCOMPARE(m_exec->tlState(QStringLiteral("v"), QStringLiteral("lower")), QStringLiteral("A"));
        // Renderer b loses the master (an error), a keeps it: the next take loads it on b only.
        m_b->setReply(D + QStringLiteral(" GOTO_TRIO $A $B"), QStringLiteral("ERROR <x> : failed"));
        Result r = run(tlTemplate(QStringLiteral("name_b"), QStringLiteral("B")), Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.startsWith(QLatin1String("B: ")), qPrintable(r.error));
        QCOMPARE(m_exec->tlState(QStringLiteral("a"), QStringLiteral("lower")), QStringLiteral("B"));
        QCOMPARE(m_exec->tlMaster(QStringLiteral("b")), QString());
        m_a->clearReceived();
        m_b->clearReceived();
        r = run(a, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(sent(m_a).contains(D + QStringLiteral(" GOTO_TRIO $B $A")));
        QVERIFY(!sent(m_a).contains(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/master")));
        QCOMPARE(sent(m_b).mid(0, 6), masterLoad());
        QVERIFY(sent(m_b).contains(D + QStringLiteral(" GOTO_TRIO $O $A")));
    }

    void initializeAndSceneOut()
    {
        const Action a = tlTemplate(QStringLiteral("name_a"), QStringLiteral("A"));
        QVERIFY(run(a, Verb::Execute).ok);
        m_a->clearReceived();
        Action init = Action::create(ActionType::TlInit, QStringLiteral("Init"));
        init.setStr("scene", QStringLiteral("show/master"));
        QVERIFY(supports(init, Verb::Execute));
        QVERIFY(!supports(init, Verb::Out));
        Result r = run(init, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(sent(m_a), masterLoad());
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
        QCOMPARE(m_exec->tlState(QStringLiteral("a"), QStringLiteral("lower")), QStringLiteral("O"));
        // The next take does not load again.
        m_a->clearReceived();
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(sent(m_a).first(), T + QStringLiteral("*object SET SCENE*/show/name_a"));
        // Scene Out on the main layer forgets the master.
        Action out = Action::create(ActionType::SceneOut);
        QVERIFY(run(out, Verb::Execute).ok);
        QCOMPARE(m_exec->tlMaster(QStringLiteral("a")), QString());
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
        m_a->clearReceived();
        QVERIFY(run(a, Verb::Execute).ok);
        QCOMPARE(sent(m_a).mid(0, 6), masterLoad());
        // A take without values: no tree read, no field SETs.
        m_a->clearReceived();
        Action nv = tlTemplate(QStringLiteral("name_a"), QStringLiteral("A"), QString());
        QVERIFY(run(nv, Verb::Execute).ok);
        QCOMPARE(sent(m_a), (QStringList{T + QStringLiteral("*object SET SCENE*/show/name_a"), D + QStringLiteral(" SHOW $A"),
                                         T + QStringLiteral("*switch INVOKE")}));
    }
};

QTEST_GUILESS_MAIN(TstControlTl)
#include "tst_control_tl.moc"
