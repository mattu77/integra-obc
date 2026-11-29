// Command feedback (specs/output/o5.md O5§3): UDP destinations registered
// with `FEEDBACK*CLIENT …` / `FEEDBACKUNICAST*CLIENT …`, subscribed to topics
// with `…*COMMAND ADD`; events of a topic become one text datagram (the
// text + one NUL) to every active subscribed client, sent from one socket
// bound to `feedback.port` (default 7476) on a sender thread. The render and
// interpreter threads only enqueue (a short critical section, never a socket
// call); the queue holds 4096 messages, overflow drops the oldest.
// The client list is global to the process (all ports and sessions).
#pragma once

#include "server/CommandServer.h"

#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QLoggingCategory>
#include <QHash>
#include <QString>
#include <QStringList>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace obc::program {

Q_DECLARE_LOGGING_CATEGORY(lcFeedback)

class Feedback
{
public:
    // The topics in the engine's order (FEEDBACK*COMMAND GET [V]); ALL = every topic.
    enum Topic {
        Playlist, Renderer, Director, Loading, Register, Memory, Texture, Internal, Fn, Mouse, Keyboard, Selected, Post, File,
        ClipStatus, ClipLoaded, ClipTc, Perf, Gpi, ClipOut, FileConvert, Tc, Telemetry, SuperChannel, EventPool, All, TopicCount
    };
    static const QStringList &topicNames();
    static int topicOf(const QString &name); // -1 unknown

    struct Settings {
        int port = 7476;        // feedback.port (0: any free port, tests; -1: closed)
        int maxClients = 64;    // feedback.maxClients
        QString version = QStringLiteral("VERSION_2.8_EXT"); // feedback.version
    };

    Feedback();
    ~Feedback();
    Feedback(const Feedback &) = delete;
    Feedback &operator=(const Feedback &) = delete;

    // Opens the socket and starts the sender thread; false (logged) when the
    // port cannot be bound: CLIENT ADD then answers `UDP port not open`.
    bool start(const Settings &settings, QString *error = nullptr);
    void stop();
    bool isOpen() const { return m_open.load(); }
    quint16 port() const { return m_port.load(); }
    const Settings &settings() const { return m_settings; }

    // Control thread: `FEEDBACK…` / `FEEDBACKUNICAST…` (O5§3.2). `steps` are
    // the location's steps, `echo` the command for error replies. Name
    // resolution of a host name answers later (≤ 2 s).
    // `context` (a control-thread QObject) receives the resolver's answer.
    server::CommandExecutor::Outcome command(const QStringList &steps, const QString &verb, const QStringList &args, const QString &echo,
                                             QObject *context);
    // FEEDBACK DEBUG (O5§3.2): the client and subscription lists as log lines.
    QStringList debugLines() const;

    // Any thread: is anybody (active) subscribed to `topic`? (one atomic load)
    bool wants(Topic topic) const { return (m_wanted.load(std::memory_order_relaxed) & (1u << topic)) != 0; }
    // Any thread: one message of `topic` (the text without its NUL).
    void send(Topic topic, const QByteArray &text);

    struct Counters {
        quint64 queued = 0, sent = 0, dropped = 0, sendErrors = 0;
        int clients = 0;
    };
    Counters counters() const;
    // The send latency of the last messages (enqueue → sendto), µs p99 (O5-G3).
    double sendLatencyP99Us() const;

private:
    struct Client {
        QString name;
        QHostAddress address;
        quint16 port = 0;
        bool active = true;
        bool unicast = false; // the FEEDBACKUNICAST list
        quint32 topics = 0;   // bit per Topic (All = every topic)
        int interval = 0;     // FEEDBACKUNICAST*CLIENT INTERVAL (stored, O5-Q5)
        QHash<int, QStringList> args; // COMMAND ADD … <args> (kept, ignored: O5-Q4)
    };
    struct Item {
        Topic topic;
        QByteArray data; // with the NUL
        qint64 queuedNs = 0;
    };
    struct Destination {
        QHostAddress address;
        quint16 port;
        quint32 topics;
    };

    server::Answer clientCommand(bool unicast, const QString &verb, const QStringList &args, const QHostAddress &addr, const QString &echo);
    server::Answer commandCommand(bool unicast, const QString &verb, const QStringList &args, const QString &echo);
    Client *find(bool unicast, const QHostAddress &addr, quint16 port);
    Client *findByName(bool unicast, const QString &name, quint16 port);
    void rebuild(); // control thread, under no lock: publishes the destinations
    void sender(int port, std::shared_ptr<struct FeedbackStart> started);

    Settings m_settings;
    QList<Client> m_clients; // control thread
    int m_mode = 0;          // FEEDBACKUNICAST*MODE (stored)
    std::atomic<quint32> m_wanted{0};
    std::atomic<bool> m_open{false};
    std::atomic<quint16> m_port{0};

    mutable std::mutex m_mutex; // the queue and the destinations
    std::condition_variable m_cond;
    std::deque<Item> m_queue;
    std::shared_ptr<const QList<Destination>> m_destinations = std::make_shared<QList<Destination>>();
    bool m_stop = false;
    std::thread m_thread;
    quint64 m_queued = 0, m_sent = 0, m_dropped = 0, m_errors = 0;
    std::vector<qint64> m_latencyUs; // ring of the last 1024
    size_t m_latencyPos = 0;
};

} // namespace obc::program
