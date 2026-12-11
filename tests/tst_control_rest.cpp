// OBC Control's REST API (specs/control/README.md CT§8, CT§10 tst_control_rest, notes
// C3a) with QNetworkAccessManager against fake engines: GET /api/status, /api/actions,
// one action by id, by name, by an URL-encoded name and the first match in tab order;
// the verbs (execute, continue, update, out, preview) answering after the replies, an
// ERROR reply (502), verbs a type does not have (409), unknown verbs (400), wrong
// methods (405), a group member running alone On Air; the value fields (GET, PUT with
// numbers / arrays / unknown ids / a bad body, ?send=update); Clean Up All Channels;
// the bearer token (none, wrong, right); the bind address (127.0.0.1 vs all
// interfaces), a port already taken, the body limit, the reply timeout (504) and the
// log entries with the source "REST". Every server runs on a free port.
#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "FakeEngine.h"
#include "RestServer.h"
#include "TemplateFields.h"
#include "TileFields.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

using namespace obc::control;

namespace {

quint16 freePort()
{
    QTcpServer s;
    s.listen(QHostAddress::LocalHost, 0);
    return s.serverPort();
}

struct TestHost : RestHost
{
    Project project;
    bool onAir = false;
    int stores = 0;
    const Project &restProject() const override { return project; }
    bool restOnAir() const override { return onAir; }
    bool restSetFields(const QString &id, const QHash<QString, QString> &values, QString *) override
    {
        Action *a = project.find(id);
        if (!a)
            return false;
        for (auto it = values.begin(); it != values.end(); ++it)
            setFieldValue(*a, it.key(), it.value());
        ++stores;
        return true;
    }
};

struct Reply
{
    int status = 0;
    QByteArray body;
    QJsonObject object() const { return QJsonDocument::fromJson(body).object(); }
    QJsonArray array() const { return QJsonDocument::fromJson(body).array(); }
};

} // namespace

class TstControlRest : public QObject
{
    Q_OBJECT

    FakeEngine *m_pgm = nullptr;
    FakeEngine *m_pvw = nullptr;
    EnginePool *m_pool = nullptr;
    ControlExecutor *m_exec = nullptr;
    RestServer *m_rest = nullptr;
    TestHost m_host;
    QNetworkAccessManager m_net;
    quint16 m_port = 0;
    QString m_cmd, m_bad, m_group, m_child1, m_child2, m_template, m_take, m_dup2;

    EngineSetup setup(bool preview) const
    {
        EngineSetup s;
        s.engines << EngineDef{QStringLiteral("p"), QStringLiteral("PGM"), QStringLiteral("127.0.0.1"), m_pgm->port(), true}
                  << EngineDef{QStringLiteral("v"), QStringLiteral("PVW"), QStringLiteral("127.0.0.1"), m_pvw->port(), true};
        s.channels << ChannelDef{QStringLiteral("Program"), ChannelRole::Program, {QStringLiteral("p")}};
        if (preview)
            s.channels << ChannelDef{QStringLiteral("Preview"), ChannelRole::Preview, {QStringLiteral("v")}};
        return s;
    }

    bool waitConnected()
    {
        return QTest::qWaitFor([this] {
            for (EngineConnection *c : m_pool->connections())
                if (c->state() != EngineConnection::State::Connected)
                    return false;
            return true;
        }, 5000);
    }

    Reply call(const QByteArray &method, const QString &path, const QByteArray &body = {}, const QByteArray &token = {},
               quint16 port = 0, const QString &host = QStringLiteral("127.0.0.1"))
    {
        QUrl url;
        url.setScheme(QStringLiteral("http"));
        url.setHost(host);
        url.setPort(port ? port : m_port);
        // The path as given (already percent-encoded where the test wants it).
        url.setPath(path.section(u'?', 0, 0), QUrl::TolerantMode);
        if (path.contains(u'?'))
            url.setQuery(path.section(u'?', 1));
        QNetworkRequest req(url);
        req.setTransferTimeout(10000);
        if (!body.isEmpty())
            req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/json"));
        if (!token.isEmpty())
            req.setRawHeader("Authorization", token);
        QNetworkReply *r = m_net.sendCustomRequest(req, method, body);
        if (!QTest::qWaitFor([r] { return r->isFinished(); }, 15000))
            return {};
        Reply out;
        out.status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        out.body = r->readAll();
        r->deleteLater();
        return out;
    }

