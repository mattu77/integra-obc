// The editor's Scene Editor view on an OBC renderer (specs/native/split/
// view-transport.md SV§2, §4, §5): a surface on the view channel whose frames
// the renderer draws; this widget only presents them — a QWindow with its
// own QRhi swapchain and present thread, embedded with createWindowContainer
// — and forwards the raw input. Without a windowing system (offscreen) it
// presents nothing but the surface still exists, so grabs work.
#pragma once

#include "viewchannel/ViewProtocol.h"

#include <QImage>
#include <QPointer>
#include <QWidget>

#include <functional>
#include <memory>

namespace obc::viewclient {

class ViewChannelClient;
class PresentLoop;
class DecodeLoop;
class SurfaceWindow;

class SurfaceView : public QWidget
{
    Q_OBJECT
public:
    struct Options {
        bool vsync = true;
        quint32 flags = 0;          // SURFACE_CREATE flags (bit 0: program monitor)
        bool forceOffscreen = false; // no window, no presenting (tests)
        QSize initialSize;          // device pixels before the widget has a size (offscreen)
    };
    // What a present showed (SV§7 instrumentation), on the present thread.
    struct Presented {
        quint64 presentNs = 0;      // CLOCK_MONOTONIC after the present was queued
        quint64 frameNumber = 0;    // renderer frame number (0: no new frame)
        quint64 lastInputSeq = 0;
        double cpuMs = 0;           // the present thread's CPU time for this frame (thread CPU clock)
        double gpuMs = 0;           // the editor's GPU time of its last completed frame
        quint32 renderCpuUs = 0, renderGpuUs = 0;
        bool scaled = false;        // the frame was scaled (a resize in flight)
        QSize content, target;
        // S6 `encoded` (SV§9): the packet of this frame.
        quint32 codec = 0;          // videocodec::StreamCodec (0: shared buffers)
        bool still = false;         // the lossless still of a static view
        quint32 packetBytes = 0, encodeUs = 0, decodeUs = 0;
    };

    SurfaceView(ViewChannelClient *client, QWidget *parent = nullptr);
    SurfaceView(ViewChannelClient *client, QWidget *parent, const Options &options);
    ~SurfaceView() override;

    quint32 surfaceId() const { return m_id; }
    QString token() const;
    bool waitForToken(int timeoutMs);
    // SV§8: the renderer's frame (no overlays: the scene frame alone).
    // sceneSize (no overlays): the scene frame rendered at that size (Snap, SV§8).
    QImage grabFrame(bool withOverlays, int timeoutMs = 5000, QSize sceneSize = {});
    QSize devicePixels() const;
    bool isOffscreen() const { return m_offscreen; }
    // Offscreen: the size the surface asks for (device pixels).
    void setOffscreenSize(QSize devicePixels);
    // Sends one INPUT (tests, the benchmark): seq and timestamp are filled in; returns seq.
    quint64 sendInput(viewchannel::Input input);
    void setPresentObserver(std::function<void(const Presented &)> observer);
    // The last STATUS line (NV§6.3) and transport name.
    QString statusText() const;
    QString transportName() const;
    // A program monitor (flags bit 0): what it shows (SV§6.2, viewchannel::MonitorSignal).
    void setMonitorMode(int signal, bool unshaped);
    // Frames presented so far (0 until the first renderer frame shows).
    quint64 presentedFrames() const;
    // Tests (SA16): the next presented swapchain image as the editor drew it.
    QImage grabPresented(int timeoutMs = 5000);
    // S6 `encoded`: the last decoded picture (what is or will be presented; offscreen too).
    QImage lastDecoded() const;
    bool isEncoded() const;

signals:
    void tokenReady(const QString &token);
    // The device-pixel size changed (coalesced to one per editor frame, SV§2.5).
    void surfaceResized(QSize devicePixels);
    void statusChanged(const QString &text);
    // The first buffers arrived: transportName() is known.
    void transportChanged();
    void focusChanged(bool in);

protected:
    void resizeEvent(QResizeEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void focusInEvent(QFocusEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
    // Offscreen: the widget takes the mouse itself.
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    friend class SurfaceWindow;
    friend class PresentLoop;
    friend class DecodeLoop;
    struct State;
    void onMessage(const viewchannel::Message &m); // I/O thread
    void sendResize();
    void sendVisible();
    void forwardMouse(quint16 kind, QMouseEvent *e, qreal dpr);
    void forwardWheel(QWheelEvent *e, qreal dpr);
    void forwardKey(quint16 kind, QKeyEvent *e);
    void startLoop();

    QPointer<ViewChannelClient> m_client;
    Options m_options;
    quint32 m_id = 0;
    bool m_offscreen = false;
    QSize m_offscreenSize{1920, 1080};
    SurfaceWindow *m_window = nullptr;
    QWidget *m_container = nullptr;
    std::shared_ptr<State> m_state;
    std::unique_ptr<PresentLoop> m_loop;
    QSize m_sentSize;
    bool m_sentVisible = true;
    bool m_resizeQueued = false;
};

} // namespace obc::viewclient
