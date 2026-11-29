#include "ShmServer.h"

#include <QDateTime>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QPointer>
#include <QStringDecoder>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>

#include <chrono>
#include <cstring>
#include <optional>

namespace obc::server {

Q_LOGGING_CATEGORY(lcShm, "obc.shm")

namespace {

qint64 nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

int hexDigit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

// The stored text: the decoded bytes as UTF-8; bytes that are not valid
// UTF-8 are taken as Latin-1 (PO§2.1 rule, O5§1.1).
QByteArray asUtf8(const QByteArray &bytes)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8(bytes);
    if (!utf8.hasError())
        return bytes;
    return QString::fromLatin1(bytes).toUtf8();
}

QString shortText(const QByteArray &b)
{
    QString t = QString::fromUtf8(b.left(120));
    return b.size() > 120 ? t + QStringLiteral("…") : t;
}

bool allowedPeer(const QList<QPair<QHostAddress, int>> &allow, QHostAddress a)
{
    if (allow.isEmpty())
        return true;
    bool v4 = false;
    const quint32 ip4 = a.toIPv4Address(&v4);
    if (v4)
        a = QHostAddress(ip4);
    for (const auto &net : allow)
        if (a.isInSubnet(net))
            return true;
    return false;
}

} // namespace

// --- wire ---------------------------------------------------------------------------------------

