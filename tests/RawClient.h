// A raw TCP client for the 6100 tests (specs/output/testing.md OX§2): plain
// POSIX sockets, so it can run on its own std::thread while the test's main
// thread keeps the server's control-thread event loop going.
#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QList>

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define poll WSAPoll
#define MSG_NOSIGNAL 0
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

class RawClient
{
public:
    RawClient() = default;
    RawClient(const RawClient &) = delete;
    RawClient &operator=(const RawClient &) = delete;
    ~RawClient() { close(); }

    bool connectTo(quint16 port)
    {
        close();
#ifdef _WIN32
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
        m_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (m_fd < 0)
            return false;
        int one = 1;
        ::setsockopt(m_fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&one), sizeof one);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(m_fd, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) {
            close();
            return false;
        }
        return true;
    }
    bool isOpen() const { return m_fd >= 0; }
    void close()
    {
        if (m_fd >= 0)
#ifdef _WIN32
            ::closesocket(m_fd);
#else
            ::close(m_fd);
#endif
        m_fd = -1;
        m_buffer.clear();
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
    // Everything received within `ms` (the connection may close earlier).
    QByteArray readFor(int ms)
    {
        QByteArray out = m_buffer;
        m_buffer.clear();
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            pollfd p{m_fd, POLLIN, 0};
            if (::poll(&p, 1, int(std::max<qint64>(1, ms - t.elapsed()))) <= 0)
                continue;
            char buf[65536];
            const ssize_t n = ::recv(m_fd, buf, sizeof buf, 0);
            if (n <= 0)
                break;
            out.append(buf, n);
        }
        return out;
    }
    // The next reply (bytes up to its NUL, without it); empty on timeout.
    QByteArray reply(int timeoutMs = 5000, bool *ok = nullptr)
    {
        QElapsedTimer t;
        t.start();
        while (!m_buffer.contains('\0') && t.elapsed() < timeoutMs) {
            pollfd p{m_fd, POLLIN, 0};
            if (::poll(&p, 1, int(std::max<qint64>(1, timeoutMs - t.elapsed()))) <= 0)
                continue;
            char buf[65536];
            const ssize_t n = ::recv(m_fd, buf, sizeof buf, 0);
            if (n <= 0)
                break;
            m_buffer.append(buf, n);
        }
        const qsizetype z = m_buffer.indexOf('\0');
        if (ok)
            *ok = z >= 0;
        if (z < 0)
            return {};
        QByteArray r = m_buffer.left(z);
        m_buffer.remove(0, z + 1);
        return r;
    }
    // Sends `<id> <command>\0` and returns the payload of the reply (after "<id> ").
    QByteArray command(const QByteArray &cmd, int timeoutMs = 10000)
    {
        const QByteArray id = QByteArray::number(++m_id);
        if (!send(id + ' ' + cmd + '\0'))
            return QByteArrayLiteral("<send failed>");
        bool ok = false;
        QByteArray r = reply(timeoutMs, &ok);
        while (ok && m_skipBroadcasts && r.startsWith("0 "))
            r = reply(timeoutMs, &ok);
        if (!ok)
            return QByteArrayLiteral("<timeout>");
        return r.startsWith(id + ' ') ? r.mid(id.size() + 1) : QByteArrayLiteral("<bad id> ") + r;
    }
    bool peerClosed(int waitMs)
    {
        pollfd p{m_fd, POLLIN, 0};
        if (::poll(&p, 1, waitMs) <= 0)
            return false;
        char c;
        return ::recv(m_fd, &c, 1, MSG_PEEK) == 0;
    }
    int fd() const { return m_fd; }
    // command(): skip id-0 broadcasts that arrive before the reply.
    void setSkipBroadcasts(bool on) { m_skipBroadcasts = on; }

private:
    int m_fd = -1;
    QByteArray m_buffer;
    int m_id = 0;
    bool m_skipBroadcasts = false;
};

// Runs `f` on a thread while the calling (control) thread processes events.
inline void runWhileProcessingEvents(const std::function<void()> &f)
{
    std::atomic<bool> done{false};
    std::thread t([&] {
        f();
        done = true;
    });
    while (!done)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    t.join();
}
