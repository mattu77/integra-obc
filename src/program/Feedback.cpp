#include "Feedback.h"

#include <QHostInfo>
#include <QPointer>
#include <QTimer>
#include <QUdpSocket>

#include <algorithm>
#include <chrono>
#include <future>

namespace obc::program {

Q_LOGGING_CATEGORY(lcFeedback, "obc.feedback")

using server::Answer;

namespace {

qint64 nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

constexpr quint32 kAllBit = 1u << Feedback::All;
constexpr quint32 kEveryTopic = (1u << Feedback::TopicCount) - 1;

quint32 effective(quint32 topics)
{
    return (topics & kAllBit) ? kEveryTopic : topics;
}

Answer ok(const QString &p = {})
{
    return Answer{p, false};
}

Answer error(const QString &echo, const QString &reason)
{
    return Answer{server::errorPayload(echo, reason), true};
}

Answer missing(const QString &echo, int need, qsizetype have)
{
    return error(echo, QStringLiteral("Missing %1 argument").arg(need - int(have)));
}

} // namespace

struct FeedbackStart {
    std::promise<std::pair<bool, QString>> bound;
};

const QStringList &Feedback::topicNames()
{
    static const QStringList names = QStringLiteral(
        "PLAYLIST RENDERER DIRECTOR LOADING REGISTER MEMORY TEXTURE INTERNAL FN MOUSE KEYBOARD SELECTED POST FILE CLIPSTATUS "
        "CLIPLOADED CLIPTC PERF GPI CLIPOUT FILECONVERT TC TELEMETRY SUPERCHANNEL EVENT_POOL ALL").split(u' ');
    return names;
}

int Feedback::topicOf(const QString &name)
{
    return int(topicNames().indexOf(name.toUpper()));
}

Feedback::Feedback()
{
    m_latencyUs.assign(1024, -1);
}

Feedback::~Feedback()
{
    stop();
}

bool Feedback::start(const Settings &settings, QString *error)
{
    stop();
    m_settings = settings;
    if (settings.port < 0)
        return false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = false;
    }
    auto started = std::make_shared<FeedbackStart>();
    std::future<std::pair<bool, QString>> f = started->bound.get_future();
    m_thread = std::thread([this, port = settings.port, started] { sender(port, started); });
    const auto r = f.get();
    if (!r.first) {
        qCWarning(lcFeedback).noquote() << "command feedback: cannot bind UDP port" << settings.port << ":" << r.second;
        if (error)
            *error = r.second;
        stop();
        return false;
    }
    m_open = true;
    qCInfo(lcFeedback).noquote() << "command feedback from UDP port" << m_port.load();
    return true;
}

void Feedback::stop()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_cond.notify_all();
    if (m_thread.joinable())
        m_thread.join();
    m_open = false;
    m_port = 0;
}

void Feedback::sender(int port, std::shared_ptr<FeedbackStart> started)
{
    QUdpSocket socket;
    if (!socket.bind(QHostAddress::AnyIPv4, quint16(port))) {
        started->bound.set_value({false, socket.errorString()});
        return;
    }
    m_port = socket.localPort();
    started->bound.set_value({true, {}});
    std::unique_lock<std::mutex> lock(m_mutex);
    for (;;) {
        m_cond.wait(lock, [this] { return m_stop || !m_queue.empty(); });
        if (m_stop)
            return;
        Item it = std::move(m_queue.front());
        m_queue.pop_front();
        const std::shared_ptr<const QList<Destination>> dests = m_destinations;
        lock.unlock();
        const quint32 bit = 1u << it.topic;
        int sent = 0, failed = 0;
        for (const Destination &d : *dests) {
            if (!(d.topics & bit))
                continue;
            if (socket.writeDatagram(it.data, d.address, d.port) == it.data.size())
                ++sent;
            else
                ++failed;
        }
        const qint64 latencyUs = (nowNs() - it.queuedNs) / 1000;
        lock.lock();
        m_sent += quint64(sent);
        m_errors += quint64(failed);
        m_latencyUs[m_latencyPos++ % m_latencyUs.size()] = latencyUs;
    }
}

void Feedback::send(Topic topic, const QByteArray &text)
{
    if (!m_open || !wants(topic))
        return;
    Item it{topic, text, nowNs()};
    it.data += '\0'; // O5§3.3: the text and one NUL
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_queue.size() >= 4096) {
            m_queue.pop_front();
            ++m_dropped;
        }
        m_queue.push_back(std::move(it));
        ++m_queued;
    }
    m_cond.notify_one();
}

Feedback::Counters Feedback::counters() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    Counters c;
    c.queued = m_queued;
    c.sent = m_sent;
    c.dropped = m_dropped;
    c.sendErrors = m_errors;
    c.clients = int(m_clients.size());
    return c;
}

double Feedback::sendLatencyP99Us() const
{
    std::vector<qint64> v;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (qint64 x : m_latencyUs)
            if (x >= 0)
                v.push_back(x);
    }
    if (v.empty())
        return 0;
    std::sort(v.begin(), v.end());
    return double(v[std::min(v.size() - 1, size_t(double(v.size()) * 0.99))]);
}

