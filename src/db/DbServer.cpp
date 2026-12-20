#include "DbServer.h"
#include "DbPlatform.h"
#include "DbJobs.h"

#include <QJsonObject>

#include "DbStore.h"

#include "gh/Cdr.h"
#include "gh/GiopConnection.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QtEndian>
#include <QPointer>

#include <future>

#ifdef Q_OS_UNIX
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

#include "platform/PosixCompat.h"
#elif defined(Q_OS_WIN)
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

Q_LOGGING_CATEGORY(lcDbCorba, "obc.db.corba")

namespace obc::db {

using namespace obc::gh;

namespace {
constexpr quint32 kMaxMessage = 16u * 1024u * 1024u; // P§2 rule 3
const QByteArray kNameServiceKey = QByteArrayLiteral("NameService");

void setKeepAlive(QTcpSocket *s)
{
    s->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
#ifdef Q_OS_UNIX
    // P§5.4: 30 s idle, 10 s interval, 3 probes.
    const int fd = int(s->socketDescriptor());
    int idle = 30, intvl = 10, cnt = 3;
#ifdef TCP_KEEPIDLE
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
#else
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &idle, sizeof idle); // macOS
#endif
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof intvl);
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof cnt);
#elif defined(Q_OS_WIN)
    // The same values; these options exist since Windows 10 1709.
    const SOCKET sock = SOCKET(s->socketDescriptor());
    DWORD idle = 30, intvl = 10, cnt = 3;
    ::setsockopt(sock, IPPROTO_TCP, TCP_KEEPIDLE, reinterpret_cast<const char *>(&idle), sizeof idle);
    ::setsockopt(sock, IPPROTO_TCP, TCP_KEEPINTVL, reinterpret_cast<const char *>(&intvl), sizeof intvl);
    ::setsockopt(sock, IPPROTO_TCP, TCP_KEEPCNT, reinterpret_cast<const char *>(&cnt), sizeof cnt);
#endif
}
} // namespace

// --- SessionManager -------------------------------------------------------------------

std::shared_ptr<Session> SessionManager::find(qint32 id) const
{
    std::lock_guard g(m_lock);
    return m_sessions.value(id);
}

std::shared_ptr<Session> SessionManager::add(int userId, const QByteArray &module, const QByteArray &host, quint32 flags,
                                             quint64 connId, const QByteArray &receiverKey, bool callbacks)
{
    std::lock_guard g(m_lock);
    if (!m_seeded) {
        m_counter = quint16(QRandomGenerator::global()->bounded(1, 0xFFFF));
        m_seeded = true;
    }
    qint32 id = 0;
    for (int guard = 0; guard < 0x10000; ++guard) {
        if (++m_counter == 0)
            ++m_counter;
        id = qint32(0x01000000u | m_counter); // P§5.2 form 0x0100xxxx
        if (!m_sessions.contains(id))
            break;
    }
    auto s = std::make_shared<Session>();
    s->id = id;
    s->userId = userId;
    s->module = module;
    s->host = host;
    s->flags = flags;
    s->loginTime = quint32(QDateTime::currentSecsSinceEpoch());
    s->lastActivity = s->loginTime;
    s->connId = m_closed.contains(connId) ? 0 : connId;
    s->orphanedAt = s->connId ? 0 : QDateTime::currentMSecsSinceEpoch();
    s->receiverKey = receiverKey;
    s->callbacks = callbacks;
    // P§6.3 default mask by Login flags. Viz Engine 5.3 logs its sessions in
    // with flags 0 (modules "viz", "viz_bgl") and must not get UpdateIn*
    // callbacks: it crashed on UpdateInDBEngine [V live 2026-11-02].
    s->mask = (flags == 0x100 || flags == 0) ? Notify::Messages
              : flags == 0x400              ? (Notify::DbEngine | Notify::Messages)
                                            : Notify::All;
    m_sessions.insert(id, s);
    return s;
}

