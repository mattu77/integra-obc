// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// OBC Control's Transition Logic templates and Playlists against a real obc-renderer
// (specs/control/README.md CT§12, §13.7): `obc-renderer --headless --offline --asset-dir` on free
// ports. The test makes its own scenes through the renderer's command port: a master with two
// Toggle layers (`lower` with the states O A B, `bug` with O A; the default Toggle keys) and three
// object scenes with a ControlObject in Transition Logic mode and a V4 text driven by ControlText.
// OBC Control reads them (Read fields: layer, state, master, field targets), then a playlist of
// three pages on the two layers is played: Take, Take (another state of the same layer, the
// cursor advanced), Take on the second layer, Update, Continue, Take Out, Take Out All; then a
// carousel over a group of the `lower` pages and an object scene with Filter Continues
// (`cancel_continues`, read by Read fields; its Continue is not sent).
#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "Playlist.h"
#include "SceneQueries.h"
#include "TemplateFields.h"
#include "TlTemplate.h"

#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace obc::control;

namespace {
const QString kFolder = QStringLiteral("obc-control-tl");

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
            else
                QCoreApplication::processEvents();
        }
        return QStringLiteral("TIMEOUT");
    }

private:
    QTcpSocket m_socket;
    QByteArray m_buffer;
    qint64 m_id = 0;
};
} // namespace

