// OBC Database GIOP server (specs/db/protocol.md, cited P§n): naming service
// (P§3), VizDb object (P§4, §13), sessions (P§5), callbacks (P§6).
//
// Threading (daemon.md D§1): sockets and GiopConnection objects live on the
// thread that owns the DbServer (the main event loop). Each connection hands
// its requests, one at a time and in order (P§2 rule 11), to a worker of a
// QThreadPool; the worker decodes the request, runs the handler against the
// thread-safe DbStore and SessionManager and posts the encoded reply back to
// the connection's thread. Long operations (search, HQL, big reads) therefore
// never block other connections. Callbacks to Receivers are always queued to
// the server thread and written by the target connection.
#pragma once

#include "DbConfig.h"
#include "DbHql.h"
#include "DbTypes.h"

#include "gh/Giop.h"

#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <QVariantMap>

#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>

class QTcpServer;
class QTimer;

namespace obc::gh {
class GiopConnection;
class CdrWriter;
} // namespace obc::gh

namespace obc::db {

class DbStore;
class DbServer;
class DbJobs;

// Notification filter bits (P§6.3).
namespace Notify {
constexpr quint32 DbEngine = 0x01, Folder = 0x02, File = 0x04, Users = 0x08, Keywords = 0x10, Messages = 0x20;
constexpr quint32 All = 0x3F;
} // namespace Notify

// The staging file of a pending write (ST§4.1): `staging/<session>/<file>.part`.
// Fragments are appended in arrival order; the file is removed when the last
// owner goes away (commit, abort, session end). Not fsynced: a crash discards it.
class PartFile
{
public:
    static std::shared_ptr<PartFile> create(const QString &path, QString *error);
    ~PartFile();
    PartFile(const PartFile &) = delete;
    PartFile &operator=(const PartFile &) = delete;
    // Appends; returns the offset of the bytes, -1 on failure.
    qint64 append(const char *data, qint64 length);
    QByteArray read(qint64 offset, qint64 length);
    QString path() const { return m_path; }
    qint64 size() const { return m_size; }

private:
    PartFile() = default;
    QString m_path;
    QFile m_file;
    qint64 m_size = 0;
};

// A unit of a pending write: attributes in memory, bytes in the part file.
struct PendingUnit {
    int index = 0;
    bool framed = true;
    QList<DbAttr> attrs;
    QList<QPair<qint64, qint64>> segments; // (offset, length) in the part file, in order
    qint64 size = 0;
    int nextFragment = 0;
};

// A file opened by a session (P§8.2).
struct OpenFile {
    enum Mode { Read, Create, Truncate } mode = Read;
    DbNode node;
    DbRevision rev; // committed revision (read; truncate: the old one)
    // writes
    DbCommit commit;
    int unitCount = 0;
    int maxAttr = 0;
    std::map<int, PendingUnit> units;
    std::shared_ptr<PartFile> part;
    QSet<GhUuid> refSet;
};

struct SearchState {
    QList<DbFileEntry> hits; // ordered by name
    bool done = true;
};

struct Session {
    qint32 id = 0;
    int userId = 0;
    QByteArray module;
    QByteArray host;
    QHostAddress peer; // socket address of the Login connection
    quint32 flags = 0;
    quint32 loginTime = 0;
    std::atomic<quint32> lastActivity{0};
    // Guarded by SessionManager's mutex:
    quint64 connId = 0;          // 0 = orphaned
    qint64 orphanedAt = 0;       // ms since epoch
    QByteArray receiverKey;
    bool callbacks = false;
    quint32 mask = Notify::All;
    // Guarded by `lock` (the session's own requests, plus abort on drop):
    std::mutex lock;
    QHash<GhUuid, OpenFile> open;
    std::unique_ptr<HqlResult> hql;
    SearchState search;
    qint32 checkFrequency = 51200;
};

class SessionManager
{
public:
    std::shared_ptr<Session> find(qint32 id) const;
    std::shared_ptr<Session> add(int userId, const QByteArray &module, const QByteArray &host, quint32 flags,
                                 quint64 connId, const QByteArray &receiverKey, bool callbacks);
    QList<std::shared_ptr<Session>> all() const;
    int count() const;
    int countForUser(int userId) const;
    std::shared_ptr<Session> remove(qint32 id);
    // Connection closed: its sessions become orphaned (P§5.5). Sessions bound
    // later to a closed connection (a Login racing the close) are orphaned at once.
    QList<std::shared_ptr<Session>> orphan(quint64 connId);
    QList<std::shared_ptr<Session>> expired(qint64 nowMs, int timeoutSec);
    bool rebind(qint32 id, quint64 connId, const QByteArray &receiverKey, bool callbacks);
    void setMask(qint32 id, quint32 mask);