QList<std::shared_ptr<Session>> SessionManager::all() const
{
    std::lock_guard g(m_lock);
    QList<std::shared_ptr<Session>> l = m_sessions.values();
    std::sort(l.begin(), l.end(), [](const auto &a, const auto &b) { return a->loginTime != b->loginTime ? a->loginTime < b->loginTime : a->id < b->id; });
    return l;
}

int SessionManager::count() const
{
    std::lock_guard g(m_lock);
    return int(m_sessions.size());
}

int SessionManager::countForUser(int userId) const
{
    std::lock_guard g(m_lock);
    int n = 0;
    for (const auto &s : m_sessions)
        if (s->userId == userId && s->connId)
            ++n;
    return n;
}

std::shared_ptr<Session> SessionManager::remove(qint32 id)
{
    std::lock_guard g(m_lock);
    return m_sessions.take(id);
}

QList<std::shared_ptr<Session>> SessionManager::orphan(quint64 connId)
{
    std::lock_guard g(m_lock);
    QList<std::shared_ptr<Session>> out;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_closed.insert(connId);
    if (m_closed.size() > 20000) // ids grow monotonically; a racing Login is seconds old at most
        for (auto it = m_closed.begin(); it != m_closed.end();)
            it = *it + 10000 < connId ? m_closed.erase(it) : std::next(it);
    for (const auto &s : m_sessions)
        if (s->connId == connId) {
            s->connId = 0;
            s->orphanedAt = now;
            s->callbacks = false;
            out.append(s);
        }
    return out;
}

QList<std::shared_ptr<Session>> SessionManager::expired(qint64 nowMs, int timeoutSec)
{
    std::lock_guard g(m_lock);
    QList<std::shared_ptr<Session>> out;
    for (auto it = m_sessions.begin(); it != m_sessions.end();) {
        if ((*it)->connId == 0 && nowMs - (*it)->orphanedAt >= qint64(timeoutSec) * 1000) {
            out.append(*it);
            it = m_sessions.erase(it);
        } else {
            ++it;
        }
    }
    return out;
}

bool SessionManager::rebind(qint32 id, quint64 connId, const QByteArray &receiverKey, bool callbacks)
{
    std::lock_guard g(m_lock);
    auto s = m_sessions.value(id);
    if (!s)
        return false;
    const bool closed = m_closed.contains(connId);
    s->connId = closed ? 0 : connId;
    s->orphanedAt = closed ? QDateTime::currentMSecsSinceEpoch() : 0;
    s->receiverKey = receiverKey;
    s->callbacks = callbacks && !closed;
    return !closed;
}

void SessionManager::setMask(qint32 id, quint32 mask)
{
    std::lock_guard g(m_lock);
    if (auto s = m_sessions.value(id))
        s->mask = mask;
}

QList<SessionManager::Target> SessionManager::targets(quint32 bit, const QByteArray &module) const
{
    std::lock_guard g(m_lock);
    QList<Target> out;
    for (const auto &s : m_sessions)
        if (s->connId && s->callbacks && (bit == 0 || (s->mask & bit)) && (module.isEmpty() || s->module == module))
            out.append({s->id, s->connId, s->receiverKey});
    return out;
}

qint32 SessionManager::lockHolder(const GhUuid &file) const
{
    std::lock_guard g(m_lock);
    return m_locks.value(file, 0);
}

bool SessionManager::lock(const GhUuid &file, qint32 session)
{
    std::lock_guard g(m_lock);
    const qint32 h = m_locks.value(file, 0);
    if (h && h != session)
        return false;
    m_locks.insert(file, session);
    return true;
}

bool SessionManager::unlock(const GhUuid &file)
{
    std::lock_guard g(m_lock);
    return m_locks.remove(file) > 0;
}

QList<GhUuid> SessionManager::locksOf(qint32 session) const
{
    std::lock_guard g(m_lock);
    QList<GhUuid> out;
    for (auto it = m_locks.cbegin(); it != m_locks.cend(); ++it)
        if (it.value() == session)
            out.append(it.key());
    std::sort(out.begin(), out.end());
    return out;
}

