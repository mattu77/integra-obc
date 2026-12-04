#include "CommandServer.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>

#ifdef Q_OS_UNIX
#include "platform/PosixCompat.h"
#endif

#include <atomic>
#include <chrono>
#include <deque>

namespace obc::server {

Q_LOGGING_CATEGORY(lcServer, "obc.server")

namespace {

qint64 nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

QString shortForLog(const QString &s)
{
    QString t = s.left(200);
    t.replace(u'\n', QStringLiteral("\\n"));
    return s.size() > 200 ? t + QStringLiteral("…") : t;
}

} // namespace

// State shared by the I/O and control threads.
struct CommandServer::RefusedHookBox {
    QMutex mutex;
    RefusedHook hook;
};

struct ServerShared {
    std::atomic<bool> passPosted{false};
    std::atomic<bool> ioPosted{false};
    std::atomic<quint64> commands{0}, replies{0}, errors{0}, refused{0}, tooLong{0}, outputKills{0};
    std::atomic<quint64> datagrams{0}, datagramsDropped{0};
    std::shared_ptr<std::atomic<quint64>> nextClient = std::make_shared<std::atomic<quint64>>(1);
    std::atomic<quint16> port{0}, udpPort{0};
    std::atomic<int> connected{0};
};

struct CommandServer::Client {
    ClientInfo info;
    // I/O thread only.
    QTcpSocket *socket = nullptr;
    RequestParser parser;
    bool paused = false;
    // Shared (mutex).
    QMutex mutex;
    std::deque<Request> inbox;
    qsizetype inboxBytes = 0;
    QByteArray outbox;
    bool resume = false;    // the control thread drained a paused inbox
    std::atomic<bool> gone{false};
    // Control thread only.
    bool parked = false;    // an asynchronous command of this client runs
    bool broadcasts = false; // id-0 messages to this client
    bool announced = false; // clientConnected() was called
    // UDP sources (O5§2.2): no socket, no replies; I/O thread: the last datagram.
    bool udp = false;
    qint64 lastSeenMs = 0;

    explicit Client(qsizetype maxRequest) : parser(maxRequest) {}
};

// The socket side, living in the I/O thread.
class CommandServer::Io : public QObject
{
public:
    Io(CommandServer *server, const ServerConfig &config, std::shared_ptr<ServerShared> shared)
        : m_server(server), m_config(config), m_shared(std::move(shared)), m_refusedHook(server->m_refusedHook)
    {
    }

    bool listen(QString *error)
    {
        m_tcp = new QTcpServer(this);
        m_tcp->setMaxPendingConnections(1024);
        if (!m_tcp->listen(m_config.listen, m_config.port)) {
            *error = QStringLiteral("cannot listen on %1:%2: %3")
                         .arg(m_config.listen.toString())
                         .arg(m_config.port)
                         .arg(m_tcp->errorString());
            return false;
        }
        m_shared->port = m_tcp->serverPort();
        connect(m_tcp, &QTcpServer::pendingConnectionAvailable, this, [this] { accept(); });
        if (m_config.udp != ServerConfig::Udp::Off)
            listenUdp();
        return true;
    }

