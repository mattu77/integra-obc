// One connection of OBC Control to an engine's command port (specs/control/README.md
// CT§2, §3; framing specs/output/protocol-6100.md PO§2): requests
// `<id> <command>\0` with a real id, replies `<id> <payload>\0`; messages with
// another id (broadcasts) are skipped. Reconnects every 3 s while enabled.
//
// Jobs (the commands of one action on this engine) are queued and run one at a
// time, their commands one after another, each sent after the previous reply:
// actions fired quickly never interleave (CT§3). An `ERROR …` reply stops the job;
// a job's step function may add commands that depend on a reply.
#pragma once

#include "EngineSetup.h"

#include <QAbstractSocket>
#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <deque>
#include <functional>

class QTcpSocket;
class QTimer;

namespace obc::control {

class EngineConnection : public QObject
{
    Q_OBJECT
public:
    enum class State { Disabled, Connecting, Connected, Unreachable };
    Q_ENUM(State)

    // Each command's outcome (for the log); `error` = an ERROR reply or a transport failure.
    using ReplyFn = std::function<void(const QString &command, const QString &reply, bool error)>;
    // The job's end: ok, or the first error (the reply text or the transport's reason).
    using DoneFn = std::function<void(bool ok, const QString &error)>;

    explicit EngineConnection(const EngineDef &def, QObject *parent = nullptr);
    ~EngineConnection() override;

    const EngineDef &def() const { return m_def; }
    State state() const { return m_state; }
    QString lastError() const { return m_lastError; }

    void setReconnectInterval(int ms) { m_reconnectMs = ms; }
    void setReplyTimeout(int ms) { m_replyTimeoutMs = ms; }

    // Connects (and keeps reconnecting) when the engine is enabled.
    void start();
    void stop();

    // After each reply that is not an ERROR: commands to send next (inserted after the
    // one answered, before the rest of the job), or `error` to fail the job there
    // (a check of the reply, CT§4 TOGGLE, §5 the ControlObject's error).
    using StepFn = std::function<void(const QString &command, const QString &reply, QStringList *next, QString *error)>;

    // Queues the commands; `done` is always called, asynchronously, exactly once.
    void enqueue(const QStringList &commands, ReplyFn onReply, DoneFn done, StepFn step = {});
    int queuedJobs() const { return int(m_jobs.size()); }

signals:
    void stateChanged(obc::control::EngineConnection::State state);

private:
    struct Job {
        QStringList commands;
        int next = 0;
        ReplyFn onReply;
        DoneFn done;
        StepFn step;
    };

    void setState(State s, const QString &error = {});
    void connectNow();
    void onConnected();
    void onDisconnected();
    void onError(QAbstractSocket::SocketError);
    void onReadyRead();
    void onReply(const QString &payload);
    void pump();
    void finishJob(bool ok, const QString &error);
    void failAll(const QString &reason);
    void scheduleReconnect();

    EngineDef m_def;
    QTcpSocket *m_socket = nullptr;
    QTimer *m_reconnect = nullptr;
    QTimer *m_connectTimeout = nullptr;
    QTimer *m_replyTimer = nullptr;
    State m_state = State::Disabled;
    QString m_lastError;
    QByteArray m_buffer;
    std::deque<Job> m_jobs;
    qint64 m_nextId = 1;
    qint64 m_waitingId = 0; // the id of the request in flight, 0 = none
    bool m_running = false;
    int m_reconnectMs = 3000;
    int m_replyTimeoutMs = 30000;
};

} // namespace obc::control
