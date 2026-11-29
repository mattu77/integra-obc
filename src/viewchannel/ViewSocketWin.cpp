// The view channel on Windows (SV§3): a named pipe in place of the Unix socket,
// or a QTcpSocket for a remote peer (no handles there).
// Descriptors are NT handles. send() duplicates them into the peer process and
// appends the values after the payload (u32 each), so a message owns its handles
// on arrival just as SCM_RIGHTS gives a Unix peer its descriptors. The pipe is
// a QLocalSocket and belongs to the socket's thread; send() from other threads
// queues the bytes and asks that thread to write them.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>

#include "ViewSocket.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QHostAddress>
#include <QLoggingCategory>
#include <QPointer>
#include <QTcpSocket>
#include <QThread>
#include <QtEndian>

#include <windows.h>

namespace obc::viewchannel {

Q_LOGGING_CATEGORY(lcViewSocket, "obc.view.socket")

namespace {
// Windows 10 1703: the probe count of SIO_KEEPALIVE_VALS.
constexpr int kTcpKeepCount = 16;

void tuneSocket(QTcpSocket *s)
{
    s->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    s->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    // Room for a few encoded frames, small enough that congestion shows in the queue (SV§9).
    s->setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, 1 << 20);
    s->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 1 << 20);
    // SL§5.3: a vanished remote peer is noticed within ~10 s.
    const SOCKET fd = SOCKET(s->socketDescriptor());
    tcp_keepalive keep{1, 5000, 1000};
    DWORD returned = 0;
    ::WSAIoctl(fd, SIO_KEEPALIVE_VALS, &keep, sizeof keep, nullptr, 0, &returned, nullptr, nullptr);
    const DWORD count = 5;
    ::setsockopt(fd, IPPROTO_TCP, kTcpKeepCount, reinterpret_cast<const char *>(&count), sizeof count);
}

QString socketError()
{
    return QStringLiteral("winsock error %1").arg(::WSAGetLastError());
}
} // namespace

QString ViewSocket::pipeName(const QString &path)
{
    const QByteArray key = QDir::cleanPath(path).toLower().toUtf8();
    return QStringLiteral("obc-view-") + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(16));
}

ViewSocket::ViewSocket(int fd, QObject *parent)
    : QObject(parent)
    , m_fd(fd)
{
    m_closed = true;
}

ViewSocket::ViewSocket(QLocalSocket *pipe, QObject *parent)
    : QObject(parent)
    , m_pipe(pipe)
{
    const HANDLE h = reinterpret_cast<HANDLE>(pipe->socketDescriptor());
    ULONG pid = 0;
    const ULONG self = ::GetCurrentProcessId();
    if (!::GetNamedPipeClientProcessId(h, &pid) || pid == self)
        ::GetNamedPipeServerProcessId(h, &pid);
    if (pid) {
        m_peerPid = pid;
        m_peerProcess = ::OpenProcess(PROCESS_DUP_HANDLE, FALSE, pid);
    }
    connect(pipe, &QLocalSocket::disconnected, this, [this] { close(QStringLiteral("peer closed")); });
    connect(pipe, &QLocalSocket::errorOccurred, this, [this] {
        onReadable(); // what arrived before the error, e.g. the peer's last Error message
        close(m_io->errorString());
    });
    attach(pipe);
}

ViewSocket::ViewSocket(QTcpSocket *tcp, QObject *parent)
    : QObject(parent)
    , m_tcp(tcp)
{
    tuneSocket(tcp);
    connect(tcp, &QTcpSocket::disconnected, this, [this] { close(QStringLiteral("peer closed")); });
    connect(tcp, &QTcpSocket::errorOccurred, this, [this] {
        onReadable();
        close(m_io->errorString());
    });
    attach(tcp);
}