    // O5§2: the UDP and / or multicast command sockets. A socket that cannot
    // be bound is logged and left closed (the TCP port keeps working).
    void listenUdp()
    {
        const quint16 port = m_config.udpPort ? m_config.udpPort : m_tcp->serverPort();
        const bool uni = m_config.udp == ServerConfig::Udp::Unicast || m_config.udp == ServerConfig::Udp::Both;
        const bool multi = m_config.udp == ServerConfig::Udp::Multicast || m_config.udp == ServerConfig::Udp::Both;
        auto open = [this](const QHostAddress &addr, quint16 p, bool group) -> QUdpSocket * {
            auto *u = new QUdpSocket(this);
            const auto mode = group ? QAbstractSocket::ShareAddress | QAbstractSocket::ReuseAddressHint : QAbstractSocket::DefaultForPlatform;
            if (!u->bind(addr, p, mode)) {
                qCWarning(lcServer).noquote() << "UDP commands: cannot bind" << addr.toString() << p << ":" << u->errorString();
                delete u;
                return nullptr;
            }
            u->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 4 << 20);
            connect(u, &QUdpSocket::readyRead, this, [this, u] { readDatagrams(u); });
            return u;
        };
        if (uni)
            if (QUdpSocket *u = open(m_config.listen, port, false)) {
                m_udpSockets << u;
                m_shared->udpPort = u->localPort();
                qCInfo(lcServer).noquote() << "UDP commands on" << m_config.listen.toString() << u->localPort();
            }
        if (multi) {
            // The group on the same port: bound to any address (a unicast socket
            // on the same port gets its own datagrams; looped-back group traffic
            // may then arrive twice, O5§2.2).
            if (QUdpSocket *u = open(QHostAddress::AnyIPv4, uni && m_shared->udpPort ? m_shared->udpPort.load() : port, true)) {
                if (joinGroup(u, m_config.multicastGroup, m_config.multicastInterface)) {
                    m_udpSockets << u;
                    if (!m_shared->udpPort)
                        m_shared->udpPort = u->localPort();
                    qCInfo(lcServer).noquote() << "multicast commands on" << m_config.multicastGroup.toString() << u->localPort();
                } else {
                    qCWarning(lcServer).noquote() << "multicast commands: cannot join" << m_config.multicastGroup.toString();
                    delete u;
                }
            }
        }
        if (!m_udpSockets.isEmpty()) {
            auto *t = new QTimer(this);
            t->setInterval(1000);
            connect(t, &QTimer::timeout, this, [this] { expireUdp(); });
            t->start();
        }
    }

    void readDatagrams(QUdpSocket *u)
    {
        bool any = false;
        while (u->hasPendingDatagrams()) {
            const QNetworkDatagram d = u->receiveDatagram();
            if (!d.isValid())
                break;
            ++m_shared->datagrams;
            any = datagram(d) || any;
        }
        if (any && !m_shared->passPosted.exchange(true)) {
            QPointer<CommandServer> server = m_server;
            QMetaObject::invokeMethod(m_server, [server] {
                if (server)
                    server->pass();
            }, Qt::QueuedConnection);
        }
    }

    // One datagram: NUL-separated requests, the last may lack its NUL (O5§2.2).
    bool datagram(const QNetworkDatagram &d)
    {
        QHostAddress peer = d.senderAddress();
        bool v4 = false;
        const quint32 ip4 = peer.toIPv4Address(&v4);
        if (v4)
            peer = QHostAddress(ip4);
        if (!allowed(peer)) {
            ++m_shared->refused;
            return false;
        }
        const QString key = QStringLiteral("%1:%2").arg(peer.toString()).arg(d.senderPort());
        std::shared_ptr<Client> c = m_udp.value(key);
        if (!c) {
            c = std::make_shared<Client>(m_config.maxRequest);
            c->udp = true;
            c->info.id = (*m_ids)++;
            c->info.peer = peer;
            c->info.peerPort = quint16(d.senderPort());
            c->info.serverPort = quint16(d.destinationPort() > 0 ? d.destinationPort() : m_shared->udpPort.load());
            c->info.name = QStringLiteral("udp:") + key;
            c->info.connectedMs = QDateTime::currentMSecsSinceEpoch();
            c->info.kind = QStringLiteral("UDP");
            c->info.udp = true;
            m_udp.insert(key, c);
            QPointer<CommandServer> server = m_server;
            QMetaObject::invokeMethod(m_server, [server, c] {
                if (server)
                    server->clientAdded(c);
            }, Qt::QueuedConnection);
        }
        c->lastSeenMs = QDateTime::currentMSecsSinceEpoch();
        const QByteArray data = d.data();
        std::vector<Request> got;
        qsizetype pos = 0;
        while (pos < data.size()) {
            qsizetype z = data.indexOf('\0', pos);
            if (z < 0)
                z = data.size();
            Request r;
            if (z > pos && RequestParser::parseOne(data.mid(pos, z - pos), &r))
                got.push_back(std::move(r));
            pos = z + 1;
        }
        if (got.empty())
            return false;
        QMutexLocker lock(&c->mutex);
        for (Request &r : got) {
            if (qsizetype(c->inbox.size()) >= m_config.maxQueuedCommands || c->inboxBytes >= m_config.maxQueuedBytes) {
                ++m_shared->datagramsDropped; // no back-pressure on UDP: dropped and counted
                continue;
            }
            c->inboxBytes += r.command.size() + r.id.size();
            c->inbox.push_back(std::move(r));
        }
        return true;
    }