QList<GhUuid> SessionManager::releaseLocks(qint32 session)
{
    std::lock_guard g(m_lock);
    QList<GhUuid> out;
    for (auto it = m_locks.begin(); it != m_locks.end();) {
        if (it.value() == session) {
            out.append(it.key());
            it = m_locks.erase(it);
        } else {
            ++it;
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// --- ServerConnection ---------------------------------------------------------------------

class ServerConnection : public QObject
{
public:
    ServerConnection(DbServer *server, QTcpSocket *socket, quint64 id, bool naming)
        : QObject(server)
        , m_server(server)
        , m_id(id)
    {
        setKeepAlive(socket);
        m_giop = new GiopConnection(socket, this);
        m_giop->setMaxMessageSize(kMaxMessage);
        // P§2 rule 5: the first callback carries CodeSets.
        m_giop->setInitialContexts({makeCodeSetsContext()});
        m_giop->setLocateHandler([server](const QByteArray &key) {
            return key == kNameServiceKey || key == server->namingContextKey() || key == server->dbKey();
        });
        m_ctx.connId = id;
        m_ctx.peer = socket->peerAddress();
        m_ctx.local = socket->localAddress();
        m_ctx.namingPort = naming;
        connect(m_giop, &GiopConnection::requestReceived, this, &ServerConnection::onRequest);
        connect(m_giop, &GiopConnection::disconnected, this, [this] { m_server->connectionClosed(this); });
        connect(m_giop, &GiopConnection::protocolError, this, [this](const QString &why) {
            qCInfo(lcDbCorba) << "connection" << m_id << "protocol error:" << why;
        });
    }

    quint64 id() const { return m_id; }
    GiopConnection *giop() const { return m_giop; }

    void onRequest(const GiopMessage &m)
    {
        if (!m_sawFirst) {
            m_sawFirst = true;
            // P§2 rule 5: CodeSets and BI_DIR_IIOP on the first request.
            for (const ServiceContext &c : m.contexts)
                if (c.id == kCtxBiDirIiop) {
                    bool ok = false;
                    m_ctx.biDir = parseBiDirContext(c.data, &ok);
                    m_ctx.hadBiDir = true;
                }
        }
        m_queue.push_back(m);
        pump();
    }

    void pump()
    {
        if (m_busy || m_queue.empty() || m_closing)
            return;
        m_busy = true;
        GiopMessage m = std::move(m_queue.front());
        m_queue.pop_front();
        const RequestContext ctx = m_ctx;
        DbServer *server = m_server;
        QPointer<ServerConnection> self(this);
        server->countRequest();
        if (server->requestTrace)
            server->requestTrace(ctx.connId, m.operation);
        server->m_pool.start([server, ctx, m, self] {
            EncodedReply r = handleRequest(*server, ctx, m);
            if (!m.responseExpected())
                r.send = false;
            QMetaObject::invokeMethod(server, [self, r, rid = m.requestId] {
                if (!self)
                    return;
                if (r.send) {
                    const QByteArray body = r.body;
                    self->m_giop->sendReply(rid, r.status, [&body](CdrWriter &w) { w.writeRaw(body); });
                }
                self->m_busy = false;
                self->pump();
            });
        });
    }

    void close()
    {
        m_closing = true;
        m_giop->close();
    }

private:
    DbServer *m_server;
    GiopConnection *m_giop = nullptr;
    quint64 m_id;
    bool m_sawFirst = false;
    bool m_busy = false;
    bool m_closing = false;
    std::deque<GiopMessage> m_queue;
    RequestContext m_ctx;
};

// --- DbServer ---------------------------------------------------------------------------

DbServer::DbServer(DbStore *store, const DbConfig &config, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_config(config)
{
    qRegisterMetaType<obc::gh::GiopMessage>();
    m_epoch = quint64(QDateTime::currentMSecsSinceEpoch()) * 1000u + quint64(QRandomGenerator::global()->bounded(1000));
    m_startTime = quint32(QDateTime::currentSecsSinceEpoch());
    QByteArray ep(8, '\0');
    qToLittleEndian<quint64>(m_epoch, ep.data());
    // P§4.2 key formats.
    m_nsKey = QByteArray("OBCNS", 6) + ep;
    m_dbKey = QByteArray("OBCDB", 6) + ep + config.serverName.toUtf8();
    const int workers = config.workers > 0 ? config.workers : std::max(2, QThread::idealThreadCount());
    m_pool.setMaxThreadCount(std::max(2, workers));
    m_pool.setExpiryTimeout(-1); // workers keep their SQLite connections
    m_jobs = std::make_unique<DbJobs>();
    m_jobs->onChange = [this](const QJsonObject &job) { notify("job", job.toVariantMap()); };
}

DbServer::~DbServer()
{
    m_jobs.reset(); // cancels and joins running jobs before the store can go
    stop();
    m_pool.waitForDone();
}

bool DbServer::start(QString *error)
{
#ifdef Q_OS_UNIX
    obc::posix::raiseDescriptorLimit(); // one socket per client (macOS starts with 256 descriptors)
#endif
    QList<QHostAddress> addrs;
    for (const QString &l : m_config.listen) {
        if (l == QLatin1String("localhost")) {
            addrs << QHostAddress(QHostAddress::LocalHost);
            continue;
        }
        QHostAddress a(l);
        if (a.isNull()) {
            *error = QStringLiteral("invalid listen address %1").arg(l);
            return false;
        }
        addrs << a;
    }
    auto bind = [&](quint16 port, bool naming, QList<QTcpServer *> *list) {
        for (const QHostAddress &a : addrs) {
            auto *srv = new QTcpServer(this);
            if (!srv->listen(a, port)) {
                *error = QStringLiteral("cannot listen on %1:%2: %3").arg(a.toString()).arg(port).arg(srv->errorString());
                delete srv;
                return false;
            }
            connect(srv, &QTcpServer::newConnection, this, [this, srv, naming] { onNewConnection(srv, naming); });
            list->append(srv);
            if (port == 0)
                port = srv->serverPort(); // same ephemeral port on every address
        }
        return true;
    };
    if (!bind(m_config.namingPort, true, &m_naming) || !bind(m_config.serverPort, false, &m_server)) {
        stop();
        return false;
    }
    m_pingTimer = new QTimer(this);
    m_pingTimer->setInterval(std::max(1, m_config.pingInterval) * 1000);
    connect(m_pingTimer, &QTimer::timeout, this, &DbServer::pingAll);
    m_pingTimer->start();
    m_orphanTimer = new QTimer(this);
    m_orphanTimer->setInterval(1000);
    connect(m_orphanTimer, &QTimer::timeout, this, &DbServer::expireOrphans);
    m_orphanTimer->start();
    qCInfo(lcDbCorba) << "naming service on port" << namingPort() << "database server" << m_config.serverName << "on port"
                      << serverPort();
    // The search index (P§9) is built in the background, so that the first
    // search does not wait for it and the start itself stays short (ST§11).
    DbStore *store = m_store;
    m_pool.start([store] { store->searchIndex(); });
    return true;
}

void DbServer::stop()
{
    for (QTcpServer *s : std::as_const(m_naming))
        s->close();
    for (QTcpServer *s : std::as_const(m_server))
        s->close();
    qDeleteAll(m_naming);
    qDeleteAll(m_server);
    m_naming.clear();
    m_server.clear();
    const auto conns = m_connections.values();
    for (ServerConnection *c : conns)
        c->close();
    if (m_pingTimer)
        m_pingTimer->stop();
    if (m_orphanTimer)
        m_orphanTimer->stop();
}

quint16 DbServer::namingPort() const
{
    return m_naming.isEmpty() ? 0 : m_naming.first()->serverPort();
}

quint16 DbServer::serverPort() const
{
    return m_server.isEmpty() ? 0 : m_server.first()->serverPort();
}

int DbServer::connectionCount() const
{
    return int(m_connections.size());
}

void DbServer::onNewConnection(QTcpServer *srv, bool naming)
{
    while (QTcpSocket *s = srv->nextPendingConnection()) {
        const quint64 id = m_nextConnId++;
        auto *c = new ServerConnection(this, s, id, naming);
        m_connections.insert(id, c);
        qCDebug(lcDbCorba) << "connection" << id << "from" << s->peerAddress().toString() << (naming ? "(naming)" : "");
    }
}

void DbServer::connectionClosed(ServerConnection *c)
{
    m_connections.remove(c->id());
    const auto orphaned = m_sessions.orphan(c->id());
    for (const auto &s : orphaned) {
        qCInfo(lcDbCorba).nospace() << "session 0x" << Qt::hex << quint32(s->id) << Qt::dec << " orphaned (connection lost)";
        // P§8.5 rule 7: pending writes are discarded; reads closed.
        std::lock_guard g(s->lock);
        s->open.clear();
    }
    if (!orphaned.isEmpty())
        notify("session", {{QStringLiteral("state"), QStringLiteral("orphaned")}});
    c->deleteLater();
}

QStringList DbServer::advertisedHosts(const QHostAddress &local) const
{
    QStringList hosts;
    auto add = [&hosts](const QString &h) {
        if (!h.isEmpty() && !hosts.contains(h))
            hosts << h;
    };
    bool ok = false;
    const quint32 v4 = local.toIPv4Address(&ok);
    if (ok && v4)
        add(QHostAddress(v4).toString());
    if (!m_config.advertise.isEmpty()) {
        for (const QString &a : m_config.advertise)
            add(a);
        return hosts;
    }
    const bool single = m_config.listen.size() == 1 && m_config.listen.first() != QLatin1String("0.0.0.0");
    if (single) {
        add(m_config.listen.first() == QLatin1String("localhost") ? QStringLiteral("127.0.0.1") : m_config.listen.first());
        return hosts;
    }
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) || (iface.flags() & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &e : iface.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                add(e.ip().toString());
    }
    add(QStringLiteral("127.0.0.1"));
    return hosts;
}

Ior DbServer::vizDbIor(const QHostAddress &local) const
{
    return Ior::make(QStringLiteral("IDL:VizDb:1.0"), advertisedHosts(local), serverPort(), m_dbKey);
}

Ior DbServer::namingIor(const QHostAddress &local) const
{
    return Ior::make(QStringLiteral("IDL:omg.org/CosNaming/NamingContextExt:1.0"), advertisedHosts(local), namingPort(),
                     m_nsKey);
}

void DbServer::broadcast(quint32 bit, const QString &op, const QByteArray &body)
{
    const auto targets = m_sessions.targets(bit);
    for (const auto &t : targets)
        sendTo(t.connId, t.key, op, body);
}

void DbServer::sendTo(quint64 connId, const QByteArray &key, const QString &op, const QByteArray &body)
{
    QMetaObject::invokeMethod(this, [this, connId, key, op, body] {
        ServerConnection *c = m_connections.value(connId);
        if (!c)
            return;
        if (traceEnabled())
            traceCallback(connId, op, body);
        c->giop()->sendRequest(key, op, [&body](CdrWriter &w) { w.writeRaw(body); }, nullptr);
    });
}

void DbServer::dbEvent(const GhUuid &id1, const GhUuid &id2, const GhUuid &id3, int event)
{
    notify("node", {{QStringLiteral("event"), event},
                    {QStringLiteral("id1"), id1.isNull() ? QString() : id1.toEngineString(false)},
                    {QStringLiteral("id2"), id2.isNull() ? QString() : id2.toEngineString(false)},
                    {QStringLiteral("id3"), id3.isNull() ? QString() : id3.toEngineString(false)}});
    CdrWriter w;
    w.writeStringBytes(id1.toCallbackHex().toLatin1());
    w.writeStringBytes(id2.toCallbackHex().toLatin1());
    w.writeStringBytes(id3.toCallbackHex().toLatin1());
    w.writeI32(event);
    broadcast(Notify::DbEngine, QStringLiteral("UpdateInDBEngine"), w.data());
}

void DbServer::journal(char kind, const QByteArray &text, const GhUuid &systemId)
{
    // ST§7 journal.level: off | errors | warnings | changes | all.
    const QString lv = m_config.journalLevel;
    const int need = kind == 'e' ? 1 : kind == 'w' ? 2 : kind == 'c' ? 3 : 4;
    const int have = lv == QLatin1String("off")        ? 0
                     : lv == QLatin1String("errors")   ? 1
                     : lv == QLatin1String("warnings") ? 2
                     : lv == QLatin1String("all")      ? 4
                                                       : 3;
    if (need > have)
        return;
    const int level = kind == 'e' ? 2 : kind == 'w' ? 1 : 0; // AlertLevel [I]
    const GhUuid row = m_store->journal(level, text, systemId, 0, DbStore::serverApplicationId());
    if (row.isNull())
        return;
    if (const auto t = m_store->hqlTable("sys_Journal"))
        dbEvent(t->id, {}, row, 13);
    notify("journal", {{QStringLiteral("level"), level}, {QStringLiteral("text"), QString::fromUtf8(text)}});
}

void DbServer::collectionChanged(const char *op, int id, int what)
{
    CdrWriter w;
    w.writeI16(qint16(id));
    w.writeI32(what);
    const QString name = QString::fromLatin1(op);
    const quint32 bit = name.contains(QLatin1String("Keyword")) || name.contains(QLatin1String("ObjectType"))
                            ? Notify::Keywords
                            : Notify::Users;
    broadcast(bit, name, w.data());
    notify("users", {{QStringLiteral("op"), name}, {QStringLiteral("id"), id}, {QStringLiteral("what"), what}});
}

int DbServer::serverMessage(const QByteArray &sender, const QByteArray &text, const QSet<int> &users)
{
    CdrWriter w;
    w.writeStringBytes(sender);
    w.writeStringBytes(text);
    int n = 0;
    for (const auto &t : m_sessions.targets(Notify::Messages)) {
        if (!users.isEmpty()) {
            const auto s = m_sessions.find(t.session);
            if (!s || !users.contains(s->userId))
                continue;
        }
        sendTo(t.connId, t.key, QStringLiteral("ServerMessage"), w.data());
        ++n;
    }
    return n;
}

bool DbServer::disconnectSession(qint32 id)
{
    const auto s = m_sessions.find(id);
    if (!s)
        return false;
    const quint64 conn = s->connId;
    if (!conn)
        return true; // already orphaned
    QMetaObject::invokeMethod(this, [this, conn] {
        if (ServerConnection *c = m_connections.value(conn))
            c->close();
    });
    return true;
}

bool DbServer::endSessionNow(qint32 id)
{
    const auto s = m_sessions.remove(id);
    if (!s)
        return false;
    qCInfo(lcDbCorba).nospace() << "session 0x" << Qt::hex << quint32(s->id) << Qt::dec << " ended by an administrator";
    endSession(s, false);
    // The user list of the GUIs changes like after an orphan expiry (P§5.5).
    CdrWriter w;
    w.writeI16(qint16(s->userId));
    w.writeI32(1);
    broadcast(Notify::Users, QStringLiteral("UpdateInUserCollection"), w.data());
    return true;
}

int DbServer::openFileCount(int *writes) const
{
    int n = 0, wr = 0;
    for (const auto &s : m_sessions.all()) {
        std::lock_guard g(s->lock);
        n += int(s->open.size());
        for (const OpenFile &of : std::as_const(s->open))
            wr += of.mode != OpenFile::Read;
    }
    if (writes)
        *writes = wr;
    return n;
}

int DbServer::lockCount() const
{
    int n = 0;
    for (const auto &s : m_sessions.all())
        n += int(m_sessions.locksOf(s->id).size());
    return n;
}

int DbServer::addObserver(Observer o)
{
    std::lock_guard g(m_obsLock);
    const int id = m_nextObserver++;
    m_observers.append({id, std::move(o)});
    return id;
}

void DbServer::removeObserver(int handle)
{
    std::lock_guard g(m_obsLock);
    for (qsizetype i = 0; i < m_observers.size(); ++i)
        if (m_observers[i].first == handle) {
            m_observers.removeAt(i);
            return;
        }
}

void DbServer::notify(const QByteArray &kind, const QVariantMap &data)
{
    // Called under the lock, so that removeObserver() waits for a running call.
    std::lock_guard g(m_obsLock);
    for (const auto &o : std::as_const(m_observers))
        o.second(kind, data);
}

void DbServer::sendCommand(const QByteArray &module, const QByteArray &a, const QByteArray &b)
{
    CdrWriter w;
    w.writeStringBytes(a);
    w.writeStringBytes(b);
    for (const auto &t : m_sessions.targets(Notify::Messages, module))
        sendTo(t.connId, t.key, QStringLiteral("DoCommand"), w.data());
}

// --- PartFile (ST§4.1) ------------------------------------------------------------------

std::shared_ptr<PartFile> PartFile::create(const QString &path, QString *error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    std::shared_ptr<PartFile> p(new PartFile);
    p->m_file.setFileName(path);
    if (!p->m_file.open(QIODevice::ReadWrite | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("cannot create %1: %2").arg(path, p->m_file.errorString());
        return {};
    }
    p->m_path = path;
    return p;
}

PartFile::~PartFile()
{
    m_file.close();
    if (!m_path.isEmpty())
        platform::remove(m_path);
}

// The owning session's lock serialises all calls (P§8.2: one handle per file).
qint64 PartFile::append(const char *data, qint64 length)
{
    const qint64 at = m_size;
    if (!m_file.seek(at) || m_file.write(data, length) != length)
        return -1;
    m_size += length;
    return at;
}

QByteArray PartFile::read(qint64 offset, qint64 length)
{
    if (!m_file.seek(offset))
        return {};
    return m_file.read(length);
}

bool DbServer::probe(quint64 connId, const QByteArray &key, int timeoutMs)
{
    Q_ASSERT(QThread::currentThread() != thread());
    auto promise = std::make_shared<std::promise<bool>>();
    std::future<bool> fut = promise->get_future();
    auto done = std::make_shared<std::atomic<bool>>(false);
    auto set = [promise, done](bool v) {
        if (!done->exchange(true))
            promise->set_value(v);
    };
    QMetaObject::invokeMethod(this, [this, connId, key, timeoutMs, set] {
        ServerConnection *c = m_connections.value(connId);
        if (!c) {
            set(false);
            return;
        }
        c->giop()->sendRequest(
            key, QStringLiteral("_non_existent"), {},
            [set](const GiopMessage &m, const GhError &e) {
                set(!e && m.replyStatus == NoException);
            },
            timeoutMs);
    });
    if (fut.wait_for(std::chrono::milliseconds(timeoutMs + 500)) != std::future_status::ready) {
        set(false);
        return false;
    }
    return fut.get();
}

void DbServer::endSession(const std::shared_ptr<Session> &s, bool orphanExpired)
{
    {
        std::lock_guard g(s->lock);
        s->open.clear(); // P§8.5 rule 7 (the part files go with them)
        s->hql.reset();
    }
    m_store->removeSessionStaging(s->id);
    for (const GhUuid &f : m_sessions.releaseLocks(s->id))
        dbEvent(f, {}, {}, 114);
    if (orphanExpired) {
        // P§5.5: UpdateInUserCollection(user, 1) [I].
        CdrWriter w;
        w.writeI16(qint16(s->userId));
        w.writeI32(1);
        broadcast(Notify::Users, QStringLiteral("UpdateInUserCollection"), w.data());
    }
    emit sessionCountChanged(m_sessions.count());
    notify("session", {{QStringLiteral("session"), s->id}, {QStringLiteral("state"), QStringLiteral("ended")}});
}

void DbServer::pingAll()
{
    for (const auto &t : m_sessions.targets(0))
        sendTo(t.connId, t.key, QStringLiteral("Ping"), {});
}

void DbServer::expireOrphans()
{
    const auto gone = m_sessions.expired(QDateTime::currentMSecsSinceEpoch(), m_config.orphanTimeout);
    for (const auto &s : gone) {
        qCInfo(lcDbCorba).nospace() << "session 0x" << Qt::hex << quint32(s->id) << Qt::dec << " expired (orphan timeout)";
        endSession(s, true);
    }
}

} // namespace obc::db
