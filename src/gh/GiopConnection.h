// One GIOP 1.2 connection over TCP, usable in both directions (BiDir GIOP,
// spec gh-corba.md §3.3/§4): it sends requests and matches replies, and it
// delivers requests that the peer sends to us.
#pragma once

#include "GhError.h"
#include "Giop.h"

#include <QAbstractSocket>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QPointer>

#include <functional>

class QTcpSocket;
class QTimer;

namespace obc::gh {

class GiopConnection : public QObject
{
    Q_OBJECT
public:
    using ReplyHandler = std::function<void(const GiopMessage &reply, const GhError &transportError)>;

    // Outgoing connection: our request ids are even (2, 4, 6, …).
    explicit GiopConnection(QObject *parent = nullptr);
    // Accepted connection: our request ids are odd. Takes ownership.
    GiopConnection(QTcpSocket *accepted, QObject *parent = nullptr);
    ~GiopConnection() override;

    void connectToHost(const QString &host, quint16 port, int timeoutMs = 5000);
    void close();
    bool isConnected() const;
    QString host() const { return m_host; }
    quint16 port() const { return m_port; }
    QHostAddress localAddress() const;

    // Sent with the first request on this connection only (BiDir + CodeSets).
    void setInitialContexts(const QList<ServiceContext> &contexts) { m_initialContexts = contexts; }

    // Two-way request when `handler` is set, one-way otherwise. Returns the
    // request id (0 if not connected; the handler is then called with an error
    // from the event loop).
    quint32 sendRequest(const QByteArray &objectKey, const QString &operation, const BodyWriter &body,
                        ReplyHandler handler, int timeoutMs = 30000);
    void sendReply(quint32 requestId, quint32 status, const BodyWriter &body);
    // Client-side guard: a request whose operation the filter rejects is not
    // sent; its handler gets GhError::Refused (read-only importers, ST§8.1).
    void setRequestFilter(std::function<bool(const QString &operation)> filter) { m_filter = std::move(filter); }
    int pendingCount() const { return int(m_pending.size()); }

    // Server side (OBC Database, specs/db/protocol.md §2): reject messages
    // larger than `bytes` with MessageError + close (default kMaxGiopMessage),
    // and answer LocateRequest with OBJECT_HERE only for keys the predicate
    // accepts (UNKNOWN_OBJECT otherwise; without a predicate: OBJECT_HERE).
    void setMaxMessageSize(quint32 bytes) { m_maxMessage = bytes; }
    void setLocateHandler(std::function<bool(const QByteArray &objectKey)> known) { m_locateKnown = std::move(known); }
    QHostAddress peerAddress() const;
    quint16 localPort() const;

signals:
    void connected();
    void connectFailed(const QString &reason);
    void disconnected();
    // A request from the peer (callbacks on our Receiver).
    void requestReceived(const obc::gh::GiopMessage &request);
    void protocolError(const QString &reason);

private:
    struct Pending {
        QString operation;
        ReplyHandler handler;
        qint64 deadline = 0;
    };

    void setupSocket();
    void onReadyRead();
    void onSocketError(QAbstractSocket::SocketError);
    void onDisconnected();
    void handleMessage(const QByteArray &bytes);
    void failAll(const GhError &e);
    void checkTimeouts();
    void write(const QByteArray &bytes);

    QTcpSocket *m_socket = nullptr;
    QTimer *m_timer = nullptr;
    QTimer *m_connectTimer = nullptr;
    QString m_host;
    quint16 m_port = 0;
    QByteArray m_buffer;
    QHash<quint32, Pending> m_pending;
    QHash<quint32, QByteArray> m_fragments; // request id -> partial message
    quint32 m_nextId = 2;
    bool m_sentFirst = false;
    bool m_connecting = false;
    QList<ServiceContext> m_initialContexts;
    quint32 m_maxMessage = kMaxGiopMessage;
    std::function<bool(const QByteArray &)> m_locateKnown;
    std::function<bool(const QString &)> m_filter;
};

} // namespace obc::gh