class TstControlTlRenderer : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QProcess m_renderer;
    quint16 m_port = 0;
    QString m_output;
    Probe m_probe;
    EnginePool *m_pool = nullptr;
    ControlExecutor *m_exec = nullptr;
    Project m_project;
    QStringList m_sent;

    struct Result {
        bool done = false, ok = false;
        QString error;
    };
    Result op(PlaylistRunner &runner, PlaylistRunner::Op o, const QString &page = {})
    {
        auto r = std::make_shared<Result>();
        const auto res = runner.run(QStringLiteral("Show"), o, page, [r](bool ok, const QString &e) {
            r->done = true;
            r->ok = ok;
            r->error = e;
        });
        if (!res.started)
            return Result{true, false, res.error};
        (void)QTest::qWaitFor([r] { return r->done; }, 30000);
        return *r;
    }

    // A master layer: a Toggle container and its director with stops at 0, 1, 2 … and the default keys.
    void makeLayer(const QString &s, const QString &name, const QStringList &states)
    {
        const QString c = m_probe.command(s + QStringLiteral("*TREE CREATE TOP"));
        QVERIFY2(c.startsWith(u'#'), qPrintable(c));
        QCOMPARE(m_probe.command(c + QStringLiteral("*NAME SET ") + name), QString());
        QCOMPARE(m_probe.command(s + QStringLiteral("*STAGE ADD ") + name), QString());
        QCOMPARE(m_probe.command(c + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Toggle")), QString());
        for (int i = 0; i < states.size(); ++i)
            QVERIFY(m_probe.command(QStringLiteral("%1*STAGE*DIRECTOR*$%2*EVENT ADD_AT_TIME %3 %4 STOP").arg(s, name).arg(i).arg(states[i])).startsWith(u'#'));
        QCOMPARE(m_probe.command(c + QStringLiteral("*FUNCTION*Toggle*default_keyframes INVOKE")), QString());
    }

    // An object scene: the root `object` with a ControlObject in TL mode and a V4 text child `txt`
    // with ControlText (field `name`), the director `Default` with a stop at 0.5.
    void makeObject(const QString &name, const QString &layer, const QString &state, const QString &text, bool filterContinues = false)
    {
        const QString s = m_probe.command(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        QVERIFY2(s.startsWith(u'#'), qPrintable(s));
        m_probe.command(s + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        QCOMPARE(m_probe.command(s + QStringLiteral("*STAGE ADD Default")), QString());
        const QString o = m_probe.command(s + QStringLiteral("*TREE CREATE TOP"));
        QVERIFY2(o.startsWith(u'#'), qPrintable(o));
        m_probe.command(o + QStringLiteral("*NAME SET object"));
        QCOMPARE(m_probe.command(o + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlObject")), QString());
        const QString co = o + QStringLiteral("*FUNCTION*ControlObject*");
        QCOMPARE(m_probe.command(co + QStringLiteral("trio_loadable SET 1")), QString());
        QCOMPARE(m_probe.command(co + QStringLiteral("layer SET ") + layer), QString());
        QCOMPARE(m_probe.command(co + QStringLiteral("state SET ") + state), QString());
        QCOMPARE(m_probe.command(co + QStringLiteral("background SET master")), QString());
        if (filterContinues)
            QCOMPARE(m_probe.command(co + QStringLiteral("cancel_continues SET 1")), QString());
        const QString t = m_probe.command(s + QStringLiteral("*TREE CREATE DOWN ") + o);
        QVERIFY2(t.startsWith(u'#'), qPrintable(t));
        m_probe.command(t + QStringLiteral("*NAME SET txt"));
        QCOMPARE(m_probe.command(t + QStringLiteral("*GEOM SET BUILT_IN*GEOM*TEXT")), QString());
        QCOMPARE(m_probe.command(t + QStringLiteral("*GEOM*UTF8_TEXT SET ") + text), QString());
        QCOMPARE(m_probe.command(t + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlText")), QString());
        QCOMPARE(m_probe.command(t + QStringLiteral("*FUNCTION*ControlText*field_id SET name")), QString());
        const QString ch = m_probe.command(t + QStringLiteral("*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION Default"));
        QVERIFY2(ch.startsWith(u'#'), qPrintable(ch));
        QVERIFY(m_probe.command(ch + QStringLiteral(" ADD_VALUE 0 0 0 0")).startsWith(u'#'));
        QVERIFY(m_probe.command(ch + QStringLiteral(" ADD_VALUE 1 10 0 0")).startsWith(u'#'));
        QVERIFY(m_probe.command(QStringLiteral("%1*STAGE*DIRECTOR*Default*EVENT ADD_AT_TIME 0.5 hold STOP").arg(s)).startsWith(u'#'));
        const QString uuid = m_probe.command(QStringLiteral("SCENE SAVE_AS \"%1\" \"/%2/%3\"").arg(s, kFolder, name));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        m_probe.command(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(s));
    }

    double layerTime(const QString &layer)
    {
        return m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*%1*TIME GET").arg(layer)).toDouble();
    }
    // The object named `current` in the layer ("" for the empty placeholder, "none" when absent).
    QString current(const QString &layer)
    {
        for (const char *s : {"A", "B"}) {
            const QString l = m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*TREE*$%1$%1,%2$current*OBC_TL_OBJECT GET").arg(layer, QLatin1String(s)));
            if (!l.startsWith(QLatin1String("ERROR")))
                return l;
        }
        return QStringLiteral("none");
    }
    // The text of the visible copy in the layer, read as a control client reads it (CT§12.2).
    QString currentText(const QString &layer)
    {
        const QString tree = m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1"));
        const QString h = tl::sideHandle(tree, layer, QStringLiteral("current"));
        if (h.isEmpty())
            return QStringLiteral("no current");
        for (const TreeNode &n : parseTree(m_probe.command(h + QStringLiteral("*SUBSCENE*TREE GET"))))
            if (n.names == QStringList{QStringLiteral("object"), QStringLiteral("txt")})
                return m_probe.command(n.handle + QStringLiteral("*GEOM*UTF8_TEXT GET"));
        return QStringLiteral("no txt");
    }

    Page readPage(const QString &number, const QString &scene)
    {
        Action a = Action::create(ActionType::Template, scene);
        a.setStr("scene", kFolder + u'/' + scene);
        auto out = std::make_shared<TemplateRead>();
        auto done = std::make_shared<bool>(false);
        readTemplate(m_pool, a.str("scene"), {}, this, [out, done](const TemplateRead &t) {
            *out = t;
            *done = true;
        });
        [&] { QVERIFY(QTest::qWaitFor([done] { return *done; }, 30000)); }();
        [&] { QVERIFY2(out->ok, qPrintable(out->error)); }();
        applyTemplateRead(a, *out);
        return playlist::fromTemplate(a, number);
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

        // The master (TREE CREATE TOP puts the second layer first: `bug`, then `lower`).
        const QString s = m_probe.command(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        QVERIFY2(s.startsWith(u'#'), qPrintable(s));
        m_probe.command(s + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        makeLayer(s, QStringLiteral("lower"), {QStringLiteral("O"), QStringLiteral("A"), QStringLiteral("B")});
        makeLayer(s, QStringLiteral("bug"), {QStringLiteral("O"), QStringLiteral("A")});
        const QString uuid = m_probe.command(QStringLiteral("SCENE SAVE_AS \"%1\" \"/%2/master\"").arg(s, kFolder));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        m_probe.command(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(s));
        makeObject(QStringLiteral("name_a"), QStringLiteral("lower"), QStringLiteral("A"), QStringLiteral("Scene_A"));
        makeObject(QStringLiteral("name_b"), QStringLiteral("lower"), QStringLiteral("B"), QStringLiteral("Scene_B"));
        makeObject(QStringLiteral("logo"), QStringLiteral("bug"), QStringLiteral("A"), QStringLiteral("Logo"));

        m_pool = new EnginePool(this);
        EngineSetup setup;
        setup.engines << EngineDef{QStringLiteral("r"), QStringLiteral("Renderer"), QStringLiteral("127.0.0.1"), m_port, true};
        setup.channels << ChannelDef{QStringLiteral("Program"), ChannelRole::Program, {QStringLiteral("r")}};
        m_pool->apply(setup);
        m_exec = new ControlExecutor(m_pool, this);
        connect(m_exec, &ControlExecutor::logged, this, [this](const LogEntry &e) {
            if (!e.engine.isEmpty() && !e.command.isEmpty())
                m_sent << e.command;
        });
        QTRY_COMPARE_WITH_TIMEOUT(m_pool->connection(QStringLiteral("r"))->state(), EngineConnection::State::Connected, 5000);
    }

    void cleanupTestCase()
    {
        delete m_exec;
        delete m_pool;
        if (m_renderer.state() == QProcess::Running) {
            m_renderer.terminate();
            if (!m_renderer.waitForFinished(10000)) {
                m_renderer.kill();
                m_renderer.waitForFinished(3000);
            }
        }
    }

    void readFieldsFindsTl()
    {
        const Page p = readPage(QStringLiteral("1001"), QStringLiteral("name_a"));
        const Action a = p.action();
        QVERIFY(tl::isTlTemplate(a));
        const tl::Info i = tl::info(a);
        QCOMPARE(i.layer, QStringLiteral("lower"));
        QCOMPARE(i.state, QStringLiteral("A"));
        QCOMPARE(i.master, kFolder + QStringLiteral("/master"));
        QCOMPARE(i.layers.size(), 2);
        QVERIFY(i.layers.contains(QStringLiteral("bug")));
        QCOMPARE(i.stateNames(), (QStringList{QStringLiteral("O"), QStringLiteral("A"), QStringLiteral("B")}));
        QCOMPARE(tl::problems(i), QStringList());
        const QList<TemplateField> f = templateFields(a);
        QCOMPARE(f.size(), 1);
        QCOMPARE(f[0].id, QStringLiteral("name"));
        QCOMPARE(f[0].target, (QStringList{QStringLiteral("object"), QStringLiteral("txt")}));
        QCOMPARE(f[0].property, QStringLiteral("GEOM*UTF8_TEXT"));
        QCOMPARE(templateValues(a).value(QStringLiteral("name")), QStringLiteral("Scene_A"));
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT")), QString()); // nothing on air
    }

    void playlistOnTwoLayers()
    {
        Playlist pl = playlist::create(QStringLiteral("Show"));
        Page a = readPage(QStringLiteral("1001"), QStringLiteral("name_a"));
        Page b = readPage(QStringLiteral("1002"), QStringLiteral("name_b"));
        Page c = readPage(QStringLiteral("1003"), QStringLiteral("logo"));
        a.data.insert(QStringLiteral("values"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Anna")}});
        b.data.insert(QStringLiteral("values"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Bob")}});
        playlist::add(pl, a);
        playlist::add(pl, b);
        playlist::add(pl, c);
        m_project.playlists = {pl};
        PlaylistRunner runner(m_exec, m_pool, [this] { return &m_project; });
        m_sent.clear();

        // Take page 1: the master is loaded and reset, the object goes in with its value, O → A.
        Result r = op(runner, PlaylistRunner::Op::Take);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT_LOCATION_PATH")), QStringLiteral("SCENE*") + kFolder + QStringLiteral("/master"));
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("lower")), QStringLiteral("SCENE*/%1/name_a").arg(kFolder), 8000);
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("lower")), 1.0, 8000);
        QCOMPARE(currentText(QStringLiteral("lower")), QStringLiteral("Anna"));
        QCOMPARE(m_exec->tlState(QStringLiteral("r"), QStringLiteral("lower")), QStringLiteral("A"));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::OnAir);
        // Advance after Take: the cursor is on page 2.
        QCOMPARE(m_project.playlists[0].cursor, b.id);

        // Take page 2: same layer, A → B (GOTO_TRIO), page 1 is no longer on air.
        r = op(runner, PlaylistRunner::Op::Take);
        QVERIFY2(r.ok, qPrintable(r.error));
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("lower")), 2.0, 8000);
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("lower")), QStringLiteral("SCENE*/%1/name_b").arg(kFolder), 8000);
        QCOMPARE(currentText(QStringLiteral("lower")), QStringLiteral("Bob"));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
        QCOMPARE(m_exec->state(b.id).kind, StateKind::OnAir);

        // Take page 3 on the other layer; the first layer stays.
        r = op(runner, PlaylistRunner::Op::Take);
        QVERIFY2(r.ok, qPrintable(r.error));
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("bug")), 1.0, 8000);
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("bug")), QStringLiteral("SCENE*/%1/logo").arg(kFolder), 8000);
        QCOMPARE(layerTime(QStringLiteral("lower")), 2.0);
        QCOMPARE(m_exec->tlLayersOnAir().size(), 2);
        QCOMPARE(currentText(QStringLiteral("bug")), QStringLiteral("Logo"));

        // Update page 3: the field only, on the visible copy.
        m_project.playlists[0].pages[2].data.insert(QStringLiteral("values"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Live")}});
        r = op(runner, PlaylistRunner::Op::Update, c.id);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(currentText(QStringLiteral("bug")), QStringLiteral("Live"));
        QCOMPARE(layerTime(QStringLiteral("bug")), 1.0);

        // Continue page 3: Toggle's continue on the layer.
        r = op(runner, PlaylistRunner::Op::Continue, c.id);
        QVERIFY2(r.ok, qPrintable(r.error));

        // A state that is no neighbour of the layer's (B → A is, O → B is not): page 1 again works
        // (B → A in reverse).
        r = op(runner, PlaylistRunner::Op::Take, a.id);
        QVERIFY2(r.ok, qPrintable(r.error));
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("lower")), 1.0, 8000);
        QCOMPARE(currentText(QStringLiteral("lower")), QStringLiteral("Anna"));

        // Take Out page 1's layer: the empty object comes in at O.
        r = op(runner, PlaylistRunner::Op::Out, a.id);
        QVERIFY2(r.ok, qPrintable(r.error));
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("lower")), 0.0, 8000);
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("lower")), QString(), 8000);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
        QCOMPARE(m_exec->tlState(QStringLiteral("r"), QStringLiteral("lower")), QStringLiteral("O"));
        // Now O → B is not possible: refused before sending.
        const int before = int(m_sent.size());
        r = op(runner, PlaylistRunner::Op::Take, b.id);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("neighbours")), qPrintable(r.error));
        QCOMPARE(int(m_sent.size()), before);

        // Take Out All: the bug layer goes out too.
        r = op(runner, PlaylistRunner::Op::OutAll);
        QVERIFY2(r.ok, qPrintable(r.error));
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("bug")), 0.0, 8000);
        QCOMPARE(m_exec->tlLayersOnAir().size(), 0);

        // Only Viz commands were sent (no OBC-only command, no ControlObject*in on a loaded copy).
        for (const QString &cmd : std::as_const(m_sent)) {
            QVERIFY2(!cmd.contains(QLatin1String("OBC_")), qPrintable(cmd));
            QVERIFY2(!cmd.contains(QLatin1String("ControlObject*in")), qPrintable(cmd));
        }
        QVERIFY(m_sent.contains(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$lower GOTO_TRIO $A $B")));
    }

    void initializeResets()
    {
        // A take, then Initialize: every layer back to O without animation.
        Playlist &pl = m_project.playlists[0];
        PlaylistRunner runner(m_exec, m_pool, [this] { return &m_project; });
        Result r = op(runner, PlaylistRunner::Op::Take, pl.pages[0].id);
        QVERIFY2(r.ok, qPrintable(r.error));
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("lower")), 1.0, 8000);
        r = op(runner, PlaylistRunner::Op::Initialize);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(layerTime(QStringLiteral("lower")), 0.0);
        QCOMPARE(m_exec->tlState(QStringLiteral("r"), QStringLiteral("lower")), QStringLiteral("O"));
        QCOMPARE(m_exec->state(pl.pages[0].id).kind, StateKind::Idle);
        // A Scene Out on the main layer forgets the master: the next take loads it again.
        Action out = Action::create(ActionType::SceneOut);
        auto done = std::make_shared<bool>(false);
        m_exec->trigger(out, Verb::Execute, [done](bool, const QString &) { *done = true; });
        QVERIFY(QTest::qWaitFor([done] { return *done; }, 10000));
        QCOMPARE(m_exec->tlMaster(QStringLiteral("r")), QString());
        r = op(runner, PlaylistRunner::Op::Take, pl.pages[0].id);
        QVERIFY2(r.ok, qPrintable(r.error));
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("lower")), 1.0, 8000);
        QCOMPARE(m_renderer.state(), QProcess::Running);
    }

    void carouselAndFilterContinues()
    {
        // CT§13.1c: a carousel over a group of the two `lower` pages loops A → B → A on the renderer.
        Playlist &pl = m_project.playlists[0];
        const QString a = pl.pages[0].id, b = pl.pages[1].id;
        playlist::addGroup(pl, QStringLiteral("Lower"), {a, b});
        pl.carouselDuration = 2.0; // longer than the 1 s animations, so each object becomes `current`
        PlaylistRunner runner(m_exec, m_pool, [this] { return &m_project; });
        const PlaylistRunner::Result started = runner.startCarousel(QStringLiteral("Show"), QStringLiteral("Lower"), a);
        QVERIFY2(started.started, qPrintable(started.error));
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("lower")), QStringLiteral("SCENE*/%1/name_b").arg(kFolder), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("lower")), 2.0, 8000);
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("lower")), QStringLiteral("SCENE*/%1/name_a").arg(kFolder), 10000);
        QVERIFY(runner.carousel(QStringLiteral("Show")).running);
        QVERIFY(runner.carousel(QStringLiteral("Show")).stopReason.isEmpty());
        // Take Out All stops it; the layer goes to O and stays there.
        Result r = op(runner, PlaylistRunner::Op::OutAll);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(!runner.carousel(QStringLiteral("Show")).running);
        QTRY_COMPARE_WITH_TIMEOUT(layerTime(QStringLiteral("lower")), 0.0, 8000);
        QTest::qWait(1500);
        QCOMPARE(current(QStringLiteral("lower")), QString());

        // CT§12.2 Filter Continues: Read fields reads it; Continue is not sent while the object is on the layer.
        makeObject(QStringLiteral("name_f"), QStringLiteral("lower"), QStringLiteral("A"), QStringLiteral("Filtered"), true);
        Page f = readPage(QStringLiteral("2000"), QStringLiteral("name_f"));
        QVERIFY(tl::info(f.action()).cancelContinues);
        const QString fid = playlist::add(pl, f);
        r = op(runner, PlaylistRunner::Op::Take, fid);
        QVERIFY2(r.ok, qPrintable(r.error));
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("lower")), QStringLiteral("SCENE*/%1/name_f").arg(kFolder), 8000);
        QVERIFY(!runner.can(*pl.page(fid), PlaylistRunner::Op::Continue));
        const int before = int(m_sent.size());
        r = op(runner, PlaylistRunner::Op::Continue, fid);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("Filter Continues")), qPrintable(r.error));
        QCOMPARE(int(m_sent.size()), before);
        QCOMPARE(m_exec->state(fid).kind, StateKind::OnAir);
        // Page 1 (same state, unfiltered) takes the layer: Continue goes out again.
        r = op(runner, PlaylistRunner::Op::Take, a);
        QVERIFY2(r.ok, qPrintable(r.error));
        QTRY_COMPARE_WITH_TIMEOUT(current(QStringLiteral("lower")), QStringLiteral("SCENE*/%1/name_a").arg(kFolder), 8000);
        r = op(runner, PlaylistRunner::Op::Continue, fid);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(m_sent.contains(QStringLiteral("RENDERER*MAIN_LAYER*TREE*$lower*FUNCTION*Toggle*continue INVOKE")));
        QVERIFY(op(runner, PlaylistRunner::Op::OutAll).ok);
        QCOMPARE(m_renderer.state(), QProcess::Running);
    }
};

QTEST_GUILESS_MAIN(TstControlTlRenderer)
#include "tst_control_tl_renderer.moc"
