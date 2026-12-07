// Text command channel to the Viz Engine (port 6999).
// See specs/protocol/engine-command-link.md.
#pragma once

#include "CommandBackend.h"

#include <QAbstractSocket>
#include <QByteArray>
#include <QList>
#include <QFuture>
#include <QLoggingCategory>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QString>

#include <functional>
#include <optional>

class QTcpSocket;
class QTimer;

namespace obc {

Q_DECLARE_LOGGING_CATEGORY(lcEngine)

class EngineLink : public CommandBackend
{
    Q_OBJECT
public:
    // Utf8 (default since M3): names are sent as UTF-8 and replies decoded as
    // UTF-8, falling back to Latin-1 for a message that is not valid UTF-8
    // (scene-tree-commands.md §8). Latin1 is kept for experiments.
    enum class Encoding { Latin1, Utf8 };

    explicit EngineLink(QObject *parent = nullptr);
    ~EngineLink() override;

    void connectToEngine(const QString &host = QStringLiteral("127.0.0.1"), quint16 port = 6999);
    void disconnectFromEngine();
    bool isConnected() const override;
    QString host() const { return m_host; }
    quint16 port() const { return m_port; }

    // Sends `<id> <command>\0` and calls `handler` with the matching reply.
    // Returns the request id, or -1 if not connected (handler is then
    // called asynchronously with a transport error).
    qint64 send(const QString &command, ReplyHandler handler = {}) override;
    // As above, but the handler is dropped if `context` is destroyed first.
    qint64 send(const QString &command, QObject *context, ReplyHandler handler) override;
    // Future-based variant.
    QFuture<EngineReply> request(const QString &command) override;
    // Fire-and-forget (`-1 <command>`); the engine sends no reply.
    bool post(const QString &command) override;

    // Blocks until everything queued has been written (used on shutdown).
    bool flush(int msecs = 1000) override;

    int pendingCount() const override { return int(m_pending.size()); }

    void setLoggingEnabled(bool on) override { m_logging = on; }
    bool loggingEnabled() const override { return m_logging; }

    void setAutoReconnect(bool on, int intervalMs = 2000);
    bool autoReconnect() const { return m_autoReconnect; }

    void setEncoding(Encoding e) { m_encoding = e; }
    Encoding encoding() const { return m_encoding; }

    // Runs the startup handshake (spec: "Startup handshake").
    // Emits handshakeFinished() or handshakeFailed().
    void startHandshake(qint64 guiPid = -1);
    // DATABASE STATUS again (the renderer logged in after the handshake, SL§8): engineInfo()'s
    // db fields follow; `done` runs after the reply (with its first word, "" on an error).
    void refreshDatabaseStatus(QObject *context, std::function<void(const QString &state)> done);

signals:
    // An OBC renderer's pushed state (`0 OBC_STATE …`, SG§4; `0 OBC_CONSOLE …`, the
    // console mirror of SC§8): an OBC-private
    // channel this client opted into, not one of the engine's broadcasts, so
    // it is not reported through unsolicited() (recordings compare those).
    void pushedState(const QString &payload);

public:

    // CommandBackend: the plain transport; the session parts (view, shutdown
    // order, services) live in EngineBackend (src/app).
    BackendCapabilities capabilities() const override { return BackendCapabilities::fromEngineTokens(m_info.capabilities); }
    // Local paths as the engine reads them: the Wine `Z:` form (NB§3.2, §3.3)
    // unless the engine reports `paths=local` (SG§3.1).
    const PathService *paths() const override;
    const EngineInfo &engineInfo() const override { return m_info; }
    bool handshakeDone() const override { return m_handshakeDone; }

private:
    struct Pending {
        QString command;
        ReplyHandler handler;
        QPointer<QObject> context;
        bool hasContext = false;
    };

    void onReadyRead();
    void onConnected();
    void onDisconnected();
    void onSocketError(QAbstractSocket::SocketError);
    void processInbox();
    void handleMessage(const QByteArray &raw);
    void dispatch(qint64 id, const QString &payload);
    void failAllPending(const QString &reason);
    QByteArray encode(const QString &s) const;
    QString decode(const QByteArray &b) const;
    void log(QChar dir, const QString &line);
    qint64 sendInternal(const QString &command, Pending p);
    bool refuse(const QString &command);

protected:
    // The guard's reason for `command` ("" = send it): refusalReason() unless a subclass
    // knows a capability-gated exception (SM§2.3).
    virtual QString guardReason(const QString &command) const { return refusalReason(command); }
    // A posted command without the guard: the capability-gated exceptions of
    // SM§2.3 (MAIN EXIT to an owned renderer) are decided by EngineBackend.
    bool postUnguarded(const QString &command);

    QTcpSocket *m_socket = nullptr;
    QTimer *m_reconnectTimer = nullptr;
    QString m_host;
    quint16 m_port = 6999;
    QByteArray m_buffer;
    QList<QByteArray> m_inbox; // complete messages not yet handled (processInbox)
    bool m_inboxScheduled = false;
    QMap<qint64, Pending> m_pending; // ordered by id == send order
    qint64 m_nextId = 1;
    bool m_logging = false;
    bool m_autoReconnect = false;
    bool m_userDisconnect = false;
    Encoding m_encoding = Encoding::Utf8;
    EngineInfo m_info;
    bool m_handshakeDone = false;
};

} // namespace obc