void Feedback::rebuild()
{
    // One destination per (address, port): a client in both lists, or
    // subscribed to a topic and to ALL, gets a message once (O5§3.3).
    auto out = std::make_shared<QList<Destination>>();
    quint32 wanted = 0;
    for (const Client &c : std::as_const(m_clients)) {
        if (!c.active || !c.topics)
            continue;
        const quint32 t = effective(c.topics);
        wanted |= t;
        auto it = std::find_if(out->begin(), out->end(), [&c](const Destination &d) { return d.address == c.address && d.port == c.port; });
        if (it == out->end())
            out->append({c.address, c.port, t});
        else
            it->topics |= t;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_destinations = std::move(out);
    }
    m_wanted = wanted;
}

Feedback::Client *Feedback::find(bool unicast, const QHostAddress &addr, quint16 port)
{
    for (Client &c : m_clients)
        if (c.unicast == unicast && c.address == addr && c.port == port)
            return &c;
    return nullptr;
}

Feedback::Client *Feedback::findByName(bool unicast, const QString &name, quint16 port)
{
    const QHostAddress a(name);
    for (Client &c : m_clients)
        if (c.unicast == unicast && c.port == port && (c.name == name || (!a.isNull() && c.address == a)))
            return &c;
    return nullptr;
}

QStringList Feedback::debugLines() const
{
    QStringList lines;
    lines << QStringLiteral("Clients List:");
    for (qsizetype i = 0; i < m_clients.size(); ++i) {
        const Client &c = m_clients[i];
        lines << QStringLiteral("ClientID=%1, IP=\"%2\", port=%3, active=%4%5")
                     .arg(i)
                     .arg(c.address.toString())
                     .arg(c.port)
                     .arg(c.active ? 1 : 0)
                     .arg(c.unicast ? QStringLiteral(" (unicast)") : QString());
    }
    lines << QStringLiteral("Commands List:");
    for (int t = 0; t < TopicCount; ++t) {
        int n = 0;
        for (const Client &c : m_clients)
            n += (c.topics & (1u << t)) ? 1 : 0;
        if (n)
            lines << QStringLiteral("command=\"%1\", nofClients=%2").arg(topicNames().value(t)).arg(n);
    }
    return lines;
}

server::CommandExecutor::Outcome Feedback::command(const QStringList &steps, const QString &verb, const QStringList &args, const QString &echo,
                                                   QObject *context)
{
    using Outcome = server::CommandExecutor::Outcome;
    const bool unicast = steps.value(0) == QLatin1String("FEEDBACKUNICAST");
    const QString root = steps.value(0);
    const QString sub = steps.value(1);
    if (steps.size() == 1) {
        if (verb == QLatin1String("DEBUG")) {
            for (const QString &l : debugLines())
                qCInfo(lcFeedback).noquote() << l;
            return {ok(), {}};
        }
        return {error(echo, QStringLiteral("invalid command ") + verb), {}};
    }
    if (steps.size() == 2 && sub == QLatin1String("CLIENT")) {
        const bool known = verb == QLatin1String("ADD") || verb == QLatin1String("REMOVE") || verb == QLatin1String("ACTIVE")
                        || (unicast && verb == QLatin1String("INTERVAL"));
        if (!known)
            return {error(echo, unicast ? QStringLiteral("Location %1*CLIENT supports only command ADD, REMOVE, ACTIVE or INTERVAL").arg(root)
                                        : QStringLiteral("Location %1*CLIENT supports only command ADD, REMOVE or ACTIVE").arg(root)),
                    {}};
        if (verb != QLatin1String("ADD"))
            return {clientCommand(unicast, verb, args, {}, echo), {}};
        if (args.size() < 2)
            return {missing(echo, 2, args.size()), {}};
        if (!m_open)
            return {ok(QStringLiteral("UDP port not open")), {}};
        const QString name = args.value(0);
        const QHostAddress direct(name);
        if (!direct.isNull())
            return {clientCommand(unicast, verb, args, direct, echo), {}};
        // A host name: resolved asynchronously (≤ 2 s); the client's later commands wait (PO§2.2).
        Outcome o;
        QPointer<QObject> ctx = context;
        o.async = [this, ctx, unicast, verb, args, echo, name](std::function<void(Answer)> done) {
            auto finished = std::make_shared<bool>(false);
            QHostInfo::lookupHost(name, ctx.data(), [this, unicast, verb, args, echo, done, finished](const QHostInfo &info) {
                if (*finished)
                    return;
                *finished = true;
                QHostAddress addr;
                for (const QHostAddress &a : info.addresses())
                    if (a.protocol() == QAbstractSocket::IPv4Protocol) {
                        addr = a;
                        break;
                    }
                if (addr.isNull())
                    return done(ok(QStringLiteral("Failed to resolve host name")));
                done(clientCommand(unicast, verb, args, addr, echo));
            });
            QTimer::singleShot(2000, ctx.data(), [done, finished] {
                if (*finished)
                    return;
                *finished = true;
                done(ok(QStringLiteral("Failed to resolve host name")));
            });
        };
        return o;
    }
    if (steps.size() == 2 && sub == QLatin1String("COMMAND")) {
        if (verb != QLatin1String("ADD") && verb != QLatin1String("REMOVE") && verb != QLatin1String("GET"))
            return {error(echo, QStringLiteral("Location %1*COMMAND supports only command ADD, REMOVE or GET").arg(root)), {}};
        return {commandCommand(unicast, verb, args, echo), {}};
    }
    if (unicast && steps.size() == 2 && sub == QLatin1String("MODE")) {
        if (verb != QLatin1String("SET"))
            return {error(echo, QStringLiteral("invalid command ") + verb), {}};
        if (args.isEmpty())
            return {missing(echo, 1, 0), {}};
        bool okN = false;
        const int mode = args.value(0).toInt(&okN);
        if (!okN)
            return {ok(QStringLiteral("Mode: %1 not set").arg(args.value(0))), {}};
        m_mode = mode; // stored, no effect (O5-Q5)
        return {ok(QStringLiteral("Mode set")), {}};
    }
    return {error(echo, QStringLiteral(" at location <%1>").arg(sub)), {}};
}

