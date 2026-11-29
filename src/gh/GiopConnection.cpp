#include "GiopConnection.h"

#include <QDateTime>
#include <QTcpSocket>
#include <QTimer>
#include <QtEndian>

#include <cstring>

namespace obc::gh {

Q_LOGGING_CATEGORY(lcGh, "obc.gh")

QString GhError::name() const
{
    // IDL:VizDb/CantGetID:1.0 -> CantGetID
    QString n = repoId;
    const qsizetype slash = n.lastIndexOf(u'/');
    if (slash >= 0)
        n = n.mid(slash + 1);
    else if (n.startsWith(QLatin1String("IDL:")))
        n = n.mid(4);
    const qsizetype colon = n.indexOf(u':');
    if (colon >= 0)
        n.truncate(colon);
    return n;
}

QString GhError::message() const
{
    switch (kind) {
    case None:
        return {};
    case UserException:
        return reason.isEmpty() ? name() : QStringLiteral("%1: %2").arg(name(), reason);
    case SystemException:
        return QStringLiteral("%1 (minor %2)").arg(name()).arg(minor);
    default:
        return reason;
    }
}

GiopConnection::GiopConnection(QObject *parent)
    : QObject(parent)
    , m_socket(new QTcpSocket(this))
{
    m_nextId = 2;
    setupSocket();
}

GiopConnection::GiopConnection(QTcpSocket *accepted, QObject *parent)
    : QObject(parent)
    , m_socket(accepted)
{
    m_socket->setParent(this);
    m_nextId = 1;
    m_host = accepted->peerAddress().toString();
    m_port = accepted->peerPort();
    setupSocket();
    if (m_socket->bytesAvailable())
        QTimer::singleShot(0, this, &GiopConnection::onReadyRead);
}

GiopConnection::~GiopConnection()
{
    // Handlers must not run during destruction.
    m_pending.clear();
}

void GiopConnection::setupSocket()
{
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    // Queued: a handler may wait for another reply in a nested event loop (a scene's script during
    // its load asks for an asset), and the socket does not signal readyRead inside its own readyRead.
    connect(m_socket, &QTcpSocket::readyRead, this, &GiopConnection::onReadyRead, Qt::QueuedConnection);
    connect(m_socket, &QTcpSocket::disconnected, this, &GiopConnection::onDisconnected);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &GiopConnection::onSocketError);
    connect(m_socket, &QTcpSocket::connected, this, [this] {
        m_connecting = false;
        if (m_connectTimer)
            m_connectTimer->stop();
        emit connected();
    });
    m_timer = new QTimer(this);
    m_timer->setInterval(500);
    connect(m_timer, &QTimer::timeout, this, &GiopConnection::checkTimeouts);
    m_timer->start();
}

void GiopConnection::connectToHost(const QString &host, quint16 port, int timeoutMs)
{
    m_host = host;
    m_port = port;
    m_buffer.clear();
    m_sentFirst = false;
    m_connecting = true;
    if (!m_connectTimer) {
        m_connectTimer = new QTimer(this);
        m_connectTimer->setSingleShot(true);
        connect(m_connectTimer, &QTimer::timeout, this, [this] {
            if (!m_connecting)
                return;
            m_connecting = false;
            m_socket->abort();
            emit connectFailed(QStringLiteral("connection to %1:%2 timed out").arg(m_host).arg(m_port));
        });
    }
    m_connectTimer->start(timeoutMs);
    m_socket->connectToHost(host, port);
}

void GiopConnection::close()
{
    m_connecting = false;
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->flush();
        m_socket->disconnectFromHost();
    }
}

bool GiopConnection::isConnected() const
{
    return m_socket->state() == QAbstractSocket::ConnectedState;
}

QHostAddress GiopConnection::localAddress() const
{
    return m_socket->localAddress();
}

QHostAddress GiopConnection::peerAddress() const
{
    return m_socket->peerAddress();
}

