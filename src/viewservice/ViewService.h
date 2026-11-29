// The renderer's view service (specs/native/split/view-transport.md SV): the
// view channel's server (a Unix socket, SV§3.1), the surfaces of the GUI
// clients and their binding to `EDITOR*n` (SV§2.2), one view render thread
// for every view (SV§2.4) drawing with ViewRenderer into buffers shared with
// the editor (vk-opaque-fd, dmabuf, shm: SV§4), the program monitor surface
// (SV§6.2), grabs (SV§8) and the input of each surface handed to its
// ViewController on the interpreter thread (SV§5).
//
// Threads: the public methods are for the interpreter thread (the thread the
// service was created on); the socket I/O runs on its own thread so that a
// busy interpreter never delays FRAME_READY / FRAME_REQUEST; the render thread
// never waits for the interpreter (it reads the view feeds, NF§2).
#pragma once

#include "native/ViewFeed.h"

#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>

#include <functional>
#include <unordered_map>
#include <memory>

class QOffscreenSurface;
class QThread;
class QVulkanInstance;

namespace obc::viewservice {

struct ViewServiceSettings {
    QString socketPath;            // view.socket (SG§1)
    int instance = 1;
    QString transport = QStringLiteral("auto"); // view.transport: auto | vk-opaque-fd | dmabuf | shm (SV§3.3)
    bool stats = false;            // view.stats: STATS at 1 Hz
    int programMonitorFps = 0;     // view.programMonitorFps (SV§2.4): 0 = every program frame
    int onAirMaxFps = 0;           // view.onAirMaxFps: editor views while on air (0 = paused)
    QVulkanInstance *vulkan = nullptr; // shared with the program channel when given
    QOffscreenSurface *fallback = nullptr; // OpenGL: made on the main thread by the caller
    QString rhi;                   // "gl" forces OpenGL (shm only)
    // S6 (SV§3.1 remote, SV§9): the view channel over TCP, `encoded` only.
    QString tcpListen;             // the address (gui.listen); empty: no TCP endpoint
    int tcpPort = -1;              // view.port (-1: off, 0: any free port)
    std::function<bool(const QString &peer)> allowPeer; // gui.allow (SG§1); null: everyone
    qint64 streamBitrate = 20'000'000; // view.streamBitrate (SV§9)
    int stillDelayMs = 200;        // view.stillDelayMs (SV§9)
    QString streamEncoder = QStringLiteral("auto"); // view.streamEncoder: auto | nvenc | vaapi | software (OO§5.2)
};

class ViewService : public QObject
{
    Q_OBJECT
public:
    explicit ViewService(const ViewServiceSettings &settings, QObject *parent = nullptr);
    ~ViewService() override;

    // Starts the render thread (its QRhi) and listens on the socket.
    bool start(QString *error);
    void stop();
    QString socketPath() const;
    // S6: the TCP view port (0: none).
    quint16 tcpPort() const;
    // The renderer's GPU side for the console / logs ("Vulkan NVIDIA RTX A4000").
    QString gpuDescription() const;

    // Interpreter thread. A 6999 client's session token (SG§3.2): HELLO binds a
    // view connection to that client. Removing it closes its connections and surfaces.
    void setClientToken(quint64 client, const QString &token);
    // S6 (SG§3.2 over the network): the 6999 client's peer address. A HELLO over TCP binds
    // only to a token whose 6999 connection came from the same address.
    void setClientPeer(quint64 client, const QString &address);
    void removeClient(quint64 client);

    // Interpreter thread. `EDITOR*n WINDOW_OPEN_ON_PARENT|WINDOW_REPARENT obcsurf:…`
    // (SG§5.2): binds the surface of `client` to view `editor`, its input
    // executing through `host`. Returns an error text, empty on success.
    QString bindSurface(const QString &token, quint64 client, int editor, native::ViewHost *host, std::shared_ptr<native::ViewFeed> feed);
    // `WINDOW_CLOSE` / `CLOSE`: the editor's surface is detached (the surface stays).
    void unbindEditor(int editor);
    // `GET_WINDOW_INFO`: the surface number and its size; false when none.
    bool editorSurface(int editor, quint32 *surface, QSize *size) const;
    // `EDITOR*n*GUI_SHORTCUT_ACTIONS EXEC <n> <phase>` (NV§4.5).
    bool execShortcut(int editor, int action, const QString &phase);
    // The program monitor's source (SV§6.2): the latest program frame (RGBA8,
    // top-down) and its number; `enable` turns the capture on while a monitor exists.
    void setProgramSource(std::function<QImage(qint64 *frame)> latest, std::function<void(bool)> enable);
    // Any thread: a new program frame was captured; the program monitor shows it at once.
    void programFrameArrived();

    // Any thread. SV§2.4: on air the editor views are throttled to onAirMaxFps (0: paused,
    // the last frame stays on screen); the program monitor keeps its rate; grabs still run.
    void setOnAir(bool on);
    bool onAir() const;
    // Frames rendered for editor views (not the monitor) since start (tests, SA23).
    quint64 viewFramesRendered() const;

    // Interpreter thread: publishes the interpreter's pending changes to the view feeds
    // (the program controller's publish; a GRAB runs it first).
    void setPublisher(std::function<void()> publish);

    // Diagnostics / tests.
    int surfaceCount() const;
    int connectionCount() const;

signals:
    // Interpreter thread: a view connection was bound / closed (console lines).
    void connectionEvent(const QString &text);

private:
    struct Shared;
    class Io;
    class RenderThread;
    struct Bound;
    class Sink;
    void handleInput(quint64 surfaceUid, const QByteArray &payload);
    void handleSurfaceGone(quint64 surfaceUid);
    void handleResize(quint64 surfaceUid, QSize size);
    void publishViews();

    std::shared_ptr<Shared> m_shared;
    std::unique_ptr<Io> m_io;
    QThread *m_ioThread = nullptr;
    std::unique_ptr<RenderThread> m_render;
    std::unordered_map<quint64, std::unique_ptr<Bound>> m_bound; // surface uid → controller (interpreter thread)
    bool m_started = false;
    bool m_defaultPath = false;
    std::function<void()> m_publish;
};

} // namespace obc::viewservice
