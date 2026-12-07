#include "EngineLink.h"

#include <QCoreApplication>
#include <QPromise>
#include <QRegularExpression>
#include <QSize>
#include <QStringDecoder>
#include <QTcpSocket>
#include <QTimer>

#include <memory>

namespace obc {

Q_LOGGING_CATEGORY(lcEngine, "obc.engine")

namespace {

// Splits "<id> <payload>" (also "<id>" with no payload).
bool splitId(QStringView msg, qint64 &id, QString &payload)
{
    qsizetype sp = msg.indexOf(u' ');
    QStringView idPart = sp < 0 ? msg : msg.left(sp);
    bool ok = false;
    id = idPart.toLongLong(&ok);
    if (!ok)
        return false;
    payload = sp < 0 ? QString() : msg.mid(sp + 1).toString();
    return true;
}

QString escapeForLog(QString s)
{
    s.replace(u'\n', QStringLiteral("\\n"));
    return s;
}

// The engine runs under Wine: a Linux path is drive Z: with backslashes.
class WinePaths : public PathService
{
public:
    static QString wine(const QString &localPath, bool backslashes)
    {
        QString p = localPath;
        if (p.size() >= 2 && p[1] == u':')
            return p; // already a Windows path
        if (backslashes)
            p.replace(u'/', u'\\');
        return QStringLiteral("Z:") + p;
    }
    QString archivePath(const QString &localPath) const override { return wine(localPath, true); }
    QString importPath(const QString &localPath) const override { return wine(localPath, false); }
};

} // namespace

const PathService *EngineLink::paths() const
{
    static const WinePaths wine;
    if (capabilities().localPaths)
        return CommandBackend::paths(); // identity (SG§3.1 paths=local)
    return &wine;
}

EngineLink::EngineLink(QObject *parent)
    : CommandBackend(parent)
    , m_socket(new QTcpSocket(this))
    , m_reconnectTimer(new QTimer(this))
{
    m_reconnectTimer->setSingleShot(true);
    m_reconnectTimer->setInterval(2000);
    connect(m_reconnectTimer, &QTimer::timeout, this, [this] {
        if (m_socket->state() == QAbstractSocket::UnconnectedState)
            m_socket->connectToHost(m_host, m_port);
    });

    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_socket, &QTcpSocket::readyRead, this, &EngineLink::onReadyRead);
    connect(m_socket, &QTcpSocket::connected, this, &EngineLink::onConnected);
    connect(m_socket, &QTcpSocket::disconnected, this, &EngineLink::onDisconnected);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &EngineLink::onSocketError);

    m_logging = qEnvironmentVariableIntValue("OBC_LOG_COMMANDS") != 0;
}

EngineLink::~EngineLink()
{
    // Do not call handlers during destruction.
    m_pending.clear();
}

void EngineLink::connectToEngine(const QString &host, quint16 port)
{
    m_host = host;
    m_port = port;
    m_userDisconnect = false;
    if (m_socket->state() != QAbstractSocket::UnconnectedState)
        m_socket->abort();
    m_buffer.clear();
    m_inbox.clear();
    m_socket->connectToHost(host, port);
}

void EngineLink::disconnectFromEngine()
{
    m_userDisconnect = true;
    m_reconnectTimer->stop();
    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->flush();
        m_socket->disconnectFromHost();
    } else {
        m_socket->abort();
    }
}

bool EngineLink::isConnected() const
{
    return m_socket->state() == QAbstractSocket::ConnectedState;
}

void EngineLink::setAutoReconnect(bool on, int intervalMs)
{
    m_autoReconnect = on;
    m_reconnectTimer->setInterval(intervalMs);
    if (!on)
        m_reconnectTimer->stop();
}

qint64 EngineLink::send(const QString &command, ReplyHandler handler)
{
    Pending p;
    p.handler = std::move(handler);
    return sendInternal(command, std::move(p));
}

qint64 EngineLink::send(const QString &command, QObject *context, ReplyHandler handler)
{
    Pending p;
    p.handler = std::move(handler);
    p.context = context;
    p.hasContext = context != nullptr;
    return sendInternal(command, std::move(p));
}

bool EngineLink::refuse(const QString &command)
{
    const QString reason = guardReason(command);
    if (reason.isEmpty())
        return false;
    qCCritical(lcEngine).noquote() << "refused to send" << escapeForLog(command.left(200)) << ":" << reason;
    emit commandRefused(command, reason);
    return true;
}