void ViewSocket::attach(QIODevice *device)
{
    m_io = device;
    device->setParent(this);
    connect(device, &QIODevice::readyRead, this, &ViewSocket::onReadable);
    connect(device, &QIODevice::bytesWritten, this, [this](qint64 n) { m_queued.fetchAndSubRelaxed(quint64(n)); });
}

ViewSocket::~ViewSocket()
{
    if (m_io)
        m_io->disconnect(this);
    if (m_peerProcess)
        ::CloseHandle(m_peerProcess);
}

ViewSocket *ViewSocket::connectTo(const QString &path, QString *error, QObject *parent)
{
    // The renderer opens its pipe in its I/O thread, just after READY.
    auto *pipe = new QLocalSocket;
    QElapsedTimer t;
    t.start();
    do {
        pipe->connectToServer(pipeName(path));
        if (pipe->waitForConnected(500))
            return new ViewSocket(pipe, parent);
        pipe->abort();
        QThread::msleep(50);
    } while (t.elapsed() < 3000);
    if (error)
        *error = QStringLiteral("cannot connect to the view pipe of %1: %2").arg(path, pipe->errorString());
    delete pipe;
    return nullptr;
}

int ViewSocket::listenAt(const QString &, QString *)
{
    return -1; // Windows listens with a QLocalServer on pipeName() (ViewService)
}

ViewSocket *ViewSocket::connectTcp(const QString &host, quint16 port, int timeoutMs, QString *error, QObject *parent)
{
    auto *tcp = new QTcpSocket;
    tcp->connectToHost(host, port);
    if (tcp->waitForConnected(timeoutMs))
        return new ViewSocket(tcp, parent);
    if (error)
        *error = QStringLiteral("%1:%2: %3").arg(host).arg(port).arg(tcp->errorString());
    delete tcp;
    return nullptr;
}

int ViewSocket::listenTcp(const QString &address, quint16 port, QString *error)
{
    WSADATA wsa;
    ::WSAStartup(MAKEWORD(2, 2), &wsa);
    sockaddr_storage ss{};
    int len = 0;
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
    const SOCKET fd = ::socket(ss.ss_family, SOCK_STREAM, 0);
    if (fd == INVALID_SOCKET) {
        if (error)
            *error = socketError();
        return -1;
    }
    ::SetHandleInformation(reinterpret_cast<HANDLE>(fd), HANDLE_FLAG_INHERIT, 0);
    const BOOL one = TRUE;
    ::setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char *>(&one), sizeof one);
    if (::bind(fd, reinterpret_cast<sockaddr *>(&ss), len) != 0 || ::listen(fd, 16) != 0) {
        if (error)
            *error = QStringLiteral("%1:%2: %3").arg(address).arg(port).arg(socketError());
        ::closesocket(fd);
        return -1;
    }
    return int(fd); // ViewService hands it to a QTcpServer in its I/O thread
}

quint16 ViewSocket::localPort(int fd)
{
    sockaddr_storage ss{};
    int len = sizeof ss;
    if (::getsockname(SOCKET(fd), reinterpret_cast<sockaddr *>(&ss), &len) != 0)
        return 0;
    if (ss.ss_family == AF_INET)
        return ntohs(reinterpret_cast<sockaddr_in *>(&ss)->sin_port);
    if (ss.ss_family == AF_INET6)
        return ntohs(reinterpret_cast<sockaddr_in6 *>(&ss)->sin6_port);
    return 0;
}

void ViewSocket::tuneTcp(int)
{
    // The constructor taking a QTcpSocket does it.
}

