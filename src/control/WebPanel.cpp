#include "WebPanel.h"

#include "ActionCommands.h"
#include "ControlLayout.h"
#include "Playlist.h"
#include "TileFields.h"
#include "http/HttpServer.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QThreadPool>
#include <QTimer>

// The panel's page, styles and scripts (resources/controlweb.qrc) live in this static
// library: their registration must be pulled in explicitly.
static void initPanelResources()
{
    Q_INIT_RESOURCE(controlweb);
}

namespace obc::control {

using obc::http::HttpRequest;
using obc::http::HttpResponse;
using obc::http::HttpServer;

namespace {

constexpr const char *kStreamPrefix = "web:";
// The page: only its own files, nothing inline, no frames.
constexpr const char *kCsp = "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; connect-src 'self'; "
                             "form-action 'self'; base-uri 'none'; frame-ancestors 'none'";

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

HttpResponse json(int status, const QJsonObject &o)
{
    HttpResponse r;
    r.status = status;
    r.body = QJsonDocument(o).toJson(QJsonDocument::Compact);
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

HttpResponse redirect(const QByteArray &to)
{
    HttpResponse r = HttpResponse::text(302, {});
    r.addHeader("Location", to);
    return r;
}

bool sameBytes(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

// A JSON value as a field's text (as the REST API takes it, notes C3a).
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

QString stateWord(StateKind k)
{
    switch (k) {
    case StateKind::Sending: return QStringLiteral("sending");
    case StateKind::OnAir: return QStringLiteral("onair");
    case StateKind::Error: return QStringLiteral("error");
    case StateKind::Idle: break;
    }
    return QStringLiteral("idle");
}

QString idleText(const Action &a)
{
    if (a.kind() == ActionType::Unknown)
        return QStringLiteral("not supported");
    if (a.kind() == ActionType::Group)
        return a.children.isEmpty() ? QStringLiteral("Group · empty")
                                    : QStringLiteral("Group · %1 action%2").arg(a.children.size()).arg(a.children.size() == 1 ? "" : "s");
    return summary(a);
}

QJsonArray verbList(const Action &a)
{
    QJsonArray out;
    for (Verb v : {Verb::Execute, Verb::Continue, Verb::Update, Verb::Out, Verb::Preview})
        if (supports(a, v))
            out.append(verbName(v).toLower());
    return out;
}

void collectIds(const QList<Action> &list, QStringList *out)
{
    for (const Action &a : list) {
        *out << a.id;
        collectIds(a.children, out);
    }
}

} // namespace

// --- password ---------------------------------------------------------------------------------

namespace webauth {

QByteArray randomToken(int bytes)
{
    QByteArray b(bytes, Qt::Uninitialized);
    QRandomGenerator *g = QRandomGenerator::system();
    for (char &c : b)
        c = char(g->bounded(256));
    return b.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

namespace {
QByteArray derive(const QString &password, const QByteArray &salt, int iterations)
{
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, password.toUtf8(), salt, iterations, 32);
}
} // namespace

QString hashPassword(const QString &password, int iterations)
{
    QByteArray salt(16, Qt::Uninitialized);
    QRandomGenerator *g = QRandomGenerator::system();
    for (char &c : salt)
        c = char(g->bounded(256));
    const QByteArray key = derive(password, salt, iterations);
    return QStringLiteral("pbkdf2-sha256$%1$%2$%3")
        .arg(iterations)
        .arg(QString::fromLatin1(salt.toBase64()), QString::fromLatin1(key.toBase64()));
}

bool verifyPassword(const QString &password, const QString &stored)
{
    const QStringList parts = stored.split(u'$');
    if (parts.size() != 4 || parts[0] != QLatin1String("pbkdf2-sha256"))
        return false;
    bool ok = false;
    const int iterations = parts[1].toInt(&ok);
    if (!ok || iterations < 1 || iterations > 10000000)
        return false;
    const QByteArray salt = QByteArray::fromBase64(parts[2].toLatin1());
    const QByteArray key = QByteArray::fromBase64(parts[3].toLatin1());
    if (salt.isEmpty() || key.size() != 32)
        return false;
    return sameBytes(derive(password, salt, iterations), key);
}

} // namespace webauth

// --- panel ------------------------------------------------------------------------------------

WebPanel::WebPanel(RestHost *host, ControlExecutor *exec, EnginePool *pool, QObject *parent)
    : QObject(parent)
    , m_host(host)
    , m_exec(exec)
    , m_pool(pool)
{
    initPanelResources();
    m_changed = new QTimer(this);
    m_changed->setSingleShot(true);
    m_changed->setInterval(30);
    connect(m_changed, &QTimer::timeout, this, [this] {
        ++m_revision;
        if (m_server && m_server->streamCount() > 0)
            m_server->push("project", QJsonDocument(QJsonObject{{QStringLiteral("revision"), qint64(m_revision)}}).toJson(QJsonDocument::Compact),
                           [](const QByteArray &k) { return k.startsWith(kStreamPrefix); });
    });
    m_ping = new QTimer(this);
    m_ping->setInterval(20000);
    connect(m_ping, &QTimer::timeout, this, &WebPanel::ping);
    m_ping->start();
    if (m_exec)
        connect(m_exec, &ControlExecutor::stateChanged, this, &WebPanel::pushState);
    if (m_pool)
        connect(m_pool, &EnginePool::setupChanged, this, &WebPanel::projectChanged); // the PVW state shown or not
}

WebPanel::~WebPanel() = default;

void WebPanel::setServer(HttpServer *server)
{
    m_server = server;
}

void WebPanel::setSettings(const RestSettings &s)
{
    const bool authChanged = s.webPasswordProtected != m_settings.webPasswordProtected || s.webPasswordHash != m_settings.webPasswordHash
        || s.webEnabled != m_settings.webEnabled;
    m_settings = s;
    if (authChanged)
        endSessions();
}

void WebPanel::setLoginLimit(int perAddress, int total, int windowMs)
{
    m_perAddress = qMax(1, perAddress);
    m_total = qMax(1, total);
    m_windowMs = qMax(1, windowMs);
}

void WebPanel::setPingInterval(int ms)
{
    m_ping->setInterval(qMax(10, ms));
}

void WebPanel::projectChanged()
{
    m_changed->start();
}

void WebPanel::logoutAll()
{
    endSessions();
}

void WebPanel::endSessions()
{
    m_sessions.clear();
    if (m_server)
        m_server->closeStreams([](const QByteArray &k) { return k.startsWith(kStreamPrefix); });
}

bool WebPanel::isPanelPath(const QString &path)
{
    return path == QLatin1String("/") || path == QLatin1String("/panel") || path.startsWith(QLatin1String("/panel/"));
}

void WebPanel::log(const QString &action, const QString &call, const QString &result, bool error)
{
    LogEntry e;
    e.time = QDateTime::currentDateTime();
    e.action = action;
    e.engine = QStringLiteral("Web");
    e.source = QStringLiteral("Web");
    e.command = call;
    e.reply = result;
    e.error = error;
    emit logged(e);
}

// --- sessions and logins -------------------------------------------------------------------

void WebPanel::prune()
{
    const qint64 now = nowMs();
    for (auto it = m_sessions.begin(); it != m_sessions.end();)
        it = it->expires <= now ? m_sessions.erase(it) : std::next(it);
    const qint64 since = now - m_windowMs;
    for (auto it = m_failures.begin(); it != m_failures.end();) {
        it->erase(std::remove_if(it->begin(), it->end(), [since](qint64 t) { return t <= since; }), it->end());
        it = it->isEmpty() ? m_failures.erase(it) : std::next(it);
    }
    m_allFailures.erase(std::remove_if(m_allFailures.begin(), m_allFailures.end(), [since](qint64 t) { return t <= since; }),
                        m_allFailures.end());
}

QString WebPanel::sessionOf(const HttpRequest &r) const
{
    const QString id = QString::fromLatin1(r.cookie(kCookie));
    if (id.isEmpty())
        return {};
    const auto it = m_sessions.constFind(id);
    return it != m_sessions.cend() && it->expires > nowMs() ? id : QString();
}

bool WebPanel::authorised(const HttpRequest &r, QString *session)
{
    if (!m_settings.webPasswordProtected)
        return true;
    prune();
    const QString id = sessionOf(r);
    if (id.isEmpty())
        return false;
    m_sessions[id].expires = nowMs() + m_sessionMs; // sliding
    if (session)
        *session = id;
    return true;
}

int WebPanel::retryAfter(const QString &peer) const
{
    const qint64 now = nowMs();
    const QList<qint64> mine = m_failures.value(peer);
    qint64 until = 0;
    if (mine.size() >= m_perAddress)
        until = mine[mine.size() - m_perAddress] + m_windowMs;
    if (m_allFailures.size() >= m_total)
        until = qMax(until, m_allFailures[m_allFailures.size() - m_total] + m_windowMs);
    return until > now ? int((until - now + 999) / 1000) : 0;
}

void WebPanel::login(const HttpRequest &r, const Respond &done)
{
    if (!m_settings.webPasswordProtected)
        return done(outcome(200, true, {}));
    prune();
    const QString peer = r.peer.toString();
    if (const int wait = retryAfter(peer); wait > 0) {
        HttpResponse resp = fail(429, QStringLiteral("too many wrong passwords: try again in %1 s").arg(wait));
        resp.addHeader("Retry-After", QByteArray::number(wait));
        log(QString(), QStringLiteral("login from %1").arg(peer), QStringLiteral("429 refused (too many attempts)"), true);
        return done(resp);
    }
    const QJsonObject body = QJsonDocument::fromJson(r.body).object();
    const QString password = body.value(QStringLiteral("password")).toString();
    const QString stored = m_settings.webPasswordHash;
    // Counted as a failure until it succeeds, so that parallel attempts cannot pass the limit.
    const qint64 attempt = nowMs();
    m_failures[peer] << attempt;
    m_allFailures << attempt;
    // PBKDF2 takes a while by design: off the window's thread.
    const QPointer<WebPanel> self(this);
    QThreadPool::globalInstance()->start([self, password, stored, peer, done, attempt] {
        const bool ok = !stored.isEmpty() && webauth::verifyPassword(password, stored);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, ok, peer, done, attempt] {
            if (!self)
                return done(fail(503, QStringLiteral("the panel stopped")));
            if (!ok) {
                self->log(QString(), QStringLiteral("login from %1").arg(peer), QStringLiteral("401 wrong password"), true);
                return done(fail(401, QStringLiteral("wrong password")));
            }
            self->m_failures.remove(peer);
            self->m_allFailures.removeOne(attempt);
            self->prune();
            // At most 64 sessions: the one that expires first makes room.
            while (self->m_sessions.size() >= 64) {
                auto oldest = self->m_sessions.begin();
                for (auto it = self->m_sessions.begin(); it != self->m_sessions.end(); ++it)
                    if (it->expires < oldest->expires)
                        oldest = it;
                self->m_sessions.erase(oldest);
            }
            const QString id = QString::fromLatin1(webauth::randomToken(32));
            self->m_sessions.insert(id, Session{nowMs() + self->m_sessionMs});
            HttpResponse resp = outcome(200, true, {});
            resp.addHeader("Set-Cookie", QByteArray(kCookie) + '=' + id.toLatin1() + "; Path=/panel; HttpOnly; SameSite=Strict; Max-Age="
                                             + QByteArray::number(self->m_sessionMs / 1000));
            self->log(QString(), QStringLiteral("login from %1").arg(peer), QStringLiteral("200"), false);
            done(resp);
        }, Qt::QueuedConnection);
    });
}

void WebPanel::logout(const HttpRequest &r, const Respond &done)
{
    const QString id = sessionOf(r);
    if (!id.isEmpty()) {
        m_sessions.remove(id);
        if (m_server) {
            const QByteArray key = QByteArray(kStreamPrefix) + id.toLatin1();
            m_server->closeStreams([key](const QByteArray &k) { return k == key; });
        }
        log(QString(), QStringLiteral("logout from %1").arg(r.peer.toString()), QStringLiteral("200"), false);
    }
    HttpResponse resp = outcome(200, true, {});
    resp.addHeader("Set-Cookie", QByteArray(kCookie) + "=; Path=/panel; HttpOnly; SameSite=Strict; Max-Age=0");
    done(resp);
}

bool WebPanel::hostAllowed(const HttpRequest &r) const
{
    if (m_settings.allInterfaces)
        return true;
    // 127.0.0.1 only: a page of another site that resolves its own name to 127.0.0.1
    // (DNS rebinding) must not reach the panel.
    QByteArray host = r.header("host").toLower();
    if (host.startsWith('[')) {
        const int end = int(host.indexOf(']'));
        host = end > 0 ? host.left(end + 1) : host;
    } else if (const int colon = int(host.lastIndexOf(':')); colon >= 0) {
        host = host.left(colon);
    }
    return host == "127.0.0.1" || host == "localhost" || host == "[::1]";
}

// --- routes -----------------------------------------------------------------------------------

void WebPanel::serveFile(const QString &resource, const QByteArray &type, bool cache, const Respond &done)
{
    QFile f(resource);
    if (!f.open(QIODevice::ReadOnly))
        return done(fail(404, QStringLiteral("not found")));
    HttpResponse r = HttpResponse::text(200, f.readAll(), type);
    if (cache)
        r.addHeader("Cache-Control", "max-age=3600");
    if (type.startsWith("text/html"))
        r.addHeader("Content-Security-Policy", kCsp);
    done(r);
}

void WebPanel::handle(const HttpRequest &r, Respond respond)
{
    if (!m_settings.webEnabled)
        return respond(fail(404, QStringLiteral("not found")));
    if (!hostAllowed(r))
        return respond(fail(403, QStringLiteral("this panel answers only to 127.0.0.1 or localhost")));
    const QByteArray m = r.method == "HEAD" ? QByteArray("GET") : r.method;
    const QString path = r.path;
    const auto only = [&](const char *allowed) {
        HttpResponse resp = fail(405, QStringLiteral("method not allowed (%1)").arg(QLatin1String(allowed)));
        resp.addHeader("Allow", allowed);
        respond(resp);
    };
    if (path == QLatin1String("/") || path == QLatin1String("/panel"))
        return m == "GET" ? respond(redirect("/panel/")) : only("GET");
    if (path == QLatin1String("/panel/") || path == QLatin1String("/panel/index.html")) {
        if (m != "GET")
            return only("GET");
        if (!authorised(r, nullptr))
            return respond(redirect("/panel/login"));
        return serveFile(QStringLiteral(":/controlweb/index.html"), "text/html; charset=utf-8", false, respond);
    }
    if (path == QLatin1String("/panel/login")) {
        if (m != "GET")
            return only("GET");
        if (!m_settings.webPasswordProtected || !sessionOf(r).isEmpty())
            return respond(redirect("/panel/"));
        return serveFile(QStringLiteral(":/controlweb/login.html"), "text/html; charset=utf-8", false, respond);
    }
    if (path.startsWith(QLatin1String("/panel/assets/"))) {
        if (m != "GET")
            return only("GET");
        static const QHash<QString, QByteArray> assets{{QStringLiteral("panel.css"), "text/css; charset=utf-8"},
                                                       {QStringLiteral("panel.js"), "text/javascript; charset=utf-8"},
                                                       {QStringLiteral("login.js"), "text/javascript; charset=utf-8"}};
        const QString name = path.mid(14);
        if (!assets.contains(name))
            return respond(fail(404, QStringLiteral("not found")));
        return serveFile(QStringLiteral(":/controlweb/") + name, assets.value(name), false, respond);
    }
    if (path.startsWith(QLatin1String("/panel/icons/"))) {
        if (m != "GET")
            return only("GET");
        static const QRegularExpression iconName(QStringLiteral("^[a-z0-9-]{1,40}\\.svg$"));
        const QString name = path.mid(13);
        if (!iconName.match(name).hasMatch())
            return respond(fail(404, QStringLiteral("not found")));
        return serveFile(QStringLiteral(":/icons/") + name, "image/svg+xml", true, respond);
    }
    if (!path.startsWith(QLatin1String("/panel/api/")))
        return respond(fail(404, QStringLiteral("not found")));

    const QStringList seg = path.mid(11).split(u'/', Qt::SkipEmptyParts);
    const int n = int(seg.size());
    // A cross-site form or image cannot send this header (no CORS is answered).
    if (m != "GET" && r.header("x-obc-panel") != "1")
        return respond(fail(403, QStringLiteral("the X-OBC-Panel header is required")));
    if (n == 1 && seg[0] == QLatin1String("login"))
        return m == "POST" ? login(r, respond) : only("POST");
    QString session;
    if (!authorised(r, &session)) {
        HttpResponse resp = fail(401, QStringLiteral("login required"));
        return respond(resp);
    }
    if (n == 1 && seg[0] == QLatin1String("logout"))
        return m == "POST" ? logout(r, respond) : only("POST");
    if (n == 1 && seg[0] == QLatin1String("project")) {
        if (m != "GET")
            return only("GET");
        return respond(json(200, projectJson()));
    }
    if (n == 1 && seg[0] == QLatin1String("events"))
        return m == "GET" ? events(session, respond) : only("GET");
    if (n == 1 && seg[0] == QLatin1String("cleanup"))
        return m == "POST" ? cleanup(respond) : only("POST");
    if (n >= 1 && seg[0] == QLatin1String("playlists"))
        return playlists(r, seg, m, respond);
    if (n == 3 && seg[0] == QLatin1String("actions") && seg[2] == QLatin1String("fields"))
        return m == "PUT" ? putFields(seg[1], r, respond) : only("PUT");
    if (n == 3 && seg[0] == QLatin1String("actions"))
        return m == "POST" ? verb(seg[1], seg[2], respond) : only("POST");
    respond(fail(404, QStringLiteral("not found")));
}

// --- the model --------------------------------------------------------------------------------

QJsonObject WebPanel::stateJson(const QString &id) const
{
    QJsonObject o{{QStringLiteral("id"), id}};
    if (!m_exec)
        return o;
    const ActionState st = m_exec->state(id);
    o.insert(QStringLiteral("state"), stateWord(st.kind));
    if (st.kind == StateKind::Error)
        o.insert(QStringLiteral("error"), st.error);
    const ChannelDef *preview = m_pool ? m_pool->setup().preview() : nullptr;
    if (preview) {
        const ActionState pst = m_exec->state(id, preview->name);
        o.insert(QStringLiteral("pvw"), stateWord(pst.kind));
        if (pst.kind == StateKind::Error)
            o.insert(QStringLiteral("pvwError"), pst.error);
    }
    return o;
}

namespace {
QJsonObject blockJson(const Action &a, int order)
{
    QJsonObject o{{QStringLiteral("id"), a.id},
                  {QStringLiteral("name"), a.name},
                  {QStringLiteral("type"), a.type},
                  {QStringLiteral("typeTitle"), typeTitle(a.kind())},
                  {QStringLiteral("icon"), actionIconName(a.kind())},
                  {QStringLiteral("colour"), a.colour},
                  {QStringLiteral("titleSize"), a.titleSize},
                  {QStringLiteral("layout"), QJsonObject{{QStringLiteral("col"), a.layout.col},
                                                         {QStringLiteral("row"), a.layout.row},
                                                         {QStringLiteral("cols"), layout::size(a).width()},
                                                         {QStringLiteral("rows"), layout::size(a).height()}}},
                  {QStringLiteral("summary"), idleText(a)},
                  {QStringLiteral("verbs"), verbList(a)}};
    if (!a.link.isEmpty())
        o.insert(QStringLiteral("linked"), true);
    if (!a.shortcut.isEmpty())
        o.insert(QStringLiteral("shortcut"), a.shortcut);
    if (!a.tooltip.isEmpty())
        o.insert(QStringLiteral("tooltip"), a.tooltip);
    if (order > 0)
        o.insert(QStringLiteral("order"), order);
    if (a.kind() == ActionType::Director)
        o.insert(QStringLiteral("op"), directorOpIconName(a.str("op", QStringLiteral("START"))));
    if (a.kind() == ActionType::Group) {
        o.insert(QStringLiteral("hidden"), layout::hiddenCount(a));
        QJsonArray children;
        for (int i = 0; i < a.children.size(); ++i)
            children.append(blockJson(a.children[i], i + 1));
        o.insert(QStringLiteral("children"), children);
    } else {
        QJsonArray fields;
        for (const TemplateField &f : tileFields(a)) {
            QJsonObject x{{QStringLiteral("id"), f.id},
                          {QStringLiteral("type"), f.type},
                          {QStringLiteral("label"), fieldLabel(a, f)},
                          {QStringLiteral("value"), fieldValue(a, f.id)}};
            if (!f.min.isEmpty())
                x.insert(QStringLiteral("min"), f.min);
            if (!f.max.isEmpty())
                x.insert(QStringLiteral("max"), f.max);
            if (f.maxchar >= 0)
                x.insert(QStringLiteral("maxchar"), f.maxchar);
            if (f.upper)
                x.insert(QStringLiteral("upper"), true);
            if (f.singleLine)
                x.insert(QStringLiteral("singleLine"), true);
            fields.append(x);
        }
        if (!fields.isEmpty())
            o.insert(QStringLiteral("fields"), fields);
    }
    return o;
}
} // namespace

QJsonObject WebPanel::projectJson() const
{
    const Project &p = m_host->restProject();
    QJsonArray tabs;
    QStringList ids;
    for (const Tab &t : p.tabs) {
        QJsonArray blocks;
        for (const Action &a : t.actions)
            blocks.append(blockJson(a, 0));
        tabs.append(QJsonObject{{QStringLiteral("name"), t.name}, {QStringLiteral("blocks"), blocks}});
        collectIds(t.actions, &ids);
    }
    QJsonObject states;
    for (const QString &id : std::as_const(ids)) {
        const QJsonObject s = stateJson(id);
        if (s.value(QStringLiteral("state")).toString() != QLatin1String("idle")
            || (s.contains(QStringLiteral("pvw")) && s.value(QStringLiteral("pvw")).toString() != QLatin1String("idle")))
            states.insert(id, s);
    }
    return QJsonObject{{QStringLiteral("program"), QStringLiteral("OBC Control")},
                       {QStringLiteral("version"), QCoreApplication::applicationVersion()},
                       {QStringLiteral("revision"), qint64(m_revision)},
                       {QStringLiteral("title"), m_host->restProjectTitle()},
                       {QStringLiteral("windowMode"), m_host->restOnAir() ? QStringLiteral("onair") : QStringLiteral("builder")},
                       {QStringLiteral("preview"), m_pool && m_pool->setup().preview() != nullptr},
                       {QStringLiteral("password"), m_settings.webPasswordProtected},
                       {QStringLiteral("tabs"), tabs},
                       {QStringLiteral("states"), states}};
}

// --- events -----------------------------------------------------------------------------------

void WebPanel::events(const QString &session, const Respond &done)
{
    HttpResponse r;
    r.contentType = "text/event-stream; charset=utf-8";
    r.stream = true;
    r.streamKey = QByteArray(kStreamPrefix) + session.toLatin1();
    r.body = "retry: 2000\nevent: hello\ndata: " + QJsonDocument(QJsonObject{{QStringLiteral("revision"), qint64(m_revision)}}).toJson(QJsonDocument::Compact)
        + "\n\n";
    done(r);
}

void WebPanel::pushState(const QString &id)
{
    if (!m_server || m_server->streamCount() == 0)
        return;
    m_server->push("state", QJsonDocument(stateJson(id)).toJson(QJsonDocument::Compact),
                   [](const QByteArray &k) { return k.startsWith(kStreamPrefix); });
}

void WebPanel::ping()
{
    prune();
    if (!m_server || m_server->streamCount() == 0)
        return;
    // Streams of sessions that ended (expired) close; the page then asks for a login.
    if (m_settings.webPasswordProtected) {
        const QHash<QString, Session> live = m_sessions;
        m_server->closeStreams([live](const QByteArray &k) {
            return k.startsWith(kStreamPrefix) && !live.contains(QString::fromLatin1(k.mid(int(qstrlen(kStreamPrefix)))));
        });
    }
    m_server->push("ping", "{}", [](const QByteArray &k) { return k.startsWith(kStreamPrefix); });
}

// --- actions ----------------------------------------------------------------------------------

void WebPanel::waitFor(const std::function<void(ControlExecutor::DoneFn)> &start, const std::function<void(bool, const QString &)> &after)
{
    auto answered = std::make_shared<bool>(false);
    QTimer::singleShot(m_replyTimeoutMs, this, [answered, after] {
        if (*answered)
            return;
        *answered = true;
        after(false, QStringLiteral("timeout"));
    });
    start([answered, after](bool ok, const QString &error) {
        if (*answered)
            return;
        *answered = true;
        after(ok, ok ? QString() : (error.isEmpty() ? QStringLiteral("failed") : error));
    });
}

void WebPanel::verb(const QString &id, const QString &word, const Respond &done)
{
    static const QHash<QString, Verb> verbs{{QStringLiteral("execute"), Verb::Execute}, {QStringLiteral("continue"), Verb::Continue},
                                            {QStringLiteral("update"), Verb::Update},   {QStringLiteral("out"), Verb::Out},
                                            {QStringLiteral("preview"), Verb::Preview}};
    if (!verbs.contains(word))
        return done(fail(404, QStringLiteral("not found")));
    const Project &p = m_host->restProject();
    const Action *clicked = p.find(id);
    if (!clicked)
        return done(fail(404, QStringLiteral("no action %1").arg(id)));
    // The panel is On Air (notes C1.4): a group member runs its whole top-level group.
    const Action *top = p.topLevelOf(id);
    const Action a = top ? *top : *clicked;
    const Verb v = verbs.value(word);
    QString call = word;
    if (a.id != clicked->id)
        call += QStringLiteral(" (clicked: %1)").arg(clicked->name);
    if (!supports(a, v)) {
        log(a.name, call, QStringLiteral("409 no %1").arg(verbName(v)), true);
        return done(fail(409, QStringLiteral("%1 has no %2").arg(typeTitle(a.kind()), verbName(v))));
    }
    if (v == Verb::Preview && !(m_pool && m_pool->setup().preview())) {
        log(a.name, call, QStringLiteral("409 no Preview channel"), true);
        return done(fail(409, QStringLiteral("no Preview channel configured")));
    }
    if (!m_exec)
        return done(fail(503, QStringLiteral("no executor")));
    const QPointer<ControlExecutor> exec = m_exec;
    const QPointer<WebPanel> self(this);
    waitFor([exec, a, v](ControlExecutor::DoneFn fn) {
        if (exec)
            exec->trigger(a, v, fn);
        else
            fn(false, QStringLiteral("no executor"));
    }, [self, done, a, call](bool ok, const QString &error) {
        const bool timeout = !ok && error == QLatin1String("timeout");
        const int status = ok ? 200 : timeout ? 504 : 502;
        if (self)
            self->log(a.name, call, ok ? QStringLiteral("200") : QStringLiteral("%1 %2").arg(status).arg(error), !ok);
        done(ok ? outcome(200, true, {}) : fail(status, timeout ? QStringLiteral("no answer from the renderers in time (the action goes on)") : error));
    });
}

void WebPanel::putFields(const QString &id, const HttpRequest &r, const Respond &done)
{
    const Project &p = m_host->restProject();
    const Action *a = p.find(id);
    if (!a)
        return done(fail(404, QStringLiteral("no action %1").arg(id)));
    // Notes C2.1: On Air only the values of the fields shown on the tile change.
    QStringList ids;
    if (a->kind() != ActionType::Group)
        for (const TemplateField &f : tileFields(*a))
            ids << f.id;
    if (ids.isEmpty())
        return done(fail(403, QStringLiteral("%1 shows no fields on its tile").arg(a->name)));
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(r.body, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return done(fail(400, QStringLiteral("the body must be a JSON object {fieldId: value}")));
    QHash<QString, QString> values;
    const QJsonObject body = doc.object();
    for (auto it = body.begin(); it != body.end(); ++it) {
        if (!ids.contains(it.key()))
            return done(fail(403, QStringLiteral("%1: only the fields shown on the tile can be changed here").arg(it.key())));
        QString text;
        if (!valueText(it.value(), &text))
            return done(fail(400, QStringLiteral("field %1: a string, number, boolean or array of them expected").arg(it.key())));
        values.insert(it.key(), text);
    }
    QString error;
    if (!values.isEmpty() && !m_host->panelSetFields(id, values, &error))
        return done(fail(409, error.isEmpty() ? QStringLiteral("refused") : error));
    const bool commit = r.queryValue("commit") == QLatin1String("1");
    // Enter: Update only while the template (or its top-level group) is on air — only it.
    if (!commit || !m_exec || !m_exec->templateOnAir(m_host->restProject(), id))
        return done(outcome(200, true, {}, {{QStringLiteral("sent"), false}}));
    const Action copy = *m_host->restProject().find(id);
    const QPointer<ControlExecutor> exec = m_exec;
    const QPointer<WebPanel> self(this);
    waitFor([exec, copy](ControlExecutor::DoneFn fn) {
        if (exec)
            exec->trigger(copy, Verb::Update, fn);
        else
            fn(false, QStringLiteral("no executor"));
    }, [self, done, copy](bool ok, const QString &error) {
        const bool timeout = !ok && error == QLatin1String("timeout");
        const int status = ok ? 200 : timeout ? 504 : 502;
        if (self)
            self->log(copy.name, QStringLiteral("update (Enter in a tile field)"), ok ? QStringLiteral("200") : QStringLiteral("%1 %2").arg(status).arg(error), !ok);
        done(ok ? outcome(200, true, {}, {{QStringLiteral("sent"), true}}) : fail(status, error));
    });
}

void WebPanel::cleanup(const Respond &done)
{
    if (!m_exec)
        return done(fail(503, QStringLiteral("no executor")));
    if (!m_pool || m_pool->setup().channels.isEmpty())
        return done(fail(409, QStringLiteral("no channel")));
    const QPointer<ControlExecutor> exec = m_exec;
    const QPointer<WebPanel> self(this);
    waitFor([exec](ControlExecutor::DoneFn fn) {
        if (exec)
            exec->cleanUpAllChannels(fn);
        else
            fn(false, QStringLiteral("no executor"));
    }, [self, done](bool ok, const QString &error) {
        const int status = ok ? 200 : error == QLatin1String("timeout") ? 504 : 502;
        if (self)
            self->log(QStringLiteral("Clean Up All Channels"), QStringLiteral("cleanup"), ok ? QStringLiteral("200") : QStringLiteral("%1 %2").arg(status).arg(error), !ok);
        done(ok ? outcome(200, true, {}) : fail(status, error));
    });
}

// --- playlists (CT§13.5) ------------------------------------------------------------------------

void WebPanel::playlists(const HttpRequest &r, const QStringList &seg, const QByteArray &m, const Respond &done)
{
    // Only what an operator does On Air: read the playlists, move the cursor, run the ops. A
    // page's fields (GET / PUT …/fields) are not offered here (notes TL-3 web).
    const int n = int(seg.size());
    const char *allowed = nullptr;
    if (n <= 2)
        allowed = "GET";
    else if (n == 3 && seg[2] == QLatin1String("cursor"))
        allowed = "PUT";
    else if (n == 3 || (n == 5 && seg[2] == QLatin1String("pages") && seg[4] != QLatin1String("fields")))
        allowed = "POST";
    if (!allowed || !m_playlistRoute)
        return done(fail(404, QStringLiteral("not found")));
    if (m != allowed) {
        HttpResponse resp = fail(405, QStringLiteral("method not allowed (%1)").arg(QLatin1String(allowed)));
        resp.addHeader("Allow", allowed);
        return done(resp);
    }
    QStringList rest{QStringLiteral("api")};
    rest << seg;
    if (m == "GET")
        return m_playlistRoute(r, rest, m, done);
    // Ops and cursor moves are log rows (source Web), as the actions' verbs.
    QString name = seg[1];
    if (const Playlist *pl = m_host->restProject().playlist(seg[1]))
        name = pl->name;
    QString call = n == 5 ? QStringLiteral("page %1: %2").arg(seg[3], seg[4]) : seg[2];
    if (n == 3 && seg[2] == QLatin1String("cursor"))
        call = QStringLiteral("cursor %1").arg(QJsonDocument::fromJson(r.body).object().value(QStringLiteral("page")).toVariant().toString());
    const QPointer<WebPanel> self(this);
    m_playlistRoute(r, rest, m, [self, done, name, call](HttpResponse resp) {
        if (self) {
            const QJsonObject o = QJsonDocument::fromJson(resp.body).object();
            const QString err = o.value(QStringLiteral("error")).toString();
            const bool bad = resp.status >= 400 || (o.contains(QStringLiteral("ok")) && !o.value(QStringLiteral("ok")).toBool());
            self->log(name, call, err.isEmpty() ? QString::number(resp.status) : QStringLiteral("%1 %2").arg(resp.status).arg(err), bad);
        }
        done(std::move(resp));
    });
}

} // namespace obc::control
