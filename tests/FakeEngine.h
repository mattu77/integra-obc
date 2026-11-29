// A scripted stand-in for the Viz Engine command port, used by the unit tests.
//
// It loads a capture in the format of tests/fixtures/engine-session1.log
// (">> <id> <command>" / "<< <id> <payload>", NUL removed, "\n" escaped) and
// answers each request with the reply recorded for the same command text,
// rewritten to the id the client used. Unsolicited id-0 messages recorded
// between a request and its reply are sent right before that reply.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QStringList>

class QTcpServer;
class QTcpSocket;
class QTimer;

class FakeEngine : public QObject
{
    Q_OBJECT
public:
    enum class Chunking {
        Whole,      // one write per message
        Coalesce,   // all replies of one read batch in one write
        Drip,       // a few bytes per write, spread over event-loop turns
    };

    explicit FakeEngine(QObject *parent = nullptr);
    ~FakeEngine() override;

    // `vectorEscapes`: the M6 vector convention ("backslash doubled, newline
    // written as \n"): \\ -> \, \n -> LF, \r -> CR.
    bool loadScript(const QString &path, QString *error = nullptr, bool vectorEscapes = false);
    void addReply(const QString &command, const QString &payload, const QStringList &unsolicitedBefore = {});

    // Requests with this command text are recorded but never answered.
    void holdReplies(const QString &command) { m_held.insert(command); }
    // Requests with this command text are answered after `ms` (a busy engine:
    // the replies to later requests wait behind it).
    void delayReplies(const QString &command, int ms) { m_delays[command] = ms; }

    bool listen(quint16 port = 0);
    quint16 port() const;
    void setChunking(Chunking c) { m_chunking = c; }

    // Sends an id-0 message to every client right now.
    void sendUnsolicited(const QString &payload);
    // Sends raw bytes (the caller adds framing) to every client.
    void sendRaw(const QByteArray &bytes);
    void dropClients();
    int clientCount() const { return int(m_clients.size()); }

    // Every request line received (with its id), in order. Decoded as UTF-8
    // (Latin-1 if not valid UTF-8), like the engine is byte-transparent.
    const QStringList &received() const { return m_received; }
    // The same lines as raw bytes.
    const QList<QByteArray> &receivedRaw() const { return m_receivedRaw; }
    // received() with request ids replaced by "N" (fire-and-forget keeps "-1"),
    // for comparing command sequences.
    QStringList receivedNormalized() const;
    void clearReceived() { m_received.clear(); m_receivedRaw.clear(); }
    // Replaces every scripted reply for `command`.
    void setReply(const QString &command, const QString &payload) { m_script[command] = {{payload, {}}}; }
    // Fallback for commands without a script: empty reply instead of ERROR.
    void setAnswerUnknownWithEmpty(bool on) { m_emptyForUnknown = on; }

    static QString unescape(const QString &s);
    static QString unescapeVector(const QString &s);

signals:
    void requestReceived(const QString &line);

private:
    struct Scripted {
        QString payload;
        QStringList unsolicitedBefore;
    };

    void onNewConnection();
    void onReadyRead(QTcpSocket *s);
    void write(QTcpSocket *s, const QByteArray &bytes);
    void pumpDrip();

    QTcpServer *m_server = nullptr;
    QList<QTcpSocket *> m_clients;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QHash<QString, QList<Scripted>> m_script;
    QStringList m_received;
    QList<QByteArray> m_receivedRaw;
    bool m_emptyForUnknown = false;
    QSet<QString> m_held;
    QHash<QString, int> m_delays;
    QHash<QTcpSocket *, QList<QByteArray>> m_busy; // replies waiting behind a delayed one
    Chunking m_chunking = Chunking::Whole;
    QList<QPair<QTcpSocket *, QByteArray>> m_drip;
    QTimer *m_dripTimer = nullptr;
};