    struct Target {
        qint32 session;
        quint64 connId;
        QByteArray key;
    };
    // Receivers whose filter admits `bit` (0 = always, e.g. Ping).
    QList<Target> targets(quint32 bit, const QByteArray &module = {}) const; // module "" = any

    // Locks (P§8.7): file -> holder session.
    qint32 lockHolder(const GhUuid &file) const;
    bool lock(const GhUuid &file, qint32 session); // false if held by another
    bool unlock(const GhUuid &file);
    QList<GhUuid> locksOf(qint32 session) const;
    QList<GhUuid> releaseLocks(qint32 session);

private:
    mutable std::mutex m_lock;
    QHash<qint32, std::shared_ptr<Session>> m_sessions;
    QHash<GhUuid, qint32> m_locks;
    QSet<quint64> m_closed;
    quint16 m_counter = 0;
    bool m_seeded = false;
};

// Per-request context handed to the handlers.
struct RequestContext {
    quint64 connId = 0;
    QHostAddress peer;
    QHostAddress local;
    QList<gh::ListenPoint> biDir;
    bool hadBiDir = false;
    bool namingPort = false;
};

struct EncodedReply {
    bool send = true; // false for one-way requests
    quint32 status = 0;
    QByteArray body;  // CDR body, encoded from offset 0 (8-aligned in the message)
};

class ServerConnection;

class DbServer : public QObject
{
    Q_OBJECT
public:
    DbServer(DbStore *store, const DbConfig &config, QObject *parent = nullptr);
    ~DbServer() override;

    // Binds the naming and server ports (exit code 4 in the CLI on failure).
    bool start(QString *error);
    void stop();
    quint16 namingPort() const;
    quint16 serverPort() const;
    QByteArray dbKey() const { return m_dbKey; }
    QByteArray namingContextKey() const { return m_nsKey; }
    quint64 epoch() const { return m_epoch; }
    DbStore *store() const { return m_store; }
    const DbConfig &config() const { return m_config; }
    SessionManager &sessions() { return m_sessions; }
    quint32 startTime() const { return m_startTime; }

    // IOR of the VizDb object / naming context, profiles ordered for a
    // request that arrived on `local` (P§3.1, §4.1).
    gh::Ior vizDbIor(const QHostAddress &local) const;
    gh::Ior namingIor(const QHostAddress &local) const;

    // --- callbacks (any thread) -------------------------------------------------
    void broadcast(quint32 bit, const QString &op, const QByteArray &body);
    void sendTo(quint64 connId, const QByteArray &key, const QString &op, const QByteArray &body);
    void dbEvent(const GhUuid &id1, const GhUuid &id2, const GhUuid &id3, int event);
    // A server journal row (ST§7) if journal.level admits `kind`, with its
    // event 13 broadcast (P§12). Kinds: 'e' error, 'w' warning, 'c' change, 'i' info.
    void journal(char kind, const QByteArray &text, const GhUuid &systemId = {});
    // ServerMessage / DoCommand relays (P§6.1).
    void sendCommand(const QByteArray &module, const QByteArray &a, const QByteArray &b);
    // Two-way `_non_existent` probe of a Receiver; blocks the calling worker
    // (never the server thread) for at most `timeoutMs`. True if it answered.
    bool probe(quint64 connId, const QByteArray &key, int timeoutMs);
    // Ends a session: releases locks (broadcast 114), aborts open files.
    void endSession(const std::shared_ptr<Session> &s, bool orphanExpired);

    int connectionCount() const;

