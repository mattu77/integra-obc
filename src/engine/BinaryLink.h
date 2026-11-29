// Binary reply channel to the Viz Engine (port 6998): plugin icons etc.
// See specs/protocol/engine-command-link.md, "Binary channel".
#pragma once

#include <QAbstractSocket>
#include <QByteArray>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QTcpSocket;

namespace obc {

struct BinaryReply {
    qint64 id = 0;
    QString command;
    QByteArray payload; // raw payload (after id + length)
    bool error = false;
    QString errorReason;
};

class BinaryLink : public QObject
{
    Q_OBJECT
public:
    using ReplyHandler = std::function<void(const BinaryReply &)>;
    using IconHandler = std::function<void(const QByteArray &png, const QString &error)>;

    // Fixed 7-byte header in front of icon payloads.
    static const QByteArray &iconPrefix();

    explicit BinaryLink(QObject *parent = nullptr);
    ~BinaryLink() override;

    void connectToEngine(const QString &host = QStringLiteral("127.0.0.1"), quint16 port = 6998);
    void disconnectFromEngine();
    bool isConnected() const;

    qint64 send(const QString &command, QObject *context, ReplyHandler handler);

    // `GET_ICON_PNG <pluginId> <w> <h>`; the handler receives the PNG bytes.
    qint64 requestIconPng(const QString &pluginId, int w, int h, QObject *context, IconHandler handler);

    // Extracts the PNG from an icon payload (checks the 7-byte prefix).
    static QByteArray extractIconPng(const QByteArray &payload, QString *error = nullptr);

signals:
    void connected();
    void disconnected();
    void connectionError(const QString &message);

private:
    struct Pending {
        QString command;
        ReplyHandler handler;
        QPointer<QObject> context;
        bool hasContext = false;
    };

    void onReadyRead();
    void failAll(const QString &reason);

    QTcpSocket *m_socket = nullptr;
    QByteArray m_buffer;
    QMap<qint64, Pending> m_pending;
    qint64 m_nextId = 1;
};

} // namespace obc