    void expireUdp()
    {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (auto it = m_udp.begin(); it != m_udp.end();) {
            if (now - it.value()->lastSeenMs < qint64(m_config.udpIdleSeconds) * 1000) {
                ++it;
                continue;
            }
            std::shared_ptr<Client> c = it.value();
            it = m_udp.erase(it);
            c->gone = true;
            QPointer<CommandServer> server = m_server;
            const quint64 id = c->info.id;
            QMetaObject::invokeMethod(m_server, [server, id] {
                if (server)
                    server->clientRemoved(id);
            }, Qt::QueuedConnection);
        }
    }

    static bool joinGroup(QUdpSocket *u, const QHostAddress &group, const QString &iface)
    {
        if (!iface.isEmpty()) {
            QNetworkInterface ni = QNetworkInterface::interfaceFromName(iface);
            if (!ni.isValid())
                for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
                    for (const QNetworkAddressEntry &e : i.addressEntries())
                        if (e.ip() == QHostAddress(iface))
                            ni = i;
            return ni.isValid() && u->joinMulticastGroup(group, ni);
        }
        // All interfaces that can multicast (O5§2.1 [I]), else the default route.
        bool any = false;
        for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
            if ((i.flags() & QNetworkInterface::IsUp) && (i.flags() & QNetworkInterface::CanMulticast))
                any = u->joinMulticastGroup(group, i) || any;
        return any || u->joinMulticastGroup(group);
    }

    void closeClient(quint64 id)
    {
        for (auto it = m_sockets.begin(); it != m_sockets.end(); ++it)
            if (it.value()->info.id == id) {
                QTcpSocket *s = it.key();
                QByteArray out;
                {
                    QMutexLocker lock(&it.value()->mutex);
                    out.swap(it.value()->outbox);
                }
                if (!out.isEmpty())
                    s->write(out);
                s->disconnectFromHost(); // the queued bytes go out first; disconnected → closed()
                return;
            }
    }

    void shutdown()
    {
        if (m_tcp)
            m_tcp->close();
        const auto all = m_sockets;
        for (auto it = all.begin(); it != all.end(); ++it) {
            // Replies already queued (the reply to MAIN EXIT) still go out.
            QByteArray out;
            {
                QMutexLocker lock(&it.value()->mutex);
                out.swap(it.value()->outbox);
            }
            if (!out.isEmpty() && it.key()->state() == QAbstractSocket::ConnectedState) {
                it.key()->write(out);
                it.key()->flush();
                it.key()->waitForBytesWritten(200);
            }
            it.value()->gone = true;
            it.key()->disconnect(this);
            it.key()->abort();
            it.key()->deleteLater();
        }
        m_sockets.clear();
        for (const auto &c : std::as_const(m_udp))
            c->gone = true;
        m_udp.clear();
        for (QUdpSocket *u : std::as_const(m_udpSockets))
            u->close();
    }

    // Writes queued replies, resumes drained clients (posted by the control thread).
    void flush()
    {
        m_shared->ioPosted = false;
        QList<QTcpSocket *> kill;
        for (auto it = m_sockets.begin(); it != m_sockets.end(); ++it) {
            Client &c = *it.value();
            QByteArray out;
            bool resume = false;
            {
                QMutexLocker lock(&c.mutex);
                out.swap(c.outbox);
                resume = c.resume;
                c.resume = false;
            }
            QTcpSocket *s = it.key();
            if (!out.isEmpty()) {
                s->write(out);
                if (s->bytesToWrite() > m_config.maxReplyBytes) {
                    qCWarning(lcServer).noquote() << c.info.name << "does not read its replies ("
                                                  << s->bytesToWrite() << "bytes queued): disconnected";
                    ++m_shared->outputKills;
                    kill.append(s);
                    continue;
                }
            }
            if (resume && c.paused) {
                c.paused = false;
                s->setReadBufferSize(0);
                QMetaObject::invokeMethod(this, [this, s] { read(s); }, Qt::QueuedConnection);
            }
        }
        for (QTcpSocket *s : std::as_const(kill))
            s->abort(); // emits disconnected → closed()
    }

private:
    bool allowed(const QHostAddress &peer) const { return CommandServer::peerAllowed(m_config, peer); }
    void refused(QTcpSocket *s, const QString &reason)
    {
        RefusedHook hook;
        if (m_refusedHook) {
            QMutexLocker lock(&m_refusedHook->mutex);
            hook = m_refusedHook->hook;
        }
        if (hook) {
            bool v4 = false;
            const quint32 ip4 = s->peerAddress().toIPv4Address(&v4);
            hook(v4 ? QHostAddress(ip4) : s->peerAddress(), s->peerPort(), s->localPort(), reason);
        }
    }

