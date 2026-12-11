#include "EngineConnection.h"

#include <QPointer>
#include <QTcpSocket>
#include <QTimer>

namespace obc::control {

EngineConnection::EngineConnection(const EngineDef &def, QObject *parent)
    : QObject(parent)
    , m_def(def)
{
    m_reconnect = new QTimer(this);
    m_reconnect->setSingleShot(true);
    connect(m_reconnect, &QTimer::timeout, this, &EngineConnection::connectNow);
    m_connectTimeout = new QTimer(this);
    m_connectTimeout->setSingleShot(true);
    connect(m_connectTimeout, &QTimer::timeout, this, [this] {
        if (m_socket && m_socket->state() != QAbstractSocket::ConnectedState) {
            m_socket->abort();
            setState(State::Unreachable, QStringLiteral("connection timed out"));
            scheduleReconnect();
        }
    });
    m_replyTimer = new QTimer(this);
    m_replyTimer->setSingleShot(true);
    connect(m_replyTimer, &QTimer::timeout, this, [this] {
        if (m_waitingId == 0)
            return;
        // The engine did not answer: give up on this job; a late reply has an id nobody waits for.
        const Job &j = m_jobs.front();
        if (j.onReply)
            j.onReply(j.commands.value(j.next), QStringLiteral("no reply"), true);
        m_waitingId = 0;
        finishJob(false, QStringLiteral("no reply from %1").arg(m_def.name));
    });
}

EngineConnection::~EngineConnection()
{
    m_running = false;
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
    }
    // Pending callbacks may refer to objects being destroyed with us: drop them.
    m_jobs.clear();
}

void EngineConnection::setState(State s, const QString &error)
{
    m_lastError = error;
    if (s == m_state)
        return;
    m_state = s;
    emit stateChanged(s);
}

void EngineConnection::start()
{
    if (m_running)
        return;
    if (!m_def.enabled) {
        setState(State::Disabled);
        return;
    }
    m_running = true;
    connectNow();
}

void EngineConnection::stop()
{
    m_running = false;
    m_reconnect->stop();
    m_connectTimeout->stop();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    failAll(QStringLiteral("connection closed"));
    setState(State::Disabled);
}

void EngineConnection::connectNow()
{
    if (!m_running)
        return;
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
    }
    m_buffer.clear();
    m_socket = new QTcpSocket(this);
    connect(m_socket, &QTcpSocket::connected, this, &EngineConnection::onConnected);
    connect(m_socket, &QTcpSocket::disconnected, this, &EngineConnection::onDisconnected);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &EngineConnection::onError);
    connect(m_socket, &QTcpSocket::readyRead, this, &EngineConnection::onReadyRead);
    if (m_state != State::Unreachable)
        setState(State::Connecting);
    m_socket->connectToHost(m_def.host, m_def.port);
    m_connectTimeout->start(3000);
}

void EngineConnection::onConnected()
{
    m_connectTimeout->stop();
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    m_socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    setState(State::Connected);
    pump();
}

void EngineConnection::onDisconnected()
{
    m_connectTimeout->stop();
    m_waitingId = 0;
    m_replyTimer->stop();
    failAll(QStringLiteral("connection to %1 lost").arg(m_def.name));
    setState(State::Unreachable, QStringLiteral("disconnected"));
    scheduleReconnect();
}

void EngineConnection::onError(QAbstractSocket::SocketError)
{
    const QString why = m_socket ? m_socket->errorString() : QString();
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState)
        return; // a disconnect follows
    m_connectTimeout->stop();
    m_waitingId = 0;
    m_replyTimer->stop();
    failAll(QStringLiteral("%1 unreachable: %2").arg(m_def.name, why));
    setState(State::Unreachable, why);
    scheduleReconnect();
}

void EngineConnection::scheduleReconnect()
{
    if (m_running && !m_reconnect->isActive())
        m_reconnect->start(m_reconnectMs);
}

void EngineConnection::enqueue(const QStringList &commands, ReplyFn onReply, DoneFn done, StepFn step)
{
    if (m_state != State::Connected) {
        const QString why = m_state == State::Disabled ? QStringLiteral("%1 is disabled").arg(m_def.name)
                                                       : QStringLiteral("%1 is not connected").arg(m_def.name);
        QTimer::singleShot(0, this, [done, why] {
            if (done)
                done(false, why);
        });
        return;
    }
    if (commands.isEmpty()) {
        QTimer::singleShot(0, this, [done] {
            if (done)
                done(true, {});
        });
        return;
    }
    m_jobs.push_back(Job{commands, 0, std::move(onReply), std::move(done), std::move(step)});
    pump();
}

void EngineConnection::pump()
{
    if (m_waitingId != 0 || m_jobs.empty() || !m_socket || m_state != State::Connected)
        return;
    Job &j = m_jobs.front();
    const qint64 id = m_nextId++;
    QByteArray bytes = QByteArray::number(id);
    bytes += ' ';
    bytes += j.commands.at(j.next).toUtf8();
    bytes += '\0';
    m_waitingId = id;
    m_socket->write(bytes);
    m_replyTimer->start(m_replyTimeoutMs);
}

void EngineConnection::onReadyRead()
{
    m_buffer += m_socket->readAll();
    qsizetype end;
    while ((end = m_buffer.indexOf('\0')) >= 0) {
        const QByteArray msg = m_buffer.left(end);
        m_buffer.remove(0, end + 1);
        // `<id> <payload>`: the id up to the first blank, one separator.
        qsizetype sp = msg.indexOf(' ');
        const QByteArray idText = sp < 0 ? msg : msg.left(sp);
        bool ok = false;
        const qint64 id = idText.toLongLong(&ok);
        if (!ok || id != m_waitingId || id == 0)
            continue; // a broadcast or a reply nobody waits for any more
        QString payload = sp < 0 ? QString() : QString::fromUtf8(msg.mid(sp + 1));
        onReply(payload);
        if (!m_socket)
            return;
    }
}

void EngineConnection::onReply(const QString &payload)
{
    m_replyTimer->stop();
    m_waitingId = 0;
    if (m_jobs.empty())
        return;
    QString text = payload;
    while (text.endsWith(u'\n') || text.endsWith(u'\r'))
        text.chop(1);
    const bool error = text.startsWith(QLatin1String("ERROR"));
    Job &j = m_jobs.front();
    const QString command = j.commands.at(j.next);
    QPointer<EngineConnection> self(this);
    if (j.onReply)
        j.onReply(command, text, error);
    if (!self)
        return;
    if (error) {
        finishJob(false, text);
        return;
    }
    if (j.step) {
        QStringList next;
        QString why;
        j.step(command, text, &next, &why);
        if (!why.isEmpty()) {
            finishJob(false, why);
            return;
        }
        for (qsizetype i = 0; i < next.size(); ++i)
            j.commands.insert(j.next + 1 + i, next.at(i));
    }
    if (++j.next >= j.commands.size()) {
        finishJob(true, {});
        return;
    }
    pump();
}

void EngineConnection::finishJob(bool ok, const QString &error)
{
    if (m_jobs.empty())
        return;
    Job j = std::move(m_jobs.front());
    m_jobs.pop_front();
    QPointer<EngineConnection> self(this);
    if (j.done)
        j.done(ok, error);
    if (self)
        pump();
}

void EngineConnection::failAll(const QString &reason)
{
    std::deque<Job> jobs;
    jobs.swap(m_jobs);
    for (Job &j : jobs)
        if (j.done)
            j.done(false, reason);
}

} // namespace obc::control
