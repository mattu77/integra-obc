// The editor's end of the view channel (specs/native/split/view-transport.md
// SV§3): connects to the renderer's view socket, says HELLO with the 6999
// session token and the editor's GPU (device / driver UUIDs, render node,
// DRM modifiers), learns the transport, and routes the messages of each
// surface to its SurfaceView. The socket lives on its own I/O thread, so a
// busy GUI thread never delays frames (SA15: 0 ms on the GUI thread).
#pragma once

#include "viewchannel/ViewProtocol.h"

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QString>

#include <array>
#include <functional>
#include <memory>

class QThread;
class QVulkanInstance;

namespace obc::viewchannel {
class ViewSocket;
}

namespace obc::viewclient {

// The editor's GPU as the HELLO describes it (probed once per process).
struct LocalGpu {
    bool vulkan = false;
    bool opaqueFd = false, dmaBuf = false, hostMemory = false;
    std::array<quint8, 16> deviceUuid{}, driverUuid{};
    quint64 drmRenderDev = 0;
    QList<quint64> modifiers;
    QString name;
};
const LocalGpu &localGpu();
// The Vulkan instance every SurfaceView uses (GUI thread; null without Vulkan).
QVulkanInstance *editorVulkanInstance();

class ViewChannelClient : public QObject
{
    Q_OBJECT
public:
    explicit ViewChannelClient(QObject *parent = nullptr);
    ~ViewChannelClient() override;

    // Connects and completes HELLO / HELLO_ACK (blocking, up to `timeoutMs`).
    // `forced`: a transport name of view.transport ("" / "auto" = the renderer picks).
    bool open(const QString &socketPath, const QString &sessionToken, QString *error, const QString &forced = QString(),
              int timeoutMs = 3000);
    // S6 (SV§3.1 remote, SV§9): the view channel of a renderer on another machine over TCP
    // (`view-port=` capability); the transport is always `encoded`.
    bool openTcp(const QString &host, quint16 port, const QString &sessionToken, QString *error, int timeoutMs = 3000);
    void close();
    bool isOpen() const;
    quint32 transport() const { return m_transport; }
    quint32 client() const { return m_client; }

    // Surfaces: the listener gets the surface's messages on the I/O thread
    // (it owns their descriptors).
    using Listener = std::function<void(const viewchannel::Message &)>;
    quint32 addSurface(Listener listener);
    void removeSurface(quint32 id);
    // Any thread.
    bool send(viewchannel::Type type, quint32 surface, const QByteArray &payload);

signals:
    void disconnected(const QString &reason);

private:
    void dispatch(const viewchannel::Message &m);
    bool handshake(viewchannel::ViewSocket *sock, const viewchannel::Hello &hello, const QString &where, QString *error, int timeoutMs);

    QThread *m_thread = nullptr;
    viewchannel::ViewSocket *m_socket = nullptr; // lives on m_thread
    mutable QMutex m_mutex;
    QHash<quint32, Listener> m_listeners;
    quint32 m_nextSurface = 1;
    quint32 m_transport = 0;
    quint32 m_client = 0;
    bool m_open = false;
    // Handshake.
    struct Pending;
    std::shared_ptr<Pending> m_pending;
};

} // namespace obc::viewclient