    void accept()
    {
        while (QTcpSocket *s = m_tcp->nextPendingConnection()) {
            const QHostAddress peer = s->peerAddress();
            if (!allowed(peer)) {
                qCWarning(lcServer).noquote() << "refused" << peer.toString() << (m_config.loopbackOnlyByDefault ? "(gui.allow)" : "(communication.allow)");
                refused(s, m_config.loopbackOnlyByDefault ? QStringLiteral("not in gui.allow") : QStringLiteral("not in communication.allow"));
                ++m_shared->refused;
                s->abort();
                s->deleteLater();
                continue;
            }
            if (m_sockets.size() >= m_config.maxConnections) {
                qCWarning(lcServer).noquote() << "refused" << peer.toString() << ": maxConnections"
                                              << m_config.maxConnections << "reached";
                refused(s, QStringLiteral("%1 clients at once (the limit)").arg(m_config.maxConnections));
                ++m_shared->refused;
                s->abort();
                s->deleteLater();
                continue;
            }
            s->setSocketOption(QAbstractSocket::LowDelayOption, 1);
            s->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
            auto c = std::make_shared<Client>(m_config.maxRequest);
            c->socket = s;
            c->info.id = (*m_ids)++;
            c->info.kind = m_config.kind;
            bool v4 = false;
            const quint32 ip4 = peer.toIPv4Address(&v4);
            c->info.peer = v4 ? QHostAddress(ip4) : peer;
            c->info.peerPort = s->peerPort();
            c->info.serverPort = s->localPort();
            c->info.name = QStringLiteral("%1:%2:%3").arg(c->info.serverPort).arg(c->info.peer.toString()).arg(c->info.peerPort);
            c->info.connectedMs = QDateTime::currentMSecsSinceEpoch();
            m_sockets.insert(s, c);
            m_shared->connected = int(m_sockets.size());
            qCDebug(lcServer).noquote() << "client" << c->info.name << "connected (" << m_sockets.size() << "clients)";
            connect(s, &QTcpSocket::readyRead, this, [this, s] { read(s); });
            connect(s, &QTcpSocket::disconnected, this, [this, s] { closed(s); });
            QPointer<CommandServer> server = m_server;
            QMetaObject::invokeMethod(m_server, [server, c] {
                if (server)
                    server->clientAdded(c);
            }, Qt::QueuedConnection);
            if (s->bytesAvailable())
                read(s);
        }
    }

    void read(QTcpSocket *s)
    {
        auto it = m_sockets.find(s);
        if (it == m_sockets.end())
            return;
        Client &c = *it.value();
        if (c.paused)
            return;
        std::vector<Request> got;
        while (s->bytesAvailable() > 0) {
            char buf[65536];
            const qint64 n = s->read(buf, sizeof buf);
            if (n <= 0)
                break;
            c.parser.feed(buf, n, got);
            if (got.size() > 4096)
                break; // hand over in bounded batches
        }
        if (got.empty() && s->bytesAvailable() == 0)
            return;
        bool full = false;
        {
            QMutexLocker lock(&c.mutex);
            for (Request &r : got) {
                c.inboxBytes += r.command.size() + r.id.size();
                c.inbox.push_back(std::move(r));
            }
            full = qsizetype(c.inbox.size()) >= m_config.maxQueuedCommands || c.inboxBytes >= m_config.maxQueuedBytes;
        }
        if (full) {
            // Back-pressure (PO§2.6): stop reading; the kernel buffer fills and TCP pushes back.
            c.paused = true;
            s->setReadBufferSize(64 * 1024);
        } else if (s->bytesAvailable() > 0) {
            QMetaObject::invokeMethod(this, [this, s] { read(s); }, Qt::QueuedConnection);
        }
        if (!got.empty() && !m_shared->passPosted.exchange(true)) {
            QPointer<CommandServer> server = m_server;
            QMetaObject::invokeMethod(m_server, [server] {
                if (server)
                    server->pass();
            }, Qt::QueuedConnection);
        }
    }

