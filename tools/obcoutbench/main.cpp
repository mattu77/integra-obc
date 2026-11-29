// obcoutbench: the 6100 traffic of the video output benchmark phases
// (specs/output/testing.md OX§5.3, §5.5) against a running obc-renderer, and
// the command latencies it sees.
//
//   obcoutbench --port <n> [--host 127.0.0.1] [--seconds 60] [--phase P3|P4]
//               [--take <scene>] [--text <location>] [--scenes <a>,<b>] [--json <file>]
//
// P3 (controller traffic): an operator client (UTF8 text SET at 10 Hz on
// --text, VIZ_COMMUNICATION map SETs at 50 Hz, every 10 s a CUE + take of
// --take on FRONT_LAYER, START, CONTINUE after 3 s, clear after 6 s, GET_INFO
// every 2 s), a client flooding 1000 GETs/s, and a latency probe (MAIN VERSION
// every 10 ms). P4 (layer storm): every 2 s each layer switches between the
// two --scenes (cued first). At the end MAIN*ONAIR*STATISTICS is printed.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QStringList>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define poll WSAPoll
#define MSG_NOSIGNAL 0
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

class Client
{
public:
    bool connectTo(const QByteArray &host, quint16 port)
    {
#ifdef _WIN32
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
        addrinfo hints{}, *res = nullptr;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host.constData(), QByteArray::number(port).constData(), &hints, &res) != 0 || !res)
            return false;
        m_fd = ::socket(res->ai_family, SOCK_STREAM, 0);
        const bool ok = m_fd >= 0 && ::connect(m_fd, res->ai_addr, res->ai_addrlen) == 0;
        freeaddrinfo(res);
        int one = 1;
        if (ok)
            ::setsockopt(m_fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&one), sizeof one);
        return ok;
    }
    ~Client()
    {
        if (m_fd >= 0)
#ifdef _WIN32
            ::closesocket(m_fd);
#else
            ::close(m_fd);
#endif
    }
    bool send(const QByteArray &b)
    {
        qsizetype off = 0;
        while (off < b.size()) {
            const ssize_t n = ::send(m_fd, b.constData() + off, size_t(b.size() - off), MSG_NOSIGNAL);
            if (n <= 0)
                return false;
            off += n;
        }
        return true;
    }
    QByteArray reply(int timeoutMs = 10000)
    {
        while (!m_buf.contains('\0')) {
            pollfd p{m_fd, POLLIN, 0};
            if (::poll(&p, 1, timeoutMs) <= 0)
                return QByteArrayLiteral("<timeout>");
            char b[65536];
            const ssize_t n = ::recv(m_fd, b, sizeof b, 0);
            if (n <= 0)
                return QByteArrayLiteral("<closed>");
            m_buf.append(b, n);
        }
        const qsizetype z = m_buf.indexOf('\0');
        QByteArray r = m_buf.left(z);
        m_buf.remove(0, z + 1);
        return r;
    }
    // Sends and waits; returns the payload and the latency (ns).
    QByteArray command(const QByteArray &cmd, qint64 *ns = nullptr)
    {
        const QByteArray id = QByteArray::number(++m_id);
        const auto t0 = Clock::now();
        send(id + ' ' + cmd + '\0');
        QByteArray r = reply();
        if (ns)
            *ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count();
        return r.startsWith(id + ' ') ? r.mid(id.size() + 1) : r;
    }

private:
    int m_fd = -1;
    QByteArray m_buf;
    int m_id = 0;
};

