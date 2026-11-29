// The 6100 command server (specs/output/protocol-6100.md PO§2, §3): sockets on
// its own I/O thread, requests framed there (Framing.h) and handed to the
// control (interpreter) thread, which executes them round-robin across
// clients through a CommandExecutor; replies go back to the I/O thread per
// client, in request order. The server knows nothing about rendering or the
// scene model: the executor (program::ProgramController in obc-renderer and,
// later, OBC Editor's On Air mode) gives the commands their meaning.
#pragma once

#include "Framing.h"

#include <QHostAddress>
#include <QList>
#include <QLoggingCategory>
#include <QObject>
#include <QPair>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>

class QThread;

namespace obc::server {

Q_DECLARE_LOGGING_CATEGORY(lcServer)

struct ServerConfig {
    QHostAddress listen = QHostAddress::AnyIPv4;   // communication.listen
    quint16 port = 6100;                             // communication.port (0: any free port, tests)
    int maxConnections = 255;                        // communication.maxConnections
    QList<QPair<QHostAddress, int>> allow;           // communication.allow (CIDRs); empty = everyone
    // gui.allow (SG§1, S6): loopback peers are always accepted, `allow` lists the
    // non-loopback peers, and an empty list means none (loopback only).
    bool loopbackOnlyByDefault = false;
    enum class Log { Off, Errors, All } log = Log::Errors; // communication.log
    QString kind = QStringLiteral("External");       // the connection kind of peer info (PO-06)
    // Unsolicited `0 <payload>` messages (broadcast()): sent to every client by
    // default on a GUI channel (6999-like); off on 6100 unless a client opts in
    // (PO§2.5, OD5; setClientBroadcasts()).
    bool broadcasts = false;
    // Limits (PO§2.1, §2.6 [I]).
    qsizetype maxRequest = RequestParser::DefaultMaxRequest;
    int maxQueuedCommands = 100000;
    qsizetype maxQueuedBytes = qsizetype(64) << 20;
    qsizetype maxReplyBytes = qsizetype(256) << 20;
    // Round-robin pass (PO§3.1): per client at most this many commands or microseconds.
    int passCommands = 64;
    int passMicros = 1000;
    // Commands over UDP / multicast on the same port number (O5§2): datagrams
    // of NUL-separated requests, executed in one client context per source
    // ip:port, never answered.
    enum class Udp { Off, Unicast, Multicast, Both } udp = Udp::Off;
    quint16 udpPort = 0;                             // communication.udpPort (0: the TCP port actually bound)
    QHostAddress multicastGroup{QStringLiteral("224.1.1.1")}; // communication.multicastAddress
    QString multicastInterface;                      // communication.multicastInterface (empty: all)
    int udpIdleSeconds = 60;                         // a source's context is dropped after this without traffic
    // MUX / preview ports (O5§5.2): `0 ERROR …` for failed `-1` commands
    // (communication.notificationsOnMuxPorts).
    bool notifySilentErrors = false;
    // Client ids shared by several servers driving one executor (6100 + MUX
    // ports, O5§5): ids stay unique across them. Null: the server's own counter.
    std::shared_ptr<std::atomic<quint64>> clientIds;
};

struct ClientInfo {
    quint64 id = 0;
    QHostAddress peer;
    quint16 peerPort = 0;
    quint16 serverPort = 0;
    QString name;            // "6100:<ip>:<port>" (PO§3.2); "udp:<ip>:<port>" for a UDP source (O5§2.2)
    qint64 connectedMs = 0;  // QDateTime::currentMSecsSinceEpoch() at accept
    QString kind;            // ServerConfig::kind of the server that accepted it
    bool udp = false;        // a UDP / multicast source: no connection, no replies (O5§2.2)
};

// One command's answer: the wire payload (an error already in the
// `ERROR <echo > : reason` form) and whether it is an error (logging). A
// binary channel (6998, SG§8) answers with `raw` bytes written verbatim
// instead of the text framing.
struct Answer {
    QString payload;
    bool error = false;
    QByteArray raw;
    bool isRaw = false;
    // A raw answer the client asked for even with id -1 (O5§4.3: RENDERER PREVIEW … ANSWER).
    bool forceSend = false;

    Answer() = default;
    Answer(QString p, bool e) : payload(std::move(p)), error(e) {}
};

// What the control thread runs for the server.
class CommandExecutor
{
public:
    virtual ~CommandExecutor() = default;
    struct Outcome {
        Answer answer;
        // Set for commands that answer later (hub I/O, waits): call it with the
        // continuation; the client's later commands wait (reply order), other
        // clients continue (PO§2.2).
        std::function<void(std::function<void(Answer)> done)> async;
    };
    virtual void clientConnected(const ClientInfo &) {}
    // The client's queued commands still run after this; their replies are dropped (PO§2.6).
    virtual void clientDisconnected(quint64 /*client*/) {}
    virtual Outcome execute(quint64 client, const QString &command) = 0;
    // The same with the request id as received (a binary channel frames its
    // reply with it, SG§8); the default ignores the id.
    virtual Outcome executeRequest(quint64 client, const QByteArray &id, const QString &command)
    {
        Q_UNUSED(id);
        return execute(client, command);
    }
    // After each round-robin pass (a publish point for the executor).
    virtual void passDone() {}
};

class CommandServer : public QObject
{
    Q_OBJECT
public:
    explicit CommandServer(QObject *parent = nullptr);
    ~CommandServer() override;

