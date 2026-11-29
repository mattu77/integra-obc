// OBC Database control channel (specs/db/daemon.md D§4.3): line-delimited
// JSON over a Unix socket (`control.socket`, default <data>/run/control.sock,
// mode 0600 — being able to open it = administrator). Used by the CLI
// (status, stop, user, group, config) and the tray (web.otp). The same admin
// commands run directly on a stopped data directory (D§2). On Windows the
// channel is the named pipe \\.\pipe\obc-db-<instance>, whose DACL plays the
// part of the socket's file mode.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>

#include <functional>

class QLocalServer;
class QLocalSocket;

namespace obc::db {

class DbServer;
class DbStore;
class DbWeb;
struct DbConfig;

// The socket path for a configuration. Paths longer than a Unix socket
// address allows (108 bytes) fall back to $XDG_RUNTIME_DIR (or the temp
// directory) with a name derived from the data directory; server and CLI
// compute the same path.
//
// On Windows it is a pipe name: `control.socket` when it already names one,
// else \\.\pipe\obc-db-<instance>, <instance> being derived from the data
// directory path so that a client needs no read access to that directory.
QString controlSocketPath(const DbConfig &config);

// The file that exists while a server listens and that a crash leaves behind
// (T§7.2): the socket itself on Unix; a pipe vanishes with its process, so
// Windows has a marker file `<data>/run/control.live`.
QString controlPresencePath(const DbConfig &config);

class DbControlServer : public QObject
{
    Q_OBJECT
public:
    using Handler = std::function<QJsonObject(const QJsonObject &request)>;
    explicit DbControlServer(Handler handler, QObject *parent = nullptr);
    ~DbControlServer() override;
    // Refuses when another server answers on the path; removes a stale socket.
    // `presence` = controlPresencePath(); used where that is not the socket.
    bool listen(const QString &path, QString *error, const QString &presence = {});
    void close();
    QString path() const { return m_path; }
    // Windows: who besides the server's own account may open the pipe. A
    // service allows SYSTEM, the Administrators and the installing user's SID.
    void allowOnPipe(const QString &sid, bool administrators);

private:
    void serve(QLocalSocket *socket);

    Handler m_handler;
    QLocalServer *m_server = nullptr;
    QString m_path;
#ifdef Q_OS_WIN
    class PipeListener;
    PipeListener *m_pipe = nullptr;
    QString m_presence;
    QString m_allowSid;
    bool m_allowAdmins = false;
#endif
};

// One request/answer over the socket (blocking, for the CLI). Empty object +
// error when nothing answers.
QJsonObject controlRequest(const QString &path, const QJsonObject &request, int timeoutMs, QString *error);

// The admin commands (user.*, group.*, config.*, ping) on a store; `server`
// (may be null on a stopped directory) gets the broadcasts of P§7.5.
// Answers {"ok":true,…} or {"ok":false,"error":"…"}.
QJsonObject runAdminCommand(DbStore &store, DbServer *server, const QJsonObject &request, int pbkdf2Iterations = 310000);

} // namespace obc::db
