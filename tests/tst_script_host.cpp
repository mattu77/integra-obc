// obcscript host (specs/script/runtime.md VR§1–§8, gates A14 and A17):
// holders and statuses, the per-field tick order, parameters and their
// change callbacks, INVOKE, shared-memory callbacks, the watchdog (D1) and the
// call-depth stop.
#include "ScriptFakeModel.h"

#include "script/Format.h"

#include <QElapsedTimer>
#include <QTest>

using namespace obc::vs;

namespace {

struct Rig {
    FakeScriptModel model;
    Host host{&model};
    Holder &container(const QByteArray &src)
    {
        const qint64 c = model.addContainer();
        Holder &h = host.ensureHolder(c, model.scene, false, c + 7);
        host.compile(h, src);
        return h;
    }
    QByteArray map(const QByteArray &key) { return mapString(host.mapGet(model.scene, key)); }
};

} // namespace

class TestScriptHost : public QObject
{
    Q_OBJECT
private slots:
    void statuses()
    {
        Rig rig;
        Holder &h = rig.container("sub OnInit()\n\tScene.Map[\"i\"] = 1\nend sub\n");
        QCOMPARE(h.status, Status::Running);
        QCOMPARE(h.last.statusText(), QByteArray("0 0 {OK}"));
        QCOMPARE(rig.map("i"), QByteArray("1"));
        rig.host.stop(h);
        QCOMPARE(h.status, Status::Editing);
        QVERIFY(!h.instance);
        // A compile error keeps the message and position (VL§11.1).
        Holder &bad = rig.container("sub OnInit()\n\tx = 1\nend sub\n");
        QVERIFY(!bad.last.ok);
        QCOMPARE(bad.last.statusText(), QByteArray("1 2 {Error: 'x': undeclared identifier (2/3)}"));
    }

    void tickOrder()
    {
        // VR§6.1 step 4: the scene script first, then the containers in tree order.
        Rig rig;
        Holder &scene = rig.host.ensureHolder(rig.model.scene, rig.model.scene, true, 1);
        rig.host.compile(scene, "sub OnExecPerField()\n\tScene.Map[\"log\"] = Scene.Map[\"log\"] & \"S\"\nend sub\n");
        rig.container("sub OnExecPerField()\n\tScene.Map[\"log\"] = Scene.Map[\"log\"] & \"A\"\nend sub\n");
        rig.container("sub OnInit()\nend sub\n"); // no per-field code
        rig.container("sub OnExecPerField()\n\tScene.Map[\"log\"] = Scene.Map[\"log\"] & \"B\"\nend sub\n");
        QVERIFY(rig.host.hasPerField(rig.model.scene));
        rig.host.tick(rig.model.scene);
        rig.host.tick(rig.model.scene);
        QCOMPARE(rig.map("log"), QByteArray("SABSAB"));
    }

    void parameters()
    {
        Rig rig;
        Holder &h = rig.container("sub OnInitParameters()\n\tRegisterParameterInt(\"n\", \"N\", 5, 0, 10)\n"
                                  "\tRegisterParameterDouble(\"d\", \"D\", 0.5, 0.0, 1.0)\nend sub\n"
                                  "sub OnParameterChanged(p as String)\n\tScene.Map[\"changed\"] = Scene.Map[\"changed\"] & p\nend sub\n");
        bool found = false;
        QCOMPARE(rig.host.parameterText(h, "n", &found), QByteArray("5"));
        QVERIFY(found);
        QVERIFY(rig.host.setParameter(h, "n", "99") == Host::SetResult::Ok); // clamped to the range
        QCOMPARE(rig.host.parameterText(h, "n", &found), QByteArray("10"));
        rig.host.setParameter(h, "n", "10"); // unchanged: no callback
        rig.host.setParameter(h, "d", "0.25");
        // Once per parameter at the start (VR§3.1 step 5), then per change.
        QCOMPARE(rig.map("changed"), QByteArray("ndnd"));
        const QList<StoredParameter> stored = rig.host.storedParameters(h);
        QCOMPARE(stored.size(), 2);
        QCOMPARE(stored[0].name, QByteArray("n"));
        QCOMPARE(stored[0].integer, 10);
    }