qint64 EngineLink::sendInternal(const QString &command, Pending p)
{
    p.command = command;
    if (refuse(command)) {
        EngineReply r;
        r.id = -1;
        r.command = command;
        r.error = true;
        r.errorReason = QStringLiteral("refused: ") + guardReason(command);
        if (p.handler) {
            QTimer::singleShot(0, this, [p, r] {
                if (!p.hasContext || p.context)
                    p.handler(r);
            });
        }
        return -1;
    }
    if (!isConnected()) {
        EngineReply r;
        r.id = -1;
        r.command = command;
        r.error = true;
        r.transportError = true;
        r.errorReason = QStringLiteral("not connected to engine");
        if (p.handler) {
            QTimer::singleShot(0, this, [p, r] {
                if (!p.hasContext || p.context)
                    p.handler(r);
            });
        }
        return -1;
    }
    const qint64 id = m_nextId++;
    const QString line = QString::number(id) + u' ' + command;
    log(u'>', line);
    QByteArray bytes = encode(line);
    bytes.append('\0');
    m_pending.insert(id, std::move(p));
    m_socket->write(bytes);
    return id;
}

QFuture<EngineReply> EngineLink::request(const QString &command)
{
    auto promise = std::make_shared<QPromise<EngineReply>>();
    QFuture<EngineReply> f = promise->future();
    promise->start();
    send(command, [promise](const EngineReply &r) {
        promise->addResult(r);
        promise->finish();
    });
    return f;
}

bool EngineLink::post(const QString &command)
{
    if (refuse(command))
        return false;
    return postUnguarded(command);
}

bool EngineLink::postUnguarded(const QString &command)
{
    if (!isConnected())
        return false;
    const QString line = QStringLiteral("-1 ") + command;
    log(u'>', line);
    QByteArray bytes = encode(line);
    bytes.append('\0');
    m_socket->write(bytes);
    return true;
}

bool EngineLink::flush(int msecs)
{
    if (!isConnected())
        return false;
    m_socket->flush();
    while (m_socket->bytesToWrite() > 0) {
        if (!m_socket->waitForBytesWritten(msecs))
            return false;
    }
    return true;
}

void EngineLink::onConnected()
{
    m_reconnectTimer->stop();
    m_buffer.clear();
    m_inbox.clear();
    m_handshakeDone = false;
    qCInfo(lcEngine) << "connected to" << m_host << m_port;
    emit connected();
}

void EngineLink::onDisconnected()
{
    qCInfo(lcEngine) << "disconnected from engine";
    // Replies that arrived before the connection closed still count.
    if (m_socket->bytesAvailable() > 0)
        onReadyRead();
    processInbox();
    failAllPending(QStringLiteral("connection to engine lost"));
    m_buffer.clear();
    m_handshakeDone = false;
    emit disconnected();
    if (m_autoReconnect && !m_userDisconnect)
        m_reconnectTimer->start();
}

void EngineLink::onSocketError(QAbstractSocket::SocketError err)
{
    const QString msg = m_socket->errorString();
    if (err != QAbstractSocket::RemoteHostClosedError)
        qCWarning(lcEngine) << "socket error:" << msg;
    emit connectionError(msg);
    // A failed connect attempt never emits disconnected(); retry from here.
    if (m_socket->state() == QAbstractSocket::UnconnectedState && m_autoReconnect && !m_userDisconnect
        && !m_reconnectTimer->isActive())
        m_reconnectTimer->start();
}

void EngineLink::onReadyRead()
{
    // Only split the stream here; the messages are handled from a queued call.
    // A reply handler may run a nested event loop (a modal dialog, the quit
    // sequence's runBlocking()); QAbstractSocket never emits readyRead()
    // recursively, so handling replies inside this slot would starve such a
    // loop of every further reply until it timed out.
    m_buffer.append(m_socket->readAll());
    qsizetype start = 0;
    for (;;) {
        const qsizetype nul = m_buffer.indexOf('\0', start);
        if (nul < 0)
            break;
        m_inbox.append(m_buffer.mid(start, nul - start));
        start = nul + 1;
    }
    if (start > 0)
        m_buffer.remove(0, start);
    if (!m_inbox.isEmpty() && !m_inboxScheduled) {
        m_inboxScheduled = true;
        QMetaObject::invokeMethod(this, &EngineLink::processInbox, Qt::QueuedConnection);
    }
}

