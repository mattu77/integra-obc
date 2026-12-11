#include "RestServer.h"

#include "ActionCommands.h"
#include "TileFields.h"
#include "WebPanel.h"
#include "http/HttpServer.h"

#include <QCoreApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QTimer>
#include <QUrl>

namespace obc::control {

using obc::http::HttpRequest;
using obc::http::HttpResponse;
using obc::http::HttpServer;

namespace {

constexpr qint64 kMaxBody = 1024 * 1024; // a fields PUT is small
constexpr int kIdleMs = 30000;

HttpResponse json(int status, const QJsonValue &v)
{
    HttpResponse r;
    r.status = status;
    r.body = v.isArray() ? QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact)
                         : QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact);
    return r;
}

HttpResponse outcome(int status, bool ok, const QString &error, QJsonObject extra = {})
{
    extra.insert(QStringLiteral("ok"), ok);
    extra.insert(QStringLiteral("error"), error);
    return json(status, extra);
}

HttpResponse fail(int status, const QString &error)
{
    return outcome(status, false, error);
}

// Constant time for equal lengths (the token is compared on every call).
bool sameSecret(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

QString engineStateWord(EngineConnection::State s)
{
    switch (s) {
    case EngineConnection::State::Connected: return QStringLiteral("connected");
    case EngineConnection::State::Connecting: return QStringLiteral("connecting");
    case EngineConnection::State::Unreachable: return QStringLiteral("unreachable");
    case EngineConnection::State::Disabled: break;
    }
    return QStringLiteral("disabled");
}

// A JSON value as a field's text (numbers like the editors show them, arrays joined by blanks).
bool valueText(const QJsonValue &v, QString *out)
{
    switch (v.type()) {
    case QJsonValue::String: *out = v.toString(); return true;
    case QJsonValue::Double: *out = QString::number(v.toDouble(), 'g', 15); return true;
    case QJsonValue::Bool: *out = v.toBool() ? QStringLiteral("1") : QStringLiteral("0"); return true;
    case QJsonValue::Null: out->clear(); return true;
    case QJsonValue::Array: {
        QStringList parts;
        for (const QJsonValue &x : v.toArray()) {
            QString t;
            if (x.isArray() || x.isObject() || !valueText(x, &t))
                return false;
            parts << t;
        }
        *out = parts.join(u' ');
        return true;
    }
    default: return false;
    }
}

bool findIn(const QList<Action> &list, const std::function<bool(const Action &)> &match, const QString &parent, const Action **found,
            QString *group)
{
    for (const Action &a : list) {
        if (match(a)) {
            *found = &a;
            if (group)
                *group = parent;
            return true;
        }
        if (findIn(a.children, match, a.id, found, group))
            return true;
    }
    return false;
}

void collect(const QList<Action> &list, const QString &parent, QList<QPair<const Action *, QString>> *out)
{
    for (const Action &a : list) {
        out->append({&a, parent});
        collect(a.children, a.id, out);
    }
}

QJsonArray verbList(const Action &a)
{
    QJsonArray out;
    for (Verb v : {Verb::Execute, Verb::Continue, Verb::Update, Verb::Out, Verb::Preview})
        if (supports(a, v))
            out.append(verbName(v).toLower());
    return out;
}

} // namespace

// --- settings ---------------------------------------------------------------------------------

RestSettings RestSettings::load(QSettings &s)
{
    RestSettings r;
    s.beginGroup(QLatin1String(kSettingsGroup));
    r.enabled = s.value(QStringLiteral("rest/enabled"), false).toBool();
    const int port = s.value(QStringLiteral("rest/port"), int(kDefaultPort)).toInt();
    r.port = port > 0 && port < 65536 ? quint16(port) : kDefaultPort;
    r.allInterfaces = s.value(QStringLiteral("rest/allInterfaces"), false).toBool();
    r.token = s.value(QStringLiteral("rest/token")).toString();
    r.webEnabled = s.value(QStringLiteral("web/enabled"), false).toBool();
    r.webPasswordProtected = s.value(QStringLiteral("web/passwordProtected"), false).toBool();
    r.webPasswordHash = s.value(QStringLiteral("web/passwordHash")).toString();
    s.endGroup();
    return r;
}

