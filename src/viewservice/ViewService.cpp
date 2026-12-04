#include "ViewService.h"

#include "OffscreenAsync.h"
#include "ViewController.h"
#include "ViewRenderer.h"

#include "viewchannel/Blitter.h"
#include "viewchannel/ViewProtocol.h"
#include "viewchannel/ViewSocket.h"
#include "viewchannel/VkShare.h"
#include "render/RtDevice.h"
#include "render/RhiMetal.h"
#include "videocodec/ViewStream.h"

#include <QElapsedTimer>
#include <QFile>
#include <QSet>
#include <QHash>
#include <QLoggingCategory>
#include <QMutex>
#include <QOffscreenSurface>
#include <QPointer>
#include <QSocketNotifier>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>
#if QT_CONFIG(vulkan)
#include <QVulkanDeviceFunctions>
#include <QVulkanInstance>
#endif
#include <rhi/qrhi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <cerrno>
#include <cstring>
#include <unistd.h>
#ifdef Q_OS_WIN
#include "viewchannel/WinCompat.h"
#include <QLocalServer>
#include <QLocalSocket>
#include <QTcpServer>
#include <QTcpSocket>
#else
#include <sys/mman.h>
#include <sys/socket.h>
#include "platform/PosixCompat.h"
#endif

Q_LOGGING_CATEGORY(lcViewService, "obc.viewservice")

namespace obc::viewservice {

namespace vc = obc::viewchannel;
using nativeview::ViewController;
using nativeview::ViewInteraction;
using nativeview::ViewRenderer;

// --- shared state ---------------------------------------------------------------------------------

namespace {

// The send side of one connection, usable from every thread while it lives.
struct Sender {
    QMutex mutex;
    vc::ViewSocket *socket = nullptr;
    bool tcp = false; // S6: a remote editor (no descriptors)
    bool send(vc::Type type, quint32 surface, const QByteArray &payload, const QList<int> &fds = {})
    {
        QMutexLocker lock(&mutex);
        return socket && socket->send(type, surface, payload, fds);
    }
    // Bytes not yet on the wire (the user-space queue and the kernel's), SV§9 congestion.
    quint64 queued()
    {
        QMutexLocker lock(&mutex);
        return socket ? socket->bytesQueued() + socket->kernelQueued() : 0;
    }
};

struct GrabWant {
    quint32 requestId = 0;
    bool overlays = false;
    QSize size; // empty: the view's frame rectangle
};

} // namespace

struct Surface {
    quint64 uid = 0;
    quint32 id = 0;          // the editor's surface number
    quint32 client = 0;      // the 6999 client
    quint64 connection = 0;
    QString token;
    bool monitor = false;
    std::atomic<int> monitorSignal{0};        // SURFACE_MODE (SV§6.2)
    std::atomic<bool> monitorUnshaped{false};
    std::shared_ptr<Sender> sender;
    quint32 transport = vc::Shm;
    QList<quint64> modifiers; // common DRM modifiers (dmabuf)

    mutable QMutex mutex;
    QSize size;
    float dpr = 1;
    bool visible = true;
    int credits = 0;
    quint64 requestSeq = 0;
    QList<quint64> latchNs; // latchDeadlineNs of the outstanding requests, oldest first (0: none given)
    std::array<bool, vc::BufferCount> released{{true, true, true, true}};
    quint32 ackGeneration = 0, ackStatus = 0;
    bool ackArrived = false;
    std::shared_ptr<native::ViewFeed> feed;
    int editor = 0;
    quint64 lastInputSeq = 0;
    native::ViewState viewState;
    QRect frameRect;
    ViewInteraction interaction;
    bool interactionChanged = false;
    QList<GrabWant> grabs;
    bool dirty = true;
    bool destroyed = false;
};

struct ViewService::Shared {
    ViewServiceSettings settings;
    mutable QMutex mutex;
    QWaitCondition cond;
    bool wakeFlag = false;
    bool stop = false;
    QHash<QString, quint64> tokens; // session token → 6999 client
    QHash<quint64, QString> peers;  // 6999 client → its peer address (S6)
    QHash<quint64, std::shared_ptr<Surface>> surfaces;
    quint64 nextUid = 1;
    int connections = 0;
    // The render thread's GPU (valid once ready).
    bool gpuReady = false, vulkan = false, opaqueFd = false, dmaBuf = false;
    std::array<quint8, 16> deviceUuid{}, driverUuid{};
    quint64 drmRenderDev = 0;
    QList<quint64> modifiers;
    QString gpu;
    std::function<QImage(qint64 *)> programLatest;
    std::function<void(bool)> programEnable;
    std::atomic<bool> onAir{false};          // SV§2.4 throttling
    std::atomic<bool> monitorBound{false};   // a program monitor surface exists (programFrameArrived wakes)
    std::atomic<quint64> viewFrames{0};      // editor-view frames rendered (not the monitor)

    void wake()
    {
        QMutexLocker lock(&mutex);
        wakeFlag = true;
        cond.wakeAll();
    }
};

// --- the controller's view of a surface (interpreter thread) ----------------------------------

class ViewService::Sink : public nativeview::ViewControllerSink
{
public:
    Sink(std::shared_ptr<Surface> s, std::shared_ptr<Shared> shared) : m_s(std::move(s)), m_shared(std::move(shared)) {}
    native::ViewState viewState() const override
    {
        QMutexLocker lock(&m_s->mutex);
        return m_s->viewState;
    }
    QRect frameRectInView() const override
    {
        QMutexLocker lock(&m_s->mutex);
        return m_s->frameRect;
    }
    void setInteraction(const ViewInteraction &i) override
    {
        {
            QMutexLocker lock(&m_s->mutex);
            m_s->interaction = i;
            m_s->interactionChanged = true;
        }
        m_shared->wake();
    }
    QSize devicePixels() const override
    {
        QMutexLocker lock(&m_s->mutex);
        return m_s->size;
    }
    void setCursorShape(Qt::CursorShape shape) override
    {
        vc::CursorMsg m;
        m.shape = quint32(shape);
        m_s->sender->send(vc::Type::Cursor, m_s->id, m.encode());
    }
    void pointerGrab(bool on) override
    {
        vc::Writer w;
        w.u8(on ? 1 : 0);
        m_s->sender->send(vc::Type::PointerGrab, m_s->id, w.data);
    }

private:
    std::shared_ptr<Surface> m_s;
    std::shared_ptr<Shared> m_shared;
};

struct ViewService::Bound {
    std::shared_ptr<Surface> surface;
    std::unique_ptr<Sink> sink;
    std::unique_ptr<ViewController> controller;
    int editor = 0;
};

// --- the socket I/O thread ----------------------------------------------------------------------

class ViewService::Io : public QObject
{
public:
    Io(std::shared_ptr<Shared> shared, ViewService *service) : m_shared(std::move(shared)), m_service(service) {}
    ~Io() override { shutdown(); }

    bool listen(QString *error)
    {
#ifdef Q_OS_WIN
        Q_UNUSED(error) // the pipe opens in begin(), in the I/O thread that owns it
        return true;
#else
        m_fd = vc::ViewSocket::listenAt(m_shared->settings.socketPath, error);
        return m_fd >= 0;
#endif
    }
    // S6: the TCP endpoint (SV§3.1 remote).
    bool listenTcp(QString *error)
    {
        const ViewServiceSettings &st = m_shared->settings;
        if (st.tcpPort < 0 || st.tcpListen.isEmpty())
            return true;
        m_tcpFd = vc::ViewSocket::listenTcp(st.tcpListen, quint16(st.tcpPort), error);
        if (m_tcpFd < 0)
            return false;
        m_tcpPort = vc::ViewSocket::localPort(m_tcpFd);
        return true;
    }
    quint16 tcpPort() const { return m_tcpPort; }
    // In the I/O thread.
    void begin()
    {
#ifdef Q_OS_WIN
        m_server = new QLocalServer(this);
        m_server->setSocketOptions(QLocalServer::UserAccessOption);
        connect(m_server, &QLocalServer::newConnection, this, &Io::accept);
        if (!m_server->listen(vc::ViewSocket::pipeName(m_shared->settings.socketPath)))
            qCWarning(lcViewService).noquote() << "view pipe:" << m_server->errorString();
#else
        m_notifier = new QSocketNotifier(qintptr(m_fd), QSocketNotifier::Read, this);
        connect(m_notifier, &QSocketNotifier::activated, this, &Io::accept);
#endif
        if (m_tcpFd >= 0) {
#ifdef Q_OS_WIN
            m_tcpServer = new QTcpServer(this);
            connect(m_tcpServer, &QTcpServer::newConnection, this, &Io::acceptTcp);
            if (!m_tcpServer->setSocketDescriptor(qintptr(m_tcpFd)))
                qCWarning(lcViewService).noquote() << "view TCP port:" << m_tcpServer->errorString();
            m_tcpFd = -1; // the server owns it
#else
            m_tcpNotifier = new QSocketNotifier(qintptr(m_tcpFd), QSocketNotifier::Read, this);
            connect(m_tcpNotifier, &QSocketNotifier::activated, this, &Io::acceptTcp);
#endif
        }
    }
    void shutdown()
    {
        for (auto it = m_conns.begin(); it != m_conns.end(); ++it)
            dropConnection(it.key(), QStringLiteral("renderer stopping"), false);
        m_conns.clear();
#ifdef Q_OS_WIN
        delete m_server;
        m_server = nullptr;
        delete m_tcpServer;
        m_tcpServer = nullptr;
#endif
        delete m_notifier;
        m_notifier = nullptr;
        delete m_tcpNotifier;
        m_tcpNotifier = nullptr;
        if (m_tcpFd >= 0) {
            ::close(m_tcpFd);
            m_tcpFd = -1;
        }
        if (m_fd >= 0) {
            ::close(m_fd);
            m_fd = -1;
            ::unlink(QFile::encodeName(m_shared->settings.socketPath).constData());
        }
    }
    void closeClient(quint64 client)
    {
        QList<quint64> ids;
        for (auto it = m_conns.cbegin(); it != m_conns.cend(); ++it)
            if (it->client == client)
                ids << it.key();
        for (quint64 id : ids)
            dropConnection(id, QStringLiteral("its 6999 client left"), true);
    }

private:
    struct Conn {
        vc::ViewSocket *socket = nullptr;
        std::shared_ptr<Sender> sender;
        quint32 client = 0;
        bool hello = false;
        quint32 transport = 0;
        QList<quint64> modifiers;
        QHash<quint32, quint64> surfaces; // editor id → uid
        bool tcp = false;  // S6: a remote editor
        QString peer;      // its address
    };

