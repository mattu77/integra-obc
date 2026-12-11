// OBC Control against a real obc-renderer (specs/control/README.md CT§10
// tst_control_renderer, C1 types): `obc-renderer --headless --offline --asset-dir`
// on free ports, its scenes made by OBC itself through the command port (SCENE NEW,
// a director with keys, SCENE SAVE_AS into the asset folder) — no recorded or user
// content. Scene Loader Take / Load / Out, Director, Command and an Action Group
// run through ControlExecutor; the renderer's state is read back on 6100. The
// Director editor's lists (SceneQueries): the directors of a saved scene loaded
// into memory only, a sub-director, the stop / tag names.
// C2: a template scene made the same way (a group with a ControlObject added by a
// ControlText on its V4 text, a classic text, an Omo with three children, a container
// with an image imported by the test from a PNG it writes, one with an Alpha function
// and one without): Text (V4 and classic), Visibility (On, Off, TOGGLE, DUAL),
// Transformation, Alpha (the missing-function error, nothing added), Omo, Image,
// Camera, the scene tree for Pick…, and the Template (Read fields, Execute with the
// load, a line break and quotes in a value, a wrong field id, Update, Out).
// Notes C2.1: Scene Out (one layer, all layers), live edits read the scene's values
// with GET first and Reset puts them back (Alpha, Transformation, V4 text), and Cleanup
// Renderer (every command answered without error; the layers empty; a scene changed
// by actions loads unchanged from storage afterwards).
#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "LivePreview.h"
#include "SceneQueries.h"
#include "TemplateFields.h"

#include <QDir>
#include <QImage>
#include <QJsonArray>
#include <QElapsedTimer>
#include <QProcess>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace obc::control;

namespace {
const QString kFolder = QStringLiteral("obc-control-test");

// A blocking `<id> <command>\0` client for the checks (broadcasts skipped).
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

class TstControlRenderer : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QProcess m_renderer;
    quint16 m_port = 0;
    QString m_output;
    Probe m_probe;
    EnginePool *m_pool = nullptr;
    ControlExecutor *m_exec = nullptr;

    struct Result {
        bool done = false, ok = false;
        QString error;
    };
    Result run(const Action &a, Verb v)
    {
        auto r = std::make_shared<Result>();
        m_exec->trigger(a, v, [r](bool ok, const QString &e) {
            r->done = true;
            r->ok = ok;
            r->error = e;
        });
        (void)QTest::qWaitFor([r] { return r->done; }, 30000);
        return *r;
    }