namespace shm {

QByteArray unescape(const QByteArray &text)
{
    if (!text.contains('$'))
        return text;
    QByteArray out;
    out.reserve(text.size());
    const qsizetype n = text.size();
    for (qsizetype i = 0; i < n; ++i) {
        const char c = text[i];
        if (c == '$' && i + 2 < n) {
            const int hi = hexDigit(text[i + 1]), lo = hexDigit(text[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out += char(hi * 16 + lo);
                i += 2;
                continue;
            }
        }
        out += c;
    }
    return out;
}

QByteArray escape(const QByteArray &bytes)
{
    static const char hex[] = "0123456789ABCDEF";
    QByteArray out;
    out.reserve(bytes.size());
    for (char ch : bytes) {
        const uchar c = uchar(ch);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '+' || c == '-') {
            out += char(c);
        } else {
            out += '$';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

Parsed parse(const QByteArray &msg)
{
    Parsed p;
    if (msg.isEmpty())
        return p;
    auto malformed = [&p](const QString &why) {
        p.kind = Parsed::Kind::Malformed;
        p.why = why;
        return p;
    };
    const qsizetype bar = msg.indexOf('|');
    if (bar < 0)
        return malformed(QStringLiteral("no '|'"));
    const QByteArray head = msg.left(bar);
    const QByteArray rest = msg.mid(bar + 1);
    // The verb forms (PO§7.1): SharedMemoryMap_…, SMM#<id>_…, SMMSystem_…
    ShmMessage m;
    QByteArray verb;
    if (head.startsWith("SharedMemoryMap_")) {
        verb = head.mid(16);
    } else if (head.startsWith("SMMSystem_")) {
        m.map = ShmMessage::Map::System;
        verb = head.mid(10);
    } else if (head.startsWith("SMM#")) {
        const qsizetype us = head.indexOf('_');
        bool ok = false;
        m.scene = us > 4 ? head.mid(4, us - 4).toLongLong(&ok) : 0;
        if (!ok)
            return malformed(QStringLiteral("bad scene id in ") + QString::fromUtf8(head));
        m.map = ShmMessage::Map::Scene;
        verb = head.mid(us + 1);
    } else {
        // `<key>|<value>` (SendToSMM).
        if (head.isEmpty())
            return malformed(QStringLiteral("empty key"));
        m.key = head;
        m.value = asUtf8(unescape(rest));
        p.kind = Parsed::Kind::Message;
        p.message = std::move(m);
        return p;
    }
    auto field = [&rest](int i, bool toEnd) -> std::optional<QByteArray> {
        qsizetype pos = 0;
        for (int k = 0; k < i; ++k) {
            const qsizetype b = rest.indexOf('|', pos);
            if (b < 0)
                return std::nullopt;
            pos = b + 1;
        }
        if (toEnd)
            return rest.mid(pos);
        const qsizetype b = rest.indexOf('|', pos);
        return b < 0 ? rest.mid(pos) : rest.mid(pos, b - pos);
    };
    const std::optional<QByteArray> key = field(0, false);
    if (!key || key->isEmpty())
        return malformed(QStringLiteral("empty key"));
    m.key = *key;
    if (verb == "SetValue" || verb == "SetValueDistribute") {
        const std::optional<QByteArray> v = field(1, true);
        if (!v)
            return malformed(QStringLiteral("no value"));
        m.value = asUtf8(unescape(*v));
        m.op = ShmMessage::Op::Set;
    } else if (verb == "CreateElement") {
        m.op = ShmMessage::Op::Create;
    } else if (verb == "DeleteElement") {
        m.op = ShmMessage::Op::Delete;
    } else if (verb == "SetPartialValue") {
        bool okI = false, okN = false;
        const std::optional<QByteArray> i = field(1, false), n = field(2, false), chunk = field(3, true);
        if (!i || !n || !chunk)
            return malformed(QStringLiteral("partial value without index, count or chunk"));
        p.index = i->toInt(&okI);
        p.count = n->toInt(&okN);
        if (!okI || !okN || p.count <= 0 || p.index < 0 || p.index >= p.count)
            return malformed(QStringLiteral("bad partial index %1 / count %2").arg(QString::fromUtf8(*i), QString::fromUtf8(*n)));
        p.kind = Parsed::Kind::Partial;
        p.key = m.key;
        p.chunk = *chunk;
        p.message = std::move(m); // the map target
        return p;
    } else {
        return malformed(QStringLiteral("unknown verb ") + QString::fromUtf8(head));
    }
    p.kind = Parsed::Kind::Message;
    p.message = std::move(m);
    return p;
}

QList<QByteArray> splitDatagram(const QByteArray &d)
{
    QList<QByteArray> out;
    qsizetype pos = 0;
    while (pos < d.size()) {
        qsizetype z = d.indexOf('\0', pos);
        if (z < 0)
            z = d.size();
        if (z > pos)
            out << d.mid(pos, z - pos);
        pos = z + 1;
    }
    return out;
}

void StreamSplitter::feed(const char *data, qsizetype size, QList<QByteArray> &out)
{
    qsizetype pos = 0;
    while (pos < size) {
        const void *nul = std::memchr(data + pos, 0, size_t(size - pos));
        const qsizetype stop = nul ? static_cast<const char *>(nul) - data : size;
        if (!m_discarding) {
            m_buffer.append(data + pos, stop - pos);
            if (m_buffer.size() > MaxMessage) {
                qCWarning(lcShm) << "TCP message over" << MaxMessage << "bytes discarded";
                m_buffer.clear();
                m_buffer.squeeze();
                m_discarding = true;
            }
        }
        if (!nul)
            return;
        if (!m_discarding && !m_buffer.isEmpty())
            out << m_buffer;
        m_buffer.clear();
        m_discarding = false;
        pos = stop + 1;
    }
}

bool PartialAssembler::add(const Parsed &p, qint64 now, ShmMessage *complete)
{
    // Keyed by target map and key: two senders of the same key share a set (as the sample's protocol allows).
    QByteArray id = p.key;
    id += '\1';
    id += QByteArray::number(int(p.message.map));
    id += ':';
    id += QByteArray::number(p.message.scene);
    Set &s = m_sets[id];
    if (s.count != p.count) {
        // A new set (or a sender restarted with another count).
        s = Set{};
        s.count = p.count;
        s.firstNs = now;
    }
    s.chunks.insert(p.index, p.chunk);
    if (s.chunks.size() < s.count)
        return false;
    QByteArray escaped;
    for (int i = 0; i < s.count; ++i)
        escaped += s.chunks.value(i);
    *complete = p.message;
    complete->op = ShmMessage::Op::Set;
    complete->key = p.key;
    complete->value = asUtf8(unescape(escaped)); // after reassembly: an escape may span chunks
    m_sets.remove(id);
    return true;
}

QList<QByteArray> PartialAssembler::expire(qint64 now, qint64 maxAgeNs)
{
    QList<QByteArray> gone;
    for (auto it = m_sets.begin(); it != m_sets.end();) {
        if (now - it->firstNs > maxAgeNs) {
            gone << it.key().left(it.key().indexOf('\1'));
            it = m_sets.erase(it);
        } else {
            ++it;
        }
    }
    return gone;
}

} // namespace shm

// --- the I/O thread ---------------------------------------------------------------------------

struct ShmServer::Shared {
    std::atomic<quint64> messages{0}, malformed{0}, partialChunks{0}, partialDropped{0}, acks{0}, refused{0};
    std::atomic<quint16> tcpPort{0}, udpPort{0}, multicastPort{0};
    std::atomic<int> tcpConnections{0};
};

class ShmServer::Io : public QObject
{
public:
    Io(ShmServer *owner, const ShmConfig &config, std::shared_ptr<Shared> shared)
        : m_owner(owner), m_config(config), m_shared(std::move(shared))
    {
        auto *t = new QTimer(this);
        t->setInterval(500);
        connect(t, &QTimer::timeout, this, [this] { expire(); });
        t->start();
    }

    QString open(Listener which)
    {
        close(which);
        switch (which) {
        case Listener::Tcp: {
            if (m_config.tcpPort < 0)
                return {};
            m_tcp = new QTcpServer(this);
            if (!m_tcp->listen(m_config.listen, quint16(m_config.tcpPort))) {
                const QString e = QStringLiteral("SHM TCP: cannot listen on %1:%2: %3").arg(m_config.listen.toString()).arg(m_config.tcpPort).arg(m_tcp->errorString());
                delete m_tcp;
                m_tcp = nullptr;
                return e;
            }
            m_shared->tcpPort = m_tcp->serverPort();
            connect(m_tcp, &QTcpServer::pendingConnectionAvailable, this, [this] { accept(); });
            qCInfo(lcShm).noquote() << "SHM TCP on" << m_config.listen.toString() << m_tcp->serverPort();
            return {};
        }
        case Listener::Udp: {
            if (m_config.udpPort < 0)
                return {};
            m_udp = new QUdpSocket(this);
            if (!m_udp->bind(m_config.listen, quint16(m_config.udpPort))) {
                const QString e = QStringLiteral("SHM UDP: cannot bind %1:%2: %3").arg(m_config.listen.toString()).arg(m_config.udpPort).arg(m_udp->errorString());
                delete m_udp;
                m_udp = nullptr;
                return e;
            }
            m_udp->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 4 << 20);
            m_shared->udpPort = m_udp->localPort();
            QUdpSocket *u = m_udp;
            connect(u, &QUdpSocket::readyRead, this, [this, u] { readDatagrams(u, m_partialUdp); });
            qCInfo(lcShm).noquote() << "SHM UDP on" << m_config.listen.toString() << m_udp->localPort();
            return {};
        }
        case Listener::Multicast: {
            if (m_config.multicastPort < 0)
                return {};
            m_multicast = new QUdpSocket(this);
            if (!m_multicast->bind(QHostAddress::AnyIPv4, quint16(m_config.multicastPort),
                                   QAbstractSocket::ShareAddress | QAbstractSocket::ReuseAddressHint)
                || !join(m_multicast)) {
                const QString e = QStringLiteral("SHM multicast: cannot bind / join %1:%2: %3")
                                      .arg(m_config.multicastAddress.toString())
                                      .arg(m_config.multicastPort)
                                      .arg(m_multicast->errorString());
                delete m_multicast;
                m_multicast = nullptr;
                return e;
            }
            m_multicast->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 4 << 20);
            m_shared->multicastPort = m_multicast->localPort();
            QUdpSocket *u = m_multicast;
            connect(u, &QUdpSocket::readyRead, this, [this, u] { readDatagrams(u, m_partialMulticast); });
            qCInfo(lcShm).noquote() << "SHM multicast on" << m_config.multicastAddress.toString() << m_multicast->localPort();
            return {};
        }
        }
        return {};
    }

    void close(Listener which)
    {
        switch (which) {
        case Listener::Tcp:
            if (m_tcp) {
                m_tcp->close();
                delete m_tcp;
                m_tcp = nullptr;
            }
            for (auto it = m_sockets.begin(); it != m_sockets.end(); ++it) {
                it.key()->disconnect(this);
                it.key()->abort();
                it.key()->deleteLater();
            }
            m_sockets.clear();
            m_shared->tcpConnections = 0;
            m_shared->tcpPort = 0;
            break;
        case Listener::Udp:
            delete m_udp;
            m_udp = nullptr;
            m_partialUdp.clear();
            m_shared->udpPort = 0;
            break;
        case Listener::Multicast:
            delete m_multicast;
            m_multicast = nullptr;
            m_partialMulticast.clear();
            m_shared->multicastPort = 0;
            break;
        }
    }

private:
    bool join(QUdpSocket *u)
    {
        const QHostAddress &group = m_config.multicastAddress;
        if (!m_config.multicastInterface.isEmpty()) {
            QNetworkInterface ni = QNetworkInterface::interfaceFromName(m_config.multicastInterface);
            if (!ni.isValid())
                for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
                    for (const QNetworkAddressEntry &e : i.addressEntries())
                        if (e.ip() == QHostAddress(m_config.multicastInterface))
                            ni = i;
            return ni.isValid() && u->joinMulticastGroup(group, ni);
        }
        bool any = false;
        for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
            if ((i.flags() & QNetworkInterface::IsUp) && (i.flags() & QNetworkInterface::CanMulticast))
                any = u->joinMulticastGroup(group, i) || any;
        return any || u->joinMulticastGroup(group);
    }

    void accept()
    {
        while (QTcpSocket *s = m_tcp->nextPendingConnection()) {
            if (!allowedPeer(m_config.allow, s->peerAddress())) {
                ++m_shared->refused;
                qCWarning(lcShm).noquote() << "SHM TCP: refused" << s->peerAddress().toString() << "(communication.allow)";
                s->abort();
                s->deleteLater();
                continue;
            }
            if (m_sockets.size() >= m_config.maxConnections) {
                // O5§1.1: accepted and closed at once, logged.
                ++m_shared->refused;
                qCWarning(lcShm).noquote() << "SHM TCP: refused" << s->peerAddress().toString() << ": shm.maxConnections" << m_config.maxConnections << "reached";
                s->abort();
                s->deleteLater();
                continue;
            }
            s->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
            s->setSocketOption(QAbstractSocket::LowDelayOption, 1);
            m_sockets.insert(s, shm::StreamSplitter{});
            m_shared->tcpConnections = int(m_sockets.size());
            if (m_config.log != ShmConfig::Log::Off)
                qCInfo(lcShm).noquote() << "SHM TCP: connection from" << s->peerAddress().toString() << s->peerPort();
            connect(s, &QTcpSocket::readyRead, this, [this, s] { read(s); });
            connect(s, &QTcpSocket::disconnected, this, [this, s] {
                m_sockets.remove(s);
                m_shared->tcpConnections = int(m_sockets.size());
                s->deleteLater();
            });
            if (s->bytesAvailable())
                read(s);
        }
    }

    void read(QTcpSocket *s)
    {
        auto it = m_sockets.find(s);
        if (it == m_sockets.end())
            return;
        QList<QByteArray> msgs;
        while (s->bytesAvailable() > 0) {
            char buf[65536];
            const qint64 n = s->read(buf, sizeof buf);
            if (n <= 0)
                break;
            it->feed(buf, n, msgs);
        }
        std::vector<ShmMessage> out;
        const qint64 t = nowNs();
        for (const QByteArray &m : std::as_const(msgs)) {
            shm::Parsed p = shm::parse(m);
            if (p.kind == shm::Parsed::Kind::Partial) {
                // UDP only (PO§7.1): on TCP a partial value is malformed.
                p.kind = shm::Parsed::Kind::Malformed;
                p.why = QStringLiteral("partial values are UDP only");
            }
            take(p, m, t, out);
        }
        if (!out.empty())
            m_owner->push(std::move(out));
    }

    void readDatagrams(QUdpSocket *u, shm::PartialAssembler &partial)
    {
        std::vector<ShmMessage> out;
        while (u->hasPendingDatagrams()) {
            const QNetworkDatagram d = u->receiveDatagram(65536);
            if (!d.isValid())
                break;
            if (!allowedPeer(m_config.allow, d.senderAddress())) {
                ++m_shared->refused;
                continue;
            }
            const qint64 t = nowNs();
            for (const QByteArray &m : shm::splitDatagram(d.data())) {
                const shm::Parsed p = shm::parse(m);
                if (p.kind != shm::Parsed::Kind::Partial) {
                    take(p, m, t, out);
                    continue;
                }
                ++m_shared->partialChunks;
                ShmMessage complete;
                const bool done = partial.add(p, t, &complete);
                // O5§1.1: one byte 0x01 back to the source for every well-formed chunk (unicast, also for multicast).
                static const QByteArray ack(1, '\x01');
                u->writeDatagram(ack, d.senderAddress(), quint16(d.senderPort()));
                ++m_shared->acks;
                if (m_config.log == ShmConfig::Log::Verbose)
                    qCInfo(lcShm).noquote() << "SHM partial" << QString::fromUtf8(p.key) << p.index << "/" << p.count;
                if (done) {
                    complete.receivedNs = t;
                    ++m_shared->messages;
                    out.push_back(std::move(complete));
                }
            }
        }
        if (!out.empty())
            m_owner->push(std::move(out));
    }

    void take(const shm::Parsed &p, const QByteArray &raw, qint64 t, std::vector<ShmMessage> &out)
    {
        switch (p.kind) {
        case shm::Parsed::Kind::Message: {
            ShmMessage m = p.message;
            m.receivedNs = t;
            ++m_shared->messages;
            if (m_config.log == ShmConfig::Log::Verbose)
                qCInfo(lcShm).noquote() << "SHM" << shortText(raw);
            out.push_back(std::move(m));
            break;
        }
        case shm::Parsed::Kind::Malformed:
            ++m_shared->malformed;
            qCWarning(lcShm).noquote() << "SHM message skipped:" << p.why << ":" << shortText(raw);
            break;
        default:
            break;
        }
    }

    void expire()
    {
        const qint64 t = nowNs();
        for (shm::PartialAssembler *a : {&m_partialUdp, &m_partialMulticast})
            for (const QByteArray &key : a->expire(t)) {
                ++m_shared->partialDropped;
                qCWarning(lcShm).noquote() << "SHM partial value" << QString::fromUtf8(key) << "incomplete after 2 s: dropped";
            }
    }

    ShmServer *m_owner;
    ShmConfig m_config;
    std::shared_ptr<Shared> m_shared;
    QTcpServer *m_tcp = nullptr;
    QHash<QTcpSocket *, shm::StreamSplitter> m_sockets;
    QUdpSocket *m_udp = nullptr, *m_multicast = nullptr;
    shm::PartialAssembler m_partialUdp, m_partialMulticast;
};

ShmServer::ShmServer(QObject *parent) : QObject(parent), m_shared(std::make_shared<Shared>()) {}

ShmServer::~ShmServer()
{
    stop();
}

void ShmServer::start(const ShmConfig &config, QStringList *errors)
{
    stop();
    m_config = config;
    m_shared = std::make_shared<Shared>();
    m_thread = new QThread;
    m_thread->setObjectName(QStringLiteral("obc-shm-io"));
    m_io = new Io(this, m_config, m_shared);
    m_io->moveToThread(m_thread);
    m_thread->start();
    for (Listener l : {Listener::Tcp, Listener::Udp, Listener::Multicast}) {
        QString e;
        QMetaObject::invokeMethod(m_io, [this, l, &e] { e = m_io->open(l); }, Qt::BlockingQueuedConnection);
        if (!e.isEmpty()) {
            qCWarning(lcShm).noquote() << e;
            if (errors)
                *errors << e;
        }
    }
}

void ShmServer::stop()
{
    if (!m_thread)
        return;
    Io *io = m_io;
    QMetaObject::invokeMethod(io, [io] {
        for (Listener l : {Listener::Tcp, Listener::Udp, Listener::Multicast})
            io->close(l);
        delete io;
    }, Qt::BlockingQueuedConnection);
    m_io = nullptr;
    m_thread->quit();
    m_thread->wait();
    delete m_thread;
    m_thread = nullptr;
}

bool ShmServer::restart(Listener which)
{
    const int port = which == Listener::Tcp ? m_config.tcpPort : which == Listener::Udp ? m_config.udpPort : m_config.multicastPort;
    if (!m_io || port < 0)
        return false;
    QString e;
    QMetaObject::invokeMethod(m_io, [this, which, &e] { e = m_io->open(which); }, Qt::BlockingQueuedConnection);
    if (!e.isEmpty())
        qCWarning(lcShm).noquote() << e;
    return true;
}

quint16 ShmServer::port(Listener which) const
{
    switch (which) {
    case Listener::Tcp:
        return m_shared->tcpPort.load();
    case Listener::Udp:
        return m_shared->udpPort.load();
    case Listener::Multicast:
        return m_shared->multicastPort.load();
    }
    return 0;
}

int ShmServer::tcpConnections() const
{
    return m_shared->tcpConnections.load();
}

void ShmServer::push(std::vector<ShmMessage> &&msgs)
{
    QMutexLocker lock(&m_mutex);
    if (m_queue.empty())
        m_queue = std::move(msgs);
    else
        m_queue.insert(m_queue.end(), std::make_move_iterator(msgs.begin()), std::make_move_iterator(msgs.end()));
    m_pending.store(true, std::memory_order_release);
}

std::vector<ShmMessage> ShmServer::take()
{
    std::vector<ShmMessage> out;
    if (!m_pending.load(std::memory_order_acquire))
        return out;
    QMutexLocker lock(&m_mutex);
    out.swap(m_queue);
    m_pending.store(false, std::memory_order_release);
    return out;
}

ShmServer::Counters ShmServer::counters() const
{
    Counters c;
    c.messages = m_shared->messages;
    c.malformed = m_shared->malformed;
    c.partialChunks = m_shared->partialChunks;
    c.partialDropped = m_shared->partialDropped;
    c.acks = m_shared->acks;
    c.refused = m_shared->refused;
    return c;
}

} // namespace obc::server
