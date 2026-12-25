// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// Transition Logic on a real obc-renderer (specs/plugins/transition-logic.md TL§6.6 item 3):
// `obc-renderer --headless --offline --asset-dir` on free ports; a master scene with two Toggle
// layers and two object scenes, all made by the test through the command port (no recorded
// content). On the program layer: take a state on layer 1 (object, GOTO_TRIO, the keys on the layer
// director press the buttons in the renderer's logic tick), take layer 2, take layer 2 out, switch
// layer 1 to another object in the same state, continue, and an object that filters continues.
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

namespace {
const QString kFolder = QStringLiteral("obc-tl-test");

// A blocking `<id> <command>\0` client (broadcasts skipped).
class Probe
{
public:
    bool connectTo(quint16 port)
    {
        m_socket.connectToHost(QStringLiteral("127.0.0.1"), port);
        return m_socket.waitForConnected(5000);
    }
    QString command(const QString &c)
    {
        const QByteArray id = QByteArray::number(++m_id);
        m_socket.write(id + ' ' + c.toUtf8() + '\0');
        m_socket.flush();
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 20000) {
            qsizetype end;
            while ((end = m_buffer.indexOf('\0')) >= 0) {
                const QByteArray msg = m_buffer.left(end);
                m_buffer.remove(0, end + 1);
                if (msg.startsWith(id + ' '))
                    return QString::fromUtf8(msg.mid(id.size() + 1));
            }
            if (m_socket.waitForReadyRead(100))
                m_buffer += m_socket.readAll();
        }
        return QStringLiteral("TIMEOUT");
    }

private:
    QTcpSocket m_socket;
    QByteArray m_buffer;
    qint64 m_id = 0;
};
} // namespace

