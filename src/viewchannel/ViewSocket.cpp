#include "ViewSocket.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QPointer>
#include <QSocketNotifier>

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#ifdef __linux__
#include <linux/sockios.h>
#endif
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#ifdef __APPLE__
#include <sys/ucred.h>
#endif
#include <unistd.h>

#include "platform/PosixCompat.h"

Q_LOGGING_CATEGORY(lcViewSocket, "obc.viewchannel")

namespace obc::viewchannel {

namespace {

constexpr int MaxFdsPerRead = 64;

void setNonBlocking(int fd)
{
    const int fl = ::fcntl(fd, F_GETFL);
    ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
}

bool fillAddress(const QString &path, sockaddr_un *addr, QString *error)
{
    const QByteArray p = QFile::encodeName(path);
    if (p.size() >= int(sizeof(addr->sun_path))) {
        if (error)
            *error = QStringLiteral("socket path too long: %1").arg(path);
        return false;
    }
    std::memset(addr, 0, sizeof(*addr));
    addr->sun_family = AF_UNIX;
    std::memcpy(addr->sun_path, p.constData(), size_t(p.size()));
    return true;
}

} // namespace

ViewSocket::ViewSocket(int fd, QObject *parent) : QObject(parent), m_fd(fd)
{
    static const int registered = qRegisterMetaType<obc::viewchannel::Message>();
    Q_UNUSED(registered);
    setNonBlocking(m_fd);
    m_read = new QSocketNotifier(qintptr(m_fd), QSocketNotifier::Read, this);
    connect(m_read, &QSocketNotifier::activated, this, &ViewSocket::onReadable);
    m_write = new QSocketNotifier(qintptr(m_fd), QSocketNotifier::Write, this);
    m_write->setEnabled(false);
    connect(m_write, &QSocketNotifier::activated, this, &ViewSocket::onWritable);
}

ViewSocket::~ViewSocket()
{
    {
        QMutexLocker lock(&m_mutex);
        for (Out &o : m_out)
            for (int f : std::as_const(o.fds))
                ::close(f);
        m_out.clear();
    }
    for (int f : std::as_const(m_inFds))
        ::close(f);
    m_inFds.clear();
    if (m_fd >= 0)
        ::close(m_fd);
}

ViewSocket *ViewSocket::connectTo(const QString &path, QString *error, QObject *parent)
{
    sockaddr_un addr;
    if (!fillAddress(path, &addr, error))
        return nullptr;
    const int fd = obc::posix::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (error)
            *error = QString::fromLocal8Bit(std::strerror(errno));
        return nullptr;
    }
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        if (error)
            *error = QStringLiteral("%1: %2").arg(path, QString::fromLocal8Bit(std::strerror(errno)));
        ::close(fd);
        return nullptr;
    }
    // Room for a few frames of messages without ever blocking (SV§3.5).
    const int buf = 1 << 20;
    ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &buf, sizeof(buf));
    return new ViewSocket(fd, parent);
}

int ViewSocket::listenAt(const QString &path, QString *error)
{
    const QString dir = QFileInfo(path).absolutePath();
    QDir().mkpath(dir);
    ::chmod(QFile::encodeName(dir).constData(), 0700);
    sockaddr_un addr;
    if (!fillAddress(path, &addr, error))
        return -1;
    const int fd = obc::posix::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (error)
            *error = QString::fromLocal8Bit(std::strerror(errno));
        return -1;
    }
    // A live listener keeps its socket (another renderer); a stale one of a crashed run is replaced.
    if (QFileInfo::exists(path)) {
        const int probe = obc::posix::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        const bool live = probe >= 0 && ::connect(probe, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0;
        if (probe >= 0)
            ::close(probe);
        if (live) {
            ::close(fd);
            if (error)
                *error = QStringLiteral("%1 is in use by another process").arg(path);
            return -1;
        }
        ::unlink(addr.sun_path);
    }
    const mode_t old = ::umask(0177);
    const int rc = ::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
    ::umask(old);
    if (rc != 0 || ::listen(fd, 16) != 0) {
        if (error)
            *error = QStringLiteral("%1: %2").arg(path, QString::fromLocal8Bit(std::strerror(errno)));
        ::close(fd);
        return -1;
    }
    ::chmod(addr.sun_path, 0600);
    setNonBlocking(fd);
    return fd;
}

void ViewSocket::tuneTcp(int fd)
{
    const int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    ::setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
    // SL§5.3: a vanished remote peer is noticed within ~10 s.
    const int idle = 5, interval = 1, count = 5;
#ifdef TCP_KEEPIDLE
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
#else
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &idle, sizeof idle); // macOS
#endif
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof interval);
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof count);
    // Room for a few encoded frames, small enough that congestion shows in the queue (SV§9).
    const int buf = 1 << 20;
    ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &buf, sizeof buf);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &buf, sizeof buf);
}