    // Control thread. Binds and starts the I/O thread; false with `error` when
    // the port cannot be bound. `executor` must outlive the server.
    bool start(const ServerConfig &config, CommandExecutor *executor, QString *error = nullptr);
    // Stops accepting, closes every connection, joins the I/O thread.
    void stop();
    bool isRunning() const;

    quint16 port() const;           // the bound port
    // Whether `peer` may connect under `config` (communication.allow / gui.allow rules).
    static bool peerAllowed(const ServerConfig &config, const QHostAddress &peer);
    const ServerConfig &config() const { return m_config; }
    QList<ClientInfo> clients() const; // connected clients, in connection order (control thread)
    int clientCount() const;
    int connectedCount() const; // any thread (the I/O thread's count)

    // Control thread: an id-0 message (`0 <payload>\0`) to every client whose
    // broadcasts are on, after the replies already queued (L§ order).
    void broadcast(const QString &payload);
    // Control thread: an id-0 message to one client (pushed state, SG§4),
    // whatever its broadcast flag.
    void sendTo(quint64 client, const QString &payload);
    void setClientBroadcasts(quint64 client, bool on);
    // Control thread: sends `last` (verbatim) after the queued replies, then
    // closes the connection (O5§5.2 mux.maxSessions).
    void closeClient(quint64 client, const QByteArray &last = {});
    // Control thread: UDP / multicast sources with a live context (O5§2.2).
    int udpSourceCount() const;
    quint16 udpPort() const; // bound UDP port (0: none)
    // Control thread: the command log level at run time (MAIN SHOW_COMMANDS, SC§4).
    void setLog(ServerConfig::Log log) { m_config.log = log; }

    // The console's hooks (specs/native/split/console.md SC§3, SC§6): called on
    // the control thread for every answered command (also silent ones and
    // errors), every broadcast and every client arriving / leaving. They must
    // be cheap when the console shows no commands (one atomic load there).
    struct CommandTrace {
        quint64 client = 0;
        QByteArray id;        // as received ("-1" for posted commands)
        bool silent = false;
        QString command;
        QString payload;      // the answer (an error in the ERROR <…> form)
        bool error = false;
        qint64 durationNs = 0;
    };
    using TraceHook = std::function<void(const CommandTrace &)>;
    using BroadcastHook = std::function<void(const QString &payload, int recipients)>;
    using ConnectionHook = std::function<void(const ClientInfo &info, bool connected)>;
    // A peer refused at accept (allow list, connection limit): called on the I/O thread.
    using RefusedHook = std::function<void(const QHostAddress &peer, quint16 peerPort, quint16 serverPort, const QString &reason)>;
    void setRefusedHook(RefusedHook hook);
    void setTraceHook(TraceHook hook) { m_trace = std::move(hook); }
    void setBroadcastHook(BroadcastHook hook) { m_broadcastHook = std::move(hook); }
    void setConnectionHook(ConnectionHook hook) { m_connectionHook = std::move(hook); }

    // Counters (any thread).
    struct Counters {
        quint64 commands = 0, replies = 0, errors = 0, refused = 0, tooLong = 0, disconnectedForOutput = 0;
        quint64 datagrams = 0, datagramsDropped = 0;
    };
    Counters counters() const;

private:
    struct Client;
    class Io;
    friend class Io;
    void schedulePass();
    void pass();
    void runClient(Client &c, qint64 deadlineNs, int maxCommands);
    void reply(Client &c, const QByteArray &id, bool silent, bool bare, const Answer &a, const QString &command, qint64 startNs);
    void clientAdded(std::shared_ptr<Client> c);
    void clientRemoved(quint64 id);
    void wakeIo();

    ServerConfig m_config;
    CommandExecutor *m_executor = nullptr;
    QThread *m_thread = nullptr;
    Io *m_io = nullptr;
    QList<std::shared_ptr<Client>> m_clients; // control thread
    TraceHook m_trace;
    BroadcastHook m_broadcastHook;
    ConnectionHook m_connectionHook;
    struct RefusedHookBox;
    std::shared_ptr<RefusedHookBox> m_refusedHook;
    bool m_passScheduled = false;             // control thread
    std::shared_ptr<struct ServerShared> m_shared;
};

} // namespace obc::server
