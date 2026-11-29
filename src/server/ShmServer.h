// The shared-memory input ports (specs/output/protocol-6100.md PO§7, o5.md
// O5§1): TCP, UDP and multicast listeners on their own I/O thread that turn
// `key|value` style messages into map writes. The socket thread only parses
// and queues (partial values are reassembled and acknowledged there); the
// writes are applied by the executor (program::ProgramController) on the
// interpreter thread at the next logic tick, through the script host, so the
// callbacks fire as for command writes (O5§1.3). Qt Core + Network only.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QLoggingCategory>
#include <QMutex>
#include <QObject>
#include <QPair>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class QThread;

namespace obc::server {

Q_DECLARE_LOGGING_CATEGORY(lcShm)

// One map write taken from the wire (PO§7.1).
struct ShmMessage {
    enum class Op { Set, Create, Delete };
    enum class Map { VizCommunication, System, Scene };
    Op op = Op::Set;
    Map map = Map::VizCommunication;
    qint64 scene = 0;  // Map::Scene: the scene handle of `SMM#<id>_…`
    QByteArray key;
    QByteArray value;  // decoded ($HH → bytes)
    qint64 receivedNs = 0; // steady clock at the socket (latency, A20)
};

// The wire rules as pure functions (unit-testable without sockets).
namespace shm {

// `$HH` (either case) → the byte; other bytes, and a `$` not followed by two
// hex digits, are kept as they are (O5§1.1).
QByteArray unescape(const QByteArray &text);
// VizControlLib's escaping: every byte outside [A-Za-z0-9.+-] as `$HH` (SYNCHRONIZE_*).
QByteArray escape(const QByteArray &bytes);

struct Parsed {
    enum class Kind { Message, Partial, Malformed, Empty };
    Kind kind = Kind::Empty;
    ShmMessage message;   // Message
    QByteArray key;       // Partial
    int index = 0, count = 0;
    QByteArray chunk;     // Partial: still escaped (unescaped after reassembly)
    QString why;          // Malformed
};
// One message without its NUL.
Parsed parse(const QByteArray &message);

// Splits a datagram into messages: NUL-separated, the last may lack its NUL.
QList<QByteArray> splitDatagram(const QByteArray &datagram);

// A TCP stream: messages end at a NUL; split / concatenated segments are fine.
class StreamSplitter
{
public:
    static constexpr qsizetype MaxMessage = 64 << 20;
    void feed(const char *data, qsizetype size, QList<QByteArray> &out);
    qsizetype pending() const { return m_buffer.size(); }

private:
    QByteArray m_buffer;
    bool m_discarding = false;
};

// Partial-value sets (`SharedMemoryMap_SetPartialValue|key|i|count|chunk`):
// stored when all chunks are present (any order, duplicates overwrite);
// an incomplete set older than `maxAgeNs` is dropped.
class PartialAssembler
{
public:
    // Adds a chunk; true with `complete` filled when the set is complete.
    bool add(const Parsed &p, qint64 nowNs, ShmMessage *complete);
    // Drops sets older than maxAgeNs; returns their keys.
    QList<QByteArray> expire(qint64 nowNs, qint64 maxAgeNs = 2'000'000'000);
    void clear() { m_sets.clear(); }
    int pendingSets() const { return int(m_sets.size()); }

private:
    struct Set {
        int count = 0;
        QHash<int, QByteArray> chunks;
        qint64 firstNs = 0;
    };
    QHash<QByteArray, Set> m_sets;
};

} // namespace shm

struct ShmConfig {
    QHostAddress listen = QHostAddress::AnyIPv4;
    int tcpPort = -1;        // shm.tcpPort (-1: off, 0: any free port)
    int udpPort = -1;        // shm.udpPort
    int multicastPort = -1;  // shm.multicastPort
    QHostAddress multicastAddress{QStringLiteral("224.2.2.2")};
    QString multicastInterface; // empty: every interface that can multicast
    int maxConnections = 1;  // shm.maxConnections (smm_thread_count)
    QList<QPair<QHostAddress, int>> allow; // communication.allow
    enum class Log { Off, On, Verbose } log = Log::Off;
};

class ShmServer : public QObject
{
    Q_OBJECT
public:
    enum class Listener { Tcp, Udp, Multicast };

    explicit ShmServer(QObject *parent = nullptr);
    ~ShmServer() override;

    // Opens the configured listeners on the I/O thread. A listener that cannot
    // be opened is logged and left closed; `errors` lists them.
    void start(const ShmConfig &config, QStringList *errors = nullptr);
    void stop();
    // VIZ_COMMUNICATION RESTART_SMM_SERVICE (O5§1.2): closes the listener (its
    // connections, its pending partial sets) and opens it again. False when
    // it is not configured.
    bool restart(Listener which);

    const ShmConfig &config() const { return m_config; }
    // The bound port (0: closed).
    quint16 port(Listener which) const;
    int tcpConnections() const;

    // Any thread: the messages received since the last call, in arrival order.
    std::vector<ShmMessage> take();
    bool hasPending() const { return m_pending.load(std::memory_order_acquire); }

    struct Counters {
        quint64 messages = 0, malformed = 0, partialChunks = 0, partialDropped = 0, acks = 0, refused = 0;
    };
    Counters counters() const;

private:
    class Io;
    void push(std::vector<ShmMessage> &&msgs);

    ShmConfig m_config;
    QThread *m_thread = nullptr;
    Io *m_io = nullptr;
    mutable QMutex m_mutex;
    std::vector<ShmMessage> m_queue;
    std::atomic<bool> m_pending{false};
    struct Shared;
    std::shared_ptr<Shared> m_shared;
};

} // namespace obc::server