ViewSocket *ViewSocket::connectTcp(const QString &host, quint16 port, int timeoutMs, QString *error, QObject *parent)
{
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *res = nullptr;
    const QByteArray h = host.toUtf8();
    const QByteArray p = QByteArray::number(port);
    if (const int rc = ::getaddrinfo(h.constData(), p.constData(), &hints, &res); rc != 0 || !res) {
        if (error)
            *error = QStringLiteral("%1: %2").arg(host, QString::fromLocal8Bit(::gai_strerror(rc)));
        return nullptr;
    }
    QString why;
    int fd = -1;
    for (addrinfo *a = res; a; a = a->ai_next) {
        fd = obc::posix::socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK, a->ai_protocol);
        if (fd < 0)
            continue;
        int rc = ::connect(fd, a->ai_addr, a->ai_addrlen);
        if (rc != 0 && errno == EINPROGRESS) {
            pollfd pfd{fd, POLLOUT, 0};
            rc = ::poll(&pfd, 1, timeoutMs);
            int err = 0;
            socklen_t len = sizeof err;
            if (rc == 1 && ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0)
                rc = 0;
            else {
                errno = rc == 0 ? ETIMEDOUT : (err ? err : errno);
                rc = -1;
            }
        }
        if (rc == 0)
            break;
        why = QString::fromLocal8Bit(std::strerror(errno));
        ::close(fd);
        fd = -1;
    }
    ::freeaddrinfo(res);
    if (fd < 0) {
        if (error)
            *error = QStringLiteral("%1:%2: %3").arg(host).arg(port).arg(why.isEmpty() ? QStringLiteral("cannot connect") : why);
        return nullptr;
    }
    tuneTcp(fd);
    return new ViewSocket(fd, parent);
}

int ViewSocket::listenTcp(const QString &address, quint16 port, QString *error)
{
    sockaddr_storage ss{};
    socklen_t len = 0;
    const QByteArray a = address.toLatin1();
    auto *v4 = reinterpret_cast<sockaddr_in *>(&ss);
    auto *v6 = reinterpret_cast<sockaddr_in6 *>(&ss);
    if (::inet_pton(AF_INET, a.constData(), &v4->sin_addr) == 1) {
        v4->sin_family = AF_INET;
        v4->sin_port = htons(port);
        len = sizeof(sockaddr_in);
    } else if (::inet_pton(AF_INET6, a.constData(), &v6->sin6_addr) == 1) {
        v6->sin6_family = AF_INET6;
        v6->sin6_port = htons(port);
        len = sizeof(sockaddr_in6);
    } else {
        if (error)
            *error = QStringLiteral("not an address: %1").arg(address);
        return -1;
    }
    const int fd = obc::posix::socket(ss.ss_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        if (error)
            *error = QString::fromLocal8Bit(std::strerror(errno));
        return -1;
    }
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (::bind(fd, reinterpret_cast<sockaddr *>(&ss), len) != 0 || ::listen(fd, 16) != 0) {
        if (error)
            *error = QStringLiteral("%1:%2: %3").arg(address).arg(port).arg(QString::fromLocal8Bit(std::strerror(errno)));
        ::close(fd);
        return -1;
    }
    return fd;
}

quint16 ViewSocket::localPort(int fd)
{
    sockaddr_storage ss{};
    socklen_t len = sizeof ss;
    if (::getsockname(fd, reinterpret_cast<sockaddr *>(&ss), &len) != 0)
        return 0;
    if (ss.ss_family == AF_INET)
        return ntohs(reinterpret_cast<sockaddr_in *>(&ss)->sin_port);
    if (ss.ss_family == AF_INET6)
        return ntohs(reinterpret_cast<sockaddr_in6 *>(&ss)->sin6_port);
    return 0;
}

bool ViewSocket::isTcp() const
{
    sockaddr_storage ss{};
    socklen_t len = sizeof ss;
    return ::getsockname(m_fd, reinterpret_cast<sockaddr *>(&ss), &len) == 0 && (ss.ss_family == AF_INET || ss.ss_family == AF_INET6);
}