    void addConnection(vc::ViewSocket *sock, bool tcp, const QString &peer)
    {
        const quint64 id = ++m_nextConn;
        Conn c;
        c.socket = sock;
        c.sender = std::make_shared<Sender>();
        c.sender->socket = sock;
        c.sender->tcp = tcp;
        c.tcp = tcp;
        c.peer = peer;
        m_conns.insert(id, c);
        {
            QMutexLocker lock(&m_shared->mutex);
            ++m_shared->connections;
        }
        connect(sock, &vc::ViewSocket::message, this, [this, id](const vc::Message &m) { onMessage(id, m); });
        connect(sock, &vc::ViewSocket::closed, this, [this, id](const QString &why) {
            QMetaObject::invokeMethod(this, [this, id, why] { dropConnection(id, why, true); }, Qt::QueuedConnection);
        });
    }

    void acceptTcp()
    {
        // S6: a remote editor's view channel; SG§1 gui.allow decides who may connect.
#ifdef Q_OS_WIN
        while (QTcpSocket *tcp = m_tcpServer->nextPendingConnection())
            admitTcp(new vc::ViewSocket(tcp, this));
#else
        while (true) {
            const int fd = obc::posix::accept4(m_tcpFd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (fd < 0)
                return;
            vc::ViewSocket::tuneTcp(fd);
            admitTcp(new vc::ViewSocket(fd, this));
        }
#endif
    }

    void admitTcp(vc::ViewSocket *sock)
    {
        const QString peer = sock->peerAddress();
        if (m_shared->settings.allowPeer && !m_shared->settings.allowPeer(peer)) {
            qCWarning(lcViewService).noquote() << "view connection from" << peer << "refused (gui.allow)";
            QMetaObject::invokeMethod(m_service, [svc = m_service, peer] {
                emit svc->connectionEvent(QStringLiteral("refused view connection from %1 (not in gui.allow)").arg(peer));
            }, Qt::QueuedConnection);
            delete sock;
            return;
        }
        addConnection(sock, true, peer);
    }

    void accept()
    {
#ifdef Q_OS_WIN
        while (QLocalSocket *pipe = m_server->nextPendingConnection())
            addConnection(new vc::ViewSocket(pipe, this), false, QString());
#else
        while (true) {
            const int fd = obc::posix::accept4(m_fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (fd < 0)
                return;
            auto *sock = new vc::ViewSocket(fd, this);
            qint64 pid = 0;
            quint32 uid = 0;
            if (!sock->peerCredentials(&pid, &uid) || uid != ::getuid()) {
                qCWarning(lcViewService) << "view connection from another user refused";
                delete sock;
                continue;
            }
            addConnection(sock, false, QString());
        }
#endif
    }

    void sendError(Conn &c, quint32 code, const QString &text)
    {
        vc::ErrorMsg e;
        e.code = code;
        e.text = text;
        c.sender->send(vc::Type::Error, 0, e.encode());
    }

    void dropConnection(quint64 id, const QString &why, bool remove)
    {
        auto it = m_conns.find(id);
        if (it == m_conns.end())
            return;
        Conn c = *it;
        if (remove)
            m_conns.erase(it);
        {
            QMutexLocker lock(&c.sender->mutex);
            c.sender->socket = nullptr;
        }
        QList<quint64> gone;
        {
            QMutexLocker lock(&m_shared->mutex);
            --m_shared->connections;
            for (quint64 uid : std::as_const(c.surfaces))
                if (auto s = m_shared->surfaces.take(uid)) {
                    QMutexLocker sl(&s->mutex);
                    s->destroyed = true;
                    gone << uid;
                }
            m_shared->wakeFlag = true;
            m_shared->cond.wakeAll();
        }
        for (quint64 uid : gone)
            QMetaObject::invokeMethod(m_service, [svc = m_service, uid] { svc->handleSurfaceGone(uid); }, Qt::QueuedConnection);
        if (c.hello)
            QMetaObject::invokeMethod(m_service, [svc = m_service, client = c.client, why] {
                emit svc->connectionEvent(QStringLiteral("view connection of client #%1 closed (%2)").arg(client).arg(why));
            }, Qt::QueuedConnection);
        c.socket->close();
        c.socket->deleteLater();
    }

    std::shared_ptr<Surface> surfaceOf(Conn &c, quint32 id)
    {
        const quint64 uid = c.surfaces.value(id);
        QMutexLocker lock(&m_shared->mutex);
        return m_shared->surfaces.value(uid);
    }

    quint32 chooseTransport(const vc::Hello &h, QList<quint64> *common, bool tcp)
    {
        const quint32 forced = vc::transportFromName(m_shared->settings.transport);
        // S6 (SV§3.3 rule 4, §9): TCP carries only `encoded`; locally it is used when forced
        // (either side's view.transport) or when the editor offers nothing else.
        if (tcp)
            return (h.transports & vc::Encoded) ? quint32(vc::Encoded) : 0u;
        if ((h.transports & vc::Encoded) && (forced == vc::Encoded || (h.transports & ~quint32(vc::Encoded)) == 0))
            return vc::Encoded;
        QMutexLocker lock(&m_shared->mutex);
        const Shared &s = *m_shared;
        // Common modifiers, the editor's order, LINEAR last (SV§4.2).
        QList<quint64> mods;
        for (quint64 m : h.modifiers)
            if (s.modifiers.contains(m) && m != 0)
                mods << m;
        if (h.modifiers.contains(0) && s.modifiers.contains(0))
            mods << 0;
        *common = mods;
        const std::array<quint8, 16> zero{};
        const bool opaque = s.vulkan && s.opaqueFd && h.api == 1 && (h.transports & vc::VkOpaqueFd) && h.deviceUuid == s.deviceUuid
                         && h.driverUuid == s.driverUuid && s.deviceUuid != zero;
        const bool dmabuf = s.vulkan && s.dmaBuf && (h.transports & vc::DmaBuf) && h.drmRenderDev && h.drmRenderDev == s.drmRenderDev
                         && !mods.isEmpty();
        if (forced == vc::VkOpaqueFd && opaque)
            return vc::VkOpaqueFd;
        if (forced == vc::DmaBuf && dmabuf)
            return vc::DmaBuf;
        if (forced == vc::Shm)
            return vc::Shm;
        if (forced && forced != vc::Shm)
            qCWarning(lcViewService).noquote() << "view.transport" << vc::transportName(forced) << "is not possible for this editor; choosing";
        if (opaque)
            return vc::VkOpaqueFd;
        if (dmabuf)
            return vc::DmaBuf;
        return vc::Shm;
    }

    void onMessage(quint64 id, const vc::Message &m0)
    {
        vc::Message m = m0;
        auto it = m_conns.find(id);
        if (it == m_conns.end()) {
            m.closeFds();
            return;
        }
        Conn &c = *it;
        if (!m.fds.isEmpty()) // the editor never sends descriptors
            m.closeFds();
        if (!c.hello && m.type != vc::Type::Hello) {
            sendError(c, 1, QStringLiteral("HELLO expected"));
            dropConnection(id, QStringLiteral("no HELLO"), true);
            return;
        }
        switch (m.type) {
        case vc::Type::Hello: {
            vc::Hello h;
            quint64 client = 0;
            bool known = false;
            if (h.decode(m.payload)) {
                QMutexLocker lock(&m_shared->mutex);
                known = m_shared->tokens.contains(h.sessionToken);
                client = m_shared->tokens.value(h.sessionToken);
                // S6 (SG§3.2 over the network): a token binds only a view connection from the
                // address its 6999 connection came from (a token seen elsewhere is useless).
                if (known && c.tcp) {
                    const QString gui = m_shared->peers.value(client);
                    known = !gui.isEmpty() && gui == c.peer;
                }
            }
            if (!known || h.version != vc::Version) {
                sendError(c, 2, known ? QStringLiteral("unsupported version") : QStringLiteral("invalid session token"));
                dropConnection(id, QStringLiteral("wrong token"), true);
                return;
            }
            c.transport = chooseTransport(h, &c.modifiers, c.tcp);
            if (!c.transport) {
                sendError(c, 4, QStringLiteral("the view channel over TCP carries only the encoded transport (SV§9)"));
                dropConnection(id, QStringLiteral("no common transport"), true);
                return;
            }
            c.hello = true;
            c.client = quint32(client);
            vc::HelloAck a;
            a.client = c.client;
            a.transport = c.transport;
            {
                QMutexLocker lock(&m_shared->mutex);
                a.deviceUuid = m_shared->deviceUuid;
                a.driverUuid = m_shared->driverUuid;
                a.drmRenderDev = m_shared->drmRenderDev;
            }
            c.sender->send(vc::Type::HelloAck, 0, a.encode());
            const QString text = c.tcp ? QStringLiteral("view connection of client #%1 from %2 (TCP): transport %3").arg(c.client).arg(c.peer, vc::transportName(c.transport))
                                       : QStringLiteral("view connection of client #%1 (pid %2): transport %3").arg(c.client).arg(h.pid).arg(vc::transportName(c.transport));
            QMetaObject::invokeMethod(m_service, [svc = m_service, text] { emit svc->connectionEvent(text); }, Qt::QueuedConnection);
            return;
        }
        case vc::Type::Bye:
            dropConnection(id, QStringLiteral("BYE"), true);
            return;
        case vc::Type::SurfaceCreate: {
            vc::SurfaceCreate sc;
            if (!sc.decode(m.payload) || c.surfaces.contains(sc.surface) || sc.width > 16384 || sc.height > 16384) {
                sendError(c, 3, QStringLiteral("invalid SURFACE_CREATE"));
                return;
            }
            auto s = std::make_shared<Surface>();
            s->id = sc.surface;
            s->client = c.client;
            s->connection = id;
            s->monitor = sc.flags & 1;
            s->sender = c.sender;
            s->transport = c.transport;
            s->modifiers = c.modifiers;
            s->size = QSize(int(sc.width), int(sc.height));
            s->dpr = sc.devicePixelRatio;
            s->token = vc::surfaceToken(m_shared->settings.instance, c.client, sc.surface);
            {
                QMutexLocker lock(&m_shared->mutex);
                s->uid = m_shared->nextUid++;
                m_shared->surfaces.insert(s->uid, s);
            }
            c.surfaces.insert(sc.surface, s->uid);
            vc::SurfaceCreated r;
            r.surface = sc.surface;
            r.token = s->token;
            c.sender->send(vc::Type::SurfaceCreated, sc.surface, r.encode());
            m_shared->wake();
            return;
        }
        default:
            break;
        }
        std::shared_ptr<Surface> s = surfaceOf(c, m.surface);
        if (!s) {
            if (m.type == vc::Type::HubLogin) {
                vc::HubLoginResult r;
                r.status = 1;
                r.message = QStringLiteral("not available on the view channel in this version: the editor hands its login over at spawn (SL§8)");
                c.sender->send(vc::Type::HubLoginResult, 0, r.encode());
            }
            return; // a surface already gone, or an unknown message: skipped (SV§3.2)
        }
        switch (m.type) {
        case vc::Type::SurfaceResize: {
            vc::SurfaceResize r;
            if (!r.decode(m.payload) || r.width > 16384 || r.height > 16384)
                return;
            {
                QMutexLocker lock(&s->mutex);
                s->size = QSize(int(r.width), int(r.height));
                s->dpr = r.devicePixelRatio;
                s->dirty = true;
            }
            const quint64 uid = s->uid;
            const QSize size(int(r.width), int(r.height));
            QMetaObject::invokeMethod(m_service, [svc = m_service, uid, size] { svc->handleResize(uid, size); }, Qt::QueuedConnection);
            break;
        }
        case vc::Type::SurfaceVisible: {
            vc::Reader r(m.payload);
            const bool on = r.u8() != 0;
            QMutexLocker lock(&s->mutex);
            if (s->visible != on)
                s->dirty = true;
            s->visible = on;
            break;
        }
        case vc::Type::SurfaceMode: {
            vc::Reader r(m.payload);
            const int signal = r.u8();
            const bool unshaped = r.u8() != 0;
            if (!s->monitor || signal > vc::MonitorFillKeyStacked)
                break;
            s->monitorSignal = signal;
            s->monitorUnshaped = unshaped;
            QMutexLocker lock(&s->mutex);
            s->dirty = true;
            break;
        }
        case vc::Type::SurfaceDestroy: {
            const quint64 uid = c.surfaces.take(m.surface);
            {
                QMutexLocker lock(&m_shared->mutex);
                m_shared->surfaces.remove(uid);
            }
            {
                QMutexLocker lock(&s->mutex);
                s->destroyed = true;
            }
            QMetaObject::invokeMethod(m_service, [svc = m_service, uid] { svc->handleSurfaceGone(uid); }, Qt::QueuedConnection);
            break;
        }
        case vc::Type::BuffersAck: {
            vc::BuffersAck a;
            if (!a.decode(m.payload))
                return;
            QMutexLocker lock(&s->mutex);
            s->ackGeneration = a.generation;
            s->ackStatus = a.status;
            s->ackArrived = true;
            break;
        }
        case vc::Type::FrameRequest: {
            vc::FrameRequest r;
            if (!r.decode(m.payload))
                return;
            QMutexLocker lock(&s->mutex);
            s->credits = std::min(s->credits + 1, 2);
            s->requestSeq = r.seq;
            s->latchNs.append(r.latchDeadlineNs);
            while (s->latchNs.size() > s->credits)
                s->latchNs.removeFirst();
            break;
        }
        case vc::Type::FrameRelease: {
            vc::FrameRelease r;
            if (!r.decode(m.payload) || r.buffer >= vc::BufferCount)
                return;
            QMutexLocker lock(&s->mutex);
            s->released[r.buffer] = true; // a release of an older generation frees the slot too
            break;
        }
        case vc::Type::Grab: {
            vc::GrabRequest g;
            if (!g.decode(m.payload))
                return;
            // Through the interpreter thread: the commands the editor sent before the GRAB
            // are published to the view first (SV§8: the grab shows their effect).
            std::weak_ptr<Surface> weak = s;
            QMetaObject::invokeMethod(m_service, [svc = m_service, weak, g, shared = m_shared] {
                svc->publishViews();
                if (auto sp = weak.lock()) {
                    QMutexLocker lock(&sp->mutex);
                    sp->grabs.append({g.requestId, bool(g.flags & 1),
                                      g.width && g.height && g.width <= 16384 && g.height <= 16384 && !(g.flags & 1)
                                          ? QSize(int(g.width), int(g.height)) : QSize()});
                }
                shared->wake();
            }, Qt::QueuedConnection);
            return;
        }
        case vc::Type::Input: {
            const quint64 uid = s->uid;
            QMetaObject::invokeMethod(m_service, [svc = m_service, uid, p = m.payload] { svc->handleInput(uid, p); }, Qt::QueuedConnection);
            return;
        }
        case vc::Type::HubLogin: {
            vc::HubLoginResult r;
            r.status = 1;
            r.message = c.tcp ? QStringLiteral("refused over TCP: a remote renderer keeps its configured login (SL§8)")
                              : QStringLiteral("not available on the view channel in this version: the editor hands its login over at spawn (SL§8)");
            c.sender->send(vc::Type::HubLoginResult, 0, r.encode());
            return;
        }
        default:
            return;
        }
        m_shared->wake();
    }

    std::shared_ptr<Shared> m_shared;
    ViewService *m_service;
    int m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
#ifdef Q_OS_WIN
    QLocalServer *m_server = nullptr;
    QTcpServer *m_tcpServer = nullptr;
#endif
    int m_tcpFd = -1;
    quint16 m_tcpPort = 0;
    QSocketNotifier *m_tcpNotifier = nullptr;
    QHash<quint64, Conn> m_conns;
    quint64 m_nextConn = 0;
};

// --- the view render thread (SV§2.4) ------------------------------------------------------------

class ViewService::RenderThread : public QThread
{
public:
    explicit RenderThread(std::shared_ptr<Shared> shared) : m_shared(std::move(shared))
    {
        setObjectName(QStringLiteral("obc-view-render"));
#if QT_CONFIG(vulkan)
        const bool gl = m_shared->settings.rhi.compare(QLatin1String("gl"), Qt::CaseInsensitive) == 0
                     || qEnvironmentVariable("OBC_RHI").compare(QLatin1String("gl"), Qt::CaseInsensitive) == 0;
        if (!gl) {
            m_vulkan = m_shared->settings.vulkan;
            if (!m_vulkan) {
                m_ownVulkan = std::make_unique<QVulkanInstance>();
                vc::prepareInstance(m_ownVulkan.get());
                if (m_ownVulkan->create())
                    m_vulkan = m_ownVulkan.get();
                else
                    m_ownVulkan.reset();
            }
        }
#endif
    }
    ~RenderThread() override
    {
        {
            QMutexLocker lock(&m_shared->mutex);
            m_shared->stop = true;
            m_shared->cond.wakeAll();
        }
        wait();
    }
    bool waitReady(int ms)
    {
        QMutexLocker lock(&m_readyMutex);
        QDeadlineTimer d(ms);
        while (!m_ready)
            if (!m_readyCond.wait(&m_readyMutex, d))
                return false;
        return m_ok;
    }

protected:
    void run() override;

private:
    struct Buf {
#if QT_CONFIG(vulkan)
        vc::SharedImage image;
#endif
        QRhiTexture *texture = nullptr;
    };
    struct Slot {
        std::shared_ptr<Surface> s;
        std::unique_ptr<ViewRenderer> vr;
        std::shared_ptr<native::ViewFeed> feed;
        QRhiTexture *work = nullptr;
        QRhiRenderBuffer *ds = nullptr;
        QRhiTextureRenderTarget *rt = nullptr;
        QRhiRenderPassDescriptor *rp = nullptr;
        QSize workSize;
        quint32 transport = vc::Shm;
        quint32 generation = 0;
        bool awaitingAck = false;
        QSize alloc;
        qint64 smallerSinceNs = 0;
        std::array<Buf, vc::BufferCount> bufs;
        int memfd = -1;
        void *map = nullptr;
        quint64 mapSize = 0;
        quint32 stride = 0;
#if QT_CONFIG(vulkan)
        vc::HostBuffer host;
#endif
        bool hostImported = false;
        quint64 frameNumber = 0;
        bool firstFrame = true;
        // Program monitor.
        QRhiTexture *monitorTex = nullptr;
        qint64 monitorFrame = -1;
        qint64 lastMonitorNs = 0;
        qint64 lastViewNs = 0; // the last editor-view frame (on-air throttling)
        std::unique_ptr<vc::Blitter> blitter;
        // Grabs.
        bool grabbing = false;
        GrabWant grab;
        // Stats (SV§3.5 STATS).
        QList<float> cpuMs, gpuMs;
        quint32 frames = 0, skipped = 0;
        qint64 statsNs = 0;
        // Pacing (SV§2.4, §7): the wall time of the recent published frames, start to FRAME_READY.
        std::array<qint64, 32> costNs{};
        int costCount = 0, costNext = 0;
        qint64 expectedCostNs() const;
        bool wasVisible = true;
        QString status;
        // S6 `encoded` (SV§9): the stream encoder of this surface (its own thread).
        std::unique_ptr<videocodec::ViewStreamEncoder> stream;
    };

    bool createRhi();
    void syncSlots();
    void releaseSlot(Slot &slot);
    void releaseBuffers(Slot &slot);
    bool ensureWork(Slot &slot, QSize size);
    bool ensureBuffers(Slot &slot, QSize size, qint64 now);
    bool allocateBuffers(Slot &slot, QSize alloc);
    void serviceSlot(Slot &slot, qint64 now, bool *busy, qint64 *wakeAtNs);
    bool renderSlot(Slot &slot, QSize size, int buffer, quint64 inputSeq, quint64 requestSeq, qint64 now);
    void finishGrab(Slot &slot, const QImage &image, quint32 status);
    void sendStats(Slot &slot, qint64 now);
    void finishGpu();
    void collectDone();

    // Frames published by the completion thread (OffscreenAsync), for the slots' pacing and stats.
    struct Done {
        quint64 uid = 0;
        qint64 costNs = 0;
        float cpuMs = 0, gpuMs = 0;
    };
    struct DoneList {
        QMutex mutex;
        QList<Done> done;
    };

    std::shared_ptr<Shared> m_shared;
    QVulkanInstance *m_vulkan = nullptr;
#if QT_CONFIG(vulkan)
    std::unique_ptr<QVulkanInstance> m_ownVulkan;
#endif
    std::shared_ptr<void> m_rtDevice; // the device of ray-traced reflections (render/RtDevice.h); released after the QRhi
    std::unique_ptr<QRhi> m_rhi;
#if QT_CONFIG(vulkan)
    vc::VkContext m_vk;
#endif
    bool m_haveVk = false;
    OffscreenAsync m_async;
    std::shared_ptr<DoneList> m_done = std::make_shared<DoneList>();
    QHash<quint64, Slot *> m_slots;
    QMutex m_readyMutex;
    QWaitCondition m_readyCond;
    bool m_ready = false, m_ok = false;
    int m_monitors = 0;
};

bool ViewService::RenderThread::createRhi()
{
#if QT_CONFIG(vulkan)
    if (m_vulkan) {
        QRhiVulkanInitParams params;
        params.inst = m_vulkan;
        params.deviceExtensions = vc::shareDeviceExtensions();
        // No QRhi timestamps: its offscreen frames would wait for them; OffscreenAsync has its own.
        m_rhi.reset(render::createVulkanRhi(&params, {}, &m_rtDevice));
        if (m_rhi) {
            m_haveVk = m_vk.init(m_rhi.get());
            QString why;
            if (m_async.init(m_rhi.get(), &why))
                qCInfo(lcViewService) << "view frames complete asynchronously (CPU and GPU overlap)";
            else
                qCInfo(lcViewService).noquote() << "view frames are synchronous:" << why;
            return true;
        }
    }
#endif
    if (m_shared->settings.rhi.compare(QLatin1String("metal"), Qt::CaseInsensitive) == 0) {
        m_rhi.reset(render::createMetalRhi(QRhi::EnableTimestamps));
        return bool(m_rhi);
    }
    if (!m_shared->settings.fallback)
        return false;
    QRhiGles2InitParams params;
    QSurfaceFormat core = QSurfaceFormat::defaultFormat();
    core.setVersion(4, 1);
    core.setProfile(QSurfaceFormat::CoreProfile);
    params.format = core;
    params.fallbackSurface = m_shared->settings.fallback;
    m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params, QRhi::EnableTimestamps));
    return bool(m_rhi);
}

void ViewService::RenderThread::run()
{
    const bool ok = createRhi();
    {
        QMutexLocker lock(&m_shared->mutex);
        m_shared->gpuReady = ok;
        if (ok) {
            m_shared->gpu = QStringLiteral("%1 %2").arg(QString::fromLatin1(m_rhi->backendName()), QString::fromUtf8(m_rhi->driverInfo().deviceName));
#if QT_CONFIG(vulkan)
            if (m_haveVk) {
                m_shared->vulkan = true;
                m_shared->opaqueFd = m_vk.opaqueFd;
                m_shared->dmaBuf = m_vk.dmaBuf;
                m_shared->deviceUuid = m_vk.deviceUuid;
                m_shared->driverUuid = m_vk.driverUuid;
                m_shared->drmRenderDev = m_vk.drmRenderDev;
                m_shared->modifiers = m_vk.supportedModifiers(VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT);
            }
#endif
        }
    }
    {
        QMutexLocker lock(&m_readyMutex);
        m_ready = true;
        m_ok = ok;
        m_readyCond.wakeAll();
    }
    if (!ok)
        return;
    while (true) {
        {
            QMutexLocker lock(&m_shared->mutex);
            if (m_shared->stop)
                break;
            m_shared->wakeFlag = false;
        }
        syncSlots();
        collectDone();
        bool busy = false;
        qint64 wakeAtNs = 0; // the earliest deferred view frame start (SV§2.4)
        for (Slot *slot : std::as_const(m_slots))
            serviceSlot(*slot, native::steadyNowNs(), &busy, &wakeAtNs);
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->stop)
            break;
        if (!m_shared->wakeFlag) {
            qint64 waitNs = (busy ? 4 : 50) * 1'000'000LL;
            if (wakeAtNs)
                waitNs = std::clamp<qint64>(wakeAtNs - native::steadyNowNs(), 0, waitNs);
            if (waitNs > 0)
                m_shared->cond.wait(&m_shared->mutex, QDeadlineTimer(std::chrono::nanoseconds(waitNs), Qt::PreciseTimer));
        }
    }
    for (Slot *slot : std::as_const(m_slots)) {
        releaseSlot(*slot);
        delete slot;
    }
    m_slots.clear();
    m_async.shutdown();
    m_rhi.reset();
    m_rtDevice.reset();
}