    void closed(QTcpSocket *s)
    {
        auto it = m_sockets.find(s);
        if (it == m_sockets.end())
            return;
        std::shared_ptr<Client> c = it.value();
        m_sockets.erase(it);
        m_shared->connected = int(m_sockets.size());
        c->gone = true;
        c->socket = nullptr;
        s->deleteLater();
        qCDebug(lcServer).noquote() << "client" << c->info.name << "disconnected (" << m_sockets.size() << "clients)";
        QPointer<CommandServer> server = m_server;
        const quint64 id = c->info.id;
        QMetaObject::invokeMethod(m_server, [server, id] {
            if (server)
                server->clientRemoved(id);
        }, Qt::QueuedConnection);
    }

    CommandServer *m_server;
    ServerConfig m_config;
    std::shared_ptr<ServerShared> m_shared;
    std::shared_ptr<CommandServer::RefusedHookBox> m_refusedHook;
    std::shared_ptr<std::atomic<quint64>> m_ids = m_config.clientIds ? m_config.clientIds : m_shared->nextClient;
    QTcpServer *m_tcp = nullptr;
    QHash<QTcpSocket *, std::shared_ptr<Client>> m_sockets;
    QList<QUdpSocket *> m_udpSockets;
    QHash<QString, std::shared_ptr<Client>> m_udp; // "ip:port" → the source's context
};

CommandServer::CommandServer(QObject *parent)
    : QObject(parent), m_refusedHook(std::make_shared<RefusedHookBox>()), m_shared(std::make_shared<ServerShared>())
{
}

void CommandServer::setRefusedHook(RefusedHook hook)
{
    QMutexLocker lock(&m_refusedHook->mutex);
    m_refusedHook->hook = std::move(hook);
}

bool CommandServer::peerAllowed(const ServerConfig &config, const QHostAddress &peer)
{
    QHostAddress a = peer;
    bool v4 = false;
    const quint32 ip4 = a.toIPv4Address(&v4);
    if (v4)
        a = QHostAddress(ip4);
    if (config.loopbackOnlyByDefault) {
        // gui.allow (SG§1, S6): loopback always; other peers only when listed.
        if (a.isLoopback())
            return true;
    } else if (config.allow.isEmpty()) {
        return true;
    }
    for (const auto &net : config.allow)
        if (a.isInSubnet(net))
            return true;
    return false;
}

CommandServer::~CommandServer()
{
    stop();
}

bool CommandServer::start(const ServerConfig &config, CommandExecutor *executor, QString *error)
{
    stop();
#ifdef Q_OS_UNIX
    obc::posix::raiseDescriptorLimit(); // communication.maxConnections sockets (macOS starts with 256)
#endif
    m_config = config;
    m_executor = executor;
    m_shared = std::make_shared<ServerShared>();
    m_thread = new QThread;
    m_thread->setObjectName(QStringLiteral("obc-server-io"));
    m_io = new Io(this, m_config, m_shared);
    m_io->moveToThread(m_thread);
    m_thread->start();
    bool ok = false;
    QString e;
    QMetaObject::invokeMethod(m_io, [this, &ok, &e] { ok = m_io->listen(&e); }, Qt::BlockingQueuedConnection);
    if (!ok) {
        if (error)
            *error = e;
        qCCritical(lcServer).noquote() << e;
        stop();
        return false;
    }
    qCInfo(lcServer).noquote() << "listening on" << m_config.listen.toString() << "port" << port();
    return true;
}

void CommandServer::stop()
{
    if (!m_thread)
        return;
    Io *io = m_io;
    QMetaObject::invokeMethod(io, [io] {
        io->shutdown();
        delete io;
    }, Qt::BlockingQueuedConnection);
    m_io = nullptr;
    m_thread->quit();
    m_thread->wait();
    delete m_thread;
    m_thread = nullptr;
    // Commands still queued are dropped with their clients.
    for (const auto &c : std::as_const(m_clients))
        if (c->announced && m_executor)
            m_executor->clientDisconnected(c->info.id);
    m_clients.clear();
}

bool CommandServer::isRunning() const
{
    return m_thread != nullptr;
}

quint16 CommandServer::port() const
{
    return m_shared->port.load();
}