void RestSettings::save(QSettings &s) const
{
    s.beginGroup(QLatin1String(kSettingsGroup));
    s.setValue(QStringLiteral("rest/enabled"), enabled);
    s.setValue(QStringLiteral("rest/port"), int(port));
    s.setValue(QStringLiteral("rest/allInterfaces"), allInterfaces);
    if (token.isEmpty())
        s.remove(QStringLiteral("rest/token"));
    else
        s.setValue(QStringLiteral("rest/token"), token);
    s.setValue(QStringLiteral("web/enabled"), webEnabled);
    s.setValue(QStringLiteral("web/passwordProtected"), webPasswordProtected);
    if (webPasswordHash.isEmpty())
        s.remove(QStringLiteral("web/passwordHash"));
    else
        s.setValue(QStringLiteral("web/passwordHash"), webPasswordHash); // the salted hash only
    s.endGroup();
}

// --- server -----------------------------------------------------------------------------------

RestServer::RestServer(RestHost *host, ControlExecutor *exec, EnginePool *pool, QObject *parent)
    : QObject(parent)
    , m_host(host)
    , m_exec(exec)
    , m_pool(pool)
{
    m_web = new WebPanel(host, exec, pool, this);
    connect(m_web, &WebPanel::logged, this, &RestServer::logged);
}

RestServer::~RestServer()
{
    stop();
}

bool RestServer::isRunning() const
{
    return m_http && m_http->port() != 0;
}

quint16 RestServer::port() const
{
    return m_http ? m_http->port() : 0;
}

void RestServer::stop()
{
    const bool was = isRunning();
    m_web->setServer(nullptr);
    if (m_http) {
        m_http->close();
        m_http.reset();
    }
    if (was)
        emit runningChanged();
}

bool RestServer::apply(const RestSettings &s)
{
    // One server for the REST API and the web panel (notes C4): it is rebound only when
    // the port or the interfaces change, or it was not running; a change of what it
    // offers (REST, the panel, the token, the password) applies to the next request.
    const bool rebind = !isRunning() || s.port != m_settings.port || s.allInterfaces != m_settings.allInterfaces || !m_error.isEmpty();
    m_web->setSettings(s);
    if (!s.serverWanted()) {
        m_settings = s;
        m_error.clear();
        stop();
        emit runningChanged();
        return true;
    }
    if (!rebind) {
        m_settings = s;
        emit runningChanged();
        return true;
    }
    stop();
    m_settings = s;
    m_error.clear();
    m_http = std::make_unique<HttpServer>([this](const HttpRequest &r, HttpServer::Responder respond) { handle(r, std::move(respond)); },
                                          this);
    m_http->maxBody = kMaxBody;
    m_http->idleTimeoutMs = kIdleMs;
    m_http->serverName = "OBC-Control";
    QString error;
    const QHostAddress address = s.allInterfaces ? QHostAddress(QHostAddress::Any) : QHostAddress(QHostAddress::LocalHost);
    if (!m_http->listen({address}, s.port, {}, {}, &error)) {
        m_http.reset();
        m_error = error.isEmpty() ? QStringLiteral("cannot listen on port %1").arg(s.port) : error;
        emit runningChanged();
        return false;
    }
    m_web->setServer(m_http.get());
    emit runningChanged();
    return true;
}

QString RestServer::webUrl() const
{
    const quint16 p = isRunning() ? port() : m_settings.port;
    QString host = QStringLiteral("127.0.0.1");
    if (m_settings.allInterfaces) {
        for (const QHostAddress &a : QNetworkInterface::allAddresses())
            if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback() && !a.isLinkLocal()) {
                host = a.toString();
                break;
            }
    }
    return QStringLiteral("http://%1:%2/panel/").arg(host).arg(p);
}

