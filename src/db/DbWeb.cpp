#include "DbWebPrivate.h"

#include "DbBackup.h"

#include "DbServer.h"
#include "DbStore.h"
#include "help/ManualIndex.h"
#include "help/ManualLocator.h"

#include <QFile>
#include <QLoggingCategory>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QStorageInfo>
#include <QRegularExpression>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>

#include <psapi.h>
#endif

Q_LOGGING_CATEGORY(lcDbHttp, "obc.db.http")

namespace obc::db {

using namespace web;

namespace {

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QByteArray randomToken(int bytes = 32)
{
    QByteArray raw(bytes, '\0');
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(raw.data()), bytes / 4);
    return raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

qint64 residentKb()
{
#ifdef Q_OS_LINUX
    QFile f(QStringLiteral("/proc/self/status"));
    if (f.open(QIODevice::ReadOnly))
        for (const QByteArray &l : f.readAll().split('\n'))
            if (l.startsWith("VmRSS:"))
                return l.mid(6).trimmed().split(' ').value(0).toLongLong();
#elif defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc))
        return qint64(pmc.WorkingSetSize / 1024);
#endif
    return 0;
}

QByteArray mimeOf(const QString &path)
{
    if (path.endsWith(QLatin1String(".html")))
        return "text/html; charset=utf-8";
    if (path.endsWith(QLatin1String(".js")))
        return "text/javascript; charset=utf-8";
    if (path.endsWith(QLatin1String(".css")))
        return "text/css; charset=utf-8";
    if (path.endsWith(QLatin1String(".svg")))
        return "image/svg+xml";
    if (path.endsWith(QLatin1String(".png")))
        return "image/png";
    if (path.endsWith(QLatin1String(".txt")))
        return "text/plain; charset=utf-8";
    return "application/octet-stream";
}

} // namespace

DbWeb::DbWeb(DbServer *server, DbStore *store, const DbConfig &config, QObject *parent)
    : QObject(parent)
    , m_server(server)
    , m_store(store)
    , m_config(config)
{
    m_startedMs = nowMs();
    m_http = std::make_unique<HttpServer>([this](const HttpRequest &r) { return handle(r); }, 4, this);
    m_http->maxBody = 8 * 1024 * 1024;
    m_http->uploadPrefix = "/api/v1/import/";
    m_http->serverName = "OBC-Database";
    if (m_server)
        m_observer = m_server->addObserver([this](const QByteArray &kind, const QVariantMap &data) { onServerEvent(kind, data); });
}

DbWeb::~DbWeb()
{
    if (m_server)
        m_server->removeObserver(m_observer);
    stop();
}

bool DbWeb::start(QString *error)
{
    QList<QHostAddress> addrs;
    for (const QString &l : m_config.httpListen) {
        if (l == QLatin1String("localhost")) {
            addrs << QHostAddress(QHostAddress::LocalHost);
            continue;
        }
        const QHostAddress a(l);
        if (a.isNull()) {
            *error = QStringLiteral("invalid http.listen address %1").arg(l);
            return false;
        }
        addrs << a;
    }
    if (!m_http->listen(addrs, m_config.httpPort, m_config.absolutePath(m_config.tlsCert),
                        m_config.absolutePath(m_config.tlsKey), error))
        return false;
    bool loopbackOnly = true;
    for (const QHostAddress &a : addrs)
        loopbackOnly &= a.isLoopback();
    if (!loopbackOnly && !m_http->tls())
        qCWarning(lcDbHttp) << "the web interface listens on a non-loopback address without TLS (http.tls_cert/tls_key)";
    qCInfo(lcDbHttp).noquote() << QStringLiteral("web interface on %1://%2:%3")
                                      .arg(m_http->tls() ? QStringLiteral("https") : QStringLiteral("http"),
                                           m_config.httpListen.join(u','))
                                      .arg(port());
    m_statusTimer = new QTimer(this);
    m_statusTimer->setInterval(2000);
    connect(m_statusTimer, &QTimer::timeout, this, &DbWeb::pushStatus);
    m_statusTimer->start();
    return true;
}

void DbWeb::stop()
{
    if (m_statusTimer)
        m_statusTimer->stop();
    if (m_http) {
        m_http->close();
    }
}

quint16 DbWeb::port() const
{
    return m_http ? m_http->port() : 0;
}

bool DbWeb::tls() const
{
    return m_http && m_http->tls();
}

QString DbWeb::baseUrl() const
{
    return QStringLiteral("%1://127.0.0.1:%2").arg(tls() ? QStringLiteral("https") : QStringLiteral("http")).arg(port());
}

void DbWeb::setState(const QString &state)
{
    {
        std::lock_guard g(m_lock);
        m_state = state;
    }
    if (state == QLatin1String("stopping") && m_http)
        m_http->push("status", QJsonDocument(QJsonObject{{QStringLiteral("state"), state}}).toJson(QJsonDocument::Compact));
}

QString DbWeb::state() const
{
    std::lock_guard g(m_lock);
    return m_state;
}

QString DbWeb::issueOtp()
{
    const QString otp = QString::fromLatin1(randomToken(24));
    std::lock_guard g(m_lock);
    const qint64 now = nowMs();
    for (auto it = m_otps.begin(); it != m_otps.end();)
        it = it.value() < now ? m_otps.erase(it) : std::next(it);
    m_otps.insert(otp, now + 60000);
    return otp;
}

// --- dispatch ---------------------------------------------------------------------------

HttpResponse DbWeb::handle(const HttpRequest &r)
{
    const QString &p = r.path;
    if (p == QLatin1String("/health") || p == QLatin1String("/health/ready")) {
        if (r.method != "GET" && r.method != "HEAD")
            return error(405, "method_not_allowed", QStringLiteral("GET only"));
        if (p.endsWith(QLatin1String("/ready"))) {
            const bool ready = m_ready && m_server && m_server->namingPort() && m_server->serverPort() && m_store->isOpen()
                               && state() != QLatin1String("stopping");
            return json(ready ? 200 : 503, QJsonObject{{QStringLiteral("ready"), ready}});
        }
        int status = 200;
        const QJsonObject h = healthJson(&status);
        return json(status, h);
    }
    if (p == QLatin1String("/login"))
        return otpLogin(r);
    if (p.startsWith(QLatin1String("/api/v1/")) || p == QLatin1String("/api/v1"))
        return api(r);
    return staticFile(r);
}

// The user manual (docs/manual), installed next to the programs (src/help/ManualLocator):
// /manual/<page>, /manual/images/<picture>, and /manual/go/<id>, which answers with the page
// that holds the anchor <id> (the web interface's Help button opens the current page's id).
// No session needed, as for the interface's own files.
static HttpResponse manualFile(const HttpRequest &r)
{
    const QString dir = obc::manual::manualDir();
    if (dir.isEmpty())
        return HttpResponse::text(404, "the manual is not installed\n");
    QString rel = r.path.mid(int(qstrlen("/manual/")));
    if (rel.startsWith(QLatin1String("go/"))) {
        static const obc::manual::ManualIndex index = [&dir] {
            obc::manual::ManualIndex i;
            i.load(dir);
            return i;
        }();
        const QString id = rel.mid(3);
        const QString file = index.fileOf(id);
        HttpResponse resp = HttpResponse::text(302, "", "text/plain");
        resp.addHeader("Location", file.isEmpty() ? QByteArray("/manual/index.html")
                                                  : (QStringLiteral("/manual/") + file + u'#' + id).toUtf8());
        return resp;
    }
    if (rel.isEmpty())
        rel = QStringLiteral("index.html");
    QString sub;
    if (rel.startsWith(QLatin1String("images/"))) {
        sub = QStringLiteral("images/");
        rel = rel.mid(7);
    }
    static const QRegularExpression safe(QStringLiteral("^[a-z0-9][a-z0-9._-]*$"));
    if (!safe.match(rel).hasMatch() || rel.contains(QLatin1String("..")))
        return HttpResponse::text(404, "not found\n");
    QFile f(dir + u'/' + sub + rel);
    if (!f.open(QIODevice::ReadOnly))
        return HttpResponse::text(404, "not found\n");
    HttpResponse resp = HttpResponse::text(200, f.readAll(), rel.endsWith(QLatin1String(".pdf")) ? QByteArray("application/pdf") : mimeOf(rel));
    if (rel.endsWith(QLatin1String(".html")))
        resp.addHeader("Content-Security-Policy",
                       "default-src 'self'; img-src 'self' data:; style-src 'self'; script-src 'none'; "
                       "frame-ancestors 'none'; base-uri 'none'; form-action 'none'");
    resp.addHeader("Cache-Control", "no-cache");
    return resp;
}

HttpResponse DbWeb::staticFile(const HttpRequest &r)
{
    if (r.method != "GET" && r.method != "HEAD")
        return error(405, "method_not_allowed", QStringLiteral("GET only"));
    if (r.path == QLatin1String("/manual")) {
        HttpResponse resp = HttpResponse::text(302, "", "text/plain");
        resp.addHeader("Location", "/manual/");
        return resp;
    }
    if (r.path.startsWith(QLatin1String("/manual/")))
        return manualFile(r);
    QString name;
    if (r.path == QLatin1String("/") || r.path == QLatin1String("/index.html"))
        name = QStringLiteral("index.html");
    else if (r.path.startsWith(QLatin1String("/assets/")))
        name = r.path.mid(8);
    static const QRegularExpression safe(QStringLiteral("^[a-z0-9][a-z0-9._-]*$"));
    if (name.isEmpty() || !safe.match(name).hasMatch() || name.contains(QLatin1String("..")))
        return HttpResponse::text(404, "not found\n");
    QFile f(QStringLiteral(":/obcdb/web/") + name);
    if (!f.open(QIODevice::ReadOnly))
        return HttpResponse::text(404, "not found\n");
    HttpResponse resp = HttpResponse::text(200, f.readAll(), mimeOf(name));
    if (name.endsWith(QLatin1String(".html")))
        resp.addHeader("Content-Security-Policy",
                       "default-src 'self'; img-src 'self' data: blob:; style-src 'self'; script-src 'self'; "
                       "connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'");
    resp.addHeader("Cache-Control", "no-cache");
    return resp;
}

// WEB§4.2: /login?otp=… from a loopback address -> session of http.local_user.
HttpResponse DbWeb::otpLogin(const HttpRequest &r)
{
    const QString otp = r.queryValue("otp");
    if (r.method != "GET" || otp.isEmpty())
        return HttpResponse::text(404, "not found\n");
    if (!r.peer.isLoopback())
        return error(403, "access_denied", QStringLiteral("one-time login links are accepted from this machine only"));
    {
        std::lock_guard g(m_lock);
        const qint64 exp = m_otps.take(otp);
        if (exp < nowMs())
            return error(403, "access_denied", QStringLiteral("the login link is invalid or expired"));
    }
    const auto u = m_store->userByNick(m_config.localUser.toUtf8());
    if (!u || !u->active)
        return error(403, "access_denied", QStringLiteral("http.local_user is not an active user"));
    WebSession ws;
    const QByteArray cookie = newSessionCookie(u->id, &ws);
    QString next = r.queryValue("next");
    if (!next.startsWith(u'/') || next.startsWith(QLatin1String("//")))
        next = QStringLiteral("/");
    HttpResponse resp = HttpResponse::text(302, "", "text/plain");
    resp.addHeader("Set-Cookie", cookie);
    resp.addHeader("Location", next.toUtf8());
    qCInfo(lcDbHttp) << "web login (one-time link) as" << QString::fromUtf8(u->nick);
    return resp;
}

QByteArray DbWeb::newSessionCookie(int user, WebSession *out)
{
    WebSession ws;
    ws.token = randomToken();
    ws.user = user;
    ws.csrf = randomToken(24);
    ws.expires = nowMs() + qint64(m_config.sessionHours) * 3600 * 1000;
    {
        std::lock_guard g(m_lock);
        const qint64 now = nowMs();
        for (auto it = m_sessions.begin(); it != m_sessions.end();)
            it = it->expires < now ? m_sessions.erase(it) : std::next(it);
        m_sessions.insert(ws.token, ws);
    }
    if (out)
        *out = ws;
    QByteArray c = "obcdb_session=" + ws.token + "; Path=/; HttpOnly; SameSite=Strict; Max-Age="
                   + QByteArray::number(m_config.sessionHours * 3600);
    if (tls())
        c += "; Secure";
    return c;
}

bool DbWeb::authenticate(Ctx &c)
{
    const QByteArray auth = c.req.header("authorization");
    if (auth.startsWith("Bearer ")) {
        const auto t = m_store->tokenFor(QString::fromLatin1(auth.mid(7).trimmed()));
        if (!t)
            return false;
        const auto u = m_store->user(t->user);
        if (!u || !u->active)
            return false;
        c.user = t->user;
        c.token = "bearer:" + t->id.toLatin1();
        return true;
    }
    const QByteArray tok = c.req.cookie("obcdb_session");
    if (tok.isEmpty())
        return false;
    std::lock_guard g(m_lock);
    auto it = m_sessions.find(tok);
    if (it == m_sessions.end())
        return false;
    if (it->expires < nowMs()) {
        m_sessions.erase(it);
        return false;
    }
    const auto u = m_store->user(it->user);
    if (!u || !u->active) {
        m_sessions.erase(it);
        return false;
    }
    c.user = it->user;
    c.viaCookie = true;
    c.token = it->token;
    c.csrf = it->csrf;
    return true;
}

// --- status / health ------------------------------------------------------------------------

QJsonObject DbWeb::healthJson(int *httpStatus)
{
    QString st = state();
    const bool readOnly = !m_store->writable();
    if (st == QLatin1String("ok") && readOnly)
        st = QStringLiteral("degraded");
    const bool naming = m_server && m_server->namingPort() != 0, server = m_server && m_server->serverPort() != 0;
    if (st == QLatin1String("ok") && (!naming || !server))
        st = QStringLiteral("degraded");
    *httpStatus = st == QLatin1String("ok") || st == QLatin1String("degraded") ? 200 : 503;
    return QJsonObject{
        {QStringLiteral("status"), st},
        {QStringLiteral("version"), QStringLiteral(OBC_DB_VERSION)},
        {QStringLiteral("instance"), m_store->instanceId()},
        {QStringLiteral("server_name"), m_config.serverName},
        {QStringLiteral("uptime_s"), qint64((nowMs() - m_startedMs) / 1000)},
        {QStringLiteral("read_only"), readOnly},
        {QStringLiteral("sessions"), m_server ? m_server->sessions().count() : 0},
        {QStringLiteral("corba"), QJsonObject{{QStringLiteral("naming"), naming}, {QStringLiteral("server"), server}}},
        {QStringLiteral("storage"), QJsonObject{{QStringLiteral("free_mb"), m_store->freeMb()}}},
    };
}

QJsonObject DbWeb::statusJson()
{
    int hs = 200;
    QJsonObject o = healthJson(&hs);
    QJsonObject byModule{{QStringLiteral("engine"), 0}, {QStringLiteral("gui"), 0}, {QStringLiteral("obc"), 0},
                         {QStringLiteral("terminal"), 0}, {QStringLiteral("other"), 0}};
    int orphaned = 0;
    if (m_server)
        for (const auto &s : m_server->sessions().all()) {
            QString kind;
            const QString mod = QString::fromUtf8(s->module);
            if (s->flags == 0 || s->flags == 0x100)
                kind = QStringLiteral("engine");
            else if (s->flags == 0x400)
                kind = QStringLiteral("terminal");
            else if (mod.startsWith(QLatin1String("obc")))
                kind = QStringLiteral("obc");
            else if (mod == QLatin1String("viz_gui") || (s->flags & 0x80000000u))
                kind = QStringLiteral("gui");
            else
                kind = QStringLiteral("other");
            byModule[kind] = byModule[kind].toInt() + 1;
            orphaned += s->connId == 0;
        }
    int writes = 0;
    const int open = m_server ? m_server->openFileCount(&writes) : 0;
    const DbStats st = m_store->stats();
    QJsonObject types;
    for (auto it = st.perType.cbegin(); it != st.perType.cend(); ++it) {
        const auto t = m_store->objectType(it.key());
        types.insert(t ? QString::fromLatin1(t->name) : QString::number(it.key()),
                     QJsonObject{{QStringLiteral("type"), it.key()},
                                 {QStringLiteral("files"), it.value().first},
                                 {QStringLiteral("bytes"), it.value().second}});
    }
    double rate = 0, peak = 0;
    {
        std::lock_guard g(m_lock);
        rate = m_rate;
        peak = m_peak;
    }
    const double uptime = std::max<double>(1.0, double(nowMs() - m_startedMs) / 1000.0);
    const quint64 total = m_server ? m_server->requestCount() : 0;
    QString host = QStringLiteral("127.0.0.1");
    if (m_config.listen.value(0) != QLatin1String("127.0.0.1") && m_config.listen.value(0) != QLatin1String("localhost")) {
        for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces())
            if ((iface.flags() & QNetworkInterface::IsUp) && !(iface.flags() & QNetworkInterface::IsLoopBack))
                for (const QNetworkAddressEntry &e : iface.addressEntries())
                    if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && host == QLatin1String("127.0.0.1"))
                        host = e.ip().toString();
    }
    QJsonArray warnings;
    bool loopbackOnly = true;
    for (const QString &l : m_config.httpListen)
        loopbackOnly &= l == QLatin1String("localhost") || QHostAddress(l).isLoopback();
    if (!loopbackOnly && !tls())
        warnings.append(QStringLiteral("The web interface is reachable from other machines without TLS."));
    if (!m_store->writable())
        warnings.append(QStringLiteral("Free disk space is below storage.min_free_mb: the server is read-only."));
    o.insert(QStringLiteral("data_dir"), m_config.dataDir);
    o.insert(QStringLiteral("started_at"), iso(quint32(m_startedMs / 1000)));
    o.insert(QStringLiteral("storage_format"), QStringLiteral("obcdb-store 1"));
    o.insert(QStringLiteral("listeners"),
             QJsonObject{
                 {QStringLiteral("naming"), QJsonObject{{QStringLiteral("port"), m_server ? m_server->namingPort() : 0},
                                                        {QStringLiteral("addresses"), QJsonArray::fromStringList(m_config.listen)}}},
                 {QStringLiteral("server"), QJsonObject{{QStringLiteral("port"), m_server ? m_server->serverPort() : 0},
                                                        {QStringLiteral("name"), m_config.serverName},
                                                        {QStringLiteral("advertise"), QJsonArray::fromStringList(m_config.advertise)}}},
                 {QStringLiteral("http"), QJsonObject{{QStringLiteral("port"), port()},
                                                      {QStringLiteral("addresses"), QJsonArray::fromStringList(m_config.httpListen)},
                                                      {QStringLiteral("tls"), tls()}}},
             });
    o.insert(QStringLiteral("session_counts"),
             QJsonObject{{QStringLiteral("total"), m_server ? m_server->sessions().count() : 0},
                         {QStringLiteral("orphaned"), orphaned},
                         {QStringLiteral("by_module"), byModule},
                         {QStringLiteral("web_streams"), m_http ? m_http->streamCount() : 0}});
    o.insert(QStringLiteral("open_files"), open);
    o.insert(QStringLiteral("open_writes"), writes);
    o.insert(QStringLiteral("locks"), m_server ? m_server->lockCount() : 0);
    o.insert(QStringLiteral("checked_out"), st.checkedOut);
    o.insert(QStringLiteral("requests"), QJsonObject{{QStringLiteral("total"), qint64(total)},
                                                     {QStringLiteral("rate"), rate},
                                                     {QStringLiteral("peak"), peak},
                                                     {QStringLiteral("average"), double(total) / uptime}});
    o.insert(QStringLiteral("disk"), QJsonObject{{QStringLiteral("free_mb"), m_store->freeMb()},
                                                 {QStringLiteral("min_free_mb"), m_config.minFreeMb},
                                                 {QStringLiteral("read_only"), !m_store->writable()},
                                                 {QStringLiteral("critical"), m_store->space() == DbSpace::Critical}});
    o.insert(QStringLiteral("memory_kb"), residentKb());
    o.insert(QStringLiteral("journal_level"), m_config.journalLevel);
    o.insert(QStringLiteral("content"), QJsonObject{{QStringLiteral("projects"), st.projects},
                                                    {QStringLiteral("folders"), st.folders},
                                                    {QStringLiteral("files"), st.files},
                                                    {QStringLiteral("bytes"), st.bytes},
                                                    {QStringLiteral("revisions"), st.revisions},
                                                    {QStringLiteral("revision_bytes"), st.revisionBytes},
                                                    {QStringLiteral("trash"), m_store->trashCount()},
                                                    {QStringLiteral("types"), types}});
    {
        // ST§6.2: the newest restore point and the next scheduled run (backup keys are live).
        const DbConfig live = DbConfig::load(m_config.dataDir);
        const QList<DbRestorePoint> points = listRestorePoints(live.absoluteBackupDir());
        QJsonValue last = QJsonValue::Null;
        if (!points.isEmpty())
            last = QJsonObject{{QStringLiteral("id"), points.first().id},
                               {QStringLiteral("time"), QDateTime::fromMSecsSinceEpoch(points.first().time, QTimeZone::UTC).toString(Qt::ISODate)},
                               {QStringLiteral("result"), points.first().result},
                               {QStringLiteral("files"), points.first().files},
                               {QStringLiteral("bytes"), points.first().bytes}};
        const QDateTime next = nextScheduledBackup(live.backupSchedule, QDateTime::currentDateTime());
        o.insert(QStringLiteral("backup"), QJsonObject{{QStringLiteral("last"), last},
                                                       {QStringLiteral("points"), int(points.size())},
                                                       {QStringLiteral("schedule"), live.backupSchedule},
                                                       {QStringLiteral("next"), next.isValid() ? QJsonValue(next.toUTC().toString(Qt::ISODate)) : QJsonValue()},
                                                       {QStringLiteral("available"), true}});
    }
    o.insert(QStringLiteral("connection"), QStringLiteral("%1@%2:%3").arg(m_config.serverName, host).arg(m_server ? m_server->namingPort() : 0));
    o.insert(QStringLiteral("warnings"), warnings);
    return o;
}