    void invoke()
    {
        Rig rig;
        Holder &h = rig.container("function Twice(a as Integer) as Integer\n\tTwice = a * 2\nend function\n"
                                  "sub Store(s as String)\n\tScene.Map[\"s\"] = s\nend sub\n");
        QByteArray reply;
        QVERIFY(rig.host.invoke(h, "twice", {"21"}, &reply));
        QCOMPARE(reply, QByteArray("42"));
        QVERIFY(rig.host.invoke(h, "Store", {"hello"}, &reply));
        QCOMPARE(rig.map("s"), QByteArray("hello"));
        QVERIFY(!rig.host.invoke(h, "Missing", {}, &reply)); // running, no such procedure
        rig.host.stop(h);
        QVERIFY(rig.host.invoke(h, "Twice", {"1"}, &reply)); // no instance: an empty reply
        QVERIFY(reply.isEmpty());
    }

    void sharedMemory()
    {
        Rig rig;
        rig.container("sub OnInit()\n\tScene.Map.RegisterChangedCallback(\"k\")\nend sub\n"
                      "sub OnSharedMemoryVariableChanged(map as SharedMemory, mapKey as String)\n\tScene.Map[\"seen\"] = mapKey & \"=\" & map[mapKey]\nend sub\n");
        rig.host.mapSet(rig.model.scene, "other", Value::fromInt(1));
        QCOMPARE(rig.map("seen"), QByteArray());
        rig.host.mapSet(rig.model.scene, "k", Value::fromInt(7));
        QCOMPARE(rig.map("seen"), QByteArray("k=7"));
    }

    void watchdog()
    {
        // A14 / VR§8.4 (D1): an endless OnExecPerField stops within 250 ms + a field.
        Rig rig;
        rig.host.setWatchdogMs(250);
        bool stopped = false;
        rig.host.onStopped = [&](Holder &) { stopped = true; };
        Holder &h = rig.container("sub OnExecPerField()\n\tdim i as Integer\n\tdo\n\t\ti += 1\n\tloop\nend sub\n");
        QElapsedTimer t;
        t.start();
        rig.host.tick(rig.model.scene);
        const qint64 ms = t.elapsed();
        QVERIFY2(ms >= 240 && ms <= 250 + 20 + 30, qPrintable(QString::number(ms)));
        QVERIFY(stopped);
        QCOMPARE(h.status, Status::Error);
        QCOMPARE(statusWord(h.status), QByteArray("RUN_TIME_ERROR"));
        QVERIFY2(h.last.statusText().contains("{Error: script stopped: time limit exceeded in OnExecPerField ("), h.last.statusText().constData());
        // The other scripts keep running (VR§6.4); a second tick is cheap.
        t.restart();
        rig.host.tick(rig.model.scene);
        QVERIFY(t.elapsed() < 50);
    }

    void callDepthStopsOnlyItsInstance()
    {
        Rig rig;
        Holder &deep = rig.container("sub r(n as Integer)\n\tr(n + 1)\nend sub\nsub OnExecPerField()\n\tr(0)\nend sub\n");
        Holder &ok = rig.container("sub OnExecPerField()\n\tScene.Map[\"ok\"] = Scene.Map[\"ok\"] & \"x\"\nend sub\n");
        rig.host.tick(rig.model.scene);
        QCOMPARE(deep.status, Status::Editing); // VL§10: EDITING, no message
        QVERIFY(deep.last.ok);
        QCOMPARE(ok.status, Status::Running);
        rig.host.tick(rig.model.scene);
        QCOMPARE(rig.map("ok"), QByteArray("xx"));
    }
};

QTEST_GUILESS_MAIN(TestScriptHost)
#include "tst_script_host.moc"