void RestServer::projectChanged()
{
    m_web->projectChanged();
}

void RestServer::log(const QString &action, const QString &call, const QString &result, bool error)
{
    LogEntry e;
    e.time = QDateTime::currentDateTime();
    e.action = action;
    e.engine = QStringLiteral("REST");
    e.source = QStringLiteral("REST");
    e.command = call;
    e.reply = result;
    e.error = error;
    emit logged(e);
}

const Action *RestServer::lookup(const Project &p, const QString &idOrName, int *tab, QString *group)
{
    if (idOrName.isEmpty())
        return nullptr;
    for (const auto &match : {std::function<bool(const Action &)>([&](const Action &a) { return a.id == idOrName; }),
                              std::function<bool(const Action &)>([&](const Action &a) { return a.name == idOrName; })}) {
        for (int t = 0; t < p.tabs.size(); ++t) {
            const Action *found = nullptr;
            if (findIn(p.tabs[t].actions, match, {}, &found, group)) {
                if (tab)
                    *tab = t;
                return found;
            }
        }
    }
    return nullptr;
}

void RestServer::handle(const HttpRequest &r, Respond respond)
{
    // Notes C4: the web panel's pages and calls (404 while it is off), not logged as REST.
    if (WebPanel::isPanelPath(r.path))
        return m_web->handle(r, std::move(respond));
    if (!m_settings.enabled)
        return respond(fail(404, QStringLiteral("not found (the REST API is off)")));
    const int q = int(r.target.indexOf('?'));
    const QByteArray rawPath = q < 0 ? r.target : r.target.left(q);
    const QString call = QString::fromLatin1(r.method) + u' ' + QString::fromUtf8(r.target).left(300);
    // Every call is logged (source REST) with its outcome.
    auto actionName = std::make_shared<QString>();
    const QPointer<RestServer> self(this);
    Respond done = [self, respond, call, actionName](HttpResponse resp) {
        if (self) {
            const QJsonObject o = QJsonDocument::fromJson(resp.body).object();
            const QString err = o.value(QStringLiteral("error")).toString();
            const bool bad = resp.status >= 400 || (o.contains(QStringLiteral("ok")) && !o.value(QStringLiteral("ok")).toBool());
            self->log(*actionName, call, err.isEmpty() ? QString::number(resp.status) : QStringLiteral("%1 %2").arg(resp.status).arg(err), bad);
        }
        respond(std::move(resp));
    };
    if (!m_settings.token.isEmpty()) {
        const QByteArray auth = r.header("authorization");
        const bool bearer = auth.size() > 7 && auth.left(7).toLower() == "bearer ";
        if (!bearer || !sameSecret(auth.mid(7).trimmed(), m_settings.token.toUtf8())) {
            HttpResponse resp = fail(401, QStringLiteral("a valid bearer token is required"));
            resp.addHeader("WWW-Authenticate", "Bearer realm=\"OBC Control\"");
            return done(resp);
        }
    }
    QStringList segments;
    for (const QByteArray &part : rawPath.split('/'))
        if (!part.isEmpty())
            segments << QUrl::fromPercentEncoding(part);
    if (segments.value(0) != QLatin1String("api"))
        return done(fail(404, QStringLiteral("not found")));
    if (segments.size() >= 3 && segments[1] == QLatin1String("actions")) {
        int tab = -1;
        if (const Action *a = lookup(m_host->restProject(), segments[2], &tab))
            *actionName = a->name;
        else
            *actionName = segments[2];
    }
    route(r, segments, done);
}

