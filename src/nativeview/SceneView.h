// The native Scene Editor view (specs/native/view.md, cited NV§n): a QWindow
// with its own QRhi swapchain, rendered by a dedicated render thread and
// embedded with QWidget::createWindowContainer (NV§1 option (a)). The GUI
// thread never waits for the GPU: it handles input through the backend's
// ViewHost (picking, the transform manipulator, navigation, NV§4) and
// exchanges state with the render thread through the ViewFeed and a few
// locked fields. Without a windowing system (QT_QPA_PLATFORM=offscreen) the
// same render thread draws into an offscreen texture, so grabs and tests
// work headless.
#pragma once

#include "native/ViewFeed.h"
#include "viewservice/ViewController.h"

#include <QPointer>
#include <QWidget>

#include <functional>
#include <memory>

class QPixmap;

namespace obc::nativeview {

class RenderLoop;
class SceneWindow;
class ViewRenderer;
struct FrameStats;

// Registers SceneView as the native backend's view factory (main.cpp).
void registerSceneView();

class SceneView : public QWidget, public native::SceneViewControl
{
    Q_OBJECT
public:
    struct Options {
        bool vsync = true;
        bool forceOffscreen = false; // render into a texture even with a windowing system
        bool continuous = false;     // render every vsync even when nothing changed (benchmarks)
        qint64 uploadBudget = 4 << 20; // bytes per frame (NF§2.3)
    };
    SceneView(QWidget *parent, native::ViewHost *host, std::shared_ptr<native::ViewFeed> feed);
    SceneView(QWidget *parent, native::ViewHost *host, std::shared_ptr<native::ViewFeed> feed, const Options &options);
    ~SceneView() override;

    // native::SceneViewControl
    QWidget *widget() const override { return const_cast<SceneView *>(this); }
    QImage grabFrame(bool withOverlays, int timeoutMs = 5000) override;
    // The scene frame rendered at `size` (Snap; SV§8 sized grab), key kept in alpha.
    QImage grabScene(QSize size, int timeoutMs = 10000);

    QString backendName() const;
    bool isOffscreen() const { return m_offscreen; }
    // Offscreen mode: the size the view renders at (device pixels).
    void setOffscreenSize(QSize devicePixels);
    // Benchmarks: called on the render thread after every submitted frame
    // with the present-to-present interval, the frame's work time (beginFrame
    // to endFrame, without the wait for the swapchain image) and the GPU time.
    void setFrameObserver(std::function<void(const FrameStats &, qint64 intervalNs, qint64 workNs, double gpuMs)> observer);
    ViewRenderer *renderer() const;
    ViewController *controller() const;

protected:
    void resizeEvent(QResizeEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void focusInEvent(QFocusEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
    // Without an embedded window (offscreen) the widget takes the mouse itself.
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    QImage grabImpl(bool withOverlays, int timeoutMs, QSize size);
    friend class SceneWindow;
    void startLoop();
    void reportSize();
    QSize devicePixels() const;
    void statusTick();
    // Input from the embedded window (GUI thread, NV§4).
    void mousePress(QMouseEvent *e);
    void mouseMove(QMouseEvent *e);
    void mouseRelease(QMouseEvent *e);
    void wheel(QWheelEvent *e);
    native::ViewHost *m_host;
    std::shared_ptr<native::ViewFeed> m_feed;
    Options m_options;
    bool m_offscreen = false;
    QSize m_offscreenSize{1920, 1080};
    SceneWindow *m_window = nullptr;
    QWidget *m_container = nullptr;
    std::unique_ptr<RenderLoop> m_loop;
    QSize m_reportedSize;
    std::function<void(const FrameStats &, qint64, qint64, double)> m_observer;
    QString m_status;

    struct Sink : ViewControllerSink {
        SceneView *view = nullptr;
        native::ViewState viewState() const override;
        QRect frameRectInView() const override;
        void setInteraction(const ViewInteraction &i) override;
        QSize devicePixels() const override;
    } m_sink;
    std::unique_ptr<ViewController> m_controller;
};

// QWidget::grab() does not include the native child window: this paints each
// SceneView's grabFrame(true) into the widget's grab at its place.
QPixmap grabWithViews(QWidget *widget);

} // namespace obc::nativeview
