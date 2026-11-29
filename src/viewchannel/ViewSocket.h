// One end of the view channel on a Unix stream socket (SV§3.1, §3.2):
// messages with descriptors passed as SCM_RIGHTS on the header's first byte.
// The object reads in the thread it lives in (socket notifiers); send() may
// be called from any thread (a frame completion thread, the interpreter) and
// never blocks: what the socket does not take at once is queued and written
// when it becomes writable. A malformed message closes the connection.
#pragma once

#include "ViewProtocol.h"

#include <QAtomicInteger>
#include <QMutex>
#include <QObject>

class QIODevice;
class QLocalSocket;
class QTcpSocket;
class QSocketNotifier;

namespace obc::viewchannel {

class ViewSocket : public QObject
{
    Q_OBJECT
public:
    // Takes ownership of a connected socket.
    explicit ViewSocket(int fd, QObject *parent = nullptr);
    ~ViewSocket() override;
#ifdef Q_OS_WIN
    // Takes ownership of a connected pipe (from QLocalServer or connectTo()).
    explicit ViewSocket(QLocalSocket *pipe, QObject *parent = nullptr);
    // Takes ownership of a connected TCP socket (a remote peer, no handles).
    explicit ViewSocket(QTcpSocket *tcp, QObject *parent = nullptr);
    // The pipe name of a view endpoint path, for QLocalServer / QLocalSocket.
    static QString pipeName(const QString &path);
#endif

    // Connects to a listening path (blocking connect, then non-blocking).
    static ViewSocket *connectTo(const QString &path, QString *error, QObject *parent = nullptr);
    // A listening socket at `path` (directory 0700 created, socket 0600, a stale socket replaced).
    static int listenAt(const QString &path, QString *error);
    // S6 (SV§3.1 remote, SV§9): the view channel over TCP — no descriptors, `encoded` only.
    // Connects to host:port within `timeoutMs` (TCP_NODELAY, keep-alive 10 s, SL§5.3).
    static ViewSocket *connectTcp(const QString &host, quint16 port, int timeoutMs, QString *error, QObject *parent = nullptr);
    // A listening TCP socket on `address` ("127.0.0.1", "0.0.0.0", "::") and `port` (0: any free port).
    static int listenTcp(const QString &address, quint16 port, QString *error);
    // The bound port of a listening TCP socket.
    static quint16 localPort(int fd);
    // Sets the options of an accepted / connected TCP socket (TCP_NODELAY, keep-alive, buffers).
    static void tuneTcp(int fd);

    // Any thread. `fds` stay owned by the caller (they are duplicated when queued).
    bool send(Type type, quint32 surface, const QByteArray &payload, const QList<int> &fds = {});
    void close(const QString &reason = QString());
    bool isOpen() const;
    // SO_PEERCRED of the peer (Unix sockets only).
    bool peerCredentials(qint64 *pid, quint32 *uid) const;
    // TCP: the peer's address ("192.168.1.5"; IPv4-mapped IPv6 as IPv4); empty for a Unix socket.
    QString peerAddress() const;
    bool isTcp() const;
    quint64 bytesQueued() const;
    // Bytes the kernel holds unsent (SIOCOUTQ; congestion of a TCP view stream, SV§9).
    quint64 kernelQueued() const;

signals:
    // In the socket's thread; the receiver owns message.fds.
    void message(const obc::viewchannel::Message &message);
    void closed(const QString &reason);

private:
    void onReadable();
    void onWritable();
    void flushLocked();
    void parse();

    int m_fd = -1;
    QSocketNotifier *m_read = nullptr, *m_write = nullptr;
    mutable QMutex m_mutex;
    struct Out {
        QByteArray bytes;
        qsizetype offset = 0;
        QList<int> fds; // owned duplicates, sent with the first byte
    };
    QList<Out> m_out;
    QByteArray m_in;
    QList<int> m_inFds;
    bool m_closed = false;
    bool m_writeArmed = false;
#ifdef Q_OS_WIN
    void attach(QIODevice *device);
    QIODevice *m_io = nullptr; // m_pipe or m_tcp
    QLocalSocket *m_pipe = nullptr;
    QTcpSocket *m_tcp = nullptr;
    void *m_peerProcess = nullptr; // handles are duplicated into it
    qint64 m_peerPid = 0;
    QByteArray m_outBytes;
    QAtomicInteger<quint64> m_queued = 0;
#endif
};

} // namespace obc::viewchannel

Q_DECLARE_METATYPE(obc::viewchannel::Message)