void EngineLink::processInbox()
{
    m_inboxScheduled = false;
    // Re-entrant: a handler's nested event loop drains the rest of the inbox
    // (in order) through a later queued call; this loop then finds it empty.
    while (!m_inbox.isEmpty())
        handleMessage(m_inbox.takeFirst());
}

void EngineLink::handleMessage(const QByteArray &raw)
{
    const QString msg = decode(raw);
    log(u'<', msg);
    qint64 id = 0;
    QString payload;
    if (!splitId(msg, id, payload)) {
        qCWarning(lcEngine) << "malformed message from engine:" << escapeForLog(msg.left(200));
        return;
    }
    if (id == 0) {
        if (payload.startsWith(QLatin1String("OBC_STATE ")) || payload.startsWith(QLatin1String("OBC_CONSOLE "))) {
            emit pushedState(payload);
            return;
        }
        emit unsolicited(payload);
        if (payload.startsWith(QLatin1String("INFORMATION_END"))) {
            emit informationEnd();
        } else if (payload.startsWith(QLatin1String("INFORMATION"))) {
            emit information(payload.mid(int(qstrlen("INFORMATION"))).trimmed());
        } else if (payload.startsWith(QLatin1String("COMMAND"))) {
            emit engineCommand(payload.mid(int(qstrlen("COMMAND"))).trimmed());
        }
        return;
    }
    dispatch(id, payload);
}

void EngineLink::dispatch(qint64 id, const QString &payload)
{
    auto it = m_pending.find(id);
    if (it == m_pending.end()) {
        qCWarning(lcEngine) << "reply for unknown request id" << id << escapeForLog(payload.left(200));
        return;
    }
    if (it != m_pending.begin()) {
        // Spec: replies arrive in request order per connection.
        qCWarning(lcEngine) << "out-of-order reply" << id << "while" << m_pending.firstKey() << "is still pending";
    }
    Pending p = std::move(it.value());
    m_pending.erase(it);

    EngineReply r;
    r.id = id;
    r.command = p.command;
    r.payload = payload;
    if (auto e = EngineError::parse(payload)) {
        r.error = true;
        r.errorReason = e->reason;
        // Errors that end a scan or answer a probe are expected (animation-commands.md §2.3, §4.4).
        if (e->reason.startsWith(QLatin1String("no keyframe at index")) || e->reason.startsWith(QLatin1String("no channel")))
            qCDebug(lcEngine).noquote() << "engine error for" << p.command << ":" << e->reason;
        else
            qCWarning(lcEngine).noquote() << "engine error for" << p.command << ":" << e->reason;
        emit errorReply(id, p.command, e->reason);
    }
    if (p.handler && (!p.hasContext || p.context))
        p.handler(r);
}

void EngineLink::failAllPending(const QString &reason)
{
    QMap<qint64, Pending> pending;
    pending.swap(m_pending);
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        Pending &p = it.value();
        if (!p.handler || (p.hasContext && !p.context))
            continue;
        EngineReply r;
        r.id = it.key();
        r.command = p.command;
        r.error = true;
        r.transportError = true;
        r.errorReason = reason;
        p.handler(r);
    }
}

QByteArray EngineLink::encode(const QString &s) const
{
    return m_encoding == Encoding::Utf8 ? s.toUtf8() : s.toLatin1();
}