    static QString enc(const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); }

private slots:
    void initTestCase()
    {
        m_pgm = new FakeEngine(this);
        m_pvw = new FakeEngine(this);
        QVERIFY(m_pgm->listen());
        QVERIFY(m_pvw->listen());
        m_pgm->setAnswerUnknownWithEmpty(true);
        m_pvw->setAnswerUnknownWithEmpty(true);
        m_pgm->addReply(QStringLiteral("BAD COMMAND"), QStringLiteral("ERROR <BAD COMMAND > : invalid command BAD"));
        m_pool = new EnginePool(this);
        m_pool->setTimings(200, 3000);
        m_exec = new ControlExecutor(m_pool, this);
        m_pool->apply(setup(true));
        QVERIFY(waitConnected());

        // Tab 1: a command, a failing command, a group with two commands, a template,
        // a scene loader; tab 2: a second action named like the first one.
        Project &p = m_host.project;
        p = Project::createDefault();
        p.tabs[0].name = QStringLiteral("Show");
        Action cmd = Action::create(ActionType::Command, QStringLiteral("Hello world/1"));
        cmd.setStr("commands", QStringLiteral("MAIN VERSION"));
        Action bad = Action::create(ActionType::Command, QStringLiteral("Bad"));
        bad.setStr("commands", QStringLiteral("BAD COMMAND"));
        Action group = Action::create(ActionType::Group, QStringLiteral("Open"));
        Action c1 = Action::create(ActionType::Command, QStringLiteral("First"));
        c1.setStr("commands", QStringLiteral("CHILD ONE"));
        Action c2 = Action::create(ActionType::Command, QStringLiteral("Second"));
        c2.setStr("commands", QStringLiteral("CHILD TWO"));
        group.children << c1 << c2;
        Action tpl = Action::create(ActionType::Template, QStringLiteral("Lower third"));
        tpl.setStr("scene", QStringLiteral("show/lower"));
        setContainerNames(tpl, {QStringLiteral("CO")}, "controlObject");
        TemplateField name, size;
        name.id = QStringLiteral("name");
        name.type = QStringLiteral("text");
        name.description = QStringLiteral("Name");
        size.id = QStringLiteral("pos");
        size.type = QStringLiteral("triplet");
        size.description = QStringLiteral("Position");
        setTemplateFields(tpl, {name, size});
        setTemplateValue(tpl, QStringLiteral("name"), QStringLiteral("Anna"));
        Action take = Action::create(ActionType::SceneLoader, QStringLiteral("Take"));
        take.setStr("scene", QStringLiteral("show/full"));
        p.tabs[0].actions << cmd << bad << group << tpl << take;
        Tab second;
        second.name = QStringLiteral("Other");
        Action dup = Action::create(ActionType::Command, QStringLiteral("Hello world/1"));
        dup.setStr("commands", QStringLiteral("OTHER TAB"));
        Action dup2 = Action::create(ActionType::Command, QStringLiteral("Only here"));
        dup2.setStr("commands", QStringLiteral("ONLY HERE"));
        second.actions << dup << dup2;
        p.tabs << second;
        m_cmd = cmd.id;
        m_bad = bad.id;
        m_group = group.id;
        m_child1 = c1.id;
        m_child2 = c2.id;
        m_template = tpl.id;
        m_take = take.id;
        m_dup2 = dup2.id;

        m_rest = new RestServer(&m_host, m_exec, m_pool, this);
        m_port = freePort();
        RestSettings rs;
        rs.enabled = true;
        rs.port = m_port;
        QVERIFY(m_rest->apply(rs));
        QVERIFY(m_rest->isRunning());
        QCOMPARE(m_rest->port(), m_port);
    }

    void init()
    {
        m_pgm->clearReceived();
        m_pvw->clearReceived();
        m_host.onAir = false;
    }

    void settingsRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings s(dir.filePath(QStringLiteral("rest.ini")), QSettings::IniFormat);
        const RestSettings def = RestSettings::load(s);
        QCOMPARE(def.enabled, false);
        QCOMPARE(def.port, quint16(9200));
        QCOMPARE(def.allInterfaces, false);
        QVERIFY(def.token.isEmpty());
        RestSettings x;
        x.enabled = true;
        x.port = 9311;
        x.allInterfaces = true;
        x.token = QStringLiteral("t0k");
        x.save(s);
        QVERIFY(s.contains(QStringLiteral("control/rest/port")));
        QVERIFY(RestSettings::load(s) == x);
        x.token.clear();
        x.save(s);
        QVERIFY(!s.contains(QStringLiteral("control/rest/token")));
    }

    void status()
    {
        const Reply r = call("GET", QStringLiteral("/api/status"));
        QCOMPARE(r.status, 200);
        const QJsonObject o = r.object();
        QCOMPARE(o.value(QStringLiteral("mode")).toString(), QStringLiteral("builder"));
        QVERIFY(o.contains(QStringLiteral("version")));
        const QJsonArray renderers = o.value(QStringLiteral("renderers")).toArray();
        QCOMPARE(renderers.size(), 2);
        QCOMPARE(renderers[0].toObject().value(QStringLiteral("name")).toString(), QStringLiteral("PGM"));
        QCOMPARE(renderers[0].toObject().value(QStringLiteral("state")).toString(), QStringLiteral("connected"));
        QCOMPARE(renderers[1].toObject().value(QStringLiteral("port")).toInt(), int(m_pvw->port()));
        const QJsonArray channels = o.value(QStringLiteral("channels")).toArray();
        QCOMPARE(channels.size(), 2);
        QCOMPARE(channels[0].toObject().value(QStringLiteral("role")).toString(), QStringLiteral("program"));
        QCOMPARE(channels[1].toObject().value(QStringLiteral("renderers")).toArray().first().toString(), QStringLiteral("v"));
        m_host.onAir = true;
        QCOMPARE(call("GET", QStringLiteral("/api/status")).object().value(QStringLiteral("mode")).toString(), QStringLiteral("onair"));
        QCOMPARE(call("POST", QStringLiteral("/api/status")).status, 405);
        QCOMPARE(call("GET", QStringLiteral("/api/nothing")).status, 404);
        QCOMPARE(call("GET", QStringLiteral("/other")).status, 404);
    }

    void actionList()
    {
        const Reply r = call("GET", QStringLiteral("/api/actions"));
        QCOMPARE(r.status, 200);
        const QJsonArray list = r.array();
        QCOMPARE(list.size(), 9); // 5 + 2 children on tab 1, 2 on tab 2
        QStringList names;
        for (const QJsonValue &v : list)
            names << v.toObject().value(QStringLiteral("name")).toString();
        QCOMPARE(names, (QStringList{QStringLiteral("Hello world/1"), QStringLiteral("Bad"), QStringLiteral("Open"), QStringLiteral("First"),
                                     QStringLiteral("Second"), QStringLiteral("Lower third"), QStringLiteral("Take"),
                                     QStringLiteral("Hello world/1"), QStringLiteral("Only here")}));
        const QJsonObject first = list[3].toObject();
        QCOMPARE(first.value(QStringLiteral("group")).toString(), m_group);
        QCOMPARE(first.value(QStringLiteral("type")).toString(), QStringLiteral("command"));
        QCOMPARE(first.value(QStringLiteral("tab")).toString(), QStringLiteral("Show"));
        QCOMPARE(first.value(QStringLiteral("state")).toString(), QStringLiteral("idle"));
        QCOMPARE(first.value(QStringLiteral("previewState")).toString(), QStringLiteral("idle"));
        QVERIFY(list[0].toObject().value(QStringLiteral("group")).isNull());
        QCOMPARE(list[8].toObject().value(QStringLiteral("tab")).toString(), QStringLiteral("Other"));
        QCOMPARE(list[5].toObject().value(QStringLiteral("verbs")).toArray(),
                 (QJsonArray{QStringLiteral("execute"), QStringLiteral("continue"), QStringLiteral("update"), QStringLiteral("out"),
                             QStringLiteral("preview")}));
    }

    void lookup()
    {
        // By id.
        Reply r = call("GET", QStringLiteral("/api/actions/") + m_template);
        QCOMPARE(r.status, 200);
        QJsonObject o = r.object();
        QCOMPARE(o.value(QStringLiteral("name")).toString(), QStringLiteral("Lower third"));
        QCOMPARE(o.value(QStringLiteral("data")).toObject().value(QStringLiteral("scene")).toString(), QStringLiteral("show/lower"));
        QCOMPARE(o.value(QStringLiteral("state")).toString(), QStringLiteral("idle"));
        // By name, URL-encoded (a blank and a slash), the first match in tab order.
        r = call("GET", QStringLiteral("/api/actions/") + enc(QStringLiteral("Hello world/1")));
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("id")).toString(), m_cmd);
        QCOMPARE(r.object().value(QStringLiteral("tab")).toString(), QStringLiteral("Show"));
        r = call("GET", QStringLiteral("/api/actions/Lower%20third"));
        QCOMPARE(r.object().value(QStringLiteral("id")).toString(), m_template);
        // A group member by name, a name on the second tab.
        r = call("GET", QStringLiteral("/api/actions/Second"));
        QCOMPARE(r.object().value(QStringLiteral("id")).toString(), m_child2);
        QCOMPARE(r.object().value(QStringLiteral("group")).toString(), m_group);
        QCOMPARE(call("GET", QStringLiteral("/api/actions/Only%20here")).object().value(QStringLiteral("id")).toString(), m_dup2);
        // Exact only: case and blanks matter.
        QCOMPARE(call("GET", QStringLiteral("/api/actions/lower%20third")).status, 404);
        QCOMPARE(call("GET", QStringLiteral("/api/actions/Lower%20third%20")).status, 404);
        r = call("GET", QStringLiteral("/api/actions/nothing"));
        QCOMPARE(r.status, 404);
        QCOMPARE(r.object().value(QStringLiteral("ok")).toBool(true), false);
        QVERIFY(!r.object().value(QStringLiteral("error")).toString().isEmpty());
        QCOMPARE(call("DELETE", QStringLiteral("/api/actions/Bad")).status, 405);
    }

    void verbs()
    {
        QSignalSpy logged(m_rest, &RestServer::logged);
        Reply r = call("POST", QStringLiteral("/api/actions/") + enc(QStringLiteral("Hello world/1")) + QStringLiteral("/execute"));
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(r.object().value(QStringLiteral("error")).toString(), QString());
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N MAIN VERSION")}); // answered after the reply
        QVERIFY(m_pvw->received().isEmpty());
        // Every call logged with the source REST.
        QVERIFY(!logged.isEmpty());
        const LogEntry e = logged.last().first().value<LogEntry>();
        QCOMPARE(e.source, QStringLiteral("REST"));
        QCOMPARE(e.action, QStringLiteral("Hello world/1"));
        QVERIFY(e.command.startsWith(QLatin1String("POST /api/actions/")));
        QVERIFY(!e.error);

        // An ERROR reply: 502 with the reply.
        r = call("POST", QStringLiteral("/api/actions/Bad/execute"));
        QCOMPARE(r.status, 502);
        QCOMPARE(r.object().value(QStringLiteral("ok")).toBool(true), false);
        QVERIFY2(r.object().value(QStringLiteral("error")).toString().contains(QLatin1String("invalid command")), r.body);
        QVERIFY(logged.last().first().value<LogEntry>().error);
        QCOMPARE(call("GET", QStringLiteral("/api/actions/Bad")).object().value(QStringLiteral("state")).toString(), QStringLiteral("error"));

        // Verbs the type does not have: 409; unknown verbs: 400; GET: 405.
        r = call("POST", QStringLiteral("/api/actions/Bad/update"));
        QCOMPARE(r.status, 409);
        QVERIFY(r.object().value(QStringLiteral("error")).toString().contains(QLatin1String("Update")));
        QCOMPARE(call("POST", QStringLiteral("/api/actions/Bad/continue")).status, 409);
        QCOMPARE(call("POST", QStringLiteral("/api/actions/Bad/out")).status, 409);
        QCOMPARE(call("POST", QStringLiteral("/api/actions/Bad/jump")).status, 400);
        QCOMPARE(call("GET", QStringLiteral("/api/actions/Bad/execute")).status, 405);
        QCOMPARE(call("POST", QStringLiteral("/api/actions/nothing/execute")).status, 404);

        // Preview: the Preview channel.
        m_pgm->clearReceived();
        r = call("POST", QStringLiteral("/api/actions/") + m_dup2 + QStringLiteral("/preview"));
        QCOMPARE(r.status, 200);
        QCOMPARE(m_pvw->receivedNormalized(), QStringList{QStringLiteral("N ONLY HERE")});
        QVERIFY(m_pgm->received().isEmpty());

        // A scene loader: execute (take) puts it on air, out takes it off.
        m_pvw->clearReceived();
        r = call("POST", QStringLiteral("/api/actions/Take/execute"));
        QCOMPARE(r.status, 200);
        QCOMPARE(m_pgm->receivedNormalized().first(), QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/full"));
        QCOMPARE(call("GET", QStringLiteral("/api/actions/Take")).object().value(QStringLiteral("state")).toString(), QStringLiteral("onair"));
        r = call("POST", QStringLiteral("/api/actions/Take/continue"));
        QCOMPARE(r.status, 200);
        QCOMPARE(m_pgm->receivedNormalized().last(), QStringLiteral("N RENDERER*MAIN_LAYER*STAGE CONTINUE"));
        r = call("POST", QStringLiteral("/api/actions/Take/out"));
        QCOMPARE(r.status, 200);
        QCOMPARE(m_pgm->receivedNormalized().last(), QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT \"NULL\""));
        QCOMPARE(call("GET", QStringLiteral("/api/actions/Take")).object().value(QStringLiteral("state")).toString(), QStringLiteral("idle"));

        // Without a Preview channel: 409.
        m_pool->apply(setup(false));
        QVERIFY(waitConnected());
        QCOMPARE(call("POST", QStringLiteral("/api/actions/Bad/preview")).status, 409);
        QVERIFY(call("GET", QStringLiteral("/api/actions")).array().first().toObject().value(QStringLiteral("previewState")).isNull());
        m_pool->apply(setup(true));
        QVERIFY(waitConnected());
    }

    void groupMemberAloneOnAir()
    {
        // Notes C3a: over REST a group member runs alone, also On Air.
        m_host.onAir = true;
        Reply r = call("POST", QStringLiteral("/api/actions/Second/execute"));
        QCOMPARE(r.status, 200);
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N CHILD TWO")});
        // The group itself runs every member in order.
        m_pgm->clearReceived();
        r = call("POST", QStringLiteral("/api/actions/") + m_group + QStringLiteral("/execute"));
        QCOMPARE(r.status, 200);
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N CHILD ONE"), QStringLiteral("N CHILD TWO")}));
    }

    void fields()
    {
        Reply r = call("GET", QStringLiteral("/api/actions/Lower%20third/fields"));
        QCOMPARE(r.status, 200);
        QJsonArray f = r.object().value(QStringLiteral("fields")).toArray();
        QCOMPARE(f.size(), 2);
        QCOMPARE(f[0].toObject().value(QStringLiteral("id")).toString(), QStringLiteral("name"));
        QCOMPARE(f[0].toObject().value(QStringLiteral("type")).toString(), QStringLiteral("text"));
        QCOMPARE(f[0].toObject().value(QStringLiteral("label")).toString(), QStringLiteral("Name"));
        QCOMPARE(f[0].toObject().value(QStringLiteral("value")).toString(), QStringLiteral("Anna"));
        QCOMPARE(f[1].toObject().value(QStringLiteral("value")).toString(), QString());

        // PUT stores (like a tile edit) and sends nothing.
        const int before = m_host.stores;
        r = call("PUT", QStringLiteral("/api/actions/") + m_template + QStringLiteral("/fields"),
                 QJsonDocument(QJsonObject{{QStringLiteral("name"), QStringLiteral("Bob \"B\"")}, {QStringLiteral("pos"), QJsonArray{1, 2.5, -3}}})
                     .toJson());
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(m_host.stores, before + 1);
        QCOMPARE(templateValues(*m_host.project.find(m_template)).value(QStringLiteral("name")), QStringLiteral("Bob \"B\""));
        QCOMPARE(templateValues(*m_host.project.find(m_template)).value(QStringLiteral("pos")), QStringLiteral("1 2.5 -3"));
        QCOMPARE(r.object().value(QStringLiteral("values")).toObject().value(QStringLiteral("pos")).toString(), QStringLiteral("1 2.5 -3"));
        QVERIFY(m_pgm->received().isEmpty());

        // Refusals: an unknown field (nothing stored), a body that is not an object, a
        // value that is an object, an unknown send word, an action without fields.
        r = call("PUT", QStringLiteral("/api/actions/") + m_template + QStringLiteral("/fields"), R"({"name":"X","nope":"1"})");
        QCOMPARE(r.status, 400);
        QVERIFY(r.object().value(QStringLiteral("error")).toString().contains(QLatin1String("nope")));
        QCOMPARE(templateValues(*m_host.project.find(m_template)).value(QStringLiteral("name")), QStringLiteral("Bob \"B\""));
        QCOMPARE(call("PUT", QStringLiteral("/api/actions/") + m_template + QStringLiteral("/fields"), "[1,2]").status, 400);
        QCOMPARE(call("PUT", QStringLiteral("/api/actions/") + m_template + QStringLiteral("/fields"), "{nope").status, 400);
        QCOMPARE(call("PUT", QStringLiteral("/api/actions/") + m_template + QStringLiteral("/fields"), R"({"name":{"a":1}})").status, 400);
        QCOMPARE(call("PUT", QStringLiteral("/api/actions/") + m_template + QStringLiteral("/fields?send=execute"), R"({"name":"Y"})").status, 400);
        QCOMPARE(call("PUT", QStringLiteral("/api/actions/Bad/fields"), R"({"x":"1"})").status, 409);
        QCOMPARE(call("GET", QStringLiteral("/api/actions/Bad/fields")).object().value(QStringLiteral("fields")).toArray().size(), 0);
        QCOMPARE(call("POST", QStringLiteral("/api/actions/Bad/fields")).status, 405);
        QVERIFY(m_pgm->received().isEmpty());

        // ?send=update: stored, then Update (the field SETs and the error checks).
        r = call("PUT", QStringLiteral("/api/actions/Lower%20third/fields?send=update"), R"({"name":"Cleo"})");
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("ok")).toBool(), true);
        const QStringList sent = m_pgm->receivedNormalized();
        QVERIFY2(sent.contains(QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$CO*FUNCTION*ControlObject*in SET ON name SET Cleo")),
                 qPrintable(sent.join(u'\n')));
        QVERIFY(!sent.join(u'\n').contains(QLatin1String("SET_OBJECT"))); // Update never loads

        // A value-type action: Alpha.
        Action alpha = Action::create(ActionType::Alpha, QStringLiteral("Fade"));
        setContainerNames(alpha, {QStringLiteral("Box")});
        m_host.project.tabs[1].actions << alpha;
        r = call("PUT", QStringLiteral("/api/actions/Fade/fields?send=update"), R"({"alpha":42.5})");
        QCOMPARE(r.status, 200);
        QCOMPARE(m_host.project.find(alpha.id)->number("alpha"), 42.5);
        QCOMPARE(m_pgm->receivedNormalized().last(), QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$Box*ALPHA*ALPHA SET 42.5"));
        // Camera has no Update: send=update is refused before anything is stored.
        Action cam = Action::create(ActionType::Camera, QStringLiteral("Cam"));
        m_host.project.tabs[1].actions << cam;
        QCOMPARE(call("PUT", QStringLiteral("/api/actions/Cam/fields?send=update"), R"({"camera":3})").status, 409);
        QCOMPARE(m_host.project.find(cam.id)->number("camera"), 1.0);
        QCOMPARE(call("PUT", QStringLiteral("/api/actions/Cam/fields"), R"({"camera":3})").status, 200);
        QCOMPARE(m_host.project.find(cam.id)->number("camera"), 3.0);
        m_host.project.tabs[1].actions.removeLast();
        m_host.project.tabs[1].actions.removeLast();
    }

    void cleanUpAllChannels()
    {
        Reply r = call("POST", QStringLiteral("/api/cleanup"));
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("ok")).toBool(), true);
        for (FakeEngine *e : {m_pgm, m_pvw}) {
            const QStringList sent = e->receivedNormalized();
            QVERIFY(sent.contains(QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT \"NULL\"")));
            QVERIFY(sent.contains(QStringLiteral("N SCENE CACHE_CLEANUP")));
            QVERIFY(!sent.join(u'\n').contains(QLatin1String("POOLS")));
        }
        QCOMPARE(call("GET", QStringLiteral("/api/cleanup")).status, 405);
    }

    void token()
    {
        RestSettings rs = m_rest->settings();
        rs.token = QStringLiteral("s3cret-test-token");
        QVERIFY(m_rest->apply(rs));
        QSignalSpy logged(m_rest, &RestServer::logged);
        Reply r = call("GET", QStringLiteral("/api/status"));
        QCOMPARE(r.status, 401);
        QCOMPARE(r.object().value(QStringLiteral("ok")).toBool(true), false);
        QCOMPARE(call("GET", QStringLiteral("/api/status"), {}, "Bearer wrong").status, 401);
        QCOMPARE(call("GET", QStringLiteral("/api/status"), {}, "Bearer s3cret-test-tokenX").status, 401);
        QCOMPARE(call("GET", QStringLiteral("/api/status"), {}, "Basic czNjcmV0").status, 401);
        QCOMPARE(call("POST", QStringLiteral("/api/actions/Bad/execute")).status, 401);
        QVERIFY(m_pgm->received().isEmpty());
        QCOMPARE(call("GET", QStringLiteral("/api/status"), {}, "Bearer s3cret-test-token").status, 200);
        QCOMPARE(call("GET", QStringLiteral("/api/status"), {}, "bearer s3cret-test-token").status, 200);
        QVERIFY(logged.size() >= 7);
        QVERIFY(logged.first().first().value<LogEntry>().error);
        rs.token.clear();
        QVERIFY(m_rest->apply(rs));
        QCOMPARE(call("GET", QStringLiteral("/api/status")).status, 200);
    }

    void bindAddress()
    {
        // Another address of this machine (not loopback): refused while bound to
        // 127.0.0.1, answered with all interfaces.
        QHostAddress other;
        for (const QHostAddress &a : QNetworkInterface::allAddresses())
            if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback() && !a.isLinkLocal()) {
                other = a;
                break;
            }
        RestServer local(&m_host, m_exec, m_pool);
        RestSettings rs;
        rs.enabled = true;
        rs.port = freePort();
        QVERIFY(local.apply(rs));
        QCOMPARE(call("GET", QStringLiteral("/api/status"), {}, {}, rs.port).status, 200);
        if (!other.isNull()) {
            QTcpSocket s;
            s.connectToHost(other, rs.port);
            QVERIFY(!s.waitForConnected(2000));
        }
        rs.allInterfaces = true;
        QVERIFY(local.apply(rs));
        QVERIFY(local.isRunning());
        QCOMPARE(call("GET", QStringLiteral("/api/status"), {}, {}, rs.port).status, 200);
        if (!other.isNull())
            QCOMPARE(call("GET", QStringLiteral("/api/status"), {}, {}, rs.port, other.toString()).status, 200);
        // Disabled: nothing listens.
        rs.enabled = false;
        QVERIFY(local.apply(rs));
        QVERIFY(!local.isRunning());
        QTcpSocket s;
        s.connectToHost(QHostAddress::LocalHost, rs.port);
        QVERIFY(!s.waitForConnected(2000));
    }

    void portTaken()
    {
        QTcpServer busy;
        QVERIFY(busy.listen(QHostAddress::LocalHost, 0));
        RestServer second(&m_host, m_exec, m_pool);
        QSignalSpy changed(&second, &RestServer::runningChanged);
        RestSettings rs;
        rs.enabled = true;
        rs.port = busy.serverPort();
        QVERIFY(!second.apply(rs));
        QVERIFY(!second.isRunning());
        QVERIFY(!second.error().isEmpty());
        QVERIFY(changed.size() >= 1);
        // Freed: the same settings start.
        busy.close();
        QVERIFY(second.apply(rs));
        QVERIFY(second.isRunning());
        QVERIFY(second.error().isEmpty());
    }

    void limits()
    {
        // A body over 1 MiB is refused from its Content-Length, before it is read.
        {
            QTcpSocket s;
            s.connectToHost(QHostAddress::LocalHost, m_port);
            QVERIFY(s.waitForConnected(3000));
            s.write("PUT /api/actions/" + m_template.toLatin1() + "/fields HTTP/1.1\r\nHost: x\r\nContent-Length: 1048600\r\n\r\n{");
            QVERIFY(QTest::qWaitFor([&s] { return s.bytesAvailable() > 0 || s.state() != QAbstractSocket::ConnectedState; }, 5000));
            s.waitForReadyRead(200);
            QVERIFY2(s.readAll().startsWith("HTTP/1.1 413"), "413 expected");
        }
        // No answer from the renderer in time: 504 (the action goes on).
        m_pgm->holdReplies(QStringLiteral("HELD"));
        Action held = Action::create(ActionType::Command, QStringLiteral("Held"));
        held.setStr("commands", QStringLiteral("HELD"));
        m_host.project.tabs[1].actions << held;
        m_rest->setReplyTimeout(300);
        const Reply r = call("POST", QStringLiteral("/api/actions/Held/execute"));
        QCOMPARE(r.status, 504);
        QCOMPARE(r.object().value(QStringLiteral("ok")).toBool(true), false);
        m_rest->setReplyTimeout(120000);
        m_host.project.tabs[1].actions.removeLast();
        // The server still answers.
        QCOMPARE(call("GET", QStringLiteral("/api/status")).status, 200);
    }
};

QTEST_GUILESS_MAIN(TstControlRest)
#include "tst_control_rest.moc"