Answer Feedback::clientCommand(bool unicast, const QString &verb, const QStringList &args, const QHostAddress &addr, const QString &echo)
{
    const QString name = args.value(0);
    bool okPort = false;
    const int port = args.value(1).toInt(&okPort);
    if (verb == QLatin1String("ADD")) {
        if (!okPort || port <= 0 || port > 65535)
            return error(echo, QStringLiteral("invalid argument ") + args.value(1));
        if (find(unicast, addr, quint16(port)))
            return ok(QStringLiteral("Client already registered"));
        if (m_clients.size() >= m_settings.maxClients)
            return ok(QStringLiteral("Max numbers of clients reached"));
        Client c;
        c.name = name;
        c.address = addr;
        c.port = quint16(port);
        c.unicast = unicast;
        m_clients.append(c); // a new client is active (O5§3.2 [I])
        rebuild();
        return ok(QStringLiteral("Client added"));
    }
    if (verb == QLatin1String("REMOVE")) {
        if (args.size() < 2)
            return missing(echo, 2, args.size());
        Client *c = findByName(unicast, name, quint16(port));
        if (!c)
            return ok(QStringLiteral("Client not registered"));
        m_clients.removeAt(c - m_clients.data());
        rebuild();
        return ok(QStringLiteral("Client removed"));
    }
    if (verb == QLatin1String("ACTIVE")) {
        if (args.size() < 3)
            return missing(echo, 3, args.size());
        Client *c = findByName(unicast, name, quint16(port));
        if (!c)
            return ok(QStringLiteral("Client  %1 Not found in client list").arg(name));
        const QString a = args.value(2).toUpper();
        c->active = !(a == QLatin1String("0") || a == QLatin1String("FALSE") || a == QLatin1String("OFF"));
        rebuild();
        return ok(QStringLiteral("Active set"));
    }
    // FEEDBACKUNICAST*CLIENT INTERVAL <name> <port> <interval>: stored (O5-Q5).
    if (args.size() < 3)
        return missing(echo, 3, args.size());
    Client *c = findByName(unicast, name, quint16(port));
    if (!c)
        return ok(QStringLiteral("Client %1 Not found in client list").arg(name));
    c->interval = args.value(2).toInt();
    return ok(QStringLiteral("Interval set"));
}

Answer Feedback::commandCommand(bool unicast, const QString &verb, const QStringList &args, const QString &echo)
{
    if (verb == QLatin1String("GET"))
        return ok(topicNames().join(u' '));
    if (args.size() < 3)
        return missing(echo, 3, args.size());
    // FEEDBACK: <name> <port> <command> [args]; FEEDBACKUNICAST: <name> <command> <port> (O5§3.2 [V]).
    const QString name = args.value(0);
    const QString portText = unicast ? args.value(2) : args.value(1);
    const QString topicText = unicast ? args.value(1) : args.value(2);
    bool okPort = false;
    const int port = portText.toInt(&okPort);
    Client *c = okPort ? findByName(unicast, name, quint16(port)) : nullptr;
    const int topic = topicOf(topicText);
    if (verb == QLatin1String("ADD")) {
        if (!c || topic < 0)
            return ok(QStringLiteral("Failed to add command %1 for Client  %2 %3").arg(topicText, name, portText));
        c->topics |= 1u << topic;
        if (!unicast && args.size() > 3)
            c->args.insert(topic, args.mid(3)); // kept, ignored (O5-Q4)
        rebuild();
        return ok(QStringLiteral("Command added"));
    }
    if (!c || topic < 0 || !(c->topics & (1u << topic)))
        return ok(QStringLiteral("Fail to remove command %1 for Client %2 %3").arg(topicText, name, portText));
    c->topics &= ~(1u << topic);
    c->args.remove(topic);
    rebuild();
    return ok(QStringLiteral("Command removed"));
}

} // namespace obc::program