QList<ClientInfo> CommandServer::clients() const
{
    QList<ClientInfo> out;
    for (const auto &c : m_clients)
        if (!c->gone && !c->udp)
            out.append(c->info);
    return out;
}

int CommandServer::clientCount() const
{
    int n = 0;
    for (const auto &c : m_clients)
        n += c->gone || c->udp ? 0 : 1;
    return n;
}

int CommandServer::udpSourceCount() const
{
    int n = 0;
    for (const auto &c : m_clients)
        n += !c->gone && c->udp ? 1 : 0;
    return n;
}

quint16 CommandServer::udpPort() const
{
    return m_shared->udpPort.load();
}

void CommandServer::closeClient(quint64 client, const QByteArray &last)
{
    for (const auto &c : std::as_const(m_clients)) {
        if (c->info.id != client || c->gone || c->udp)
            continue;
        if (!last.isEmpty()) {
            QMutexLocker lock(&c->mutex);
            c->outbox += last;
        }
        Io *io = m_io;
        if (io)
            QMetaObject::invokeMethod(io, [io, client] { io->closeClient(client); }, Qt::QueuedConnection);
        return;
    }
}

int CommandServer::connectedCount() const
{
    return m_shared->connected.load();
}

CommandServer::Counters CommandServer::counters() const
{
    Counters c;
    c.commands = m_shared->commands;
    c.replies = m_shared->replies;
    c.errors = m_shared->errors;
    c.refused = m_shared->refused;
    c.tooLong = m_shared->tooLong;
    c.disconnectedForOutput = m_shared->outputKills;
    c.datagrams = m_shared->datagrams;
    c.datagramsDropped = m_shared->datagramsDropped;
    return c;
}

void CommandServer::clientAdded(std::shared_ptr<Client> c)
{
    if (!m_thread)
        return;
    m_clients.append(c);
    c->broadcasts = m_config.broadcasts;
    if (m_connectionHook)
        m_connectionHook(c->info, true);
    if (m_executor) {
        c->announced = true;
        m_executor->clientConnected(c->info);
    }
    schedulePass();
}

void CommandServer::broadcast(const QString &payload)
{
    const QByteArray bytes = encodeReply("0", payload);
    int any = 0;
    for (const auto &c : std::as_const(m_clients)) {
        if (!c->broadcasts || c->gone || c->udp)
            continue;
        QMutexLocker lock(&c->mutex);
        c->outbox += bytes;
        ++any;
    }
    if (m_broadcastHook)
        m_broadcastHook(payload, any);
    if (any)
        wakeIo();
}

void CommandServer::sendTo(quint64 client, const QString &payload)
{
    for (const auto &c : std::as_const(m_clients)) {
        if (c->info.id != client || c->gone || c->udp)
            continue;
        {
            QMutexLocker lock(&c->mutex);
            c->outbox += encodeReply("0", payload);
        }
        wakeIo();
        return;
    }
}

void CommandServer::setClientBroadcasts(quint64 client, bool on)
{
    for (const auto &c : std::as_const(m_clients))
        if (c->info.id == client)
            c->broadcasts = on;
}

void CommandServer::clientRemoved(quint64)
{
    schedulePass(); // its queued commands still run; the pass forgets it afterwards
}

void CommandServer::schedulePass()
{
    if (m_shared->passPosted.exchange(true))
        return;
    QMetaObject::invokeMethod(this, [this] { pass(); }, Qt::QueuedConnection);
}

void CommandServer::wakeIo()
{
    if (!m_io || m_shared->ioPosted.exchange(true))
        return;
    Io *io = m_io;
    QMetaObject::invokeMethod(io, [io] { io->flush(); }, Qt::QueuedConnection);
}

void CommandServer::pass()
{
    m_shared->passPosted = false;
    if (!m_thread)
        return;
    // Round robin (PO§3.1): each client at most passCommands or passMicros, in turn.
    const QList<std::shared_ptr<Client>> clients = m_clients;
    for (const auto &c : clients) {
        if (c->parked)
            continue;
        runClient(*c, nowNs() + qint64(m_config.passMicros) * 1000, m_config.passCommands);
    }
    if (m_executor)
        m_executor->passDone();
    bool more = false;
    for (qsizetype i = 0; i < m_clients.size();) {
        Client &c = *m_clients[i];
        bool empty;
        {
            QMutexLocker lock(&c.mutex);
            empty = c.inbox.empty();
        }
        if (!empty && !c.parked)
            more = true;
        if (c.gone && empty && !c.parked) {
            if (c.announced && m_executor)
                m_executor->clientDisconnected(c.info.id);
            if (m_connectionHook)
                m_connectionHook(c.info, false);
            m_clients.removeAt(i);
            continue;
        }
        ++i;
    }
    // Rotate so that the next pass starts with another client.
    if (m_clients.size() > 1)
        m_clients.append(m_clients.takeFirst());
    if (more)
        schedulePass();
}