void ViewService::RenderThread::syncSlots()
{
    QList<std::shared_ptr<Surface>> live;
    {
        QMutexLocker lock(&m_shared->mutex);
        live = m_shared->surfaces.values();
    }
    QSet<quint64> uids;
    for (const auto &s : live) {
        uids.insert(s->uid);
        if (!m_slots.contains(s->uid)) {
            auto *slot = new Slot;
            slot->s = s;
            slot->transport = s->transport == vc::Encoded ? quint32(vc::Encoded) : m_haveVk ? s->transport : quint32(vc::Shm);
            m_slots.insert(s->uid, slot);
            if (s->monitor && m_monitors++ == 0) {
                std::function<void(bool)> enable;
                {
                    QMutexLocker lock(&m_shared->mutex);
                    enable = m_shared->programEnable;
                }
                if (enable)
                    enable(true);
            }
        }
    }
    for (auto it = m_slots.begin(); it != m_slots.end();) {
        if (!uids.contains(it.key())) {
            if ((*it)->s->monitor && --m_monitors == 0) {
                std::function<void(bool)> enable;
                {
                    QMutexLocker lock(&m_shared->mutex);
                    enable = m_shared->programEnable;
                }
                if (enable)
                    enable(false);
            }
            releaseSlot(**it);
            delete *it;
            it = m_slots.erase(it);
        } else {
            ++it;
        }
    }
}

