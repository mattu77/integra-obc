#include "ViewChannelClient.h"

#include "viewchannel/ViewSocket.h"
#include "viewchannel/VkShare.h"

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QThread>
#include <QWaitCondition>
#if QT_CONFIG(vulkan)
#include <QVulkanInstance>
#endif
#include <rhi/qrhi.h>

#include <unistd.h>

Q_LOGGING_CATEGORY(lcViewClient, "obc.viewclient")

namespace obc::viewclient {

namespace vc = obc::viewchannel;

QVulkanInstance *editorVulkanInstance()
{
#if QT_CONFIG(vulkan)
    if (qEnvironmentVariable("OBC_RHI").compare(QLatin1String("gl"), Qt::CaseInsensitive) == 0)
        return nullptr;
    static QVulkanInstance *inst = [] {
        auto *i = new QVulkanInstance;
        vc::prepareInstance(i);
        if (!i->create()) {
            delete i;
            return static_cast<QVulkanInstance *>(nullptr);
        }
        return i;
    }();
    return inst;
#else
    return nullptr;
#endif
}

const LocalGpu &localGpu()
{
    static const LocalGpu gpu = [] {
        LocalGpu g;
#if QT_CONFIG(vulkan)
        QVulkanInstance *inst = editorVulkanInstance();
        if (!inst)
            return g;
        QRhiVulkanInitParams params;
        params.inst = inst;
        params.deviceExtensions = vc::shareDeviceExtensions();
        std::unique_ptr<QRhi> rhi(QRhi::create(QRhi::Vulkan, &params));
        vc::VkContext c;
        if (!rhi || !c.init(rhi.get()))
            return g;
        g.vulkan = true;
        g.opaqueFd = c.opaqueFd;
        g.dmaBuf = c.dmaBuf;
        g.hostMemory = c.hostMemory;
        g.deviceUuid = c.deviceUuid;
        g.driverUuid = c.driverUuid;
        g.drmRenderDev = c.drmRenderDev;
        g.modifiers = c.supportedModifiers(VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
        g.name = QString::fromUtf8(rhi->driverInfo().deviceName);
#endif
        return g;
    }();
    return gpu;
}

struct ViewChannelClient::Pending {
    QMutex mutex;
    QWaitCondition cond;
    bool done = false, ok = false;
    QString error;
    vc::HelloAck ack;
};

ViewChannelClient::ViewChannelClient(QObject *parent) : QObject(parent) {}

ViewChannelClient::~ViewChannelClient()
{
    close();
}

bool ViewChannelClient::open(const QString &socketPath, const QString &sessionToken, QString *error, const QString &forced, int timeoutMs)
{
    close();
    const LocalGpu &gpu = localGpu();
    QString why;
    vc::ViewSocket *sock = vc::ViewSocket::connectTo(socketPath, &why);
    if (!sock) {
        if (error)
            *error = why;
        return false;
    }
    vc::Hello h;
    h.pid = quint32(::getpid());
    h.sessionToken = sessionToken;
    h.api = gpu.vulkan ? 1 : 2;
    h.transports = vc::Shm;
    if (gpu.vulkan && gpu.opaqueFd)
        h.transports |= vc::VkOpaqueFd;
    if (gpu.vulkan && gpu.dmaBuf)
        h.transports |= vc::DmaBuf;
    const quint32 f = vc::transportFromName(forced);
    if (f)
        h.transports &= f | vc::Shm; // the forced one (shm stays possible as the last resort)
    if (f == vc::Shm)
        h.transports = vc::Shm;
    if (f == vc::Encoded)
        h.transports = vc::Encoded; // S6: the encoded stream on a local socket (tests, measurements)
    h.deviceUuid = gpu.deviceUuid;
    h.driverUuid = gpu.driverUuid;
    h.drmRenderDev = gpu.drmRenderDev;
    h.modifiers = gpu.modifiers;
    if (!handshake(sock, h, socketPath, error, timeoutMs))
        return false;
    qCInfo(lcViewClient).noquote() << "view channel" << socketPath << "client" << m_client << "transport" << vc::transportName(m_transport)
                                   << (gpu.name.isEmpty() ? QString() : QStringLiteral("(%1)").arg(gpu.name));
    return true;
}

bool ViewChannelClient::openTcp(const QString &host, quint16 port, const QString &sessionToken, QString *error, int timeoutMs)
{
    close();
    QString why;
    vc::ViewSocket *sock = vc::ViewSocket::connectTcp(host, port, timeoutMs, &why);
    if (!sock) {
        if (error)
            *error = why;
        return false;
    }
    // No GPU sharing over the network: only `encoded` (SV§3.3 rule 4).
    vc::Hello h;
    h.pid = quint32(::getpid());
    h.sessionToken = sessionToken;
    h.api = 0;
    h.transports = vc::Encoded;
    const QString where = QStringLiteral("%1:%2").arg(host).arg(port);
    if (!handshake(sock, h, where, error, timeoutMs))
        return false;
    qCInfo(lcViewClient).noquote() << "view channel over TCP" << where << "client" << m_client << "transport" << vc::transportName(m_transport);
    return true;
}

bool ViewChannelClient::handshake(vc::ViewSocket *sock, const vc::Hello &h, const QString &where, QString *error, int timeoutMs)
{
    Q_UNUSED(where);
    m_thread = new QThread;
    m_thread->setObjectName(QStringLiteral("obc-view-client"));
    sock->moveToThread(m_thread);
    m_socket = sock;
    m_pending = std::make_shared<Pending>();
    connect(sock, &vc::ViewSocket::message, sock, [this](const vc::Message &m) { dispatch(m); }, Qt::DirectConnection);
    connect(sock, &vc::ViewSocket::closed, sock, [this, p = m_pending](const QString &reason) {
        {
            QMutexLocker lock(&p->mutex);
            if (!p->done) {
                p->done = true;
                p->error = reason;
                p->cond.wakeAll();
            }
        }
        {
            QMutexLocker lock(&m_mutex);
            m_open = false;
        }
        QMetaObject::invokeMethod(this, [this, reason] { emit disconnected(reason); }, Qt::QueuedConnection);
    }, Qt::DirectConnection);
    m_thread->start();
    sock->send(vc::Type::Hello, 0, h.encode());
    {
        QMutexLocker lock(&m_pending->mutex);
        QDeadlineTimer d(timeoutMs);
        while (!m_pending->done)
            if (!m_pending->cond.wait(&m_pending->mutex, d))
                break;
        if (!m_pending->done || !m_pending->ok) {
            if (error)
                *error = m_pending->done ? m_pending->error : QStringLiteral("no HELLO_ACK within %1 ms").arg(timeoutMs);
            lock.unlock();
            close();
            return false;
        }
        m_transport = m_pending->ack.transport;
        m_client = m_pending->ack.client;
    }
    {
        QMutexLocker lock(&m_mutex);
        m_open = true;
    }
    return true;
}

void ViewChannelClient::close()
{
    if (!m_thread)
        return;
    if (m_socket) {
        vc::ViewSocket *sock = m_socket;
        {
            QMutexLocker lock(&m_mutex);
            m_socket = nullptr;
            m_open = false;
        }
        QMetaObject::invokeMethod(sock, [sock] {
            sock->send(vc::Type::Bye, 0, {});
            QObject::disconnect(sock, nullptr, nullptr, nullptr);
            delete sock;
        }, Qt::BlockingQueuedConnection);
    }
    m_thread->quit();
    m_thread->wait();
    delete m_thread;
    m_thread = nullptr;
}

bool ViewChannelClient::isOpen() const
{
    QMutexLocker lock(&m_mutex);
    return m_open;
}

quint32 ViewChannelClient::addSurface(Listener listener)
{
    QMutexLocker lock(&m_mutex);
    const quint32 id = m_nextSurface++;
    m_listeners.insert(id, std::move(listener));
    return id;
}

void ViewChannelClient::removeSurface(quint32 id)
{
    QMutexLocker lock(&m_mutex);
    m_listeners.remove(id);
}

bool ViewChannelClient::send(vc::Type type, quint32 surface, const QByteArray &payload)
{
    QMutexLocker lock(&m_mutex);
    return m_socket && m_open && m_socket->send(type, surface, payload);
}

void ViewChannelClient::dispatch(const vc::Message &m0)
{
    vc::Message m = m0;
    if (m.type == vc::Type::HelloAck || (m.type == vc::Type::Error && m.surface == 0)) {
        std::shared_ptr<Pending> p = m_pending;
        QMutexLocker lock(&p->mutex);
        if (!p->done) {
            p->done = true;
            if (m.type == vc::Type::HelloAck)
                p->ok = p->ack.decode(m.payload);
            else {
                vc::ErrorMsg e;
                e.decode(m.payload);
                p->error = e.text;
            }
            p->cond.wakeAll();
        } else if (m.type == vc::Type::Error) {
            vc::ErrorMsg e;
            e.decode(m.payload);
            qCWarning(lcViewClient).noquote() << "view channel error" << e.code << e.text;
        }
        m.closeFds();
        return;
    }
    Listener l;
    {
        QMutexLocker lock(&m_mutex);
        l = m_listeners.value(m.surface);
    }
    if (l)
        l(m);
    else
        m.closeFds();
}

} // namespace obc::viewclient