void RestServer::route(const HttpRequest &r, const QStringList &seg, const Respond &done)
{
    const QByteArray m = r.method == "HEAD" ? QByteArray("GET") : r.method;
    const auto only = [&](const char *allowed) {
        HttpResponse resp = fail(405, QStringLiteral("method not allowed (%1)").arg(QLatin1String(allowed)));
        resp.addHeader("Allow", allowed);
        done(resp);
    };
    const int n = int(seg.size());
    if (n == 2 && seg[1] == QLatin1String("status"))
        return m == "GET" ? status(done) : only("GET");
    if (n == 2 && seg[1] == QLatin1String("cleanup"))
        return m == "POST" ? cleanup(done) : only("POST");
    if (n >= 2 && seg[1] == QLatin1String("actions")) {
        if (n == 2)
            return m == "GET" ? actions(done) : only("GET");
        if (n == 3)
            return m == "GET" ? action(seg[2], done) : only("GET");
        if (n == 4 && seg[3] == QLatin1String("fields")) {
            if (m == "GET")
                return fields(seg[2], done);
            if (m == "PUT")
                return putFields(seg[2], r, done);
            return only("GET, PUT");
        }
        if (n == 4)
            return m == "POST" ? verb(seg[2], seg[3], done) : only("POST");
    }
    done(fail(404, QStringLiteral("not found")));
}

QString RestServer::stateWord(const QString &actionId, const QString &channel) const
{
    if (!m_exec)
        return QStringLiteral("idle");
    switch (m_exec->state(actionId, channel).kind) {
    case StateKind::Sending: return QStringLiteral("sending");
    case StateKind::OnAir: return QStringLiteral("onair");
    case StateKind::Error: return QStringLiteral("error");
    case StateKind::Idle: break;
    }
    return QStringLiteral("idle");
}

void RestServer::status(const Respond &done)
{
    QJsonObject o;
    o.insert(QStringLiteral("program"), QStringLiteral("OBC Control"));
    o.insert(QStringLiteral("version"), QCoreApplication::applicationVersion());
    o.insert(QStringLiteral("mode"), m_host->restOnAir() ? QStringLiteral("onair") : QStringLiteral("builder"));
    QJsonArray renderers, channels;
    if (m_pool) {
        const EngineSetup &setup = m_pool->setup();
        for (const EngineDef &e : setup.engines) {
            const EngineConnection *c = m_pool->connection(e.id);
            QJsonObject x{{QStringLiteral("id"), e.id},
                          {QStringLiteral("name"), e.name},
                          {QStringLiteral("host"), e.host},
                          {QStringLiteral("port"), int(e.port)},
                          {QStringLiteral("enabled"), e.enabled},
                          {QStringLiteral("state"), engineStateWord(c ? c->state() : EngineConnection::State::Disabled)}};
            if (c && !c->lastError().isEmpty() && c->state() != EngineConnection::State::Connected)
                x.insert(QStringLiteral("error"), c->lastError());
            renderers.append(x);
        }
        for (const ChannelDef &c : setup.channels)
            channels.append(QJsonObject{{QStringLiteral("name"), c.name},
                                        {QStringLiteral("role"), roleWord(c.role)},
                                        {QStringLiteral("renderers"), QJsonArray::fromStringList(c.engines)}});
    }
    o.insert(QStringLiteral("renderers"), renderers);
    o.insert(QStringLiteral("channels"), channels);
    done(json(200, o));
}

void RestServer::actions(const Respond &done)
{
    const Project &p = m_host->restProject();
    const ChannelDef *preview = m_pool ? m_pool->setup().preview() : nullptr;
    QJsonArray out;
    for (int t = 0; t < p.tabs.size(); ++t) {
        QList<QPair<const Action *, QString>> all;
        collect(p.tabs[t].actions, {}, &all);
        for (const auto &[a, group] : std::as_const(all)) {
            QJsonObject o{{QStringLiteral("id"), a->id},
                          {QStringLiteral("name"), a->name},
                          {QStringLiteral("type"), a->type},
                          {QStringLiteral("tab"), p.tabs[t].name},
                          {QStringLiteral("group"), group.isEmpty() ? QJsonValue() : QJsonValue(group)},
                          {QStringLiteral("state"), stateWord(a->id, a->channel)},
                          {QStringLiteral("previewState"), preview ? QJsonValue(stateWord(a->id, preview->name)) : QJsonValue()},
                          {QStringLiteral("verbs"), verbList(*a)}};
            out.append(o);
        }
    }
    done(json(200, out));
}

