// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// The editor's Transition Logic dock model against a real obc-renderer (specs/plugins/
// transition-logic.md TL§4, §6.3): `obc-renderer --headless --offline --asset-dir` on free ports,
// the editor's connection (EngineLink). The dock's model builds a master in an editor scene (a
// layer, its states and the default keys), creates an object scene in the master's folder, takes
// it (the object, GOTO_TRIO; the keys on the layer director press Toggle's buttons in the
// renderer's logic tick), animates to the same state again (SHOW + switch) and takes the layer
// out. Only commands the original renderer knows are sent by the model. Then the model follows the
// Stage (§6.5b): a layer director renamed and back, a stop added and renamed on the Stage, a scrub
// and a SHOW onto a stop, without opening the scene again.
#include "engine/EngineLink.h"
#include "model/StageData.h"
#include "model/StageSession.h"
#include "model/TransitionLogic.h"

#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace obc;

namespace {
const QString kFolder = QStringLiteral("obc-tle-test");
} // namespace

class TstTlEditorRenderer : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QProcess m_renderer;
    quint16 m_port = 0;
    QString m_output;
    EngineLink m_link;
    QString m_master;
    QList<tl::Session::SceneRef> m_made;
    QStringList m_sent;
    bool m_probing = false; // the test's own reads are not the model's

    QString cmd(const QString &c)
    {
        QString out;
        bool done = false;
        m_probing = true;
        m_link.send(c, [&](const EngineReply &r) {
            out = r.ok() ? r.payload : QStringLiteral("ERROR ") + r.errorReason;
            done = true;
        });
        m_probing = false;
        QElapsedTimer t;
        t.start();
        while (!done && t.elapsed() < 20000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        return done ? out : QStringLiteral("TIMEOUT");
    }

    static bool run(const std::function<void(tl::Session::Done)> &step, QString *error = nullptr)
    {
        bool finished = false, ok = false;
        step([&](bool good, const QString &e) {
            finished = true;
            ok = good;
            if (error)
                *error = e;
        });
        QElapsedTimer t;
        t.start();
        while (!finished && t.elapsed() < 20000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        return finished && ok;
    }

    static void wait(const std::function<void(std::function<void()>)> &step)
    {
        bool finished = false;
        step([&] { finished = true; });
        QElapsedTimer t;
        t.start();
        while (!finished && t.elapsed() < 20000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }

    QString side(const char *s) const { return m_master + QStringLiteral("*TREE*$lay$lay,%1").arg(QLatin1String(s)); }
    // The location of the object named `current` on either side ("" for the empty placeholder).
    QString current()
    {
        for (const char *s : {"A", "B"}) {
            const QString l = cmd(side(s) + QStringLiteral("$current*OBC_TL_OBJECT GET"));
            if (!l.startsWith(QLatin1String("ERROR")))
                return l;
        }
        return QStringLiteral("none");
    }
    double layerTime() { return cmd(m_master + QStringLiteral("*STAGE*DIRECTOR*$lay*TIME GET")).toDouble(); }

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
        QSignalSpy conn(&m_link, &EngineLink::connected);
        m_link.connectToEngine(QStringLiteral("127.0.0.1"), m_port);
        QVERIFY(conn.wait(5000));
        // The commands the model sends (all of them, read back below).
        m_link.setLoggingEnabled(true);
        connect(&m_link, &CommandBackend::commandLogged, this, [this](QChar dir, const QString &c) {
            if (dir == u'>' && !m_probing)
                m_sent << c;
        });

        // The master: a new scene saved into the folder, then opened as the editor opens a scene.
        const QString draft = cmd(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', -1);
        QVERIFY2(draft.startsWith(u'#'), qPrintable(draft));
        cmd(draft + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        const QString uuid = cmd(QStringLiteral("SCENE SAVE_AS \"%1\" \"/%2/master\"").arg(draft, kFolder));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        cmd(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(draft));
        m_master = cmd(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid)).section(u'*', -1);
        QVERIFY2(m_master.startsWith(u'#'), qPrintable(m_master));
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

    void buildTakeAndOut()
    {
        tl::Session s(&m_link);
        s.setSceneLister([this](const QString &folder, QObject *, auto done) {
            QCOMPARE(folder, kFolder);
            done(m_made, {});
        });
        connect(&s, &tl::Session::objectSceneCreated, this, [this](const QString &name, const QString &uuid) {
            m_made << tl::Session::SceneRef{name, uuid};
        });
        s.setScene(m_master);
        wait([&](auto d) { s.refresh(d); });
        QCOMPARE(s.masterPath(), kFolder + QStringLiteral("/master"));

        m_sent.clear();
        QString error;
        QVERIFY2(run([&](auto d) { s.addLayer(QStringLiteral("lay"), d); }, &error), qPrintable(error));
        QVERIFY2(run([&](auto d) { s.addState(QStringLiteral("lay"), QStringLiteral("A"), d); }, &error), qPrintable(error));
        const tl::TlLayer *l = s.layer(QStringLiteral("lay"));
        QVERIFY(l && l->sideA && l->sideB);
        QCOMPARE(l->stateNames(), (QStringList{QStringLiteral("O"), QStringLiteral("A")}));
        QVERIFY2(run([&](auto d) { s.createObjectScene(QStringLiteral("lay"), QStringLiteral("A"), QStringLiteral("obj"), d); }, &error),
                 qPrintable(error));
        QCOMPARE(m_made.size(), 1);
        const tl::TlScene *o = s.sceneByName(QStringLiteral("obj"));
        QVERIFY(o);
        QCOMPARE(o->kind, tl::SceneKind::Valid);

        // Take: the object into the layer, the layer from O to A; `switch_in` at 0.98 s brings it in.
        QCOMPARE(current(), QString());
        QVERIFY2(run([&](auto d) { s.take(QStringLiteral("obj"), d); }, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(current(), QStringLiteral("SCENE*/%1/obj").arg(kFolder), 8000);
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(), 1.0, 8000);
        QCOMPARE(s.currentState(QStringLiteral("lay")), QStringLiteral("A"));

        // The same state again: SHOW + switch (another load of the same object, no director run).
        QVERIFY2(run([&](auto d) { s.animate(QStringLiteral("lay"), QStringLiteral("A"), d); }, &error), qPrintable(error));
        QCOMPARE(layerTime(), 1.0);

        // Out: the object emptied first, then A to O; the empty placeholder comes in at O.
        QVERIFY2(run([&](auto d) { s.animate(QStringLiteral("lay"), QStringLiteral("O"), d); }, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(), 0.0, 8000);
        QTRY_COMPARE_WITH_TIMEOUT(current(), QString(), 8000);
        QCOMPARE(s.currentState(QStringLiteral("lay")), QStringLiteral("O"));
        // A state that is no neighbour of the current one is refused before anything is sent.
        QVERIFY(run([&](auto d) { s.addState(QStringLiteral("lay"), QStringLiteral("B"), d); }));
        QVERIFY(!run([&](auto d) { s.animate(QStringLiteral("lay"), QStringLiteral("B"), d); }));

        // Every command was one of the original's (no OBC-only command).
        for (const QString &c : std::as_const(m_sent))
            QVERIFY2(!c.contains(QLatin1String("OBC_")), qPrintable(c));
        QCOMPARE(m_renderer.state(), QProcess::Running);
    }

    // §6.5b: edits on the Stage reach the model without a reopen; the current state follows the
    // layer director's time (the Stage's scrub, another client's SHOW).
    void followStage()
    {
        tl::Session s(&m_link);
        anim::StageSession st(&m_link);
        st.setScene(m_master);
        s.setScene(m_master);
        s.setReadDelay(50);
        s.followEditor(nullptr, &st);
        s.setFollowing(true);
        wait([&](auto d) { s.refresh(d); });
        QSignalSpy staged(&st, &anim::StageSession::refreshed);
        st.refresh();
        QVERIFY(staged.wait(5000));
        const tl::TlLayer *l = s.layer(QStringLiteral("lay"));
        QVERIFY(l && !l->director.isEmpty());
        const QString dir = l->director;
        QVERIFY(st.model().director(dir)); // the stage and the model name directors alike
        QCOMPARE(l->stateNames(), (QStringList{QStringLiteral("O"), QStringLiteral("A"), QStringLiteral("B")}));
        m_sent.clear();

        // The layer director renamed on the Stage: the layer has no director any more; back.
        st.renameDirector(dir, QStringLiteral("lay_x"));
        QTRY_VERIFY_WITH_TIMEOUT(s.layer(QStringLiteral("lay")) && s.layer(QStringLiteral("lay"))->director.isEmpty(), 8000);
        st.renameDirector(dir, QStringLiteral("lay"));
        QTRY_VERIFY_WITH_TIMEOUT(s.layer(QStringLiteral("lay")) && s.layer(QStringLiteral("lay"))->director == dir, 8000);

        // A stop added on the Stage, then renamed there: a new state, then its new name.
        st.addEvent(dir, 4.0, QStringLiteral("STOP"));
        QTRY_VERIFY_WITH_TIMEOUT(s.layer(QStringLiteral("lay"))->stateNames().size() == 4, 8000);
        const QString added = s.layer(QStringLiteral("lay"))->stateNames().last();
        QString handle;
        for (const tl::TlEvent &e : s.layer(QStringLiteral("lay"))->events)
            if (e.name == added)
                handle = e.handle;
        QVERIFY(!handle.isEmpty());
        st.runBracket({handle}, QStringLiteral("Rename Event"), {handle + QStringLiteral("*NAME SET C")});
        QTRY_VERIFY_WITH_TIMEOUT(s.layer(QStringLiteral("lay"))->hasState(QStringLiteral("C")), 8000);
        QVERIFY(!s.layer(QStringLiteral("lay"))->hasState(added));

        // The Stage scrubs the layer director onto A's stop, then between stops (A kept).
        QSignalSpy followed(&s, &tl::Session::currentChanged);
        st.setDirectorTime(dir, 1.0);
        QCOMPARE(followed.size(), 1);
        QCOMPARE(s.currentState(QStringLiteral("lay")), QStringLiteral("A"));
        st.setDirectorTime(dir, 1.5);
        QCOMPARE(s.currentState(QStringLiteral("lay")), QStringLiteral("A"));
        // Another client shows B: the next read takes it.
        cmd(dir + QStringLiteral(" SHOW $B"));
        wait([&](auto d) { s.refresh(d); });
        QCOMPARE(s.currentState(QStringLiteral("lay")), QStringLiteral("B"));
        // No OBC-only command was sent.
        for (const QString &c : std::as_const(m_sent))
            QVERIFY2(!c.contains(QLatin1String("OBC_")), qPrintable(c));
    }
};

QTEST_GUILESS_MAIN(TstTlEditorRenderer)
#include "tst_tl_editor_renderer.moc"