void ViewService::RenderThread::finishGpu()
{
    m_rhi->finish();
    m_async.drain(); // every deferred frame published before its resources change
    collectDone();
}

void ViewService::RenderThread::collectDone()
{
    QList<Done> done;
    {
        QMutexLocker lock(&m_done->mutex);
        done.swap(m_done->done);
    }
    for (const Done &d : std::as_const(done)) {
        Slot *slot = m_slots.value(d.uid);
        if (!slot)
            continue;
        slot->costNs[size_t(slot->costNext)] = d.costNs;
        slot->costNext = (slot->costNext + 1) % int(slot->costNs.size());
        slot->costCount = std::min(slot->costCount + 1, int(slot->costNs.size()));
        slot->cpuMs << d.cpuMs;
        slot->gpuMs << d.gpuMs;
    }
}

void ViewService::RenderThread::releaseSlot(Slot &slot)
{
    finishGpu();
    if (slot.feed)
        slot.feed->setWakeUp({});
    slot.vr.reset();
    slot.stream.reset(); // joins the encoder thread (its sink only holds the sender)
    releaseBuffers(slot);
    if (slot.blitter && slot.monitorTex)
        slot.blitter->forget(slot.monitorTex);
    slot.blitter.reset();
    delete slot.monitorTex;
    slot.monitorTex = nullptr;
    delete slot.rt;
    delete slot.rp;
    delete slot.ds;
    delete slot.work;
    slot.rt = nullptr;
    slot.rp = nullptr;
    slot.ds = nullptr;
    slot.work = nullptr;
}

void ViewService::RenderThread::releaseBuffers(Slot &slot)
{
    for (Buf &b : slot.bufs) {
        delete b.texture;
        b.texture = nullptr;
#if QT_CONFIG(vulkan)
        if (m_haveVk)
            b.image.destroy(m_vk);
#endif
    }
#if QT_CONFIG(vulkan)
    if (m_haveVk)
        slot.host.destroy(m_vk);
#endif
    slot.hostImported = false;
    if (slot.map)
        ::munmap(slot.map, size_t(slot.mapSize));
    slot.map = nullptr;
    if (slot.memfd >= 0)
        vc::closeShared(slot.memfd);
    slot.memfd = -1;
    slot.alloc = QSize();
}

bool ViewService::RenderThread::ensureWork(Slot &slot, QSize size)
{
    if (slot.work && slot.workSize == size)
        return true;
    finishGpu();
    if (slot.blitter && slot.monitorTex)
        slot.blitter->forget(slot.monitorTex);
    delete slot.rt;
    delete slot.ds;
    delete slot.work;
    slot.work = m_rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
    if (!slot.work->create())
        return false;
    slot.ds = m_rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1);
    slot.ds->create();
    QRhiTextureRenderTargetDescription desc{QRhiColorAttachment(slot.work)};
    desc.setDepthStencilBuffer(slot.ds);
    slot.rt = m_rhi->newTextureRenderTarget(desc);
    if (!slot.rp)
        slot.rp = slot.rt->newCompatibleRenderPassDescriptor();
    slot.rt->setRenderPassDescriptor(slot.rp);
    slot.workSize = size;
    if (slot.vr)
        slot.vr->markDirty();
    return slot.rt->create();
}