void RestServer::action(const QString &key, const Respond &done)
{
    const Project &p = m_host->restProject();
    int tab = -1;
    QString group;
    const Action *a = lookup(p, key, &tab, &group);
    if (!a)
        return done(fail(404, QStringLiteral("no action %1").arg(key)));
    const ChannelDef *preview = m_pool ? m_pool->setup().preview() : nullptr;
    QJsonObject o = a->toJson();
    o.insert(QStringLiteral("tab"), p.tabs[tab].name);
    o.insert(QStringLiteral("group"), group.isEmpty() ? QJsonValue() : QJsonValue(group));
    o.insert(QStringLiteral("state"), stateWord(a->id, a->channel));
    o.insert(QStringLiteral("previewState"), preview ? QJsonValue(stateWord(a->id, preview->name)) : QJsonValue());
    o.insert(QStringLiteral("verbs"), verbList(*a));
    const QString err = m_exec ? m_exec->state(a->id, a->channel).error : QString();
    if (!err.isEmpty())
        o.insert(QStringLiteral("stateError"), err);
    done(json(200, o));
}

void RestServer::waitFor(const std::function<void(ControlExecutor::DoneFn)> &start, const QString &, const QString &,
                         const Respond &done)
{
    auto answered = std::make_shared<bool>(false);
    QTimer::singleShot(m_replyTimeoutMs, this, [answered, done] {
        if (*answered)
            return;
        *answered = true;
        done(fail(504, QStringLiteral("no answer from the renderers in time (the action goes on)")));
    });
    start([answered, done](bool ok, const QString &error) {
        if (*answered)
            return;
        *answered = true;
        done(ok ? outcome(200, true, {}) : fail(502, error.isEmpty() ? QStringLiteral("failed") : error));
    });
}

void RestServer::verb(const QString &key, const QString &word, const Respond &done)
{
    static const QHash<QString, Verb> verbs{{QStringLiteral("execute"), Verb::Execute}, {QStringLiteral("continue"), Verb::Continue},
                                            {QStringLiteral("update"), Verb::Update},   {QStringLiteral("out"), Verb::Out},
                                            {QStringLiteral("preview"), Verb::Preview}};
    if (!verbs.contains(word))
        return done(fail(400, QStringLiteral("unknown verb %1 (execute, continue, update, out, preview)").arg(word)));
    const Action *found = lookup(m_host->restProject(), key);
    if (!found)
        return done(fail(404, QStringLiteral("no action %1").arg(key)));
    const Verb v = verbs.value(word);
    if (!supports(*found, v))
        return done(fail(409, QStringLiteral("%1 has no %2").arg(typeTitle(found->kind()), verbName(v))));
    if (v == Verb::Preview && !(m_pool && m_pool->setup().preview()))
        return done(fail(409, QStringLiteral("no Preview channel configured")));
    if (!m_exec)
        return done(fail(503, QStringLiteral("no executor")));
    // Notes C3a: over REST the action runs alone, also a group member On Air.
    const Action a = *found;
    const QPointer<ControlExecutor> exec = m_exec;
    waitFor([exec, a, v](ControlExecutor::DoneFn fn) {
        if (exec)
            exec->trigger(a, v, fn);
        else
            fn(false, QStringLiteral("no executor"));
    }, a.name, word, done);
}

