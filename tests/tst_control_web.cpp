// OBC Control's web operator panel (specs/control/README.md notes C4) with
// QNetworkAccessManager against fake engines: the panel off (404) and on (the page,
// its assets and the program's icons); the project model (tabs, blocks at their cells,
// groups with their children and the +N count, tile fields only, colours, title sizes,
// Director icons, links, states); the verbs obeying the On Air group rule; tile field
// values and Enter sending Update only while the template is on air; no endpoint that
// changes the project's structure; the event stream (a state change, a project change,
// two browsers); the password (login page, wrong passwords refused and rate limited,
// the session cookie, logout, expiry, a password change ending sessions, only the
// salted hash in the settings); the Host check on 127.0.0.1; Clean Up All Channels;
// the log with the source "Web"; the playlists (CT§13) through the REST API's handler: the
// list, a playlist with its pages as REST shows it, the cursor, the ops on the cursor page and
// on a page, no page fields and no editing, the login, no runner. Every server runs on a free
// port.
#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "ControlLayout.h"
#include "FakeEngine.h"
#include "Playlist.h"
#include "RestServer.h"
#include "TemplateFields.h"
#include "TileFields.h"
#include "WebPanel.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpServer>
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
    RestServer *server = nullptr;
    PlaylistRunner *runner = nullptr;
    const Project &restProject() const override { return project; }
    PlaylistRunner *restPlaylists() override { return runner; }
    void restCursorSet(const QString &plId, const QString &pageId) override
    {
        if (Playlist *pl = project.playlist(plId))
            pl->cursor = pageId;
    }
    QString restProjectTitle() const override { return QStringLiteral("Evening show"); }
    bool restOnAir() const override { return false; }
    bool restSetFields(const QString &id, const QHash<QString, QString> &values, QString *) override
    {
        Action *a = project.find(id);
        if (!a)
            return false;
        for (auto it = values.begin(); it != values.end(); ++it)
            setFieldValue(*a, it.key(), it.value());
        if (server)
            server->projectChanged(); // the window: setDirty()
        return true;
    }
};

struct Reply
{
    int status = 0;
    QByteArray body;
    QList<QNetworkReply::RawHeaderPair> headers;
    QJsonObject object() const { return QJsonDocument::fromJson(body).object(); }
    QByteArray header(const QByteArray &name) const
    {
        for (const auto &[k, v] : headers)
            if (k.compare(name, Qt::CaseInsensitive) == 0)
                return v;
        return {};
    }
};

// An open event stream.
struct Stream
{
    QNetworkReply *reply = nullptr;
    QByteArray data;
    bool has(const QByteArray &what) const { return data.contains(what); }
};

} // namespace

class TstControlWeb : public QObject
{
    Q_OBJECT

    FakeEngine *m_pgm = nullptr;
    FakeEngine *m_pvw = nullptr;
    EnginePool *m_pool = nullptr;
    ControlExecutor *m_exec = nullptr;
    RestServer *m_rest = nullptr;
    PlaylistRunner *m_runner = nullptr;
    TestHost m_host;
    QNetworkAccessManager m_net;
    quint16 m_port = 0;
    QString m_cmd, m_group, m_child1, m_child2, m_template, m_alpha, m_director, m_linked, m_take;

    EngineSetup setup() const
    {
        EngineSetup s;
        s.engines << EngineDef{QStringLiteral("p"), QStringLiteral("PGM"), QStringLiteral("127.0.0.1"), m_pgm->port(), true}
                  << EngineDef{QStringLiteral("v"), QStringLiteral("PVW"), QStringLiteral("127.0.0.1"), m_pvw->port(), true};
        s.channels << ChannelDef{QStringLiteral("Program"), ChannelRole::Program, {QStringLiteral("p")}}
                   << ChannelDef{QStringLiteral("Preview"), ChannelRole::Preview, {QStringLiteral("v")}};
        return s;
    }

    RestSettings settings(bool web = true) const
    {
        RestSettings rs;
        rs.enabled = false;
        rs.webEnabled = web;
        rs.port = m_port;
        return rs;
    }

    QNetworkRequest request(const QString &path, const QByteArray &cookie = {}, const QByteArray &host = {}) const
    {
        QUrl url(QStringLiteral("http://127.0.0.1:%1").arg(m_port));
        url.setPath(path.section(u'?', 0, 0));
        if (path.contains(u'?'))
            url.setQuery(path.section(u'?', 1));
        QNetworkRequest req(url);
        req.setTransferTimeout(10000);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        // Cookies only as the test sends them.
        req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        if (!cookie.isEmpty())
            req.setRawHeader("Cookie", cookie);
        if (!host.isEmpty())
            req.setRawHeader("Host", host);
        return req;
    }

    Reply call(const QByteArray &method, const QString &path, const QByteArray &body = {}, const QByteArray &cookie = {},
               bool panelHeader = true, const QByteArray &host = {})
    {
        QNetworkRequest req = request(path, cookie, host);
        if (!body.isEmpty())
            req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/json"));
        if (panelHeader)
            req.setRawHeader("X-OBC-Panel", "1");
        QNetworkReply *r = m_net.sendCustomRequest(req, method, body);
        if (!QTest::qWaitFor([r] { return r->isFinished(); }, 15000))
            return {};
        Reply out;
        out.status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        out.body = r->readAll();
        out.headers = r->rawHeaderPairs();
        r->deleteLater();
        return out;
    }

    Stream *openStream(const QByteArray &cookie = {})
    {
        auto *s = new Stream;
        QNetworkRequest req = request(QStringLiteral("/panel/api/events"), cookie);
        req.setTransferTimeout(0);
        req.setRawHeader("Accept", "text/event-stream");
        s->reply = m_net.get(req);
        connect(s->reply, &QNetworkReply::readyRead, this, [s] { s->data += s->reply->readAll(); });
        return s;
    }

    void closeStream(Stream *s)
    {
        s->reply->abort();
        s->reply->deleteLater();
        delete s;
    }