bool ViewService::RenderThread::allocateBuffers(Slot &slot, QSize alloc)
{
    if (slot.transport == vc::Encoded) {
        // SV§9: no shared buffers; the stream encoder sizes itself (a keyframe on resize).
        slot.generation++;
        slot.alloc = alloc;
        slot.awaitingAck = false;
        QMutexLocker lock(&slot.s->mutex);
        slot.s->released.fill(true);
        return true;
    }
    finishGpu();
    releaseBuffers(slot);
    slot.generation++;
    vc::SurfaceBuffers sb;
    sb.generation = slot.generation;
    sb.allocWidth = quint32(alloc.width());
    sb.allocHeight = quint32(alloc.height());
    QList<int> fds;
    QString error;
    bool ok = true;
#if QT_CONFIG(vulkan)
    if (m_haveVk && (slot.transport == vc::VkOpaqueFd || slot.transport == vc::DmaBuf)) {
        const vc::Handle handle = slot.transport == vc::VkOpaqueFd ? vc::Handle::OpaqueFd : vc::Handle::DmaBuf;
        sb.usage = quint32(vc::sharedImageUsage());
        sb.tiling = slot.transport == vc::DmaBuf ? quint32(VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT) : quint32(VK_IMAGE_TILING_OPTIMAL);
        for (int i = 0; i < vc::BufferCount && ok; ++i) {
            Buf &b = slot.bufs[size_t(i)];
            int fd = -1;
            ok = vc::createExportImage(m_vk, quint32(alloc.width()), quint32(alloc.height()), handle, slot.s->modifiers, &b.image, &fd, &error);
            if (!ok)
                break;
            fds << fd;
            b.texture = m_rhi->newTexture(QRhiTexture::RGBA8, alloc, 1, QRhiTexture::UsedAsTransferSource);
            ok = b.texture->createFrom({quint64(b.image.image), int(VK_IMAGE_LAYOUT_UNDEFINED)});
            vc::SurfaceBuffers::Buffer d;
            d.allocationSize = b.image.size;
            d.drmModifier = b.image.modifier;
            d.planes << vc::SurfaceBuffers::Plane{b.image.offset, b.image.rowPitch};
            sb.buffers << d;
        }
        if (!ok) {
            for (int fd : std::as_const(fds))
                vc::closeShared(fd);
            qCWarning(lcViewService).noquote() << "view buffers (" << vc::transportName(slot.transport) << "):" << error << "- falling back to shm";
            releaseBuffers(slot);
            slot.transport = vc::Shm;
            sb.buffers.clear();
            fds.clear();
            ok = true;
        }
    }
#endif
    if (slot.transport == vc::Shm) {
        slot.stride = quint32(alloc.width()) * 4;
        const quint64 one = quint64(slot.stride) * quint64(alloc.height());
        quint64 total = one * vc::BufferCount;
        total = (total + 65535) & ~quint64(65535);
        slot.mapSize = total;
        slot.memfd = vc::createMemfd("obc-view", total, &slot.map);
        if (slot.memfd < 0) {
            qCWarning(lcViewService) << "memfd for the view failed:" << std::strerror(errno);
            return false;
        }
#if QT_CONFIG(vulkan)
        if (m_haveVk) {
            QString why;
            slot.hostImported = vc::importHostPointer(m_vk, slot.map, total, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &slot.host, &why);
            if (!slot.hostImported)
                qCInfo(lcViewService).noquote() << "shm without host-memory import:" << why << "(one CPU copy per frame)";
        }
#endif
        for (int i = 0; i < vc::BufferCount; ++i) {
            vc::SurfaceBuffers::Buffer d;
            d.allocationSize = total;
            d.planes << vc::SurfaceBuffers::Plane{quint32(one * quint64(i)), slot.stride};
            sb.buffers << d;
        }
        fds << slot.memfd;
    }
    sb.count = quint32(sb.buffers.size());
    slot.alloc = alloc;
    slot.awaitingAck = true;
    {
        QMutexLocker lock(&slot.s->mutex);
        slot.s->released.fill(true);
        slot.s->ackArrived = false;
    }
    slot.s->sender->send(vc::Type::SurfaceBuffers, slot.s->id, sb.encode(), fds);
    if (slot.transport != vc::Shm)
        for (int fd : std::as_const(fds))
            vc::closeShared(fd);
    return true;
}

bool ViewService::RenderThread::ensureBuffers(Slot &slot, QSize size, qint64 now)
{
    const QSize need(int(vc::roundAlloc(quint32(size.width()))), int(vc::roundAlloc(quint32(size.height()))));
    QSize alloc = slot.alloc;
    if (alloc.isEmpty() || need.width() > alloc.width() || need.height() > alloc.height()) {
        alloc = alloc.isEmpty() ? need : alloc.expandedTo(need);
        slot.smallerSinceNs = 0;
        return allocateBuffers(slot, alloc);
    }
    if (need != alloc) {
        // Shrink only after 2 s at a smaller size (SV§2.5).
        if (!slot.smallerSinceNs)
            slot.smallerSinceNs = now;
        else if (now - slot.smallerSinceNs > 2'000'000'000) {
            slot.smallerSinceNs = 0;
            return allocateBuffers(slot, need);
        }
    } else {
        slot.smallerSinceNs = 0;
    }
    return true;
}

qint64 ViewService::RenderThread::Slot::expectedCostNs() const
{
    // The 75th percentile of the last 32 frames plus 1 ms [I]: started that long before the latch
    // deadline, a frame makes it unless it is clearly slower than its predecessors (measured in
    // the virtual KWin on NB-2: p90 + 1 ms gave the same misses and ~3 ms more latency, p50 + 0.5 ms
    // more misses).
    if (!costCount)
        return std::numeric_limits<qint64>::max() / 4; // unknown yet: start at once
    std::array<qint64, 32> c = costNs;
    const auto end = c.begin() + costCount;
    const auto nth = c.begin() + std::min(costCount - 1, (costCount * 3) / 4);
    std::nth_element(c.begin(), nth, end);
    return *nth + 1'000'000;
}