void RestServer::fields(const QString &key, const Respond &done)
{
    const Action *a = lookup(m_host->restProject(), key);
    if (!a)
        return done(fail(404, QStringLiteral("no action %1").arg(key)));
    QJsonArray out;
    for (const TemplateField &f : valueFields(*a)) {
        QJsonObject o = f.toJson();
        o.insert(QStringLiteral("label"), fieldLabel(*a, f));
        o.insert(QStringLiteral("value"), fieldValue(*a, f.id));
        o.insert(QStringLiteral("onTile"), showsOnTile(*a, f.id));
        out.append(o);
    }
    done(json(200, QJsonObject{{QStringLiteral("id"), a->id}, {QStringLiteral("name"), a->name}, {QStringLiteral("fields"), out}}));
}

void RestServer::putFields(const QString &key, const HttpRequest &r, const Respond &done)
{
    const Action *a = lookup(m_host->restProject(), key);
    if (!a)
        return done(fail(404, QStringLiteral("no action %1").arg(key)));
    const QList<TemplateField> all = valueFields(*a);
    if (all.isEmpty())
        return done(fail(409, QStringLiteral("%1 has no value fields").arg(typeTitle(a->kind()))));
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(r.body, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return done(fail(400, QStringLiteral("the body must be a JSON object {fieldId: value}")));
    const QString send = r.queryValue("send");
    if (!send.isEmpty() && send != QLatin1String("update"))
        return done(fail(400, QStringLiteral("send=%1: only send=update is known").arg(send)));
    const bool update = send == QLatin1String("update");
    if (update && !supports(*a, Verb::Update))
        return done(fail(409, QStringLiteral("%1 has no Update").arg(typeTitle(a->kind()))));
    QStringList ids;
    for (const TemplateField &f : all)
        ids << f.id;
    QHash<QString, QString> values;
    const QJsonObject body = doc.object();
    for (auto it = body.begin(); it != body.end(); ++it) {
        if (!ids.contains(it.key()))
            return done(fail(400, QStringLiteral("%1 has no field %2").arg(a->name, it.key())));
        QString text;
        if (!valueText(it.value(), &text))
            return done(fail(400, QStringLiteral("field %1: a string, number, boolean or array of them expected").arg(it.key())));
        values.insert(it.key(), text);
    }
    const QString id = a->id;
    QString error;
    if (!values.isEmpty() && !m_host->restSetFields(id, values, &error))
        return done(fail(409, error.isEmpty() ? QStringLiteral("refused") : error));
    const Action *now = m_host->restProject().find(id);
    if (!now)
        return done(fail(404, QStringLiteral("no action %1").arg(key)));
    QJsonObject stored;
    for (const TemplateField &f : valueFields(*now))
        if (values.contains(f.id))
            stored.insert(f.id, fieldValue(*now, f.id));
    if (!update)
        return done(outcome(200, true, {}, {{QStringLiteral("values"), stored}}));
    const Action copy = *now;
    const QPointer<ControlExecutor> exec = m_exec;
    waitFor([exec, copy](ControlExecutor::DoneFn fn) {
        if (exec)
            exec->trigger(copy, Verb::Update, fn);
        else
            fn(false, QStringLiteral("no executor"));
    }, copy.name, QStringLiteral("update"), [done, stored](HttpResponse resp) {
        QJsonObject o = QJsonDocument::fromJson(resp.body).object();
        o.insert(QStringLiteral("values"), stored);
        resp.body = QJsonDocument(o).toJson(QJsonDocument::Compact);
        done(resp);
    });
}

void RestServer::cleanup(const Respond &done)
{
    if (!m_exec)
        return done(fail(503, QStringLiteral("no executor")));
    if (!m_pool || m_pool->setup().channels.isEmpty())
        return done(fail(409, QStringLiteral("no channel")));
    const QPointer<ControlExecutor> exec = m_exec;
    waitFor([exec](ControlExecutor::DoneFn fn) {
        if (exec)
            exec->cleanUpAllChannels(fn);
        else
            fn(false, QStringLiteral("no executor"));
    }, QStringLiteral("Clean Up All Channels"), QStringLiteral("cleanup"), done);
}

} // namespace obc::control