class TstTlRenderer : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QProcess m_renderer;
    quint16 m_port = 0;
    QString m_output;
    Probe m_probe;

    QString cmd(const QString &c) { return m_probe.command(c); }

    QString directorOf(const QString &scene, const QString &name)
    {
        static const QRegularExpression row(QStringLiteral("\\{(#\\d+) (\\S+) ([^}]*)\\}"));
        auto it = row.globalMatch(cmd(scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS")));
        while (it.hasNext()) {
            const auto m = it.next();
            if (m.captured(3) == name)
                return m.captured(1);
        }
        return {};
    }

    // An object scene: `box` moved by `obj` from x 0 to `x` in 0.4 s, a stop at 0.2 s.
    // `extra`: a container `extra` above `box` that is not under the ControlObject (box gets one).
    void makeObject(const QString &name, double x, bool cancel, bool extra = false)
    {
        const QString s = QStringLiteral("SCENE*") + cmd(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        QString above;
        if (extra) {
            above = cmd(s + QStringLiteral("*TREE CREATE TOP"));
            QVERIFY2(above.startsWith(u'#'), qPrintable(above));
            cmd(above + QStringLiteral("*NAME SET extra"));
        }
        const QString box = extra ? cmd(s + QStringLiteral("*TREE CREATE BOTTOM ") + above) : cmd(s + QStringLiteral("*TREE CREATE TOP"));
        QVERIFY2(box.startsWith(u'#'), qPrintable(box));
        cmd(box + QStringLiteral("*NAME SET box"));
        QCOMPARE(cmd(box + QStringLiteral("*GEOM SET BUILT_IN*GEOM*RECTANGLE")), QString());
        QCOMPARE(cmd(s + QStringLiteral("*STAGE ADD obj")), QString());
        const QString ch = cmd(box + QStringLiteral("*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION obj"));
        QVERIFY2(ch.startsWith(u'#'), qPrintable(ch));
        cmd(ch + QStringLiteral(" ADD_VALUE 0 0 0 0"));
        cmd(ch + QStringLiteral(" ADD_VALUE 0.4 %1 0 0").arg(x));
        QVERIFY(cmd(directorOf(s, QStringLiteral("obj")) + QStringLiteral("*EVENT ADD_AT_TIME 0.2 s1 STOP")).startsWith(u'#'));
        if (extra)
            QCOMPARE(cmd(box + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlObject")), QString());
        if (cancel) {
            if (!extra)
                QCOMPARE(cmd(box + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlObject")), QString());
            QCOMPARE(cmd(box + QStringLiteral("*FUNCTION*ControlObject*cancel_continues SET 1")), QString());
        }
        const QString uuid = cmd(QStringLiteral("SCENE SAVE_AS \"%1\" \"/%2/%3\"").arg(s, kFolder, name));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
    }

    // The master: layers `lay1` and `lay2` with Toggle, each with a layer director (stops O at 0,
    // A at 0.3 s) and Toggle's default keys.
    void makeMaster()
    {
        const QString s = QStringLiteral("SCENE*") + cmd(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        QString last;
        for (const QString &l : {QStringLiteral("lay1"), QStringLiteral("lay2")}) {
            const QString c = last.isEmpty() ? cmd(s + QStringLiteral("*TREE CREATE TOP")) : cmd(s + QStringLiteral("*TREE CREATE BOTTOM ") + last);
            QVERIFY2(c.startsWith(u'#'), qPrintable(c));
            last = c;
            cmd(c + QStringLiteral("*NAME SET ") + l);
            QCOMPARE(cmd(c + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Toggle")), QString());
            QCOMPARE(cmd(s + QStringLiteral("*STAGE ADD ") + l), QString());
            const QString d = directorOf(s, l);
            QVERIFY(!d.isEmpty());
            QVERIFY(cmd(d + QStringLiteral("*EVENT ADD_AT_TIME 0 O STOP")).startsWith(u'#'));
            QVERIFY(cmd(d + QStringLiteral("*EVENT ADD_AT_TIME 0.3 A STOP")).startsWith(u'#'));
            QCOMPARE(cmd(c + QStringLiteral("*FUNCTION*Toggle*default_keyframes INVOKE")), QString());
        }
        QVERIFY(!directorOf(s, QStringLiteral("lay1,AX")).isEmpty());
        const QString uuid = cmd(QStringLiteral("SCENE SAVE_AS \"%1\" \"/%2/master\"").arg(s, kFolder));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
    }

    static QString P(const QString &rest) { return QStringLiteral("RENDERER*MAIN_LAYER*") + rest; }
    QString side(const QString &layer, const char *s) { return P(QStringLiteral("TREE*$%1$%1,%2").arg(layer, QLatin1String(s))); }
    double alpha(const QString &layer, const char *s) { return cmd(side(layer, s) + QStringLiteral("*ALPHA*ALPHA GET")).toDouble(); }
    // The location of the object named `current` on either side ("" when it is a placeholder).
    QString current(const QString &layer)
    {
        for (const char *s : {"A", "B"}) {
            const QString c = side(layer, s) + QStringLiteral("$current");
            const QString l = cmd(c + QStringLiteral("*OBC_TL_OBJECT GET"));
            if (!l.startsWith(QLatin1String("ERROR")))
                return l;
        }
        return QStringLiteral("none");
    }
    // The box of the current object on `layer`: its x position.
    double currentX(const QString &layer)
    {
        for (const char *s : {"A", "B"}) {
            const QString c = side(layer, s) + QStringLiteral("$current");
            static const QRegularExpression box(QStringLiteral("\\{\\S+ (\\d+) box"));
            const auto m = box.match(cmd(c + QStringLiteral("*GEOM*TREE GET")));
            if (m.hasMatch())
                return cmd(QStringLiteral("#%1*TRANSFORMATION*POSITION*X GET").arg(m.captured(1))).toDouble();
        }
        return -1;
    }
    void take(const QString &layer, const char *from, const char *to)
    {
        QCOMPARE(cmd(P(QStringLiteral("STAGE*DIRECTOR*%1 GOTO_TRIO $%2 $%3").arg(layer, QLatin1String(from), QLatin1String(to)))), QString());
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        const QString assets = m_dir.filePath(QStringLiteral("assets"));
        QVERIFY(QDir().mkpath(assets + u'/' + kFolder));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), m_dir.filePath(QStringLiteral("config")));
        env.insert(QStringLiteral("XDG_STATE_HOME"), m_dir.filePath(QStringLiteral("state")));
        env.insert(QStringLiteral("XDG_DATA_HOME"), m_dir.filePath(QStringLiteral("data")));
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        m_renderer.setProcessEnvironment(env);
        m_renderer.setProcessChannelMode(QProcess::MergedChannels);
        m_renderer.start(QStringLiteral(OBC_RENDERER_EXE),
                         {QStringLiteral("--headless"), QStringLiteral("--offline"), QStringLiteral("--asset-dir"), assets, QStringLiteral("--no-console"),
                          QStringLiteral("--port"), QStringLiteral("0"), QStringLiteral("--listen"), QStringLiteral("127.0.0.1"),
                          QStringLiteral("--gui-port"), QStringLiteral("0"), QStringLiteral("--gui-binary-port"), QStringLiteral("0"),
                          QStringLiteral("--no-mux"), QStringLiteral("--feedback-port"), QStringLiteral("0"),
                          QStringLiteral("--set"), QStringLiteral("view.socket=") + m_dir.filePath(QStringLiteral("view.sock")),
                          QStringLiteral("--log-level"), QStringLiteral("info")});
        QVERIFY2(m_renderer.waitForStarted(5000), qPrintable(m_renderer.errorString()));
        static const QRegularExpression listening(QStringLiteral("listening on port (\\d+)"));
        QElapsedTimer t;
        t.start();
        while (m_port == 0 && t.elapsed() < 60000 && m_renderer.state() == QProcess::Running) {
            m_renderer.waitForReadyRead(100);
            m_output += QString::fromUtf8(m_renderer.readAll());
            if (const auto m = listening.match(m_output); m.hasMatch())
                m_port = quint16(m.captured(1).toUInt());
        }
        QVERIFY2(m_port != 0, qPrintable(m_output.right(3000)));
        QVERIFY(m_probe.connectTo(m_port));
        makeObject(QStringLiteral("obj1"), 100, false);
        makeObject(QStringLiteral("obj2"), -100, false);
        makeObject(QStringLiteral("held"), 40, true);
        makeObject(QStringLiteral("branch"), 70, false, true);
        makeMaster();
        const QString loaded = cmd(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*%1/master").arg(kFolder));
        QVERIFY2(!loaded.startsWith(QLatin1String("ERROR")), qPrintable(loaded));
        QCOMPARE(cmd(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT_LOCATION_PATH")), QStringLiteral("SCENE*%1/master").arg(kFolder));
    }

    void cleanupTestCase()
    {
        if (m_renderer.state() == QProcess::Running) {
            m_renderer.terminate();
            if (!m_renderer.waitForFinished(10000)) {
                m_renderer.kill();
                m_renderer.waitForFinished(3000);
            }
        }
    }

    // Layer 1 to state A with obj1: the `switch_in` key at 0.28 s switches the object in.
    void takeLayer1()
    {
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay1*FUNCTION*Toggle*object SET SCENE*%1/obj1").arg(kFolder))), QString());
        QCOMPARE(current(QStringLiteral("lay1")), QString()); // the placeholder until the key
        take(QStringLiteral("lay1"), "O", "A");
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("lay1")), QStringLiteral("SCENE*%1/obj1").arg(kFolder), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(alpha(QStringLiteral("lay1"), "B"), 100.0, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(currentX(QStringLiteral("lay1")), 50.0, 5000); // on its stop
        QCOMPARE(cmd(P(QStringLiteral("STAGE*DIRECTOR*lay1*TIME GET"))).toDouble(), 0.3);
    }

    void takeLayer2()
    {
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay2*FUNCTION*Toggle*object SET SCENE*%1/obj2").arg(kFolder))), QString());
        take(QStringLiteral("lay2"), "O", "A");
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("lay2")), QStringLiteral("SCENE*%1/obj2").arg(kFolder), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(currentX(QStringLiteral("lay2")), -50.0, 5000);
        QCOMPARE(current(QStringLiteral("lay1")), QStringLiteral("SCENE*%1/obj1").arg(kFolder)); // layer 1 stays
    }

    // Out: back to O; the REVERSE `out` key fades the side out and continues the object.
    void outLayer2()
    {
        take(QStringLiteral("lay2"), "A", "O");
        QTRY_COMPARE_WITH_TIMEOUT(alpha(QStringLiteral("lay2"), "B"), 0.0, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(cmd(P(QStringLiteral("STAGE*DIRECTOR*lay2*TIME GET"))).toDouble(), 0.0, 5000);
        QCOMPARE(alpha(QStringLiteral("lay1"), "B"), 100.0);
    }

    // The same state with another object: object, then `switch` (no layer director run).
    void switchSameState()
    {
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay1*FUNCTION*Toggle*object SET SCENE*%1/obj2").arg(kFolder))), QString());
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay1*FUNCTION*Toggle*switch INVOKE"))), QString());
        QCOMPARE(current(QStringLiteral("lay1")), QStringLiteral("SCENE*%1/obj2").arg(kFolder));
        QTRY_COMPARE_WITH_TIMEOUT(alpha(QStringLiteral("lay1"), "A"), 100.0, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(alpha(QStringLiteral("lay1"), "B"), 0.0, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(currentX(QStringLiteral("lay1")), -50.0, 5000);
    }

    void continueAndCancel()
    {
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay1*FUNCTION*Toggle*continue INVOKE"))), QString());
        QTRY_COMPARE_WITH_TIMEOUT(currentX(QStringLiteral("lay1")), -100.0, 5000);
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay1*FUNCTION*Toggle*object SET SCENE*%1/held").arg(kFolder))), QString());
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay1*FUNCTION*Toggle*switch INVOKE"))), QString());
        QTRY_COMPARE_WITH_TIMEOUT(currentX(QStringLiteral("lay1")), 20.0, 5000);
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay1*FUNCTION*Toggle*continue INVOKE"))), QString());
        QTest::qWait(500);
        QCOMPARE(currentX(QStringLiteral("lay1")), 20.0); // filtered
        QCOMPARE(m_renderer.state(), QProcess::Running);
    }

    // OBC rule: only the ControlObject's container and what is below it is loaded, not `extra`.
    void onlyControlObjectBranch()
    {
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay2*FUNCTION*Toggle*object SET SCENE*%1/branch").arg(kFolder))), QString());
        QCOMPARE(cmd(P(QStringLiteral("TREE*$lay2*FUNCTION*Toggle*switch INVOKE"))), QString());
        QCOMPARE(current(QStringLiteral("lay2")), QStringLiteral("SCENE*%1/branch").arg(kFolder));
        QString tree;
        for (const char *sd : {"A", "B"}) {
            const QString t = cmd(side(QStringLiteral("lay2"), sd) + QStringLiteral("$current*GEOM*TREE GET"));
            if (!t.startsWith(QLatin1String("ERROR")))
                tree = t;
        }
        QVERIFY2(tree.contains(QLatin1String(" box")), qPrintable(tree));
        QVERIFY2(!tree.contains(QLatin1String("extra")), qPrintable(tree));
        QTRY_COMPARE_WITH_TIMEOUT(currentX(QStringLiteral("lay2")), 35.0, 5000); // its own director still drives it
    }
};

QTEST_GUILESS_MAIN(TstTlRenderer)
#include "tst_tl_renderer.moc"