struct Lat {
    std::mutex m;
    QList<qint64> ns;
    int errors = 0;
    void add(qint64 v, const QByteArray &reply)
    {
        std::lock_guard<std::mutex> l(m);
        ns << v;
        if (reply.startsWith("ERROR") || reply == "<timeout>" || reply == "<closed>")
            ++errors;
    }
    QJsonObject summary(const char *name)
    {
        std::lock_guard<std::mutex> l(m);
        QList<qint64> v = ns;
        std::sort(v.begin(), v.end());
        auto at = [&](double p) { return v.isEmpty() ? 0.0 : v[std::min<qsizetype>(v.size() - 1, qsizetype(p * v.size()))] / 1e6; };
        std::printf("%-10s n %6lld  p50 %7.3f  p99 %7.3f  max %8.3f ms  errors %d\n", name, static_cast<long long>(v.size()), at(0.5), at(0.99),
                    v.isEmpty() ? 0.0 : v.last() / 1e6, errors);
        return QJsonObject{{QStringLiteral("count"), v.size()}, {QStringLiteral("p50"), at(0.5)}, {QStringLiteral("p99"), at(0.99)},
                           {QStringLiteral("max"), v.isEmpty() ? 0.0 : v.last() / 1e6}, {QStringLiteral("errors"), errors}};
    }
};

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QByteArray host = "127.0.0.1";
    quint16 port = 6100;
    int seconds = 60;
    QString phase = QStringLiteral("P3"), json;
    QByteArray take, text, scenes;
    const QStringList a = app.arguments();
    for (int i = 1; i < a.size(); ++i) {
        auto next = [&] { return i + 1 < a.size() ? a[++i] : QString(); };
        if (a[i] == QLatin1String("--port"))
            port = quint16(next().toUInt());
        else if (a[i] == QLatin1String("--host"))
            host = next().toUtf8();
        else if (a[i] == QLatin1String("--seconds"))
            seconds = next().toInt();
        else if (a[i] == QLatin1String("--phase"))
            phase = next();
        else if (a[i] == QLatin1String("--take"))
            take = next().toUtf8();
        else if (a[i] == QLatin1String("--text"))
            text = next().toUtf8();
        else if (a[i] == QLatin1String("--scenes"))
            scenes = next().toUtf8();
        else if (a[i] == QLatin1String("--json"))
            json = next();
        else {
            std::fprintf(stderr, "usage: obcoutbench --port <n> [--host h] [--seconds s] [--phase P3|P4] [--take scene] [--text location] "
                                 "[--scenes a,b] [--json file]\n");
            return 2;
        }
    }
    std::atomic<bool> stop{false};
    Lat probe, operatorLat, flood;
    std::vector<std::thread> threads;
    // The latency probe (all phases).
    threads.emplace_back([&] {
        Client c;
        if (!c.connectTo(host, port))
            return;
        while (!stop) {
            const auto t0 = Clock::now();
            qint64 ns = 0;
            const QByteArray r = c.command("MAIN VERSION", &ns);
            probe.add(ns, r);
            std::this_thread::sleep_until(t0 + std::chrono::milliseconds(10));
        }
    });
    if (phase == QLatin1String("P3")) {
        threads.emplace_back([&] {
            Client c;
            if (!c.connectTo(host, port))
                return;
            const auto start = Clock::now();
            qint64 n = 0;
            while (!stop) {
                const auto tick = start + std::chrono::milliseconds(20 * n);
                std::this_thread::sleep_until(tick);
                const qint64 ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
                qint64 ns = 0;
                QByteArray r = c.command("VIZ_COMMUNICATION*MAP SET_STRING_ELEMENT obc_out_bench " + QByteArray::number(n), &ns);
                operatorLat.add(ns, r);
                if (!text.isEmpty() && n % 5 == 0) {
                    r = c.command(text + " SET value " + QByteArray::number(n), &ns);
                    operatorLat.add(ns, r);
                }
                if (n % 100 == 0) {
                    r = c.command("MAIN*ONAIR GET_INFO", &ns);
                    operatorLat.add(ns, r);
                }
                if (!take.isEmpty()) {
                    const qint64 cycle = ms % 10000;
                    static int state = -1;
                    const int want = cycle < 3000 ? 0 : cycle < 6000 ? 1 : 2;
                    if (want != state) {
                        state = want;
                        if (want == 0) {
                            for (const QByteArray &cmd : {take + " CUE", "RENDERER*FRONT_LAYER SET_OBJECT " + take, QByteArray("FRONT_SCENE*STAGE START")}) {
                                r = c.command(cmd, &ns);
                                operatorLat.add(ns, r);
                            }
                        } else if (want == 1) {
                            r = c.command("FRONT_SCENE*STAGE CONTINUE", &ns);
                            operatorLat.add(ns, r);
                        } else {
                            r = c.command("RENDERER*FRONT_LAYER SET_OBJECT", &ns);
                            operatorLat.add(ns, r);
                        }
                    }
                }
                ++n;
            }
            c.command("VIZ_COMMUNICATION*MAP DELETE_ELEMENT obc_out_bench");
        });
        threads.emplace_back([&] {
            Client c;
            if (!c.connectTo(host, port))
                return;
            const auto start = Clock::now();
            qint64 n = 0;
            while (!stop) {
                std::this_thread::sleep_until(start + std::chrono::microseconds(1000 * n));
                qint64 ns = 0;
                const QByteArray r = c.command("GLOBAL*MAP GET_ELEMENT obc_out_nokey", &ns);
                flood.add(ns, r);
                ++n;
            }
        });
    } else if (phase == QLatin1String("P4")) {
        const QList<QByteArray> two = scenes.split(',');
        threads.emplace_back([&, two] {
            Client c;
            if (!c.connectTo(host, port) || two.size() != 2)
                return;
            for (const QByteArray &s : two)
                c.command(s + " CUE");
            int n = 0;
            while (!stop) {
                for (const char *layer : {"BACK_LAYER", "MAIN_LAYER", "FRONT_LAYER"}) {
                    qint64 ns = 0;
                    const QByteArray r = c.command(QByteArray("RENDERER*") + layer + " SET_OBJECT " + two[(n + (layer[0] == 'M')) % 2], &ns);
                    operatorLat.add(ns, r);
                }
                ++n;
                std::this_thread::sleep_for(std::chrono::seconds(2));
            }
        });
    }
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    stop = true;
    for (auto &t : threads)
        t.join();
    QJsonObject out{{QStringLiteral("phase"), phase}, {QStringLiteral("seconds"), seconds}};
    out.insert(QStringLiteral("probe"), probe.summary("probe"));
    out.insert(QStringLiteral("operator"), operatorLat.summary("operator"));
    out.insert(QStringLiteral("flood"), flood.summary("flood"));
    Client c;
    if (c.connectTo(host, port)) {
        const QByteArray stats = c.command("MAIN*ONAIR*STATISTICS GET");
        std::printf("%s", stats.constData());
        out.insert(QStringLiteral("statistics"), QString::fromUtf8(stats));
    }
    if (!json.isEmpty()) {
        QFile f(json);
        if (f.open(QIODevice::WriteOnly))
            f.write(QJsonDocument(out).toJson());
    }
    return 0;
}