quint16 GiopConnection::localPort() const
{
    return m_socket->localPort();
}

void GiopConnection::write(const QByteArray &bytes)
{
    m_socket->write(bytes);
}

quint32 GiopConnection::sendRequest(const QByteArray &objectKey, const QString &operation, const BodyWriter &body,
                                    ReplyHandler handler, int timeoutMs)
{
    if (!isConnected()) {
        if (handler)
            QTimer::singleShot(0, this, [handler] { handler({}, GhError::notConnected()); });
        return 0;
    }
    if (m_filter && !m_filter(operation)) {
        qCWarning(lcGh) << "request" << operation << "refused by the connection's request filter";
        if (handler)
            QTimer::singleShot(0, this, [handler, operation] {
                handler({}, GhError::refused(QStringLiteral("%1 is not allowed on this connection").arg(operation)));
            });
        return 0;
    }
    const quint32 id = m_nextId;
    m_nextId += 2;
    QList<ServiceContext> ctx;
    if (!m_sentFirst) {
        ctx = m_initialContexts;
        m_sentFirst = true;
    }
    const EncodedMessage msg = encodeRequest(id, bool(handler), objectKey, operation, ctx, body);
    if (handler) {
        Pending p;
        p.operation = operation;
        p.handler = std::move(handler);
        p.deadline = timeoutMs > 0 ? QDateTime::currentMSecsSinceEpoch() + timeoutMs : 0;
        m_pending.insert(id, std::move(p));
    }
    qCDebug(lcGh).nospace() << "> " << id << ' ' << operation << " (" << msg.bytes.size() << " bytes)";
    write(msg.bytes);
    return id;
}

void GiopConnection::sendReply(quint32 requestId, quint32 status, const BodyWriter &body)
{
    if (!isConnected())
        return;
    const EncodedMessage msg = encodeReply(requestId, status, {}, body);
    qCDebug(lcGh).nospace() << "> reply " << requestId << " status " << status;
    write(msg.bytes);
}

void GiopConnection::onReadyRead()
{
    m_buffer.append(m_socket->readAll());
    while (true) {
        const qint64 n = giopFrameSize(m_buffer);
        if (n > qint64(kGiopHeaderSize) + qint64(m_maxMessage)) {
            // Too large: MessageError (type 6, empty body) and close.
            static const char err[12] = {'G', 'I', 'O', 'P', 1, 2, 1, 6, 0, 0, 0, 0};
            m_socket->write(err, 12);
            m_socket->flush();
            emit protocolError(QStringLiteral("message of %1 bytes from %2:%3 exceeds the limit").arg(n).arg(m_host).arg(m_port));
            m_buffer.clear();
            m_socket->disconnectFromHost();
            return;
        }
        if (n == 0 || (n > 0 && m_buffer.size() < n))
            return;
        if (n < 0) {
            emit protocolError(QStringLiteral("invalid GIOP header from %1:%2").arg(m_host).arg(m_port));
            m_buffer.clear();
            m_socket->abort();
            return;
        }
        const QByteArray msg = m_buffer.left(n);
        m_buffer.remove(0, n);
        handleMessage(msg);
    }
}