bool ViewSocket::send(Type type, quint32 surface, const QByteArray &payload, const QList<int> &fds)
{
    QMutexLocker lock(&m_mutex);
    qCDebug(lcViewSocket) << "send type" << int(type) << "surface" << surface << "bytes" << payload.size() << "handles" << fds.size()
                          << (m_closed ? "closed" : "open");
    if (m_closed || !m_io || (m_tcp && !fds.isEmpty()))
        return false;
    QByteArray bytes = encodeHeader(type, quint16(fds.size()), quint32(payload.size()), surface);
    bytes += payload;
    for (int f : fds) {
        HANDLE dup = nullptr;
        if (!m_peerProcess
            || !::DuplicateHandle(::GetCurrentProcess(), reinterpret_cast<HANDLE>(quintptr(f)), m_peerProcess, &dup, 0, FALSE,
                                  DUPLICATE_SAME_ACCESS)) {
            qCWarning(lcViewSocket) << "cannot pass a handle to process" << m_peerPid << "error" << ::GetLastError();
            return false;
        }
        char value[4];
        qToLittleEndian<quint32>(quint32(quintptr(dup)), value);
        bytes.append(value, 4);
    }
    m_queued.fetchAndAddRelaxed(quint64(bytes.size()));
    m_outBytes += bytes;
    if (QThread::currentThread() == thread()) {
        flushLocked();
    } else if (!m_writeArmed) {
        m_writeArmed = true;
        QMetaObject::invokeMethod(this, &ViewSocket::onWritable, Qt::QueuedConnection);
    }
    return true;
}

void ViewSocket::flushLocked()
{
    if (m_io && !m_outBytes.isEmpty()) {
        m_io->write(m_outBytes);
        m_outBytes.clear();
    }
}

void ViewSocket::onWritable()
{
    QMutexLocker lock(&m_mutex);
    m_writeArmed = false;
    flushLocked();
}

void ViewSocket::close(const QString &reason)
{
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this, reason] { close(reason); }, Qt::QueuedConnection);
        return;
    }
    {
        QMutexLocker lock(&m_mutex);
        if (m_closed)
            return;
        flushLocked(); // as on a Unix socket, where a sent message is already in the kernel
        m_closed = true;
    }
    if (m_io)
        m_io->disconnect(this);
    if (m_pipe) {
        m_pipe->flush();
        m_pipe->abort();
    }
    if (m_tcp) {
        m_tcp->flush();
        m_tcp->disconnectFromHost(); // abort() would reset the connection and lose those bytes
    }
    emit closed(reason);
}

bool ViewSocket::isOpen() const
{
    QMutexLocker lock(&m_mutex);
    return !m_closed;
}

bool ViewSocket::peerCredentials(qint64 *pid, quint32 *uid) const
{
    if (pid)
        *pid = m_peerPid;
    if (uid)
        *uid = 0; // the pipe's ACL admits this user only (QLocalServer::UserAccessOption)
    return m_peerPid != 0;
}

QString ViewSocket::peerAddress() const
{
    if (!m_tcp)
        return {};
    QHostAddress a = m_tcp->peerAddress();
    bool mapped = false;
    const quint32 v4 = a.toIPv4Address(&mapped);
    return mapped ? QHostAddress(v4).toString() : a.toString();
}

bool ViewSocket::isTcp() const
{
    return m_tcp != nullptr;
}

quint64 ViewSocket::bytesQueued() const
{
    return m_queued.loadRelaxed();
}

quint64 ViewSocket::kernelQueued() const
{
    return 0; // Windows does not report it: bytesQueued() holds what Qt has not handed over
}

void ViewSocket::onReadable()
{
    if (!m_io)
        return;
    m_in += m_io->readAll();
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
        const qsizetype total = HeaderSize + qsizetype(h.length) + qsizetype(h.fdCount) * 4;
        if (m_in.size() < total)
            return;
        qCDebug(lcViewSocket) << "recv type" << h.type << "surface" << h.surface << "bytes" << h.length << "handles" << h.fdCount;
        Message m;
        m.type = Type(h.type);
        m.surface = h.surface;
        m.payload = m_in.mid(HeaderSize, h.length);
        for (int i = 0; i < h.fdCount; ++i)
            m.fds << int(qFromLittleEndian<quint32>(m_in.constData() + HeaderSize + h.length + i * 4));
        m_in.remove(0, total);
        emit message(m);
    }
}

} // namespace obc::viewchannel