    QByteArray loginCookie(const QString &password)
    {
        const Reply r = call("POST", QStringLiteral("/panel/api/login"), QJsonDocument(QJsonObject{{QStringLiteral("password"), password}}).toJson());
        if (r.status != 200)
            return {};
        const QByteArray set = r.header("Set-Cookie");
        return set.left(set.indexOf(';'));
    }

private slots:
    void initTestCase()
    {
        m_pgm = new FakeEngine(this);
        m_pvw = new FakeEngine(this);
        QVERIFY(m_pgm->listen());
        QVERIFY(m_pvw->listen());
        m_pgm->setAnswerUnknownWithEmpty(true);
        m_pvw->setAnswerUnknownWithEmpty(true);
        m_pool = new EnginePool(this);
        m_pool->setTimings(200, 3000);
        m_exec = new ControlExecutor(m_pool, this);
        m_pool->apply(setup());
        QVERIFY(QTest::qWaitFor([this] {
            for (EngineConnection *c : m_pool->connections())
                if (c->state() != EngineConnection::State::Connected)
                    return false;
            return true;
        }, 5000));

        // Tab "Show": a command at (0,0); a 2 × 2 group at (1,0) with two command children
        // (one hidden outside it); a template (large title, a colour) at (3,0) whose fourth
        // field is not on the tile; an Alpha without tile fields; a Director; a linked
        // Scene Loader. Tab "Other": one command.
        Project &p = m_host.project;
        p = Project::createDefault();
        p.tabs[0].name = QStringLiteral("Show");
        Action cmd = Action::create(ActionType::Command, QStringLiteral("Hello"));
        cmd.setStr("commands", QStringLiteral("MAIN VERSION"));
        cmd.shortcut = QStringLiteral("Ctrl+7");
        cmd.layout = GridRect{0, 0, 1, 1};
        Action group = Action::create(ActionType::Group, QStringLiteral("Open"));
        group.layout = GridRect{1, 0, 2, 2};
        Action c1 = Action::create(ActionType::Command, QStringLiteral("First"));
        c1.setStr("commands", QStringLiteral("CHILD ONE"));
        c1.layout = GridRect{0, 0, 1, 1};
        Action c2 = Action::create(ActionType::Command, QStringLiteral("Second"));
        c2.setStr("commands", QStringLiteral("CHILD TWO"));
        c2.layout = GridRect{0, 3, 1, 1}; // outside the 2 × 2 group's inner area: hidden
        c1.placed = c2.placed = true;
        group.children << c1 << c2;
        Action tpl = Action::create(ActionType::Template, QStringLiteral("Lower third"));
        tpl.setStr("scene", QStringLiteral("show/lower"));
        tpl.colour = QStringLiteral("#d04040");
        tpl.titleSize = QStringLiteral("large");
        tpl.layout = GridRect{3, 0, 2, 2};
        setContainerNames(tpl, {QStringLiteral("CO")}, "controlObject");
        QList<TemplateField> fields;
        for (const char *id : {"name", "title", "pos", "extra"}) {
            TemplateField f;
            f.id = QLatin1String(id);
            f.type = f.id == QLatin1String("pos") ? QStringLiteral("triplet") : QStringLiteral("text");
            f.description = f.id.toUpper();
            fields << f;
        }
        setTemplateFields(tpl, fields);
        setTemplateValue(tpl, QStringLiteral("name"), QStringLiteral("Anna"));
        Action alpha = Action::create(ActionType::Alpha, QStringLiteral("Fade"));
        alpha.layout = GridRect{0, 2, 1, 1};
        setContainerNames(alpha, {QStringLiteral("box")});
        Action director = Action::create(ActionType::Director, QStringLiteral("Stop it"));
        director.setStr("op", QStringLiteral("STOP"));
        director.layout = GridRect{1, 2, 1, 1};
        Action take = Action::create(ActionType::SceneLoader, QStringLiteral("Take"));
        take.setStr("scene", QStringLiteral("show/full"));
        take.layout = GridRect{2, 2, 1, 1};
        Action linked = links::makeLinkedCopy(take);
        linked.layout = GridRect{5, 0, 1, 1};
        for (Action *a : {&cmd, &group, &tpl, &alpha, &director, &take, &linked})
            a->placed = true;
        p.tabs[0].actions << cmd << group << tpl << linked << alpha << director << take;
        layout::sortReading(p.tabs[0].actions);
        QVERIFY(layout::valid(p.tabs[0].actions));
        Tab second;
        second.name = QStringLiteral("Other");
        Action other = Action::create(ActionType::Command, QStringLiteral("Elsewhere"));
        other.setStr("commands", QStringLiteral("OTHER TAB"));
        second.actions << other;
        p.tabs << second;
        // CT§13: a playlist "Show" of three plain template pages (the third on the front layer)
        // and an empty one.
        Playlist show = playlist::create(QStringLiteral("Show"));
        for (const char *number : {"2001", "2002", "2003"}) {
            Action page = tpl;
            if (qstrcmp(number, "2003") == 0)
                page.setStr("layer", QStringLiteral("FRONT_LAYER"));
            playlist::add(show, playlist::fromTemplate(page, QLatin1String(number)));
        }
        p.playlists << show << playlist::create(QStringLiteral("Spare"));
        m_cmd = cmd.id;
        m_group = group.id;
        m_child1 = c1.id;
        m_child2 = c2.id;
        m_template = tpl.id;
        m_alpha = alpha.id;
        m_director = director.id;
        m_take = take.id;
        m_linked = linked.id;

        m_runner = new PlaylistRunner(m_exec, m_pool, [this] { return &m_host.project; }, this);
        m_host.runner = m_runner;
        m_rest = new RestServer(&m_host, m_exec, m_pool, this);
        m_host.server = m_rest;
        m_port = freePort();
        QVERIFY(m_rest->apply(settings()));
        QVERIFY(m_rest->webRunning());
        QVERIFY(!m_rest->restRunning());
    }

    void init()
    {
        m_pgm->clearReceived();
        m_pvw->clearReceived();
        QVERIFY(m_rest->apply(settings()));
    }