void ViewService::RenderThread::serviceSlot(Slot &slot, qint64 now, bool *busy, qint64 *wakeAtNs)
{
    Surface &s = *slot.s;
    QSize size;
    bool visible, dirty, interactionChanged, ackArrived;
    int credits;
    quint32 ackGen = 0, ackStatus = 0;
    std::shared_ptr<native::ViewFeed> feed;
    ViewInteraction interaction;
    quint64 inputSeq, requestSeq, latchNs;
    int freeBuffer = -1;
    {
        QMutexLocker lock(&s.mutex);
        size = s.size;
        visible = s.visible;
        dirty = s.dirty;
        credits = s.credits;
        feed = s.feed;
        interaction = s.interaction;
        interactionChanged = s.interactionChanged;
        s.interactionChanged = false;
        inputSeq = s.lastInputSeq;
        requestSeq = s.requestSeq;
        latchNs = s.latchNs.isEmpty() ? 0 : s.latchNs.first();
        ackArrived = s.ackArrived;
        ackGen = s.ackGeneration;
        ackStatus = s.ackStatus;
        if (!slot.grabbing && !s.grabs.isEmpty()) {
            slot.grab = s.grabs.takeFirst();
            slot.grabbing = true;
        }
        for (int i = 0; i < vc::BufferCount; ++i)
            if (s.released[size_t(i)]) {
                freeBuffer = i;
                break;
            }
    }
    // The view's feed (a bind or a rebind).
    if (!s.monitor && feed != slot.feed) {
        finishGpu();
        if (slot.feed)
            slot.feed->setWakeUp({});
        slot.vr.reset();
        slot.feed = feed;
        if (feed) {
            slot.vr = std::make_unique<ViewRenderer>(m_rhi.get(), feed);
            if (!slot.vr->isValid()) {
                qCWarning(lcViewService).noquote() << "view renderer:" << slot.vr->error();
                slot.vr.reset();
            }
            std::weak_ptr<Shared> weak = m_shared;
            feed->setWakeUp([weak] {
                if (auto sh = weak.lock())
                    sh->wake();
            });
        }
        dirty = true;
    }
    if (slot.vr && interactionChanged)
        slot.vr->setInteraction(interaction);
    if (slot.vr)
        slot.vr->setOnAir(m_shared->onAir.load(std::memory_order_relaxed)); // no plugin editing overlays on air (PRB§7.1)
    const bool encoded = slot.transport == vc::Encoded;
    if (encoded) {
        freeBuffer = 0; // no buffers to release (SV§9)
        latchNs = 0;    // the editor's clock is another machine's: no latch pacing
        if (!slot.stream) {
            const ViewServiceSettings &st = m_shared->settings;
            videocodec::StreamEncoderSettings es;
            es.encoder = st.streamEncoder;
            es.bitrate = st.streamBitrate;
            es.stillDelayMs = st.stillDelayMs;
            std::shared_ptr<Sender> sender = s.sender;
            const quint32 id = s.id;
            slot.stream = std::make_unique<videocodec::ViewStreamEncoder>(
                es,
                [sender, id](const videocodec::StreamFrameMeta &m, const videocodec::StreamPacket &p) {
                    vc::FrameReady fr;
                    fr.generation = m.generation;
                    fr.buffer = 0;
                    fr.contentWidth = quint32(m.content.width());
                    fr.contentHeight = quint32(m.content.height());
                    fr.frameNumber = m.frameNumber;
                    fr.requestSeq = m.requestSeq;
                    fr.lastInputSeq = m.lastInputSeq;
                    fr.sceneTime = m.sceneTime;
                    fr.flags = m.flags | (p.still ? quint32(vc::FrameReady::Still) : 0u)
                             | (p.codec == videocodec::StreamCodec::None ? quint32(vc::FrameReady::Skipped) : 0u);
                    fr.renderCpuUs = m.renderCpuUs;
                    fr.gpuUs = m.gpuUs;
                    fr.codec = quint32(p.codec); // 0 (skipped): no packet
                    fr.keyframe = p.keyframe ? 1 : 0;
                    fr.packet = p.data;
                    fr.encodeUs = quint32(std::min<qint64>(p.encodeUs, 0xffffffff));
                    sender->send(vc::Type::FrameReady, id, fr.encode());
                },
                [sender] { return sender->queued(); });
        }
    }
    if (slot.awaitingAck && ackArrived && ackGen == slot.generation) {
        slot.awaitingAck = false;
        if (ackStatus != 0) {
            // SV§3.4: the editor could not import: the next transport.
#if QT_CONFIG(vulkan)
            const bool dmabuf = m_haveVk && m_vk.dmaBuf;
#else
            const bool dmabuf = false;
#endif
            const quint32 next = slot.transport == vc::VkOpaqueFd && dmabuf && !s.modifiers.isEmpty() ? quint32(vc::DmaBuf) : quint32(vc::Shm);
            qCWarning(lcViewService).noquote() << "the editor could not import" << vc::transportName(slot.transport) << "buffers (status" << ackStatus
                                               << "): falling back to" << vc::transportName(next);
            slot.transport = next;
            slot.alloc = QSize();
        }
    }
    if (visible && !slot.wasVisible)
        dirty = true;
    slot.wasVisible = visible;
    if (size.isEmpty())
        return;
    const bool grabWaiting = slot.grabbing;
    if (!visible && !grabWaiting)
        return;
    if (!s.monitor && !slot.vr) {
        if (grabWaiting)
            finishGrab(slot, QImage(), 1);
        return;
    }
    // Monitor: every new program frame (woken by programFrameArrived), or at most
    // programMonitorFps when set (SV§6.2).
    bool monitorNew = false;
    if (s.monitor) {
        m_shared->monitorBound.store(true, std::memory_order_relaxed);
        const int fps = m_shared->settings.programMonitorFps;
        const qint64 interval = fps > 0 ? 1'000'000'000LL / fps : 0;
        if (now - slot.lastMonitorNs >= interval) {
            std::function<QImage(qint64 *)> latest;
            {
                QMutexLocker lock(&m_shared->mutex);
                latest = m_shared->programLatest;
            }
            qint64 frame = -1;
            if (latest) {
                const QImage img = latest(&frame);
                monitorNew = frame != slot.monitorFrame && !img.isNull();
            }
        }
        *busy = true; // the program keeps changing: poll
    }
    const bool wants = dirty || slot.firstFrame || (slot.vr && slot.vr->wantsFrame(now)) || monitorNew || slot.alloc.isEmpty();
    if (!wants && !grabWaiting)
        return;
    if (!s.monitor && !grabWaiting && !slot.firstFrame && m_shared->onAir.load(std::memory_order_relaxed)) {
        // SV§2.4: on air the editor views pause (onAirMaxFps 0: the last frame stays) or run
        // at onAirMaxFps, leaving the GPU to the program; the monitor keeps its own rate.
        const int fps = m_shared->settings.onAirMaxFps;
        if (fps <= 0)
            return; // setOnAir(false) wakes the thread; the dirty flag is kept
        const qint64 at = slot.lastViewNs + 1'000'000'000LL / fps;
        if (now < at) {
            *wakeAtNs = *wakeAtNs ? std::min(*wakeAtNs, at) : at;
            return;
        }
    }
    if (!ensureBuffers(slot, size, now))
        return;
    const bool canPublish = credits > 0 && freeBuffer >= 0 && !slot.awaitingAck && !slot.alloc.isEmpty();
    if (!canPublish && !grabWaiting) {
        if (credits > 0 && freeBuffer < 0)
            ++slot.skipped; // SV§3.5: no buffer free, the view skips its turn
        *busy = *busy || (credits > 0 && slot.awaitingAck);
        return;
    }
    if (canPublish && !grabWaiting && latchNs && !s.monitor) {
        // SV§2.4 / §7 pacing: the frame starts as late as still makes the editor's latch
        // deadline (latch − the expected frame time), so the input that arrives until then is in
        // it — as the in-process view starts at the vblank instead of right after the last present.
        const qint64 startAt = qint64(latchNs) - slot.expectedCostNs();
        if (startAt > now) {
            *wakeAtNs = *wakeAtNs ? std::min(*wakeAtNs, startAt) : startAt;
            return;
        }
    }
    if (canPublish) {
        // The input that arrived until now is in this frame; a later one marks the view dirty again.
        QMutexLocker lock(&s.mutex);
        inputSeq = s.lastInputSeq;
        requestSeq = s.requestSeq;
        s.dirty = false;
    }
    if (!renderSlot(slot, size, canPublish ? freeBuffer : -1, inputSeq, requestSeq, now)) {
        if (canPublish) {
            QMutexLocker lock(&s.mutex);
            s.dirty = true;
        }
        return;
    }
    if (canPublish) {
        QMutexLocker lock(&s.mutex);
        s.credits = std::max(0, s.credits - 1);
        if (!s.latchNs.isEmpty())
            s.latchNs.removeFirst();
        if (!encoded)
            s.released[size_t(freeBuffer)] = false;
    }
    slot.firstFrame = false;
    if (!s.monitor) {
        slot.lastViewNs = now;
        m_shared->viewFrames.fetch_add(1, std::memory_order_relaxed);
    }
    if (slot.vr) {
        const native::ViewState st = slot.vr->viewState();
        const QRect fr = slot.vr->frameRectInView();
        {
            QMutexLocker lock(&s.mutex);
            s.viewState = st;
            s.frameRect = fr;
        }
        // NV§6.3: the "Approximate: …" line of the shown frame (empty = exact).
        const QString status = slot.vr->statusLine();
        if (status != slot.status) {
            slot.status = status;
            s.sender->send(vc::Type::Status, s.id, vc::StatusMsg{status}.encode());
        }
    }
    if (slot.grabbing || (slot.vr && slot.vr->wantsFrame(now)))
        *busy = true;
    if (m_shared->settings.stats)
        sendStats(slot, now);
}