QString ViewSocket::peerAddress() const
{
    sockaddr_storage ss{};
    socklen_t len = sizeof ss;
    if (::getpeername(m_fd, reinterpret_cast<sockaddr *>(&ss), &len) != 0)
        return {};
    char buf[INET6_ADDRSTRLEN] = {};
    if (ss.ss_family == AF_INET) {
        ::inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in *>(&ss)->sin_addr, buf, sizeof buf);
        return QString::fromLatin1(buf);
    }
    if (ss.ss_family == AF_INET6) {
        const in6_addr &a6 = reinterpret_cast<sockaddr_in6 *>(&ss)->sin6_addr;
        if (IN6_IS_ADDR_V4MAPPED(&a6)) {
            ::inet_ntop(AF_INET, a6.s6_addr + 12, buf, sizeof buf);
            return QString::fromLatin1(buf);
        }
        ::inet_ntop(AF_INET6, &a6, buf, sizeof buf);
        return QString::fromLatin1(buf);
    }
    return {};
}

bool ViewSocket::isOpen() const
{
    QMutexLocker lock(&m_mutex);
    return !m_closed;
}

quint64 ViewSocket::bytesQueued() const
{
    QMutexLocker lock(&m_mutex);
    quint64 n = 0;
    for (const Out &o : m_out)
        n += quint64(o.bytes.size() - o.offset);
    return n;
}

quint64 ViewSocket::kernelQueued() const
{
    int n = 0;
#ifdef SIOCOUTQ
    if (::ioctl(m_fd, SIOCOUTQ, &n) != 0 || n < 0)
        return 0;
#elif defined(SO_NWRITE)
    socklen_t len = sizeof(n);
    if (::getsockopt(m_fd, SOL_SOCKET, SO_NWRITE, &n, &len) != 0 || n < 0)
        return 0;
#endif
    return quint64(n);
}

bool ViewSocket::peerCredentials(qint64 *pid, quint32 *uid) const
{
#ifdef SO_PEERCRED
    ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(m_fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0)
        return false;
    if (pid)
        *pid = cred.pid;
    if (uid)
        *uid = cred.uid;
    return true;
#elif defined(LOCAL_PEERCRED)
    xucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(m_fd, SOL_LOCAL, LOCAL_PEERCRED, &cred, &len) != 0 || cred.cr_version != XUCRED_VERSION)
        return false;
    pid_t peer = 0;
    socklen_t plen = sizeof(peer);
    if (pid) {
        if (::getsockopt(m_fd, SOL_LOCAL, LOCAL_PEERPID, &peer, &plen) != 0)
            return false;
        *pid = peer;
    }
    if (uid)
        *uid = cred.cr_uid;
    return true;
#else
    Q_UNUSED(pid);
    Q_UNUSED(uid);
    return false;
#endif
}

bool ViewSocket::send(Type type, quint32 surface, const QByteArray &payload, const QList<int> &fds)
{
    QByteArray bytes = encodeHeader(type, quint16(fds.size()), quint32(payload.size()), surface);
    bytes.append(payload);
    QMutexLocker lock(&m_mutex);
    if (m_closed)
        return false;
    qsizetype offset = 0;
    if (m_out.isEmpty()) {
        // Try at once; descriptors ride on the first byte.
        msghdr msg{};
        iovec iov{const_cast<char *>(bytes.constData()), size_t(bytes.size())};
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        QByteArray control;
        if (!fds.isEmpty()) {
            control.resize(qsizetype(CMSG_SPACE(sizeof(int) * size_t(fds.size()))));
            control.fill(0);
            msg.msg_control = control.data();
            msg.msg_controllen = size_t(control.size());
            cmsghdr *c = CMSG_FIRSTHDR(&msg);
            c->cmsg_level = SOL_SOCKET;
            c->cmsg_type = SCM_RIGHTS;
            c->cmsg_len = CMSG_LEN(sizeof(int) * size_t(fds.size()));
            std::memcpy(CMSG_DATA(c), fds.constData(), sizeof(int) * size_t(fds.size()));
        }
        const ssize_t n = ::sendmsg(m_fd, &msg, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            const QString why = QString::fromLocal8Bit(std::strerror(errno));
            lock.unlock();
            QMetaObject::invokeMethod(this, [this, why] { close(why); }, Qt::QueuedConnection);
            return false;
        }
        if (n == bytes.size())
            return true;
        if (n > 0) {
            offset = n;
            Out o;
            o.bytes = bytes;
            o.offset = offset;
            m_out.append(o); // the descriptors went with the first byte
        }
    }
    if (offset == 0) {
        Out o;
        o.bytes = bytes;
        for (int f : fds)
            o.fds << ::fcntl(f, F_DUPFD_CLOEXEC, 3);
        m_out.append(o);
    }
    if (!m_writeArmed) {
        m_writeArmed = true;
        QMetaObject::invokeMethod(this, [this] {
            if (m_write)
                m_write->setEnabled(true);
        }, Qt::QueuedConnection);
    }
    return true;
}