    void panelOffAndOn()
    {
        // REST only: the panel's pages and calls are 404, REST answers.
        RestSettings rs = settings(false);
        rs.enabled = true;
        QVERIFY(m_rest->apply(rs));
        QVERIFY(m_rest->isRunning());
        QVERIFY(!m_rest->webRunning());
        for (const char *path : {"/", "/panel", "/panel/", "/panel/login", "/panel/assets/panel.js", "/panel/icons/play.svg",
                                 "/panel/api/project", "/panel/api/events"})
            QCOMPARE(call("GET", QLatin1String(path)).status, 404);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_cmd + QStringLiteral("/execute")).status, 404);
        QVERIFY(m_pgm->received().isEmpty());
        QCOMPARE(call("GET", QStringLiteral("/api/status")).status, 200);
        // The panel only: /api/… is off.
        QVERIFY(m_rest->apply(settings(true)));
        QCOMPARE(call("GET", QStringLiteral("/api/status")).status, 404);
        QCOMPARE(call("POST", QStringLiteral("/api/actions/Hello/execute")).status, 404);
        QVERIFY(m_pgm->received().isEmpty());
        QCOMPARE(call("GET", QStringLiteral("/panel/")).status, 200);
        // Both off: no server at all.
        QVERIFY(m_rest->apply(RestSettings{}));
        QVERIFY(!m_rest->isRunning());
        QCOMPARE(call("GET", QStringLiteral("/panel/")).status, 0);
        QVERIFY(m_rest->apply(settings()));
        QCOMPARE(m_rest->webUrl(), QStringLiteral("http://127.0.0.1:%1/panel/").arg(m_port));
    }

    void pageAndAssets()
    {
        Reply r = call("GET", QStringLiteral("/"));
        QCOMPARE(r.status, 302);
        QCOMPARE(r.header("Location"), QByteArray("/panel/"));
        QCOMPARE(call("GET", QStringLiteral("/panel")).header("Location"), QByteArray("/panel/"));
        r = call("GET", QStringLiteral("/panel/"));
        QCOMPARE(r.status, 200);
        QVERIFY(r.header("Content-Type").startsWith("text/html"));
        QVERIFY(r.header("Content-Security-Policy").contains("default-src 'none'"));
        QVERIFY(r.body.contains("assets/panel.js"));
        QVERIFY(r.body.contains("GPL-3.0-only"));
        QVERIFY(!r.body.contains("http://") && !r.body.contains("https://")); // nothing external
        // Without a password the login page leads to the panel.
        QCOMPARE(call("GET", QStringLiteral("/panel/login")).header("Location"), QByteArray("/panel/"));
        r = call("GET", QStringLiteral("/panel/assets/panel.js"));
        QCOMPARE(r.status, 200);
        QVERIFY(r.header("Content-Type").startsWith("text/javascript"));
        QVERIFY(r.body.contains("EventSource"));
        QVERIFY(r.body.contains("GPL-3.0-only"));
        QVERIFY(!r.body.contains("https://"));
        r = call("GET", QStringLiteral("/panel/assets/panel.css"));
        QCOMPARE(r.status, 200);
        QVERIFY(r.header("Content-Type").startsWith("text/css"));
        QVERIFY(r.body.contains("#1e2226")); // the theme's base colour
        QCOMPARE(call("GET", QStringLiteral("/panel/assets/login.js")).status, 200);
        QCOMPARE(call("GET", QStringLiteral("/panel/assets/other.js")).status, 404);
        QCOMPARE(call("GET", QStringLiteral("/panel/assets/%2E%2E%2Findex.html")).status, 404);
        // The program's own icons.
        r = call("GET", QStringLiteral("/panel/icons/play.svg"));
        QCOMPARE(r.status, 200);
        QCOMPARE(r.header("Content-Type"), QByteArray("image/svg+xml"));
        QVERIFY(r.body.startsWith("<svg"));
        QCOMPARE(call("GET", QStringLiteral("/panel/icons/obc-control.svg")).status, 200);
        QCOMPARE(call("GET", QStringLiteral("/panel/icons/nothing.svg")).status, 404);
        QCOMPARE(call("GET", QStringLiteral("/panel/icons/%2E%2E%2Fcontrol.svg")).status, 404);
        QCOMPARE(call("GET", QStringLiteral("/panel/icons/Play.SVG")).status, 404);
        QCOMPARE(call("GET", QStringLiteral("/panel/nothing")).status, 404);
        QCOMPARE(call("POST", QStringLiteral("/panel/")).status, 405);
    }

    void projectModel()
    {
        const Reply r = call("GET", QStringLiteral("/panel/api/project"));
        QCOMPARE(r.status, 200);
        const QJsonObject o = r.object();
        QCOMPARE(o.value(QStringLiteral("title")).toString(), QStringLiteral("Evening show"));
        QCOMPARE(o.value(QStringLiteral("preview")).toBool(), true);
        QCOMPARE(o.value(QStringLiteral("password")).toBool(true), false);
        QVERIFY(o.value(QStringLiteral("revision")).toInteger() > 0);
        const QJsonArray tabs = o.value(QStringLiteral("tabs")).toArray();
        QCOMPARE(tabs.size(), 2);
        QCOMPARE(tabs[0].toObject().value(QStringLiteral("name")).toString(), QStringLiteral("Show"));
        QCOMPARE(tabs[1].toObject().value(QStringLiteral("blocks")).toArray().size(), 1);
        // Every top-level block as in the project, at its cells, in reading order.
        const QJsonArray blocks = tabs[0].toObject().value(QStringLiteral("blocks")).toArray();
        const QList<Action> &actions = m_host.project.tabs[0].actions;
        QCOMPARE(blocks.size(), actions.size());
        QHash<QString, QJsonObject> byId;
        for (int i = 0; i < blocks.size(); ++i) {
            const QJsonObject b = blocks[i].toObject();
            const Action &a = actions[i];
            QCOMPARE(b.value(QStringLiteral("id")).toString(), a.id);
            QCOMPARE(b.value(QStringLiteral("name")).toString(), a.name);
            QCOMPARE(b.value(QStringLiteral("type")).toString(), a.type);
            const QJsonObject l = b.value(QStringLiteral("layout")).toObject();
            QCOMPARE(l.value(QStringLiteral("col")).toInt(), a.layout.col);
            QCOMPARE(l.value(QStringLiteral("row")).toInt(), a.layout.row);
            QCOMPARE(l.value(QStringLiteral("cols")).toInt(), a.layout.cols);
            QCOMPARE(l.value(QStringLiteral("rows")).toInt(), a.layout.rows);
            QCOMPARE(b.value(QStringLiteral("icon")).toString(), actionIconName(a.kind()));
            byId.insert(a.id, b);
        }
        // The group: its children at their inner cells, execution order, one hidden.
        const QJsonObject g = byId.value(m_group);
        QCOMPARE(g.value(QStringLiteral("hidden")).toInt(), 1);
        QCOMPARE(g.value(QStringLiteral("summary")).toString(), QStringLiteral("Group · 2 actions"));
        const QJsonArray children = g.value(QStringLiteral("children")).toArray();
        QCOMPARE(children.size(), 2);
        QCOMPARE(children[0].toObject().value(QStringLiteral("id")).toString(), m_child1);
        QCOMPARE(children[0].toObject().value(QStringLiteral("order")).toInt(), 1);
        QCOMPARE(children[1].toObject().value(QStringLiteral("order")).toInt(), 2);
        QCOMPARE(children[1].toObject().value(QStringLiteral("layout")).toObject().value(QStringLiteral("row")).toInt(), 3);
        // The template: colour, title size, its first three fields on the tile (not the fourth).
        const QJsonObject t = byId.value(m_template);
        QCOMPARE(t.value(QStringLiteral("colour")).toString(), QStringLiteral("#d04040"));
        QCOMPARE(t.value(QStringLiteral("titleSize")).toString(), QStringLiteral("large"));
        QCOMPARE(t.value(QStringLiteral("verbs")).toArray(), (QJsonArray{QStringLiteral("execute"), QStringLiteral("continue"), QStringLiteral("update"),
                                                                          QStringLiteral("out"), QStringLiteral("preview")}));
        const QJsonArray f = t.value(QStringLiteral("fields")).toArray();
        QCOMPARE(f.size(), 3);
        QCOMPARE(f[0].toObject().value(QStringLiteral("id")).toString(), QStringLiteral("name"));
        QCOMPARE(f[0].toObject().value(QStringLiteral("value")).toString(), QStringLiteral("Anna"));
        QCOMPARE(f[0].toObject().value(QStringLiteral("label")).toString(), QStringLiteral("NAME"));
        QCOMPARE(f[2].toObject().value(QStringLiteral("type")).toString(), QStringLiteral("triplet"));
        // No tile fields on the Alpha (opt-in), the Director's op icon, the link, the shortcut.
        QVERIFY(!byId.value(m_alpha).contains(QStringLiteral("fields")));
        QCOMPARE(byId.value(m_director).value(QStringLiteral("op")).toString(), QStringLiteral("stop"));
        QCOMPARE(byId.value(m_linked).value(QStringLiteral("linked")).toBool(), true);
        QCOMPARE(byId.value(m_cmd).value(QStringLiteral("shortcut")).toString(), QStringLiteral("Ctrl+7"));
        // A state.
        QVERIFY(o.value(QStringLiteral("states")).toObject().isEmpty());
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_take + QStringLiteral("/execute")).status, 200);
        const QJsonObject s = call("GET", QStringLiteral("/panel/api/project")).object().value(QStringLiteral("states")).toObject();
        QCOMPARE(s.value(m_take).toObject().value(QStringLiteral("state")).toString(), QStringLiteral("onair"));
        QCOMPARE(s.value(m_take).toObject().value(QStringLiteral("pvw")).toString(), QStringLiteral("idle"));
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_take + QStringLiteral("/out")).status, 200);
        QCOMPARE(call("PUT", QStringLiteral("/panel/api/project"), "{}").status, 405);
    }

    void verbsOnAirRule()
    {
        QSignalSpy logged(m_rest, &RestServer::logged);
        // A click on a group member runs the whole top-level group, in order.
        Reply r = call("POST", QStringLiteral("/panel/api/actions/") + m_child2 + QStringLiteral("/execute"));
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N CHILD ONE"), QStringLiteral("N CHILD TWO")}));
        QVERIFY(!logged.isEmpty());
        const LogEntry e = logged.last().first().value<LogEntry>();
        QCOMPARE(e.source, QStringLiteral("Web"));
        QCOMPARE(e.engine, QStringLiteral("Web"));
        QCOMPARE(e.action, QStringLiteral("Open"));
        QVERIFY(e.command.contains(QStringLiteral("Second")));
        QVERIFY(!e.error);
        // A top-level block runs alone.
        m_pgm->clearReceived();
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_cmd + QStringLiteral("/execute")).status, 200);
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N MAIN VERSION")});
        // Preview goes to the Preview channel (the whole group again).
        m_pgm->clearReceived();
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_child1 + QStringLiteral("/preview")).status, 200);
        QVERIFY(m_pgm->received().isEmpty());
        QCOMPARE(m_pvw->receivedNormalized(), (QStringList{QStringLiteral("N CHILD ONE"), QStringLiteral("N CHILD TWO")}));
        // Refusals: a verb the type lacks, an unknown verb, an unknown action, no header, GET.
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_cmd + QStringLiteral("/continue")).status, 409);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_cmd + QStringLiteral("/delete")).status, 404);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/nothing/execute")).status, 404);
        m_pgm->clearReceived();
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_cmd + QStringLiteral("/execute"), {}, {}, false).status, 403);
        QCOMPARE(call("GET", QStringLiteral("/panel/api/actions/") + m_cmd + QStringLiteral("/execute")).status, 405);
        QVERIFY(m_pgm->received().isEmpty());
        // A renderer's ERROR answer.
        m_pgm->addReply(QStringLiteral("MAIN VERSION"), QStringLiteral("ERROR <MAIN VERSION > : nope"));
        r = call("POST", QStringLiteral("/panel/api/actions/") + m_cmd + QStringLiteral("/execute"));
        QCOMPARE(r.status, 502);
        QVERIFY(r.object().value(QStringLiteral("error")).toString().contains(QStringLiteral("nope")));
        QVERIFY(logged.last().first().value<LogEntry>().error);
        m_pgm->setReply(QStringLiteral("MAIN VERSION"), QString());
    }

    void tileFieldsAndEnter()
    {
        const QString path = QStringLiteral("/panel/api/actions/") + m_template + QStringLiteral("/fields");
        // A value is stored (On Air too) and nothing is sent.
        Reply r = call("PUT", path, R"({"name":"Bob"})");
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("sent")).toBool(true), false);
        QCOMPARE(templateValues(*m_host.project.find(m_template)).value(QStringLiteral("name")), QStringLiteral("Bob"));
        QVERIFY(m_pgm->received().isEmpty());
        // Enter while the template is not on air: stored only.
        r = call("PUT", path + QStringLiteral("?commit=1"), R"({"pos":[1,2,3]})");
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("sent")).toBool(true), false);
        QCOMPARE(templateValues(*m_host.project.find(m_template)).value(QStringLiteral("pos")), QStringLiteral("1 2 3"));
        QVERIFY(m_pgm->received().isEmpty());
        // On air (Execute loads its scene): Enter sends Update, only the field SETs.
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_template + QStringLiteral("/execute")).status, 200);
        QCOMPARE(m_exec->state(m_template).kind, StateKind::OnAir);
        m_pgm->clearReceived();
        r = call("PUT", path + QStringLiteral("?commit=1"), R"({"name":"Carl"})");
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("sent")).toBool(), true);
        const QStringList sent = m_pgm->receivedNormalized();
        QVERIFY(sent.contains(QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$CO*FUNCTION*ControlObject*in SET ON name SET Carl")));
        for (const QString &c : sent)
            QVERIFY2(!c.contains(QLatin1String("SET_OBJECT")) && !c.contains(QLatin1String("STAGE")), qPrintable(c));
        // Without commit nothing is sent, even on air.
        m_pgm->clearReceived();
        QCOMPARE(call("PUT", path, R"({"name":"Dora"})").object().value(QStringLiteral("sent")).toBool(true), false);
        QVERIFY(m_pgm->received().isEmpty());
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_template + QStringLiteral("/out")).status, 200);
        // Only the tile's fields: the fourth one, unknown ids, a block without tile fields.
        r = call("PUT", path, R"({"extra":"x"})");
        QCOMPARE(r.status, 403);
        QVERIFY(!templateValues(*m_host.project.find(m_template)).contains(QStringLiteral("extra")));
        QCOMPARE(call("PUT", path, R"({"name":"Eve","nope":"1"})").status, 403);
        QCOMPARE(templateValues(*m_host.project.find(m_template)).value(QStringLiteral("name")), QStringLiteral("Dora"));
        QCOMPARE(call("PUT", QStringLiteral("/panel/api/actions/") + m_alpha + QStringLiteral("/fields"), R"({"alpha":5})").status, 403);
        QCOMPARE(call("PUT", QStringLiteral("/panel/api/actions/") + m_group + QStringLiteral("/fields"), R"({"x":5})").status, 403);
        QCOMPARE(call("PUT", path, "[1]").status, 400);
        QCOMPARE(call("PUT", path, R"({"name":"F"})", {}, false).status, 403); // no panel header
    }

    void noEditing()
    {
        // Nothing reachable changes the project's structure, layout or actions.
        const QByteArray before = m_host.project.toJson();
        const QString a = QStringLiteral("/panel/api/actions/") + m_cmd;
        const QList<QPair<QByteArray, QString>> attempts{
            {"PUT", QStringLiteral("/panel/api/project")},       {"POST", QStringLiteral("/panel/api/project")},
            {"DELETE", QStringLiteral("/panel/api/project")},    {"POST", QStringLiteral("/panel/api/actions")},
            {"PUT", a},                                          {"DELETE", a},
            {"PATCH", a},                                        {"POST", a},
            {"PUT", a + QStringLiteral("/layout")},              {"POST", a + QStringLiteral("/move")},
            {"POST", a + QStringLiteral("/duplicate")},          {"POST", a + QStringLiteral("/edit")},
            {"DELETE", a + QStringLiteral("/execute")},          {"PUT", a + QStringLiteral("/name")},
            {"POST", QStringLiteral("/panel/api/tabs")},         {"PUT", QStringLiteral("/panel/api/tabs/0")},
            {"POST", QStringLiteral("/panel/api/save")},         {"POST", QStringLiteral("/panel/api/open")},
            {"PUT", QStringLiteral("/panel/api/actions/") + m_group + QStringLiteral("/children")},
            {"PUT", QStringLiteral("/panel/api/actions/") + m_template + QStringLiteral("/data")},
            // Playlists: no page is added, deleted, moved or edited from the panel.
            {"POST", QStringLiteral("/panel/api/playlists")},    {"PUT", QStringLiteral("/panel/api/playlists/Show")},
            {"DELETE", QStringLiteral("/panel/api/playlists/Show")}, {"POST", QStringLiteral("/panel/api/playlists/Show/pages")},
            {"PUT", QStringLiteral("/panel/api/playlists/Show/pages/2001")}, {"DELETE", QStringLiteral("/panel/api/playlists/Show/pages/2001")},
            {"PUT", QStringLiteral("/panel/api/playlists/Show/pages/2001/fields")},
            {"POST", QStringLiteral("/panel/api/playlists/Show/pages/2001/move")},
            {"PUT", QStringLiteral("/panel/api/playlists/Show/advance")},
        };
        for (const auto &[method, path] : attempts) {
            const int status = call(method, path, R"({"name":"Hacked","layout":{"col":9}})").status;
            QVERIFY2(status == 403 || status == 404 || status == 405, qPrintable(QStringLiteral("%1 %2 → %3").arg(QString::fromLatin1(method), path).arg(status)));
        }
        QCOMPARE(m_host.project.toJson(), before);
    }

    void events()
    {
        Stream *one = openStream();
        Stream *two = openStream();
        QVERIFY(QTest::qWaitFor([&] { return one->has("event: hello") && two->has("event: hello"); }, 5000));
        QCOMPARE(one->reply->header(QNetworkRequest::ContentTypeHeader).toString().left(17), QStringLiteral("text/event-stream"));
        QVERIFY(QTest::qWaitFor([&] { return m_rest->webPanel() && m_rest->isRunning(); }, 1000));
        // A state change (an action run from anywhere: here the executor itself).
        one->data.clear();
        two->data.clear();
        Action take = *m_host.project.find(m_take);
        m_exec->trigger(take, Verb::Execute);
        QVERIFY(QTest::qWaitFor([&] { return one->has("event: state") && one->has(m_take.toLatin1()) && one->has("\"state\":\"onair\""); }, 5000));
        QVERIFY(QTest::qWaitFor([&] { return two->has("\"state\":\"onair\""); }, 5000));
        // A project change (the window's setDirty, a reload): a new revision.
        const quint64 rev = m_rest->webPanel()->revision();
        one->data.clear();
        m_rest->projectChanged();
        QVERIFY(QTest::qWaitFor([&] { return one->has("event: project"); }, 5000));
        QVERIFY(one->has(QByteArray("\"revision\":") + QByteArray::number(rev + 1)));
        QCOMPARE(m_rest->webPanel()->revision(), rev + 1);
        // A field stored from another browser reaches the stream too.
        two->data.clear();
        QCOMPARE(call("PUT", QStringLiteral("/panel/api/actions/") + m_template + QStringLiteral("/fields"), R"({"title":"T"})").status, 200);
        QVERIFY(QTest::qWaitFor([&] { return two->has("event: project"); }, 5000));
        // Pings keep the streams alive.
        m_rest->webPanel()->setPingInterval(50);
        one->data.clear();
        QVERIFY(QTest::qWaitFor([&] { return one->has("event: ping"); }, 5000));
        m_rest->webPanel()->setPingInterval(20000);
        m_exec->trigger(*m_host.project.find(m_take), Verb::Out);
        QVERIFY(QTest::qWaitFor([&] { return m_exec->state(m_take).kind == StateKind::Idle; }, 5000));
        closeStream(one);
        closeStream(two);
    }

    void passwordAndSessions()
    {
        const QString password = QStringLiteral("throwaway-%1").arg(QRandomGenerator::global()->generate());
        QElapsedTimer t;
        t.start();
        const QString hash = webauth::hashPassword(password);
        qInfo("PBKDF2 (%d iterations): %lld ms", webauth::kIterations, t.elapsed());
        QVERIFY(hash.startsWith(QStringLiteral("pbkdf2-sha256$")));
        QVERIFY(!hash.contains(password));
        QVERIFY(webauth::verifyPassword(password, hash));
        QVERIFY(!webauth::verifyPassword(password + u'x', hash));
        QVERIFY(webauth::hashPassword(password) != hash); // salted
        QVERIFY(!webauth::verifyPassword(password, QStringLiteral("plain")));
        QVERIFY(!webauth::verifyPassword(password, QStringLiteral("pbkdf2-sha256$x$y$z")));

        RestSettings rs = settings();
        rs.webPasswordProtected = true;
        rs.webPasswordHash = hash;
        QVERIFY(m_rest->apply(rs));
        WebPanel *web = m_rest->webPanel();
        web->setLoginLimit(3, 100, 1500);

        // Login first.
        Reply r = call("GET", QStringLiteral("/panel/"));
        QCOMPARE(r.status, 302);
        QCOMPARE(r.header("Location"), QByteArray("/panel/login"));
        r = call("GET", QStringLiteral("/panel/login"));
        QCOMPARE(r.status, 200);
        QVERIFY(r.body.contains("type=\"password\""));
        QCOMPARE(call("GET", QStringLiteral("/panel/assets/login.js")).status, 200); // the login page's own files
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project")).status, 401);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_cmd + QStringLiteral("/execute")).status, 401);
        QCOMPARE(call("GET", QStringLiteral("/panel/api/events")).status, 401);
        QVERIFY(m_pgm->received().isEmpty());

        // Wrong passwords: refused, then rate limited (also the right one while limited).
        QSignalSpy logged(m_rest, &RestServer::logged);
        const auto login = [&](const QString &pw) {
            return call("POST", QStringLiteral("/panel/api/login"), QJsonDocument(QJsonObject{{QStringLiteral("password"), pw}}).toJson());
        };
        for (int i = 0; i < 3; ++i)
            QCOMPARE(login(QStringLiteral("wrong")).status, 401);
        r = login(password);
        QCOMPARE(r.status, 429);
        QVERIFY(r.header("Retry-After").toInt() >= 1);
        QVERIFY(r.header("Set-Cookie").isEmpty());
        for (const QList<QVariant> &row : std::as_const(logged)) {
            const LogEntry e = row.first().value<LogEntry>();
            QCOMPARE(e.source, QStringLiteral("Web"));
            QVERIFY(!e.command.contains(password) && !e.reply.contains(password) && !e.command.contains(QLatin1String("wrong")));
        }
        QCOMPARE(call("POST", QStringLiteral("/panel/api/login"), "{}", {}, false).status, 403); // no panel header
        // After the window: the right password gives a session cookie.
        QTest::qWait(1600);
        r = login(password);
        QCOMPARE(r.status, 200);
        const QByteArray set = r.header("Set-Cookie");
        QVERIFY(set.startsWith(QByteArray(WebPanel::kCookie) + '='));
        QVERIFY(set.contains("HttpOnly"));
        QVERIFY(set.contains("SameSite=Strict"));
        QVERIFY(set.contains("Path=/panel"));
        QVERIFY(set.contains("Max-Age="));
        const QByteArray cookie = set.left(set.indexOf(';'));
        QVERIFY(cookie.size() > 40); // 32 random bytes
        QCOMPARE(web->sessionCount(), 1);
        QCOMPARE(call("GET", QStringLiteral("/panel/"), {}, cookie).status, 200);
        QCOMPARE(call("GET", QStringLiteral("/panel/login"), {}, cookie).header("Location"), QByteArray("/panel/"));
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, cookie).object().value(QStringLiteral("password")).toBool(), true);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/") + m_cmd + QStringLiteral("/execute"), {}, cookie).status, 200);
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N MAIN VERSION")});
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, QByteArray(WebPanel::kCookie) + "=forged").status, 401);
        Stream *s = openStream(cookie);
        QVERIFY(QTest::qWaitFor([&] { return s->has("event: hello"); }, 5000));

        // Logout: the cookie is dead and its stream ends.
        r = call("POST", QStringLiteral("/panel/api/logout"), {}, cookie);
        QCOMPARE(r.status, 200);
        QVERIFY(r.header("Set-Cookie").contains("Max-Age=0"));
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, cookie).status, 401);
        QVERIFY(QTest::qWaitFor([&] { return s->reply->isFinished(); }, 5000));
        closeStream(s);
        QCOMPARE(web->sessionCount(), 0);

        // A session expires (sliding lifetime).
        web->setSessionLifetime(400);
        QByteArray c2 = loginCookie(password);
        QVERIFY(!c2.isEmpty());
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, c2).status, 200);
        QTest::qWait(600);
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, c2).status, 401);
        web->setSessionLifetime(qint64(12) * 3600 * 1000);

        // A password change ends every session.
        c2 = loginCookie(password);
        QVERIFY(!c2.isEmpty());
        const QString newPassword = password + QStringLiteral("-2");
        rs.webPasswordHash = webauth::hashPassword(newPassword);
        QVERIFY(m_rest->apply(rs));
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, c2).status, 401);
        QVERIFY(loginCookie(password).isEmpty());
        QVERIFY(!loginCookie(newPassword).isEmpty());

        // Protection off: no login needed.
        rs.webPasswordProtected = false;
        QVERIFY(m_rest->apply(rs));
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project")).status, 200);

        // Only the salted hash is stored in the settings.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString ini = dir.filePath(QStringLiteral("web.ini"));
        {
            QSettings st(ini, QSettings::IniFormat);
            rs.webPasswordProtected = true;
            rs.save(st);
            QVERIFY(RestSettings::load(st) == rs);
            QCOMPARE(st.value(QStringLiteral("control/web/passwordHash")).toString(), rs.webPasswordHash);
        }
        QFile f(ini);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        QVERIFY(text.contains("pbkdf2-sha256"));
        QVERIFY(!text.contains(newPassword.toUtf8()));
        QVERIFY(!text.contains(password.toUtf8()));
        web->setLoginLimit(5, 20, 60000);
    }

    void hostCheck()
    {
        // 127.0.0.1 only: another Host (DNS rebinding) is refused; localhost is fine.
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, {}, true, "evil.example:" + QByteArray::number(m_port)).status, 403);
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, {}, true, "localhost:" + QByteArray::number(m_port)).status, 200);
        RestSettings rs = settings();
        rs.allInterfaces = true;
        QVERIFY(m_rest->apply(rs));
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, {}, true, "obc-box.lan:" + QByteArray::number(m_port)).status, 200);
        QVERIFY(m_rest->webUrl().endsWith(QStringLiteral(":%1/panel/").arg(m_port)));
    }

    void cleanUpAllChannels()
    {
        QSignalSpy logged(m_rest, &RestServer::logged);
        QCOMPARE(call("GET", QStringLiteral("/panel/api/cleanup")).status, 405);
        const Reply r = call("POST", QStringLiteral("/panel/api/cleanup"));
        QCOMPARE(r.status, 200);
        const QStringList expected = [] {
            QStringList out;
            for (const QString &c : cleanupCommands())
                out << QStringLiteral("N ") + c;
            return out;
        }();
        QCOMPARE(m_pgm->receivedNormalized(), expected);
        QCOMPARE(m_pvw->receivedNormalized(), expected);
        QCOMPARE(logged.last().first().value<LogEntry>().source, QStringLiteral("Web"));
    }

    void playlists()
    {
        // The page offers the Playlists view; its script calls the playlist endpoints.
        Reply r = call("GET", QStringLiteral("/panel/"));
        QVERIFY(r.body.contains("id=\"playlists\"") && r.body.contains("data-op=\"outall\"") && r.body.contains("data-op=\"initialize\""));
        QVERIFY(r.body.contains("data-view=\"playlists\""));
        r = call("GET", QStringLiteral("/panel/assets/panel.js"));
        QVERIFY(r.body.contains("'playlists/'") && r.body.contains("/cursor'"));
        for (const char *icon : {"cue", "take-out", "take-out-all", "tl-init", "cursor", "playlist", "actions", "transition-logic"})
            QVERIFY2(call("GET", QStringLiteral("/panel/icons/%1.svg").arg(QLatin1String(icon))).status == 200, icon);

        Playlist &pl = m_host.project.playlists[0];
        pl.cursor = pl.pages[0].id;
        // The list and a playlist: what the REST API answers, byte for byte.
        r = call("GET", QStringLiteral("/panel/api/playlists"));
        QCOMPARE(r.status, 200);
        const QJsonArray list = QJsonDocument::fromJson(r.body).array();
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].toObject().value(QStringLiteral("name")).toString(), QStringLiteral("Show"));
        QCOMPARE(list[0].toObject().value(QStringLiteral("pages")).toInt(), 3);
        r = call("GET", QStringLiteral("/panel/api/playlists/") + pl.id);
        QCOMPARE(r.status, 200);
        QJsonObject o = r.object();
        QCOMPARE(o.value(QStringLiteral("cursor")).toString(), pl.pages[0].id);
        QCOMPARE(o.value(QStringLiteral("advance")).toBool(), true);
        const QJsonArray pages = o.value(QStringLiteral("pages")).toArray();
        QCOMPARE(pages.size(), 3);
        QCOMPARE(pages[0].toObject().value(QStringLiteral("number")).toString(), QStringLiteral("2001"));
        QCOMPARE(pages[0].toObject().value(QStringLiteral("template")).toString(), QStringLiteral("show/lower"));
        QCOMPARE(pages[0].toObject().value(QStringLiteral("state")).toString(), QStringLiteral("idle"));
        QCOMPARE(pages[0].toObject().value(QStringLiteral("previewState")).toString(), QStringLiteral("idle"));
        QCOMPARE(pages[0].toObject().value(QStringLiteral("layer")).toString(), QStringLiteral("MAIN_LAYER"));
        QCOMPARE(pages[2].toObject().value(QStringLiteral("layer")).toString(), QStringLiteral("FRONT_LAYER"));
        const QJsonArray verbs = pages[0].toObject().value(QStringLiteral("verbs")).toArray();
        for (const char *v : {"read", "take", "update", "out"})
            QVERIFY2(verbs.contains(QLatin1String(v)), v);
        RestSettings both = settings();
        both.enabled = true;
        QVERIFY(m_rest->apply(both));
        QCOMPARE(call("GET", QStringLiteral("/api/playlists/") + pl.id).body, r.body);
        QVERIFY(m_rest->apply(settings()));
        QCOMPARE(call("GET", QStringLiteral("/panel/api/playlists/Show")).status, 200); // by name too
        QCOMPARE(call("GET", QStringLiteral("/panel/api/playlists/nope")).status, 404);

        // The cursor by a row (id or number); without the panel's header 403.
        QCOMPARE(call("PUT", QStringLiteral("/panel/api/playlists/Show/cursor"), R"({"page":"2002"})", {}, false).status, 403);
        QCOMPARE(pl.cursor, pl.pages[0].id);
        QSignalSpy logged(m_rest, &RestServer::logged);
        r = call("PUT", QStringLiteral("/panel/api/playlists/Show/cursor"), R"({"page":"2002"})");
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("cursor")).toString(), pl.pages[1].id);
        QCOMPARE(pl.cursor, pl.pages[1].id);
        QCOMPARE(call("PUT", QStringLiteral("/panel/api/playlists/Show/cursor"), R"({"page":"x"})").status, 404);

        // Read: the cursor page on Preview; Take: on Program, the cursor advances (and the next
        // page is read); Update; Continue (a plain template without a Continue: 409); Take Out.
        m_pgm->clearReceived();
        m_pvw->clearReceived();
        r = call("POST", QStringLiteral("/panel/api/playlists/Show/read"));
        QVERIFY2(r.status == 200, r.body.constData());
        QVERIFY(m_pvw->receivedNormalized().join(u'\n').contains(QLatin1String("SET_OBJECT SCENE*show/lower")));
        QVERIFY(m_pgm->receivedNormalized().isEmpty());
        QCOMPARE(m_exec->state(pl.pages[1].id, QStringLiteral("Preview")).kind, StateKind::OnAir);
        r = call("POST", QStringLiteral("/panel/api/playlists/Show/take"));
        QVERIFY2(r.status == 200, r.body.constData());
        QCOMPARE(r.object().value(QStringLiteral("cursor")).toString(), pl.pages[2].id);
        QVERIFY(m_pgm->receivedNormalized().join(u'\n').contains(QLatin1String("SET_OBJECT SCENE*show/lower")));
        QCOMPARE(m_exec->state(pl.pages[1].id).kind, StateKind::OnAir);
        o = call("GET", QStringLiteral("/panel/api/playlists/Show")).object();
        QCOMPARE(o.value(QStringLiteral("cursor")).toString(), pl.pages[2].id);
        QCOMPARE(o.value(QStringLiteral("pages")).toArray()[1].toObject().value(QStringLiteral("state")).toString(), QStringLiteral("onair"));
        // A page's own op (the cursor moves to it first).
        r = call("POST", QStringLiteral("/panel/api/playlists/Show/pages/2002/update"));
        QVERIFY2(r.status == 200, r.body.constData());
        QCOMPARE(pl.cursor, pl.pages[1].id);
        r = call("POST", QStringLiteral("/panel/api/playlists/Show/pages/2002/out"));
        QVERIFY2(r.status == 200, r.body.constData());
        QCOMPARE(m_exec->state(pl.pages[1].id).kind, StateKind::Idle);
        // Take Out All; Initialize without a Transition Logic page is refused (409).
        QVERIFY(call("POST", QStringLiteral("/panel/api/playlists/Show/take")).status == 200);
        r = call("POST", QStringLiteral("/panel/api/playlists/Show/outall"));
        QVERIFY2(r.status == 200, r.body.constData());
        for (const Page &pg : pl.pages)
            QCOMPARE(m_exec->state(pg.id).kind, StateKind::Idle);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/initialize")).status, 409);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Spare/take")).status, 409); // empty
        // Next / previous.
        pl.cursor = pl.pages[0].id;
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/next")).status, 200);
        QCOMPARE(pl.cursor, pl.pages[1].id);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/previous")).status, 200);
        QCOMPARE(pl.cursor, pl.pages[0].id);
        // Unknown ops and pages; methods.
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/jump")).status, 404);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/pages/9999/take")).status, 404);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/pages/2001/outall")).status, 404);
        QCOMPARE(call("GET", QStringLiteral("/panel/api/playlists/Show/take")).status, 405);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/cursor"), R"({"page":"2002"})").status, 405);
        // A page's fields are not offered on the panel.
        QCOMPARE(call("GET", QStringLiteral("/panel/api/playlists/Show/pages/2001/fields")).status, 404);
        QCOMPARE(call("PUT", QStringLiteral("/panel/api/playlists/Show/pages/2001/fields"), R"({"name":"X"})").status, 404);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/pages/2001/fields"), R"({"name":"X"})").status, 404);
        QCOMPARE(templateValues(pl.pages[0].action()).value(QStringLiteral("name")), QStringLiteral("Anna"));

        // Ops and cursor moves are log rows of the panel (source Web, the playlist's name).
        int web = 0;
        bool sawTake = false, sawCursor = false, sawRefusal = false;
        for (const QList<QVariant> &row : std::as_const(logged)) {
            const LogEntry e = row.first().value<LogEntry>();
            QCOMPARE(e.source, QStringLiteral("Web"));
            ++web;
            if (e.action == QLatin1String("Show") && e.command == QLatin1String("take") && e.reply == QLatin1String("200"))
                sawTake = true;
            if (e.command == QLatin1String("cursor 2002") && !e.error)
                sawCursor = true;
            if (e.command == QLatin1String("initialize") && e.error && e.reply.startsWith(QLatin1String("409")))
                sawRefusal = true;
        }
        QVERIFY(web > 0 && sawTake && sawCursor && sawRefusal);

        // With a password: the playlists need the session like everything else.
        RestSettings rs = settings();
        rs.webPasswordProtected = true;
        rs.webPasswordHash = webauth::hashPassword(QStringLiteral("pl-secret"));
        QVERIFY(m_rest->apply(rs));
        QCOMPARE(call("GET", QStringLiteral("/panel/api/playlists")).status, 401);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/take")).status, 401);
        const QByteArray cookie = loginCookie(QStringLiteral("pl-secret"));
        QVERIFY(!cookie.isEmpty());
        QCOMPARE(call("GET", QStringLiteral("/panel/api/playlists"), {}, cookie).status, 200);
        QVERIFY(m_rest->apply(settings()));

        // No playlists in the host (no runner): 404, the page hides the view.
        m_host.runner = nullptr;
        QCOMPARE(call("GET", QStringLiteral("/panel/api/playlists")).status, 404);
        QCOMPARE(call("POST", QStringLiteral("/panel/api/playlists/Show/take")).status, 404);
        m_host.runner = m_runner;
    }
};

QTEST_GUILESS_MAIN(TstControlWeb)
#include "tst_control_web.moc"