bool ViewService::RenderThread::renderSlot(Slot &slot, QSize size, int buffer, quint64 inputSeq, quint64 requestSeq, qint64 now)
{
    Surface &s = *slot.s;
    if (!ensureWork(slot, size))
        return false;
    // At most one other frame in flight: waits when the one before last still runs (SV§2.4).
    const int token = m_async.prepareFrame();
    QElapsedTimer cpu;
    cpu.start();
    QRhiCommandBuffer *cb = nullptr;
    if (m_rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
        return false;
    if (m_haveVk)
        m_async.beginTimestamps(cb, token);
    if (slot.grabbing && slot.vr && !slot.vr->grabPending())
        slot.vr->requestGrab(slot.grab.overlays, slot.grab.size);
    QImage monitorImage;
    if (s.monitor) {
        std::function<QImage(qint64 *)> latest;
        {
            QMutexLocker lock(&m_shared->mutex);
            latest = m_shared->programLatest;
        }
        qint64 frame = -1;
        if (latest)
            monitorImage = latest(&frame);
        slot.monitorFrame = frame;
        slot.lastMonitorNs = now;
        QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
        if (!monitorImage.isNull()) {
            const QImage img = monitorImage.convertToFormat(QImage::Format_RGBA8888);
            if (!slot.monitorTex || slot.monitorTex->pixelSize() != img.size()) {
                if (slot.blitter && slot.monitorTex)
                    slot.blitter->forget(slot.monitorTex);
                delete slot.monitorTex;
                slot.monitorTex = m_rhi->newTexture(QRhiTexture::RGBA8, img.size());
                slot.monitorTex->create();
            }
            u->uploadTexture(slot.monitorTex, img);
        }
        if (!slot.blitter)
            slot.blitter = std::make_unique<vc::Blitter>(m_rhi.get());
        const bool draw = slot.monitorTex && slot.blitter->prepare(u, slot.rp, slot.monitorTex, QRectF(0, 0, 1, 1), true, s.monitorSignal.load(), s.monitorUnshaped.load());
        cb->beginPass(slot.rt, QColor::fromRgbF(0, 0, 0, 1), {1.0f, 0}, u);
        if (draw)
            slot.blitter->draw(cb, size);
        cb->endPass();
    } else {
        slot.vr->frame(cb, slot.rt, slot.work, size, now);
    }
    // Into the shared buffer (SV§4).
    bool readbackShm = false;
    QRhiReadbackResult readback;
    const bool encoded = slot.transport == vc::Encoded;
    if (buffer >= 0 && encoded) {
        // SV§9: read back, then the stream encoder (conversion + H.264 on its thread).
        QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
        u->readBackTexture(QRhiReadbackDescription(slot.work), &readback);
        cb->resourceUpdate(u);
    } else if (buffer >= 0) {
#if QT_CONFIG(vulkan)
        if (m_haveVk && slot.transport != vc::Shm) {
            Buf &b = slot.bufs[size_t(buffer)];
            cb->beginExternal();
            VkCommandBuffer vcb = static_cast<const QRhiVulkanCommandBufferNativeHandles *>(cb->nativeHandles())->commandBuffer;
            // The previous contents are discarded: no acquire from the editor needed (SV§4.1).
            vc::imageBarrier(m_vk, vcb, b.image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_QUEUE_FAMILY_IGNORED,
                             VK_QUEUE_FAMILY_IGNORED, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT);
            cb->endExternal();
            b.texture->setNativeLayout(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
            QRhiTextureCopyDescription d;
            d.setPixelSize(size);
            u->copyTexture(b.texture, slot.work, d);
            cb->resourceUpdate(u);
            cb->beginExternal();
            vcb = static_cast<const QRhiVulkanCommandBufferNativeHandles *>(cb->nativeHandles())->commandBuffer;
            // Release to the editor's queue (VK_QUEUE_FAMILY_EXTERNAL) in SHADER_READ_ONLY_OPTIMAL.
            vc::imageBarrier(m_vk, vcb, b.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                             m_vk.gfxFamily, VK_QUEUE_FAMILY_EXTERNAL, VK_ACCESS_TRANSFER_WRITE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
            cb->endExternal();
            b.texture->setNativeLayout(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        } else if (m_haveVk && slot.hostImported) {
            // shm: the GPU writes straight into the memfd pages (SV§4.3).
            QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
            cb->resourceUpdate(u); // flushes QRhi's own commands first
            cb->beginExternal();
            VkCommandBuffer vcb = static_cast<const QRhiVulkanCommandBufferNativeHandles *>(cb->nativeHandles())->commandBuffer;
            const auto nt = slot.work->nativeTexture();
            const VkImage img = VkImage(nt.object);
            const VkImageLayout layout = VkImageLayout(nt.layout);
            vc::imageBarrier(m_vk, vcb, img, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
                             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy region{};
            region.bufferOffset = VkDeviceSize(quint64(slot.stride) * quint64(slot.alloc.height()) * quint64(buffer));
            region.bufferRowLength = slot.stride / 4;
            region.bufferImageHeight = quint32(slot.alloc.height());
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {quint32(size.width()), quint32(size.height()), 1};
            m_vk.df->vkCmdCopyImageToBuffer(vcb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot.host.buffer, 1, &region);
            VkMemoryBarrier mb{};
            mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            m_vk.df->vkCmdPipelineBarrier(vcb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
            cb->endExternal();
            slot.work->setNativeLayout(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        } else
#endif
        {
            QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
            u->readBackTexture(QRhiReadbackDescription(slot.work), &readback);
            cb->resourceUpdate(u);
            readbackShm = true;
        }
    }
    if (m_haveVk)
        m_async.endTimestamps(cb, token);
    vc::FrameReady fr;
    if (buffer >= 0) {
        fr.generation = slot.generation;
        fr.buffer = quint32(buffer);
        fr.contentWidth = quint32(size.width());
        fr.contentHeight = quint32(size.height());
        fr.frameNumber = ++slot.frameNumber;
        fr.requestSeq = requestSeq;
        fr.lastInputSeq = inputSeq;
        fr.flags = slot.vr && !slot.vr->statusLine().isEmpty() ? 1 : 0;
    }
    // A published frame without a CPU step after the GPU (no read-back, no grab) completes
    // asynchronously: FRAME_READY leaves from the completion thread once the GPU finished it
    // (SV§3.5, §4.1) while this thread goes on with the next frame.
    const bool defer = buffer >= 0 && !readbackShm && !encoded && !slot.grabbing;
    double gpuMs = 0;
    bool deferred = false;
    if (defer) {
        const double cpuMs = cpu.nsecsElapsed() / 1e6;
        fr.renderCpuUs = quint32(cpuMs * 1000);
        auto publish = [sender = s.sender, id = s.id, fr, uid = s.uid, startNs = now, cpuMs, done = m_done,
                        weak = std::weak_ptr<Shared>(m_shared)](double gpu) mutable {
            fr.gpuUs = quint32(std::max(0.0, gpu) * 1000);
            sender->send(vc::Type::FrameReady, id, fr.encode());
            {
                QMutexLocker lock(&done->mutex);
                done->done.append({uid, native::steadyNowNs() - startNs, float(cpuMs), float(gpu)});
            }
            if (auto sh = weak.lock())
                sh->wake();
        };
        deferred = m_async.endFrame(m_rhi.get(), token, true, std::move(publish), &gpuMs);
    } else {
        m_async.endFrame(m_rhi.get(), token, false, {}, &gpuMs); // waits for the GPU (and every earlier frame's FRAME_READY)
    }
    if (!m_haveVk)
        gpuMs = cb->lastCompletedGpuTime() * 1000.0;
    if (readbackShm && slot.map) {
        // Without host-memory import: one copy into the memfd (SV§4.3).
        const int w = readback.pixelSize.width(), h = readback.pixelSize.height();
        const uchar *src = reinterpret_cast<const uchar *>(readback.data.constData());
        uchar *dst = static_cast<uchar *>(slot.map) + quint64(slot.stride) * quint64(slot.alloc.height()) * quint64(buffer);
        const bool flip = m_rhi->isYUpInFramebuffer();
        for (int y = 0; y < h; ++y)
            std::memcpy(dst + quint64(y) * slot.stride, src + quint64(flip ? h - 1 - y : y) * quint64(w) * 4, size_t(w) * 4);
    }
    if (slot.vr)
        slot.vr->frameSubmitted(native::steadyNowNs());
    if (buffer >= 0) {
        ++slot.frames;
        if (!deferred) {
            const double cpuMs = cpu.nsecsElapsed() / 1e6;
            fr.renderCpuUs = quint32(cpuMs * 1000);
            fr.gpuUs = quint32(std::max(0.0, gpuMs) * 1000);
            if (encoded) {
                const int w = readback.pixelSize.width(), h = readback.pixelSize.height();
                QImage img(reinterpret_cast<const uchar *>(readback.data.constData()), w, h, qsizetype(w) * 4, QImage::Format_RGBA8888);
                if (readback.format == QRhiTexture::BGRA8)
                    img = img.rgbSwapped();
                img = m_rhi->isYUpInFramebuffer() ? img.flipped(Qt::Vertical) : img.copy();
                videocodec::StreamFrameMeta meta;
                meta.generation = fr.generation;
                meta.frameNumber = fr.frameNumber;
                meta.requestSeq = fr.requestSeq;
                meta.lastInputSeq = fr.lastInputSeq;
                meta.sceneTime = fr.sceneTime;
                meta.flags = fr.flags;
                meta.renderCpuUs = fr.renderCpuUs;
                meta.gpuUs = fr.gpuUs;
                meta.content = size;
                if (slot.stream && !img.isNull())
                    slot.stream->submit(std::move(img), meta);
            } else {
                s.sender->send(vc::Type::FrameReady, s.id, fr.encode());
            }
            slot.costNs[size_t(slot.costNext)] = native::steadyNowNs() - now;
            slot.costNext = (slot.costNext + 1) % int(slot.costNs.size());
            slot.costCount = std::min(slot.costCount + 1, int(slot.costNs.size()));
            slot.cpuMs << float(cpuMs);
            slot.gpuMs << float(gpuMs);
        }
    }
    if (slot.grabbing) {
        if (s.monitor) {
            finishGrab(slot, monitorImage.convertToFormat(QImage::Format_RGBA8888), monitorImage.isNull() ? 1 : 0);
        } else {
            QImage img;
            if (slot.vr->takeGrab(&img))
                finishGrab(slot, img.convertToFormat(QImage::Format_RGBA8888), img.isNull() ? 1 : 0);
        }
    }
    return true;
}

void ViewService::RenderThread::finishGrab(Slot &slot, const QImage &image, quint32 status)
{
    vc::GrabResult r;
    r.requestId = slot.grab.requestId;
    r.status = status;
    QList<int> fds;
    int fd = -1;
    if (!image.isNull() && slot.s->sender->tcp) {
        // S6: no descriptors over TCP; the image inline, lossless (QOI).
        r.width = quint32(image.width());
        r.height = quint32(image.height());
        r.stride = quint32(image.width()) * 4;
        r.inlineCodec = quint32(videocodec::StreamCodec::Qoi);
        r.inlineData = videocodec::qoiEncode(image.constBits(), image.width(), image.height(), image.bytesPerLine());
    } else if (!image.isNull()) {
        r.width = quint32(image.width());
        r.height = quint32(image.height());
        r.stride = quint32(image.width()) * 4;
        void *map = nullptr;
        const quint64 size = quint64(r.stride) * r.height;
        fd = vc::createMemfd("obc-view-grab", std::max<quint64>(size, 1), &map);
        if (fd >= 0) {
            for (int y = 0; y < image.height(); ++y)
                std::memcpy(static_cast<uchar *>(map) + quint64(y) * r.stride, image.constScanLine(y), r.stride);
            ::munmap(map, size_t(std::max<quint64>(size, 1)));
            fds << fd;
        } else {
            r.status = 2;
        }
    }
    slot.s->sender->send(vc::Type::GrabResult, slot.s->id, r.encode(), fds);
    if (fd >= 0)
        vc::closeShared(fd);
    slot.grabbing = false;
}

void ViewService::RenderThread::sendStats(Slot &slot, qint64 now)
{
    if (!slot.statsNs)
        slot.statsNs = now;
    if (now - slot.statsNs < 1'000'000'000)
        return;
    slot.statsNs = now;
    auto pct = [](QList<float> v, double p) {
        if (v.isEmpty())
            return 0.f;
        std::sort(v.begin(), v.end());
        return v[qsizetype(std::min<double>(double(v.size() - 1), p * double(v.size())))];
    };
    vc::StatsMsg m;
    m.frames = slot.frames;
    m.skipped = slot.skipped;
    m.renderP50 = pct(slot.cpuMs, 0.5);
    m.renderP99 = pct(slot.cpuMs, 0.99);
    m.gpuP50 = pct(slot.gpuMs, 0.5);
    m.gpuP99 = pct(slot.gpuMs, 0.99);
    slot.s->sender->send(vc::Type::Stats, slot.s->id, m.encode());
    slot.frames = slot.skipped = 0;
    slot.cpuMs.clear();
    slot.gpuMs.clear();
}

// --- ViewService ----------------------------------------------------------------------------------

ViewService::ViewService(const ViewServiceSettings &settings, QObject *parent) : QObject(parent), m_shared(std::make_shared<Shared>())
{
    m_shared->settings = settings;
    if (m_shared->settings.socketPath.isEmpty()) {
        m_shared->settings.socketPath = vc::defaultSocketPath(settings.instance);
        m_defaultPath = true;
    }
}

ViewService::~ViewService()
{
    stop();
}

bool ViewService::start(QString *error)
{
    if (m_started)
        return true;
    m_render = std::make_unique<RenderThread>(m_shared);
    m_render->start();
    if (!m_render->waitReady(20000)) {
        if (error)
            *error = QStringLiteral("no GPU for the view render thread");
        m_render.reset();
        return false;
    }
    m_io = std::make_unique<Io>(m_shared, this);
    QString why;
    if (!m_io->listen(&why)) {
        // The default endpoint belongs to another renderer (a second one on the same
        // instance, tests on free ports): a per-process path, announced by the capability.
        const QString fallback = vc::defaultSocketPath(m_shared->settings.instance).replace(QLatin1String(".view"),
                                                                                             QStringLiteral("-%1.view").arg(::getpid()));
        if (!m_defaultPath || m_shared->settings.socketPath == fallback) {
            if (error)
                *error = why;
            m_io.reset();
            m_render.reset();
            return false;
        }
        qCInfo(lcViewService).noquote() << why << "- using" << fallback;
        m_shared->settings.socketPath = fallback;
        if (!m_io->listen(error)) {
            m_io.reset();
            m_render.reset();
            return false;
        }
    }
    if (!m_io->listenTcp(&why)) {
        if (error)
            *error = QStringLiteral("view port: %1").arg(why);
        m_io.reset();
        m_render.reset();
        return false;
    }
    m_ioThread = new QThread;
    m_ioThread->setObjectName(QStringLiteral("obc-view-io"));
    m_io->moveToThread(m_ioThread);
    m_ioThread->start();
    QMetaObject::invokeMethod(m_io.get(), [io = m_io.get()] { io->begin(); }, Qt::BlockingQueuedConnection);
    m_started = true;
    qCInfo(lcViewService).noquote() << "view channel on" << m_shared->settings.socketPath << "-" << gpuDescription();
    return true;
}

void ViewService::stop()
{
    if (!m_started)
        return;
    m_started = false;
    m_bound.clear(); // controllers end their drags
    if (m_io) {
        QMetaObject::invokeMethod(m_io.get(), [io = m_io.get(), t = QThread::currentThread()] {
            io->shutdown();
            io->moveToThread(t);
        }, Qt::BlockingQueuedConnection);
        m_ioThread->quit();
        m_ioThread->wait();
        delete m_ioThread;
        m_ioThread = nullptr;
        m_io.reset();
    }
    {
        QMutexLocker lock(&m_shared->mutex);
        m_shared->surfaces.clear();
    }
    m_render.reset();
}

QString ViewService::socketPath() const
{
    return m_shared->settings.socketPath;
}

quint16 ViewService::tcpPort() const
{
    return m_io ? m_io->tcpPort() : 0;
}

void ViewService::setClientPeer(quint64 client, const QString &address)
{
    QMutexLocker lock(&m_shared->mutex);
    if (address.isEmpty())
        m_shared->peers.remove(client);
    else
        m_shared->peers.insert(client, address);
}

QString ViewService::gpuDescription() const
{
    QMutexLocker lock(&m_shared->mutex);
    QStringList t;
    if (m_shared->opaqueFd)
        t << vc::transportName(vc::VkOpaqueFd);
    if (m_shared->dmaBuf)
        t << QStringLiteral("dmabuf");
    t << QStringLiteral("shm");
    if (m_shared->settings.tcpPort >= 0 && !m_shared->settings.tcpListen.isEmpty())
        t << QStringLiteral("encoded");
    return QStringLiteral("%1 (%2)").arg(m_shared->gpu, t.join(QStringLiteral(", ")));
}

void ViewService::setClientToken(quint64 client, const QString &token)
{
    QMutexLocker lock(&m_shared->mutex);
    for (auto it = m_shared->tokens.begin(); it != m_shared->tokens.end();)
        it = it.value() == client ? m_shared->tokens.erase(it) : std::next(it);
    if (!token.isEmpty())
        m_shared->tokens.insert(token, client);
}

void ViewService::removeClient(quint64 client)
{
    setClientToken(client, QString());
    setClientPeer(client, QString());
    if (m_io)
        QMetaObject::invokeMethod(m_io.get(), [io = m_io.get(), client] { io->closeClient(client); }, Qt::QueuedConnection);
}

QString ViewService::bindSurface(const QString &token, quint64 client, int editor, native::ViewHost *host, std::shared_ptr<native::ViewFeed> feed)
{
    int instance = 0;
    quint32 tokenClient = 0, id = 0;
    if (!vc::parseSurfaceToken(token, &instance, &tokenClient, &id) || instance != m_shared->settings.instance || tokenClient != client)
        return QStringLiteral("invalid window handle");
    std::shared_ptr<Surface> s;
    {
        QMutexLocker lock(&m_shared->mutex);
        for (const auto &x : std::as_const(m_shared->surfaces))
            if (x->token == token)
                s = x;
    }
    if (!s)
        return QStringLiteral("invalid window handle");
    // One surface per editor, one editor per surface.
    unbindEditor(editor);
    for (auto it = m_bound.begin(); it != m_bound.end();)
        it = it->second->surface == s ? m_bound.erase(it) : std::next(it);
    {
        QMutexLocker lock(&s->mutex);
        s->editor = editor;
        s->feed = s->monitor ? nullptr : feed;
        s->dirty = true;
    }
    if (!s->monitor) {
        auto b = std::make_unique<Bound>();
        b->surface = s;
        b->editor = editor;
        b->sink = std::make_unique<Sink>(s, m_shared);
        b->controller = std::make_unique<ViewController>(host, b->sink.get());
        QSize size;
        {
            QMutexLocker lock(&s->mutex);
            size = s->size;
        }
        if (host && !size.isEmpty())
            host->viewResized(size);
        m_bound[s->uid] = std::move(b);
    }
    m_shared->wake();
    return {};
}

void ViewService::unbindEditor(int editor)
{
    for (auto it = m_bound.begin(); it != m_bound.end();) {
        if (it->second->editor == editor) {
            {
                QMutexLocker lock(&it->second->surface->mutex);
                it->second->surface->feed.reset();
                it->second->surface->editor = 0;
            }
            it = m_bound.erase(it);
        } else {
            ++it;
        }
    }
    // A monitor surface (no controller).
    QMutexLocker lock(&m_shared->mutex);
    for (const auto &s : std::as_const(m_shared->surfaces)) {
        QMutexLocker sl(&s->mutex);
        if (s->monitor && s->editor == editor)
            s->editor = 0;
    }
}

bool ViewService::editorSurface(int editor, quint32 *surface, QSize *size) const
{
    QMutexLocker lock(&m_shared->mutex);
    for (const auto &s : std::as_const(m_shared->surfaces)) {
        QMutexLocker sl(&s->mutex);
        if (s->editor == editor) {
            if (surface)
                *surface = s->id;
            if (size)
                *size = s->size;
            return true;
        }
    }
    return false;
}

bool ViewService::execShortcut(int editor, int action, const QString &phase)
{
    for (auto &[uid, b] : m_bound)
        if (b->editor == editor)
            return b->controller->execShortcut(action, phase);
    return false;
}

void ViewService::setProgramSource(std::function<QImage(qint64 *)> latest, std::function<void(bool)> enable)
{
    QMutexLocker lock(&m_shared->mutex);
    m_shared->programLatest = std::move(latest);
    m_shared->programEnable = std::move(enable);
}

void ViewService::programFrameArrived()
{
    if (m_shared->monitorBound.load(std::memory_order_relaxed))
        m_shared->wake();
}

void ViewService::setOnAir(bool on)
{
    if (m_shared->onAir.exchange(on) != on)
        m_shared->wake(); // off air: the paused views catch up at once
}

bool ViewService::onAir() const
{
    return m_shared->onAir.load();
}

quint64 ViewService::viewFramesRendered() const
{
    return m_shared->viewFrames.load();
}

int ViewService::surfaceCount() const
{
    QMutexLocker lock(&m_shared->mutex);
    return int(m_shared->surfaces.size());
}

int ViewService::connectionCount() const
{
    QMutexLocker lock(&m_shared->mutex);
    return m_shared->connections;
}

void ViewService::setPublisher(std::function<void()> publish)
{
    m_publish = std::move(publish);
}

void ViewService::publishViews()
{
    if (m_publish)
        m_publish();
}

void ViewService::handleSurfaceGone(quint64 uid)
{
    m_bound.erase(uid);
}

void ViewService::handleResize(quint64 uid, QSize size)
{
    auto it = m_bound.find(uid);
    if (it != m_bound.end() && it->second->controller->host())
        it->second->controller->host()->viewResized(size); // DROP / UNPROJECT use it (SG§5.2)
}

void ViewService::handleInput(quint64 uid, const QByteArray &payload)
{
    vc::Input in;
    if (!in.decode(payload))
        return;
    auto it = m_bound.find(uid);
    if (it == m_bound.end())
        return;
    Bound &b = *it->second;
    ViewController &c = *b.controller;
    c.setOnAir(m_shared->onAir.load(std::memory_order_relaxed)); // plugins get no mouse events on air (PRB§8.1)
    Qt::KeyboardModifiers mods;
    if (in.modifiers & 1)
        mods |= Qt::ShiftModifier;
    if (in.modifiers & 2)
        mods |= Qt::ControlModifier;
    if (in.modifiers & 4)
        mods |= Qt::AltModifier;
    if (in.modifiers & 8)
        mods |= Qt::MetaModifier;
    if (in.modifiers & 16) // OBC addition: the key came from the keypad
        mods |= Qt::KeypadModifier;
    QElapsedTimer handled;
    handled.start();
    const QPointF p(in.x, in.y);
    const auto buttons = Qt::MouseButtons::fromInt(int(in.buttons & 7));
    const auto button = Qt::MouseButton(in.button & 7);
    switch (in.kind) {
    case vc::Input::Move: c.mouseMove(p, buttons, mods); break;
    case vc::Input::Press: c.mousePress(p, button, buttons, mods); break;
    case vc::Input::Release: c.mouseRelease(p, button, buttons, mods); break;
    case vc::Input::DoubleClick: c.doubleClick(p, button, mods); break;
    case vc::Input::Wheel: c.wheel(p, QPoint(in.angleDeltaX, in.angleDeltaY), mods); break;
    case vc::Input::Leave: c.leave(); break;
    case vc::Input::KeyPress: c.keyPress(int(in.qtKey), mods, in.autoRepeat); break;
    case vc::Input::KeyRelease: c.keyRelease(int(in.qtKey), mods, in.autoRepeat); break;
    case vc::Input::FocusIn: c.focusIn(); break;
    case vc::Input::FocusOut: c.focusOut(); break;
    default: break;
    }
    if (handled.elapsed() > 50 || qint64(vc::monotonicNs() - in.timestampNs) > 100'000'000)
        qCInfo(lcViewService).noquote() << "input" << in.seq << "kind" << in.kind << "took" << handled.elapsed() << "ms on the interpreter thread,"
                                        << (vc::monotonicNs() - in.timestampNs) / 1000000 << "ms after the editor sent it";
    {
        QMutexLocker lock(&b.surface->mutex);
        b.surface->lastInputSeq = std::max(b.surface->lastInputSeq, in.seq);
        b.surface->dirty = true; // the frame that shows this input carries its seq (SV§5.5)
    }
    m_shared->wake();
}

} // namespace obc::viewservice