void CommandServer::runClient(Client &c, qint64 deadlineNs, int maxCommands)
{
    for (int n = 0; n < maxCommands; ++n) {
        Request r;
        bool resume = false;
        {
            QMutexLocker lock(&c.mutex);
            if (c.inbox.empty())
                break;
            r = std::move(c.inbox.front());
            c.inbox.pop_front();
            c.inboxBytes -= r.command.size() + r.id.size();
            if (c.inbox.size() == size_t(m_config.maxQueuedCommands / 2) || (c.inbox.empty() && c.inboxBytes == 0)) {
                c.resume = true;
                resume = true;
            }
        }
        if (resume)
            wakeIo();
        const qint64 start = nowNs();
        ++m_shared->commands;
        if (r.kind == Request::Kind::TooLong) {
            ++m_shared->tooLong;
            const QString echo = decodeCommand(r.command) + QStringLiteral("…");
            qCWarning(lcServer).noquote() << c.info.name << "request over" << m_config.maxRequest << "bytes discarded";
            reply(c, r.id, r.silent, false, Answer{errorPayload(echo, QStringLiteral("command too long")), true}, echo, start);
            continue;
        }
        const QString command = decodeCommand(r.command);
        if (!m_executor) {
            reply(c, r.id, r.silent, r.bare, Answer{}, command, start);
            continue;
        }
        CommandExecutor::Outcome o = m_executor->executeRequest(c.info.id, r.id, command);
        if (o.async) {
            c.parked = true;
            std::weak_ptr<Client> weak;
            for (const auto &p : std::as_const(m_clients))
                if (p.get() == &c)
                    weak = p;
            QPointer<CommandServer> self = this;
            const QByteArray id = r.id;
            const bool silent = r.silent, bare = r.bare;
            o.async([self, weak, id, silent, bare, command, start](Answer a) {
                const std::shared_ptr<Client> cl = weak.lock();
                if (!self || !cl)
                    return;
                cl->parked = false;
                self->reply(*cl, id, silent, bare, a, command, start);
                self->schedulePass();
            });
            return;
        }
        reply(c, r.id, r.silent, r.bare, o.answer, command, start);
        if (nowNs() >= deadlineNs)
            break;
    }
}

void CommandServer::reply(Client &c, const QByteArray &id, bool silent, bool bare, const Answer &a, const QString &command, qint64 startNs)
{
    if (a.error)
        ++m_shared->errors;
    const bool logAll = m_config.log == ServerConfig::Log::All;
    if (logAll || (a.error && m_config.log == ServerConfig::Log::Errors))
        qCInfo(lcServer).noquote() << c.info.name << QString::fromUtf8(id) << shortForLog(command) << "->"
                                   << shortForLog(a.payload) << QStringLiteral("(%1 us)").arg((nowNs() - startNs) / 1000);
    if (m_trace)
        m_trace(CommandTrace{c.info.id, id, silent, command, a.isRaw ? QStringLiteral("<binary>") : a.payload, a.error, nowNs() - startNs});
    if (c.gone || c.udp)
        return; // UDP: never answered, errors only logged (O5§2.2)
    if (silent && !(a.isRaw && a.forceSend)) {
        // O5§5.2: error notifications on MUX / preview ports.
        if (a.error && m_config.notifySilentErrors) {
            QMutexLocker lock(&c.mutex);
            c.outbox += encodeReply("0", a.payload);
            lock.unlock();
            wakeIo();
        }
        return;
    }
    ++m_shared->replies;
    Q_UNUSED(bare); // a bare request's raw answer has no id (O5§4.3); a text answer keeps the framing
    const QByteArray bytes = a.isRaw ? a.raw : encodeReply(id, a.payload);
    {
        QMutexLocker lock(&c.mutex);
        c.outbox += bytes;
    }
    wakeIo();
}

} // namespace obc::server