    // A scene with a top-level director `Main` (a position key at 0 and 1 s) and `Second`.
    void makeScene(const QString &name)
    {
        const QString s = m_probe.command(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        QVERIFY2(s.startsWith(u'#'), qPrintable(s));
        QCOMPARE(m_probe.command(s + QStringLiteral("*STAGE ADD Main")), QString());
        QCOMPARE(m_probe.command(s + QStringLiteral("*STAGE ADD Second")), QString());
        const QString c = m_probe.command(s + QStringLiteral("*TREE CREATE TOP"));
        QVERIFY2(c.startsWith(u'#'), qPrintable(c));
        const QString ch = m_probe.command(c + QStringLiteral("*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION Main"));
        QVERIFY2(ch.startsWith(u'#'), qPrintable(ch));
        QVERIFY(m_probe.command(ch + QStringLiteral(" ADD_VALUE 0 0 0 0")).startsWith(u'#'));
        QVERIFY(m_probe.command(ch + QStringLiteral(" ADD_VALUE 1 100 0 0")).startsWith(u'#'));
        const QString uuid = m_probe.command(QStringLiteral("SCENE SAVE_AS \"%1\" \"/%2/%3\"").arg(s, kFolder, name));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
    }

    // `Main` with a sub-director `Sub`, a stop `pilot1` at 0.5 s and a tag `tagA` at 1 s;
    // `Second` without events.
    void makeDirectorScene(const QString &name)
    {
        const QString s = m_probe.command(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        QVERIFY2(s.startsWith(u'#'), qPrintable(s));
        for (const char *d : {"Main", "Second", "Sub"})
            QCOMPARE(m_probe.command(s + QStringLiteral("*STAGE ADD ") + QLatin1String(d)), QString());
        const auto handleOf = [&](const QString &dir) {
            const QString all = m_probe.command(s + QStringLiteral("*STAGE GET_ALL_DIRECTORS"));
            for (const DirectorInfo &d : parseAllDirectors(all))
                if (d.name == dir)
                    return d.handle;
            return QString();
        };
        const QString main = handleOf(QStringLiteral("Main")), sub = handleOf(QStringLiteral("Sub"));
        QVERIFY(!main.isEmpty() && !sub.isEmpty());
        // A sub-director (A§3.3): copied under Main, the top-level one deleted.
        const QString moved = m_probe.command(QStringLiteral("%1*STAGE COPY_DIRECTOR %2 %3 UNDER 0 Sub").arg(s, sub, main));
        QVERIFY2(moved.startsWith(u'#'), qPrintable(moved));
        QCOMPARE(m_probe.command(QStringLiteral("%1*STAGE DELETE_DIRECTOR %2").arg(s, sub)), QString());
        const QString c = m_probe.command(s + QStringLiteral("*TREE CREATE TOP"));
        const QString ch = m_probe.command(c + QStringLiteral("*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION Main"));
        QVERIFY2(ch.startsWith(u'#'), qPrintable(ch));
        QVERIFY(m_probe.command(ch + QStringLiteral(" ADD_VALUE 0 0 0 0")).startsWith(u'#'));
        QVERIFY(m_probe.command(ch + QStringLiteral(" ADD_VALUE 2 100 0 0")).startsWith(u'#'));
        QVERIFY(m_probe.command(main + QStringLiteral("*EVENT ADD_AT_TIME 0.5 pilot1 STOP")).startsWith(u'#'));
        QVERIFY(m_probe.command(main + QStringLiteral("*EVENT ADD_AT_TIME 1 tagA TAG")).startsWith(u'#'));
        const QString uuid = m_probe.command(QStringLiteral("SCENE SAVE_AS \"%1\" \"/%2/%3\"").arg(s, kFolder, name));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
    }

    // The C2 template scene (see the file comment); two images in the folder.
    void makeTemplateScene(const QString &name)
    {
        for (const char *img : {"red", "blue"}) {
            QImage pic(8, 8, QImage::Format_RGB32);
            pic.fill(QLatin1String(img) == QLatin1String("red") ? Qt::red : Qt::blue);
            const QString file = m_dir.filePath(QLatin1String(img) + QStringLiteral(".png"));
            QVERIFY(pic.save(file));
            QCOMPARE(m_probe.command(QStringLiteral("IMAGE IMPORT \"/%1\" %2 \"%3\" NONE").arg(kFolder, QLatin1String(img), file)),
                     QStringLiteral("IMAGE*%1/%2").arg(kFolder, QLatin1String(img)));
        }
        const QString s = m_probe.command(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        QVERIFY2(s.startsWith(u'#'), qPrintable(s));
        QCOMPARE(m_probe.command(s + QStringLiteral("*STAGE ADD Main")), QString());
        const auto child = [&](const QString &parent, const QString &nm) {
            const QString c = parent.isEmpty() ? m_probe.command(s + QStringLiteral("*TREE CREATE TOP"))
                                               : m_probe.command(s + QStringLiteral("*TREE CREATE DOWN ") + parent);
            [&] { QVERIFY2(c.startsWith(u'#'), qPrintable(c)); }();
            m_probe.command(c + QStringLiteral("*NAME SET ") + nm);
            return c;
        };
        const QString group = child({}, QStringLiteral("Group"));
        const QString ch = m_probe.command(group + QStringLiteral("*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION Main"));
        QVERIFY2(ch.startsWith(u'#'), qPrintable(ch));
        QVERIFY(m_probe.command(ch + QStringLiteral(" ADD_VALUE 0 0 0 0")).startsWith(u'#'));
        QVERIFY(m_probe.command(ch + QStringLiteral(" ADD_VALUE 2 10 0 0")).startsWith(u'#'));
        // CREATE DOWN puts a new child first: make them in reverse order.
        const QString noAlpha = child(group, QStringLiteral("NoAlpha"));
        const QString logo = child(group, QStringLiteral("Logo"));
        QCOMPARE(m_probe.command(logo + QStringLiteral("*ALPHA SET ALPHA*ALPHA")), QString());
        const QString pic = child(group, QStringLiteral("Pic"));
        QCOMPARE(m_probe.command(pic + QStringLiteral("*IMAGE SET IMAGE*/") + kFolder + QStringLiteral("/red")), QString());
        const QString omo = child(group, QStringLiteral("Switch"));
        QCOMPARE(m_probe.command(omo + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Omo")), QString());
        for (int i = 0; i < 3; ++i)
            child(omo, QStringLiteral("opt%1").arg(2 - i));
        const QString classic = child(group, QStringLiteral("Classic"));
        QCOMPARE(m_probe.command(classic + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT")), QString());
        const QString title = child(group, QStringLiteral("Title"));
        QCOMPARE(m_probe.command(title + QStringLiteral("*GEOM SET BUILT_IN*GEOM*TEXT")), QString());
        QCOMPARE(m_probe.command(title + QStringLiteral("*GEOM*UTF8_TEXT SET Default title")), QString());
        // PCT§1: the ControlText's ControlObject goes on the parent (Group).
        QCOMPARE(m_probe.command(title + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlText")), QString());
        QCOMPARE(m_probe.command(title + QStringLiteral("*FUNCTION*ControlText*field_id SET title")), QString());
        QCOMPARE(m_probe.command(group + QStringLiteral("*FUNCTION GET")), QStringLiteral("FUNCTION*ControlObject"));
        const QString uuid = m_probe.command(QStringLiteral("SCENE SAVE_AS \"%1\" \"/%2/%3\"").arg(s, kFolder, name));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
    }

    static Action on(ActionType t, const QStringList &names)
    {
        Action a = Action::create(t);
        setContainerNames(a, names);
        return a;
    }

    DirectorList directors(const QString &scene, const QString &layer = QStringLiteral("MAIN_LAYER"))
    {
        auto out = std::make_shared<DirectorList>();
        auto done = std::make_shared<bool>(false);
        readDirectors(m_pool, scene, layer, this, [out, done](const DirectorList &l) {
            *out = l;
            *done = true;
        });
        (void)QTest::qWaitFor([done] { return *done; }, 30000);
        return *out;
    }

    Action loader(const QString &scene, const QString &layer = QStringLiteral("MAIN_LAYER"))
    {
        Action a = Action::create(ActionType::SceneLoader, scene);
        a.setStr("scene", kFolder + u'/' + scene);
        a.setStr("layer", layer);
        return a;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        const QString assets = m_dir.filePath(QStringLiteral("assets"));
        QVERIFY(QDir().mkpath(assets + u'/' + kFolder)); // SAVE_AS needs the folder
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), m_dir.filePath(QStringLiteral("config")));
        env.insert(QStringLiteral("XDG_STATE_HOME"), m_dir.filePath(QStringLiteral("state")));
        env.insert(QStringLiteral("XDG_DATA_HOME"), m_dir.filePath(QStringLiteral("data")));
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        m_renderer.setProcessEnvironment(env);
        m_renderer.setProcessChannelMode(QProcess::MergedChannels);
        // Free ports everywhere (never 6100, 6999, the MUX or GFX ports), loopback only.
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
        QVERIFY(m_probe.command(QStringLiteral("MAIN VERSION")).startsWith(QLatin1String("Version:")));
        makeScene(QStringLiteral("take"));
        makeScene(QStringLiteral("second scene"));
        makeDirectorScene(QStringLiteral("directors"));
        makeTemplateScene(QStringLiteral("template"));

        m_pool = new EnginePool(this);
        EngineSetup setup;
        setup.engines << EngineDef{QStringLiteral("r"), QStringLiteral("Renderer"), QStringLiteral("127.0.0.1"), m_port, true};
        setup.channels << ChannelDef{QStringLiteral("Program"), ChannelRole::Program, {QStringLiteral("r")}};
        m_pool->apply(setup);
        m_exec = new ControlExecutor(m_pool, this);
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

    void sceneLoaderTakeAndOut()
    {
        const Action a = loader(QStringLiteral("take"));
        const Result r = run(a, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::OnAir);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT_LOCATION_PATH")), QStringLiteral("SCENE*") + kFolder + QStringLiteral("/take"));
        QVERIFY(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Main GET_STATUS")).startsWith(QLatin1String("RUNNING")));
        QVERIFY2(run(a, Verb::Continue).ok, "Continue");
        const Result out = run(a, Verb::Out);
        QVERIFY2(out.ok, qPrintable(out.error));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT")), QString());
    }

    void sceneLoaderLoadWithSpace()
    {
        Action a = loader(QStringLiteral("second scene"), QStringLiteral("FRONT_LAYER"));
        a.setStr("mode", QStringLiteral("load"));
        const Result r = run(a, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*FRONT_LAYER GET_OBJECT_LOCATION_PATH")),
                 QStringLiteral("SCENE*") + kFolder + QStringLiteral("/second scene"));
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*FRONT_LAYER*STAGE*DIRECTOR*Main*TIME GET")).toDouble(), 0.0);
        QVERIFY(m_probe.command(QStringLiteral("RENDERER*FRONT_LAYER*STAGE*DIRECTOR*Main GET_STATUS")).startsWith(QLatin1String("STOP")));
        QVERIFY(run(a, Verb::Out).ok);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*FRONT_LAYER GET_OBJECT")), QString());
    }

    void sceneLoaderMissingScene()
    {
        const Action a = loader(QStringLiteral("not there"));
        const Result r = run(a, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("ERROR")), qPrintable(r.error));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Error);
    }

    void director()
    {
        QVERIFY(run(loader(QStringLiteral("take")), Verb::Execute).ok);
        Action d = Action::create(ActionType::Director);
        d.setStr("director", QStringLiteral("Main"));
        d.setStr("op", QStringLiteral("SHOW"));
        d.setNumber("time", 0.5);
        Result r = run(d, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Main*TIME GET")).toDouble(), 0.5);
        // The whole stage.
        d.setStr("director", QString());
        d.setNumber("time", 1);
        QVERIFY(run(d, Verb::Execute).ok);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Main*TIME GET")).toDouble(), 1.0);
        d.setStr("director", QStringLiteral("Main"));
        d.setStr("op", QStringLiteral("START REVERSE"));
        QVERIFY(run(d, Verb::Execute).ok);
        QVERIFY(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Main GET_STATUS")).startsWith(QLatin1String("RUNNING")));
        d.setStr("op", QStringLiteral("STOP"));
        QVERIFY(run(d, Verb::Execute).ok);
        QVERIFY(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Main GET_STATUS")).startsWith(QLatin1String("STOP")));
        QVERIFY(run(d, Verb::Continue).ok);
        // A director the scene does not have: the renderer's error on the tile.
        d.setStr("director", QStringLiteral("Nope"));
        r = run(d, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("invalid location")), qPrintable(r.error));
        QCOMPARE(m_exec->state(d.id).kind, StateKind::Error);
        QVERIFY(run(loader(QStringLiteral("take")), Verb::Out).ok);
    }

    // CT§4 Director: the editor's lists, read through the engine (SceneQueries).
    void directorList()
    {
        for (const char *l : {"FRONT_LAYER", "MAIN_LAYER", "BACK_LAYER"})
            QCOMPARE(m_probe.command(QStringLiteral("RENDERER*%1 GET_OBJECT").arg(QLatin1String(l))), QString());
        DirectorList l = directors(QStringLiteral("/") + kFolder + QStringLiteral("/directors"));
        QVERIFY2(l.ok, qPrintable(l.error));
        QCOMPARE(l.engine, QStringLiteral("Renderer"));
        QVERIFY(l.source.startsWith(u'#'));
        QStringList names;
        for (const DirectorInfo &d : l.directors)
            names << d.name;
        QVERIFY2(names.contains(QStringLiteral("Main")) && names.contains(QStringLiteral("Second")) && names.contains(QStringLiteral("$Main$Sub")),
                 qPrintable(names.join(u',')));
        for (const DirectorInfo &d : l.directors) {
            if (d.name == QLatin1String("Main")) {
                QCOMPARE(d.stops, QStringList{QStringLiteral("pilot1")});
                QCOMPARE(d.tags, QStringList{QStringLiteral("tagA")});
                QCOMPARE(d.depth, 0);
            } else if (d.name == QLatin1String("$Main$Sub")) {
                QCOMPARE(d.depth, 1);
            } else {
                QVERIFY(d.stops.isEmpty() && d.tags.isEmpty());
            }
        }
        // Loaded into memory only: no layer shows it.
        for (const char *ly : {"FRONT_LAYER", "MAIN_LAYER", "BACK_LAYER"})
            QCOMPARE(m_probe.command(QStringLiteral("RENDERER*%1 GET_OBJECT").arg(QLatin1String(ly))), QString());
        // No scene: the scene on the layer — nothing there is an error.
        l = directors(QString());
        QVERIFY(!l.ok);
        QVERIFY2(l.error.contains(QLatin1String("MAIN_LAYER")), qPrintable(l.error));
        // A missing scene.
        l = directors(kFolder + QStringLiteral("/not there"));
        QVERIFY(!l.ok);
        // The scene on the layer, and the names work as Director actions there.
        Action take = loader(QStringLiteral("directors"));
        take.setStr("mode", QStringLiteral("load"));
        QVERIFY(run(take, Verb::Execute).ok);
        l = directors(QString());
        QVERIFY2(l.ok, qPrintable(l.error));
        QCOMPARE(l.source, QStringLiteral("RENDERER*MAIN_LAYER"));
        QCOMPARE(l.directors.size(), names.size());
        Action d = Action::create(ActionType::Director);
        d.setStr("director", QStringLiteral("$Main$Sub"));
        d.setStr("op", QStringLiteral("START"));
        Result r = run(d, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        d.setStr("op", QStringLiteral("STOP"));
        QVERIFY(run(d, Verb::Execute).ok);
        d.setStr("director", QStringLiteral("Main"));
        d.setStr("op", QStringLiteral("GOTO"));
        d.setStr("from", QStringLiteral("pilot1"));
        d.setStr("to", QStringLiteral("tagA"));
        r = run(d, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(run(take, Verb::Out).ok);
    }

    // C2 container actions on the scene on MAIN (CT§4, as verified, notes C2).
    void containerActions()
    {
        const Action take = loader(QStringLiteral("template"));
        QVERIFY(run(take, Verb::Execute).ok);
        const QString G = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Group");
        // Text: V4 (GEOM*UTF8_TEXT) and classic (GEOM*TEXT), chosen by OBJECT_TYPE.
        Action text = on(ActionType::Text, {QStringLiteral("Group"), QStringLiteral("Title")});
        text.setStr("text", QStringLiteral("Zażółć \"V4\" {x}"));
        Result r = run(text, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*GEOM*UTF8_TEXT GET")), QStringLiteral("Zażółć \"V4\" {x}"));
        text.setStr("text", QStringLiteral("two\nlines"));
        QVERIFY(run(text, Verb::Update).ok);
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*GEOM*UTF8_TEXT GET")), QStringLiteral("two\nlines"));
        Action classic = on(ActionType::Text, {QStringLiteral("Classic")}); // a single name: the first of that name
        classic.setStr("text", QStringLiteral("Classic words"));
        r = run(classic, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Classic*GEOM*TEXT GET")), QStringLiteral("Classic words\n"));
        // A container without a text geometry.
        r = run(on(ActionType::Text, {QStringLiteral("Group"), QStringLiteral("Logo")}), Verb::Execute);
        QVERIFY(!r.ok);

        // Visibility: Off, On, TOGGLE twice, DUAL.
        Action vis = on(ActionType::Visibility, {QStringLiteral("Group"), QStringLiteral("Title")});
        vis.setStr("mode", QStringLiteral("off"));
        QVERIFY(run(vis, Verb::Execute).ok);
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*ACTIVE GET")), QStringLiteral("0"));
        vis.setStr("mode", QStringLiteral("toggle"));
        QVERIFY(run(vis, Verb::Execute).ok);
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*ACTIVE GET")), QStringLiteral("1"));
        QVERIFY(run(vis, Verb::Execute).ok);
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*ACTIVE GET")), QStringLiteral("0"));
        vis.setStr("mode", QStringLiteral("dual"));
        QVERIFY(run(vis, Verb::Execute).ok);
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*ACTIVE GET")), QStringLiteral("1"));
        QVERIFY(run(vis, Verb::Continue).ok);
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*ACTIVE GET")), QStringLiteral("0"));
        vis.setStr("mode", QStringLiteral("on"));
        QVERIFY(run(vis, Verb::Execute).ok);
        // A path the scene does not have.
        r = run(on(ActionType::Visibility, {QStringLiteral("Group"), QStringLiteral("Nope")}), Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("invalid location")), qPrintable(r.error));

        // Transformation.
        Action tr = on(ActionType::Transformation, {QStringLiteral("Group"), QStringLiteral("Pic")});
        tr.data.insert(QStringLiteral("position"), QJsonArray{1, 2, 3});
        tr.data.insert(QStringLiteral("rotation"), QJsonArray{0, 0, 45});
        tr.data.insert(QStringLiteral("scaling"), QJsonArray{2, 2, 2});
        tr.setFlag("useRotation", true);
        tr.setFlag("useScaling", true);
        r = run(tr, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Pic*TRANSFORMATION*POSITION GET")), QStringLiteral("1.000000 2.000000 3.000000"));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Pic*TRANSFORMATION*ROTATION GET")), QStringLiteral("0.000000 0.000000 45.000000"));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Pic*TRANSFORMATION*SCALING GET")), QStringLiteral("2.000000 2.000000 2.000000"));

        // Alpha: on a container with the function; without one the renderer's error, nothing added.
        Action alpha = on(ActionType::Alpha, {QStringLiteral("Group"), QStringLiteral("Logo")});
        alpha.setNumber("alpha", 40);
        r = run(alpha, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Logo*ALPHA*ALPHA GET")).toDouble(), 40.0);
        setContainerNames(alpha, {QStringLiteral("Group"), QStringLiteral("NoAlpha")});
        r = run(alpha, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("at location <ALPHA>")), qPrintable(r.error));
        QVERIFY(m_probe.command(G + QStringLiteral("$NoAlpha*ALPHA*ALPHA GET")).startsWith(QLatin1String("ERROR")));

        // Omo.
        Action omo = on(ActionType::Omo, {QStringLiteral("Group"), QStringLiteral("Switch")});
        omo.setNumber("value", 2);
        r = run(omo, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Switch*FUNCTION*Omo*vis_con GET")), QStringLiteral("2"));

        // Image: the container's texture image; a container without a texture errors.
        Action img = on(ActionType::Image, {QStringLiteral("Group"), QStringLiteral("Pic")});
        img.setStr("image", QStringLiteral("/") + kFolder + QStringLiteral("/blue"));
        r = run(img, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Pic*TEXTURE*IMAGE GET")), QStringLiteral("IMAGE*%1/blue").arg(kFolder));
        img.setStr("image", kFolder + QStringLiteral("/not there"));
        QVERIFY(!run(img, Verb::Execute).ok);
        setContainerNames(img, {QStringLiteral("Group"), QStringLiteral("Logo")});
        img.setStr("image", kFolder + QStringLiteral("/red"));
        r = run(img, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("TEXTURE")), qPrintable(r.error));

        // Camera.
        Action cam = Action::create(ActionType::Camera);
        cam.setNumber("camera", 3);
        r = run(cam, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*CURRENT_CAMERA GET")), QStringLiteral("3"));
        QVERIFY(run(take, Verb::Out).ok);
        // On an empty layer every container action fails with the renderer's error.
        r = run(vis, Verb::Execute);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("MAIN_LAYER")), qPrintable(r.error));
    }

    // Pick… (CT§6): the tree of the saved scene, loaded into memory only.
    void sceneTree()
    {
        auto out = std::make_shared<SceneTree>();
        auto done = std::make_shared<bool>(false);
        readTree(m_pool, kFolder + QStringLiteral("/template"), QStringLiteral("MAIN_LAYER"), this, [out, done](const SceneTree &t) {
            *out = t;
            *done = true;
        });
        QVERIFY(QTest::qWaitFor([done] { return *done; }, 30000));
        QVERIFY2(out->ok, qPrintable(out->error));
        QHash<QString, TreeNode> byPath;
        for (const TreeNode &n : out->nodes)
            byPath.insert(containerPathText(n.names), n);
        QVERIFY2(byPath.contains(QStringLiteral("$Group$Title")), qPrintable(QStringList(byPath.keys()).join(u' ')));
        QVERIFY(byPath.value(QStringLiteral("$Group")).functions.contains(QStringLiteral("ControlObject")));
        QVERIFY(byPath.value(QStringLiteral("$Group$Switch")).functions.contains(QStringLiteral("Omo")));
        QVERIFY(byPath.contains(QStringLiteral("$Group$Switch$opt0")));
        QVERIFY(byPath.value(QStringLiteral("$Group$Title")).hasGeometry);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT")), QString());
    }

    // CT§5: Read fields, Execute (load, fields, START), a wrong field, Update, Out.
    void templateAction()
    {
        auto out = std::make_shared<TemplateRead>();
        auto done = std::make_shared<bool>(false);
        readTemplate(m_pool, kFolder + QStringLiteral("/template"), {}, this, [out, done](const TemplateRead &t) {
            *out = t;
            *done = true;
        });
        QVERIFY(QTest::qWaitFor([done] { return *done; }, 30000));
        QVERIFY2(out->ok, qPrintable(out->error));
        QCOMPARE(out->controlObject, QStringList{QStringLiteral("Group")});
        QCOMPARE(out->fields.size(), 1);
        QCOMPARE(out->fields[0].id, QStringLiteral("title"));
        QCOMPARE(out->fields[0].type, QStringLiteral("text"));
        QCOMPARE(out->fields[0].description, QStringLiteral("Title"));
        QVERIFY(out->fields[0].singleLine);
        // The scene's current text (the scene stays loaded after the actions above).
        const QString h = m_probe.command(QStringLiteral("SCENE LOAD SCENE*") + kFolder + QStringLiteral("/template"));
        QCOMPARE(out->values.value(QStringLiteral("title")), m_probe.command(h + QStringLiteral("*TREE*$Group$Title*GEOM*UTF8_TEXT GET")));
        QVERIFY(!out->values.value(QStringLiteral("title")).isEmpty());
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT")), QString());

        Action a = Action::create(ActionType::Template, QStringLiteral("Lower"));
        a.setStr("scene", kFolder + QStringLiteral("/template"));
        setContainerNames(a, out->controlObject, "controlObject");
        setTemplateFields(a, out->fields);
        setTemplateValue(a, QStringLiteral("title"), QStringLiteral("Anna \"Ann\"  Nowak\nsecond line"));
        Result r = run(a, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::OnAir);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT_LOCATION_PATH")), QStringLiteral("SCENE*") + kFolder + QStringLiteral("/template"));
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Group$Title*GEOM*UTF8_TEXT GET")), QStringLiteral("Anna \"Ann\"  Nowak\nsecond line"));
        QVERIFY(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Main GET_STATUS")).startsWith(QLatin1String("RUNNING")));
        // Update: the field only.
        setTemplateValue(a, QStringLiteral("title"), QStringLiteral("Updated"));
        QVERIFY(run(a, Verb::Update).ok);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Group$Title*GEOM*UTF8_TEXT GET")), QStringLiteral("Updated"));
        QVERIFY(run(a, Verb::Continue).ok);
        // A field the ControlObject does not have: its error text, no director op.
        QList<TemplateField> fields = out->fields;
        TemplateField bad = fields[0];
        bad.id = QStringLiteral("nope");
        fields.prepend(bad);
        setTemplateFields(a, fields);
        setTemplateValue(a, QStringLiteral("nope"), QStringLiteral("x"));
        r = run(a, Verb::Update);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.startsWith(QLatin1String("ControlObject error.")) && r.error.contains(QLatin1String("'nope'")), qPrintable(r.error));
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Error);
        // Out takes the scene off.
        QVERIFY(run(a, Verb::Out).ok);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT")), QString());
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);
    }

    void command()
    {
        Action c = Action::create(ActionType::Command);
        c.setStr("commands", QStringLiteral("MAIN VERSION\nRENDERER*MAIN_LAYER GET_OBJECT"));
        QVERIFY(run(c, Verb::Execute).ok);
        c.setStr("commands", QStringLiteral("RENDERER*MAIN_LAYER*STAGE START\nMAIN VERSION"));
        const Result r = run(c, Verb::Execute); // an empty layer
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("MAIN_LAYER")), qPrintable(r.error));
    }

    void group()
    {
        Action g = Action::create(ActionType::Group);
        Action take = loader(QStringLiteral("take"), QStringLiteral("BACK_LAYER"));
        Action show = Action::create(ActionType::Director);
        show.setStr("layer", QStringLiteral("BACK_LAYER"));
        show.setStr("director", QStringLiteral("Second"));
        show.setStr("op", QStringLiteral("SHOW"));
        show.setNumber("time", 0.25);
        show.delayMs = 100;
        g.children << take << show;
        const Result r = run(g, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_exec->state(g.id).kind, StateKind::OnAir);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*BACK_LAYER GET_OBJECT_LOCATION_PATH")), QStringLiteral("SCENE*") + kFolder + QStringLiteral("/take"));
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*BACK_LAYER*STAGE*DIRECTOR*Second*TIME GET")).toDouble(), 0.25);
        QVERIFY(run(g, Verb::Out).ok);
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*BACK_LAYER GET_OBJECT")), QString());
        QCOMPARE(m_exec->state(g.id).kind, StateKind::Idle);
    }

    // Notes C2.1: Scene Out.
    void sceneOut()
    {
        QVERIFY(run(loader(QStringLiteral("take")), Verb::Execute).ok);
        QVERIFY(run(loader(QStringLiteral("second scene"), QStringLiteral("FRONT_LAYER")), Verb::Execute).ok);
        Action out = Action::create(ActionType::SceneOut);
        Result r = run(out, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT")), QString());
        QVERIFY(m_probe.command(QStringLiteral("RENDERER*FRONT_LAYER GET_OBJECT")).startsWith(u'#'));
        QVERIFY(run(loader(QStringLiteral("take"), QStringLiteral("BACK_LAYER")), Verb::Execute).ok);
        out.setFlag("allLayers", true);
        r = run(out, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        for (const char *l : {"FRONT_LAYER", "MAIN_LAYER", "BACK_LAYER"})
            QCOMPARE(m_probe.command(QStringLiteral("RENDERER*%1 GET_OBJECT").arg(QLatin1String(l))), QString());
        // An empty layer: no error.
        QVERIFY(run(out, Verb::Execute).ok);
    }

    // Notes C2.1: live edits read the values first; Reset restores what GET read.
    void liveEditAndReset()
    {
        QVERIFY(run(loader(QStringLiteral("template")), Verb::Execute).ok);
        const QString G = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Group");
        LivePreview live(m_pool);
        live.setDelay(20);
        QCOMPARE(live.channel(), QStringLiteral("Program"));
        QSignalSpy read(&live, &LivePreview::defaultsRead);
        QSignalSpy finished(&live, &LivePreview::done);
        const auto edit = [&](Action &a, const std::function<void(Action &)> &change) {
            Action b = a;
            change(b);
            live.edited(a, b);
            [&] { QVERIFY(finished.wait(10000)); }();
            if (!read.isEmpty() && read.last().at(0).toString() == b.id)
                b.data.insert(QStringLiteral("sceneDefaults"), read.last().at(1).toJsonObject());
            a = b;
        };
        // Alpha.
        const double alpha0 = m_probe.command(G + QStringLiteral("$Logo*ALPHA*ALPHA GET")).toDouble();
        Action al = on(ActionType::Alpha, {QStringLiteral("Group"), QStringLiteral("Logo")});
        al.setNumber("alpha", alpha0);
        edit(al, [](Action &x) { x.setNumber("alpha", 12); });
        QCOMPARE(m_probe.command(G + QStringLiteral("$Logo*ALPHA*ALPHA GET")).toDouble(), 12.0);
        QVERIFY(hasSceneDefaults(al));
        edit(al, [](Action &x) { x.setNumber("alpha", 33); });
        QCOMPARE(m_probe.command(G + QStringLiteral("$Logo*ALPHA*ALPHA GET")).toDouble(), 33.0);
        edit(al, [](Action &x) { QVERIFY(applySceneDefaults(x)); });
        QCOMPARE(m_probe.command(G + QStringLiteral("$Logo*ALPHA*ALPHA GET")).toDouble(), alpha0);
        // Transformation (position).
        const QString pos0 = m_probe.command(G + QStringLiteral("$Pic*TRANSFORMATION*POSITION GET"));
        Action tr = on(ActionType::Transformation, {QStringLiteral("Group"), QStringLiteral("Pic")});
        edit(tr, [](Action &x) { x.data.insert(QStringLiteral("position"), QJsonArray{7, 8, 9}); });
        QCOMPARE(m_probe.command(G + QStringLiteral("$Pic*TRANSFORMATION*POSITION GET")), QStringLiteral("7.000000 8.000000 9.000000"));
        edit(tr, [](Action &x) { QVERIFY(applySceneDefaults(x)); });
        QCOMPARE(m_probe.command(G + QStringLiteral("$Pic*TRANSFORMATION*POSITION GET")), pos0);
        // V4 text (OBJECT_TYPE, then UTF8_TEXT GET).
        const QString text0 = m_probe.command(G + QStringLiteral("$Title*GEOM*UTF8_TEXT GET"));
        Action tx = on(ActionType::Text, {QStringLiteral("Group"), QStringLiteral("Title")});
        tx.setStr("text", text0);
        edit(tx, [](Action &x) { x.setStr("text", QStringLiteral("Live")); });
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*GEOM*UTF8_TEXT GET")), QStringLiteral("Live"));
        QCOMPARE(tx.data.value(QStringLiteral("sceneDefaults")).toObject().value(QStringLiteral("text")).toString(), text0);
        edit(tx, [](Action &x) { QVERIFY(applySceneDefaults(x)); });
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*GEOM*UTF8_TEXT GET")), text0);
        // A template whose scene is not on the layer: nothing is sent, a hint.
        Action t = Action::create(ActionType::Template);
        t.setStr("scene", kFolder + QStringLiteral("/take"));
        setContainerNames(t, {QStringLiteral("Group")}, "controlObject");
        TemplateField f;
        f.id = QStringLiteral("title");
        f.type = QStringLiteral("text");
        setTemplateFields(t, {f});
        QSignalSpy status(&live, &LivePreview::status);
        edit(t, [](Action &x) { setTemplateValue(x, QStringLiteral("title"), QStringLiteral("Nope")); });
        QVERIFY2(status.last().at(1).toString().contains(QLatin1String("load the scene")), qPrintable(status.last().at(1).toString()));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*GEOM*UTF8_TEXT GET")), text0);
        // Its own scene on the layer: the field is set.
        t.setStr("scene", kFolder + QStringLiteral("/template"));
        edit(t, [](Action &x) { setTemplateValue(x, QStringLiteral("title"), QStringLiteral("Templated")); });
        QCOMPARE(status.last().at(1).toString(), QString());
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*GEOM*UTF8_TEXT GET")), QStringLiteral("Templated"));
        QVERIFY(run(loader(QStringLiteral("template")), Verb::Out).ok);
    }

    // Notes C2.1: Cleanup Renderer.
    void cleanupRenderer()
    {
        const QString G = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Group");
        const Action take = loader(QStringLiteral("template"));
        QVERIFY(run(take, Verb::Execute).ok);
        QVERIFY(run(loader(QStringLiteral("take"), QStringLiteral("FRONT_LAYER")), Verb::Execute).ok);
        QVERIFY(run(loader(QStringLiteral("second scene"), QStringLiteral("BACK_LAYER")), Verb::Execute).ok);
        Action text = on(ActionType::Text, {QStringLiteral("Group"), QStringLiteral("Title")});
        text.setStr("text", QStringLiteral("Changed by an action"));
        QVERIFY(run(text, Verb::Execute).ok);
        Action alpha = on(ActionType::Alpha, {QStringLiteral("Group"), QStringLiteral("Logo")});
        alpha.setNumber("alpha", 5);
        QVERIFY(run(alpha, Verb::Execute).ok);
        const QString before = m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT"));
        QVERIFY(before.startsWith(u'#'));
        QCOMPARE(m_exec->state(take.id).kind, StateKind::OnAir);
        // Every command answered without an error.
        const Action clean = Action::create(ActionType::Cleanup);
        const Result r = run(clean, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        for (const QString &c : cleanupCommands())
            QVERIFY2(!m_probe.command(c).startsWith(QLatin1String("ERROR")), qPrintable(c));
        QCOMPARE(m_exec->state(take.id).kind, StateKind::Idle);
        for (const char *l : {"FRONT_LAYER", "MAIN_LAYER", "BACK_LAYER"})
            QCOMPARE(m_probe.command(QStringLiteral("RENDERER*%1 GET_OBJECT").arg(QLatin1String(l))), QString());
        // The scene was dropped from memory: it loads again, unchanged, from storage.
        QVERIFY(run(take, Verb::Execute).ok);
        const QString after = m_probe.command(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT"));
        QVERIFY(after.startsWith(u'#'));
        QVERIFY2(after != before, qPrintable(after));
        QCOMPARE(m_probe.command(G + QStringLiteral("$Title*GEOM*UTF8_TEXT GET")), QStringLiteral("Default title"));
        QVERIFY(m_probe.command(G + QStringLiteral("$Logo*ALPHA*ALPHA GET")).toDouble() > 5);
        QVERIFY(run(take, Verb::Out).ok);
    }
};

QTEST_GUILESS_MAIN(TstControlRenderer)
#include "tst_control_renderer.moc"