void ViewSocket::flushLocked()
{
    while (!m_out.isEmpty()) {
        Out &o = m_out.first();
        msghdr msg{};
        iovec iov{o.bytes.data() + o.offset, size_t(o.bytes.size() - o.offset)};
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        QByteArray control;
        if (!o.fds.isEmpty()) {
            control.resize(qsizetype(CMSG_SPACE(sizeof(int) * size_t(o.fds.size()))));
            control.fill(0);
            msg.msg_control = control.data();
            msg.msg_controllen = size_t(control.size());
            cmsghdr *c = CMSG_FIRSTHDR(&msg);
            c->cmsg_level = SOL_SOCKET;
            c->cmsg_type = SCM_RIGHTS;
            c->cmsg_len = CMSG_LEN(sizeof(int) * size_t(o.fds.size()));
            std::memcpy(CMSG_DATA(c), o.fds.constData(), sizeof(int) * size_t(o.fds.size()));
        }
        const ssize_t n = ::sendmsg(m_fd, &msg, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
                return;
            m_closed = true;
            return;
        }
        for (int f : std::as_const(o.fds))
            ::close(f);
        o.fds.clear();
        o.offset += n;
        if (o.offset >= o.bytes.size())
            m_out.removeFirst();
    }
}

void ViewSocket::onWritable()
{
    bool closedNow = false;
    {
        QMutexLocker lock(&m_mutex);
        const bool wasClosed = m_closed;
        flushLocked();
        closedNow = !wasClosed && m_closed;
        if (m_out.isEmpty() || m_closed) {
            m_writeArmed = false;
            m_write->setEnabled(false);
        }
    }
    if (closedNow)
        close(QStringLiteral("write failed"));
}

void ViewSocket::onReadable()
{
    char buf[65536];
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int) * MaxFdsPerRead)];
    while (true) {
        msghdr msg{};
        iovec iov{buf, sizeof(buf)};
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        msg.msg_control = control;
        msg.msg_controllen = sizeof(control);
        const ssize_t n = ::recvmsg(m_fd, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            if (errno == EINTR)
                continue;
            close(QString::fromLocal8Bit(std::strerror(errno)));
            return;
        }
        for (cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c))
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
                const int count = int((c->cmsg_len - CMSG_LEN(0)) / sizeof(int));
                const int *fds = reinterpret_cast<const int *>(CMSG_DATA(c));
                for (int i = 0; i < count; ++i) {
#ifndef __linux__
                    ::fcntl(fds[i], F_SETFD, FD_CLOEXEC); // no MSG_CMSG_CLOEXEC
#endif
                    m_inFds << fds[i];
                }
            }
        if (msg.msg_flags & MSG_CTRUNC) {
            close(QStringLiteral("too many descriptors in one read"));
            return;
        }
        if (n == 0) {
            parse();
            close(QStringLiteral("peer closed"));
            return;
        }
        m_in.append(buf, n);
        if (n < ssize_t(sizeof(buf)))
            break;
    }
    parse();
}

void ViewSocket::parse()
{
    QPointer<ViewSocket> self(this);
    while (self && m_in.size() >= HeaderSize) {
        const Header h = decodeHeader(m_in.constData());
        if (h.magic != Magic || h.length > MaxPayload) {
            qCWarning(lcViewSocket) << "malformed view channel message: bad header";
            close(QStringLiteral("malformed message"));
            return;
        }
        if (m_in.size() < HeaderSize + qsizetype(h.length))
            return;
        if (m_inFds.size() < h.fdCount) {
            qCWarning(lcViewSocket) << "malformed view channel message: missing descriptors";
            close(QStringLiteral("malformed message (descriptors)"));
            return;
        }
        Message m;
        m.type = Type(h.type);
        m.surface = h.surface;
        m.payload = m_in.mid(HeaderSize, h.length);
        m.fds = m_inFds.mid(0, h.fdCount);
        m_inFds.remove(0, h.fdCount);
        m_in.remove(0, HeaderSize + h.length);
        emit message(m);
    }
}

void ViewSocket::close(const QString &reason)
{
    {
        QMutexLocker lock(&m_mutex);
        if (m_closed && !m_read)
            return;
        m_closed = true;
    }
    if (m_read) {
        m_read->setEnabled(false);
        m_read->deleteLater();
        m_read = nullptr;
    }
    if (m_write) {
        m_write->setEnabled(false);
        m_write->deleteLater();
        m_write = nullptr;
    }
    ::shutdown(m_fd, SHUT_RDWR);
    emit closed(reason.isEmpty() ? QStringLiteral("closed") : reason);
}

} // namespace obc::viewchannel