QString EngineLink::decode(const QByteArray &b) const
{
    if (m_encoding == Encoding::Latin1)
        return QString::fromLatin1(b);
    // UTF-8, with a Latin-1 fallback for messages that are not valid UTF-8
    // (names stored by older clients; scene-tree-commands.md §8).
    QStringDecoder dec(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    QString s = dec.decode(b);
    if (dec.hasError())
        return QString::fromLatin1(b);
    return s;
}

void EngineLink::log(QChar dir, const QString &line)
{
    if (!m_logging)
        return;
    const QString l = escapeForLog(line);
    qCInfo(lcEngine).noquote() << dir << dir << l.left(400);
    emit commandLogged(dir, l);
}

// ---------------------------------------------------------------------------
// Startup handshake

void EngineLink::refreshDatabaseStatus(QObject *context, std::function<void(const QString &)> done)
{
    send(QStringLiteral("DATABASE STATUS"), context, [this, done](const EngineReply &r) {
        if (!r.ok()) {
            if (done)
                done(QString());
            return;
        }
        const QStringList w = ReplyParser::words(r.payload);
        m_info.dbState = w.value(0);
        m_info.dbUser = w.value(1);
        m_info.dbServer = w.value(2);
        m_info.dbNamingHost = w.value(3);
        m_info.dbNamingPort = w.value(4).toInt();
        m_info.dbTimeout = w.value(5).toInt();
        if (done)
            done(m_info.dbState);
    });
}

void EngineLink::startHandshake(qint64 guiPid)
{
    if (guiPid < 0)
        guiPid = QCoreApplication::applicationPid();
    m_info = EngineInfo{};
    m_handshakeDone = false;

    // NOTE: the original GUI registers its PID with `MAIN*GUI*PID SET`. We are
    // an additional client next to (possibly) the original GUI; registering
    // our PID would make the engine track us instead. Opt-in only.
    if (qEnvironmentVariableIntValue("OBC_REGISTER_GUI_PID"))
        post(QStringLiteral("MAIN*GUI*PID SET %1").arg(guiPid));

    auto noteError = [this](const EngineReply &r) {
        if (r.error && !r.transportError)
            m_info.handshakeErrors.append(r.command);
    };

    send(QStringLiteral("MAIN VERSION"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        QString v = r.trimmed();
        if (v.startsWith(QLatin1String("Version:")))
            v = v.mid(8).trimmed();
        m_info.version = v;
    });
    send(QStringLiteral("MAIN*STARTUP_MODE GET"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        m_info.startupMode = r.trimmed();
    });
    send(QStringLiteral("TRIO*ACTIVE GET"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        m_info.trioActive = r.trimmed() == QLatin1String("1");
    });
    send(QStringLiteral("MAIN IS_ON_AIR"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        m_info.onAir = r.trimmed() == QLatin1String("1");
    });
    send(QStringLiteral("CONFIGURATION*DATABASE*GLOBAL_TIMEOUT GET"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        m_info.dbGlobalTimeout = r.trimmed().toInt();
    });
    send(QStringLiteral("CONFIGURATION*DATABASE*OPENSERVER_TIMEOUT GET"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        m_info.dbOpenServerTimeout = r.trimmed().toInt();
    });
    send(QStringLiteral("CONFIGURATION*DATA_ROOT_DIRECTORY GET"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        m_info.dataRoot = r.trimmed();
    });
    send(QStringLiteral("DATABASE STATUS"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        const QStringList w = ReplyParser::words(r.payload);
        m_info.dbState = w.value(0);
        m_info.dbUser = w.value(1);
        m_info.dbServer = w.value(2);
        m_info.dbNamingHost = w.value(3);
        m_info.dbNamingPort = w.value(4).toInt();
        m_info.dbTimeout = w.value(5).toInt();
    });
    send(QStringLiteral("CONFIGURATION*DATABASE*FAILOVER GET"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        m_info.dbFailover = r.trimmed();
    });
    // Additional plain GETs listed in the spec.
    send(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT GET"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        m_info.videoOutput = r.trimmed();
    });
    send(QStringLiteral("MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE GET"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        const QStringList w = ReplyParser::words(r.payload);
        if (w.size() >= 2)
            m_info.outputSize = QSize(w[0].toInt(), w[1].toInt());
    });
    send(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT_INTERLACED GET"), this, [this, noteError](const EngineReply &r) {
        noteError(r);
        m_info.outputInterlaced = r.trimmed() == QLatin1String("1");
    });
    // SG§3.1: the capability read, right after the L§ handshake; an error
    // (Viz.exe: "invalid command GET") is the empty set.
    send(QStringLiteral("MAIN*OBC_CAPABILITIES GET"), this, [this](const EngineReply &r) {
        m_info.capabilities = r.ok() ? r.trimmed() : QString();
        // Last one: replies arrive in order, so everything above is done.
        if (r.transportError) {
            emit handshakeFailed(r.errorReason);
            return;
        }
        if (m_info.version.isEmpty()) {
            emit handshakeFailed(QStringLiteral("engine did not report a version"));
            return;
        }
        m_handshakeDone = true;
        emit handshakeFinished(m_info);
    });
}

} // namespace obc