// --- live updates (WEB§2) ----------------------------------------------------------------------

void DbWeb::pushStatus()
{
    const qint64 now = nowMs();
    const quint64 count = m_server ? m_server->requestCount() : 0;
    {
        std::lock_guard g(m_lock);
        if (m_lastSampleMs) {
            m_rate = double(count - m_lastCount) * 1000.0 / double(std::max<qint64>(1, now - m_lastSampleMs));
            m_peak = std::max(m_peak, m_rate);
        }
        m_lastCount = count;
        m_lastSampleMs = now;
        // expire web sessions, forget old login failures
        for (auto it = m_sessions.begin(); it != m_sessions.end();)
            it = it->expires < now ? m_sessions.erase(it) : std::next(it);
        for (auto it = m_attempts.begin(); it != m_attempts.end();) {
            const bool stale = it->blockedUntil < now
                               && (it->failures.isEmpty() || it->failures.last() < now - qint64(rateWindowSec) * 1000);
            it = stale ? m_attempts.erase(it) : std::next(it);
        }
    }
    if (!m_http || m_http->streamCount() == 0)
        return;
    int hs = 200;
    QJsonObject h = healthJson(&hs);
    h.insert(QStringLiteral("rate"), m_rate);
    m_http->push("status", QJsonDocument(h).toJson(QJsonDocument::Compact));
}

void DbWeb::onServerEvent(const QByteArray &kind, const QVariantMap &data)
{
    if (!m_http || m_http->streamCount() == 0)
        return;
    m_http->push(kind, QJsonDocument(QJsonObject::fromVariantMap(data)).toJson(QJsonDocument::Compact));
}

} // namespace obc::db