void GiopConnection::handleMessage(const QByteArray &bytesIn)
{
    QByteArray bytes = bytesIn;
    if (bytes.size() >= 16) {
        const quint8 flags = quint8(bytes[6]);
        const auto type = GiopMsgType(quint8(bytes[7]));
        const bool le = flags & 1;
        const quint32 rid = le ? qFromLittleEndian<quint32>(bytes.constData() + 12)
                               : qFromBigEndian<quint32>(bytes.constData() + 12);
        // Fragment reassembly (GIOP 1.2: fragments carry the request id).
        if (type == GiopMsgType::Fragment) {
            auto it = m_fragments.find(rid);
            if (it == m_fragments.end()) {
                emit protocolError(QStringLiteral("fragment for unknown request %1").arg(rid));
                return;
            }
            it->append(bytes.mid(16));
            if (flags & 0x02)
                return; // more to come
            bytes = *it;
            m_fragments.erase(it);
            const quint32 size = quint32(bytes.size() - kGiopHeaderSize);
            const quint32 w = le ? qToLittleEndian(size) : qToBigEndian(size);
            std::memcpy(bytes.data() + 8, &w, 4);
            bytes[6] = char(quint8(bytes[6]) & ~0x02);
        } else if ((flags & 0x02) && (type == GiopMsgType::Request || type == GiopMsgType::Reply)) {
            m_fragments.insert(rid, bytes);
            return;
        }
    }

    const GiopMessage m = parseGiop(bytes);
    if (!m.valid) {
        emit protocolError(m.error);
        return;
    }
    switch (m.type) {
    case GiopMsgType::Reply: {
        auto it = m_pending.find(m.requestId);
        if (it == m_pending.end()) {
            qCDebug(lcGh) << "reply for unknown request" << m.requestId;
            return;
        }
        Pending p = std::move(*it);
        m_pending.erase(it);
        qCDebug(lcGh).nospace() << "< " << m.requestId << ' ' << p.operation << " status " << m.replyStatus << " ("
                                << bytes.size() << " bytes)";
        if (p.handler)
            p.handler(m, {});
        break;
    }
    case GiopMsgType::Request:
        qCDebug(lcGh).nospace() << "< request " << m.requestId << ' ' << m.operation;
        emit requestReceived(m);
        break;
    case GiopMsgType::CloseConnection:
        qCDebug(lcGh) << "peer sent CloseConnection";
        m_socket->disconnectFromHost();
        break;
    case GiopMsgType::MessageError:
        emit protocolError(QStringLiteral("peer reported MessageError"));
        m_socket->abort();
        break;
    case GiopMsgType::LocateRequest: {
        // Answer OBJECT_HERE (1), or UNKNOWN_OBJECT (0) for a key the
        // server does not know.
        const bool here = !m_locateKnown || m_locateKnown(m.objectKey);
        CdrWriter w;
        w.writeRaw("GIOP");
        w.writeU8(1);
        w.writeU8(2);
        w.writeU8(1);
        w.writeU8(quint8(GiopMsgType::LocateReply));
        w.writeU32(8);
        w.writeU32(m.requestId);
        w.writeU32(here ? 1 : 0);
        write(w.data());
        break;
    }
    default:
        break;
    }
}

void GiopConnection::onSocketError(QAbstractSocket::SocketError)
{
    if (m_connecting) {
        m_connecting = false;
        if (m_connectTimer)
            m_connectTimer->stop();
        emit connectFailed(QStringLiteral("%1:%2: %3").arg(m_host).arg(m_port).arg(m_socket->errorString()));
        return;
    }
    qCDebug(lcGh) << "socket error" << m_socket->errorString();
}

void GiopConnection::onDisconnected()
{
    onReadyRead(); // what arrived with the close, before the pending requests fail
    failAll(GhError::transport(QStringLiteral("connection to %1:%2 closed").arg(m_host).arg(m_port)));
    m_fragments.clear();
    emit disconnected();
}

void GiopConnection::failAll(const GhError &e)
{
    auto pending = std::move(m_pending);
    m_pending.clear();
    for (auto it = pending.begin(); it != pending.end(); ++it)
        if (it->handler)
            it->handler({}, e);
}

void GiopConnection::checkTimeouts()
{
    if (m_pending.isEmpty())
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<quint32> expired;
    for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it)
        if (it->deadline && it->deadline < now)
            expired.append(it.key());
    for (quint32 id : expired) {
        Pending p = m_pending.take(id);
        qCWarning(lcGh) << "request" << id << p.operation << "timed out";
        if (p.handler)
            p.handler({}, GhError::transport(QStringLiteral("%1 timed out").arg(p.operation)));
    }
}

} // namespace obc::gh