    // --- administration (web.md WEB§3.5, P§13 tier C) ------------------------------
    // UpdateInUserCollection / UpdateInGroupCollection / UpdateInKeywordCollection /
    // UpdateInObjectTypeCollection(id, what) to every session whose filter admits it.
    void collectionChanged(const char *op, int id, int what);
    // ServerMessage(sender, text) (P§6.1) to all sessions (users empty) or the
    // sessions of these users; returns the number of sessions addressed.
    int serverMessage(const QByteArray &sender, const QByteArray &text, const QSet<int> &users = {});
    // Closes the TCP connection that carries the session: its sessions become
    // orphaned exactly as after a network loss (P§5.5).
    bool disconnectSession(qint32 id);
    // Ends the session now: locks released (114), pending writes discarded.
    bool endSessionNow(qint32 id);
    // Web session limit (WEB§3.5): 0 none, 1 at most `n` sessions, 2 no new
    // logins, 3 no new logins except administrators. Not persisted.
    void setSessionLimit(int mode, int n) { m_limitMode = mode; m_limitN = n; }
    int sessionLimitMode() const { return m_limitMode; }
    int sessionLimitN() const { return m_limitN; }
    // CORBA SetSessionLimit (P§13 tier C): stored, not enforced.
    std::atomic<qint32> corbaSessionLimit{-2};
    // Counters for the dashboard (WEB§3.1).
    quint64 requestCount() const { return m_requests.load(); }
    void countRequest() { ++m_requests; }
    int openFileCount(int *writes = nullptr) const;
    int lockCount() const;
    // Observers of state changes (the web UI's live updates, WEB§2): called on
    // any thread with ("node", {event, id1, id2, id3}), ("session", {…}),
    // ("journal", {…}), ("users", {…}).
    using Observer = std::function<void(const QByteArray &kind, const QVariantMap &data)>;
    int addObserver(Observer o); // returns a handle for removeObserver
    void removeObserver(int handle);
    void notify(const QByteArray &kind, const QVariantMap &data);
    // ServerShutdown (P§13, allow_remote_shutdown) and the web's stop/restart.
    std::function<void(bool restart)> shutdownHandler;
    // Long operations (WEB§5 jobs): import, export, backup, restore, check.
    DbJobs &jobs() { return *m_jobs; }
    // Every request received, on the server thread (tests: the GIOP trace of a client).
    std::function<void(quint64 connId, const QString &operation)> requestTrace;

signals:
    void sessionCountChanged(int sessions);

private:
    friend class ServerConnection;
    void onNewConnection(QTcpServer *srv, bool naming);
    void connectionClosed(ServerConnection *c);
    void pingAll();
    void expireOrphans();
    QStringList advertisedHosts(const QHostAddress &local) const;

    DbStore *m_store;
    DbConfig m_config;
    QList<QTcpServer *> m_naming;
    QList<QTcpServer *> m_server;
    QHash<quint64, ServerConnection *> m_connections; // server thread only
    std::atomic<quint64> m_nextConnId{1};
    SessionManager m_sessions;
    QThreadPool m_pool;
    QTimer *m_pingTimer = nullptr;
    QTimer *m_orphanTimer = nullptr;
    quint64 m_epoch = 0;
    quint32 m_startTime = 0;
    QByteArray m_dbKey;
    QByteArray m_nsKey;
    std::atomic<int> m_limitMode{0};
    std::atomic<int> m_limitN{0};
    std::atomic<quint64> m_requests{0};
    std::unique_ptr<DbJobs> m_jobs;
    mutable std::mutex m_obsLock;
    QList<QPair<int, Observer>> m_observers;
    int m_nextObserver = 1;
};

// Free-text search of P§9 (DbProtocol.cpp), ordered by name. Thread-safe.
QList<DbFileEntry> searchFiles(DbStore &store, const QByteArray &query);

// Decodes and runs one request (DbProtocol.cpp). Thread-safe.
EncodedReply handleRequest(DbServer &server, const RequestContext &ctx, const gh::GiopMessage &m);
// D§5 log level `trace`: hex dumps of requests, replies and callbacks (never the
// bodies of Login / AddUser / …PassWord).
bool traceEnabled();
void traceCallback(quint64 connId, const QString &op, const QByteArray &body);

} // namespace obc::db
