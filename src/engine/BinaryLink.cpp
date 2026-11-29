#include "BinaryLink.h"

#include "EngineLink.h" // lcEngine

#include <QTcpSocket>
#include <QTimer>
#include <QtEndian>

namespace obc {

const QByteArray &BinaryLink::iconPrefix()
{
    static const QByteArray p = QByteArray::fromHex("81da0001394859");
    return p;
}

BinaryLink::BinaryLink(QObject *parent)
    : QObject(parent)
    , m_socket(new QTcpSocket(this))
{
    connect(m_socket, &QTcpSocket::readyRead, this, &BinaryLink::onReadyRead);
    connect(m_socket, &QTcpSocket::connected, this, &BinaryLink::connected);
    connect(m_socket, &QTcpSocket::disconnected, this, [this] {
        failAll(QStringLiteral("binary channel closed"));
        m_buffer.clear();
        emit disconnected();
    });
    connect(m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        emit connectionError(m_socket->errorString());
        if (m_socket->state() == QAbstractSocket::UnconnectedState)
            failAll(m_socket->errorString());
    });
}

BinaryLink::~BinaryLink()
{
    m_pending.clear();
}

void BinaryLink::connectToEngine(const QString &host, quint16 port)
{
    if (m_socket->state() != QAbstractSocket::UnconnectedState)
        m_socket->abort();
    m_buffer.clear();
    m_socket->connectToHost(host, port);
}

void BinaryLink::disconnectFromEngine()
{
    m_socket->disconnectFromHost();
}

bool BinaryLink::isConnected() const
{
    return m_socket->state() == QAbstractSocket::ConnectedState;
}

qint64 BinaryLink::send(const QString &command, QObject *context, ReplyHandler handler)
{
    Pending p;
    p.command = command;
    p.handler = std::move(handler);
    p.context = context;
    p.hasContext = context != nullptr;

    if (!isConnected()) {
        if (p.handler) {
            QTimer::singleShot(0, this, [p] {
                if (p.hasContext && !p.context)
                    return;
                BinaryReply r;
                r.id = -1;
                r.command = p.command;
                r.error = true;
                r.errorReason = QStringLiteral("binary channel not connected");
                p.handler(r);
            });
        }
        return -1;
    }
    const qint64 id = m_nextId++;
    QByteArray bytes = QByteArray::number(id) + ' ' + command.toLatin1();
    bytes.append('\0');
    m_pending.insert(id, std::move(p));
    m_socket->write(bytes);
    return id;
}

qint64 BinaryLink::requestIconPng(const QString &pluginId, int w, int h, QObject *context, IconHandler handler)
{
    const QString cmd = QStringLiteral("GET_ICON_PNG %1 %2 %3").arg(pluginId).arg(w).arg(h);
    return send(cmd, context, [handler = std::move(handler)](const BinaryReply &r) {
        if (!handler)
            return;
        if (r.error) {
            handler({}, r.errorReason);
            return;
        }
        QString err;
        QByteArray png = extractIconPng(r.payload, &err);
        handler(png, err);
    });
}

QByteArray BinaryLink::extractIconPng(const QByteArray &payload, QString *error)
{
    const QByteArray &prefix = iconPrefix();
    if (payload.size() < prefix.size() + 2 || !payload.startsWith(prefix)) {
        if (error)
            *error = QStringLiteral("unexpected icon header");
        // Be lenient: look for the PNG signature anyway.
        const qsizetype sig = payload.indexOf(QByteArray::fromHex("89504e470d0a1a0a"));
        return sig >= 0 ? payload.mid(sig) : QByteArray();
    }
    const quint16 n = qFromBigEndian<quint16>(payload.constData() + prefix.size());
    const qsizetype offset = prefix.size() + 2;
    const qsizetype available = payload.size() - offset;
    if (n > available) {
        if (error)
            *error = QStringLiteral("truncated icon payload");
        return {};
    }
    if (error)
        error->clear();
    return payload.mid(offset, n);
}

void BinaryLink::onReadyRead()
{
    m_buffer.append(m_socket->readAll());
    for (;;) {
        if (m_buffer.size() < 8)
            return;
        const quint32 id = qFromLittleEndian<quint32>(m_buffer.constData());
        const quint32 len = qFromLittleEndian<quint32>(m_buffer.constData() + 4);
        if (qsizetype(m_buffer.size()) < 8 + qsizetype(len))
            return;
        BinaryReply r;
        r.id = id;
        r.payload = m_buffer.mid(8, len);
        m_buffer.remove(0, 8 + qsizetype(len));

        auto it = m_pending.find(r.id);
        if (it == m_pending.end()) {
            qCWarning(lcEngine) << "binary reply for unknown id" << r.id;
            continue;
        }
        Pending p = std::move(it.value());
        m_pending.erase(it);
        r.command = p.command;
        if (p.handler && (!p.hasContext || p.context))
            p.handler(r);
    }
}

void BinaryLink::failAll(const QString &reason)
{
    QMap<qint64, Pending> pending;
    pending.swap(m_pending);
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        Pending &p = it.value();
        if (!p.handler || (p.hasContext && !p.context))
            continue;
        BinaryReply r;
        r.id = it.key();
        r.command = p.command;
        r.error = true;
        r.errorReason = reason;
        p.handler(r);
    }
}

} // namespace obc
