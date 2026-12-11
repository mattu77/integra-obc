// The view controller (specs/native/view.md NV§4, view-transport.md SV§5):
// picking, the transform manipulator, navigation, hover, view keys and the
// SHORTCUT protocol of one Scene Editor view. It runs where the view's
// commands run — the interpreter thread — and talks to the view only through
// a ViewControllerSink (the view state of the last frame, the interaction the
// overlays draw, the size, the pointer). The in-process SceneView (until S5)
// and the renderer's view service (SV) use the same controller, so both give
// the same commands and broadcasts (SA17).
#pragma once

#include "RibbonEdit.h"
#include "ViewGeometry.h"
#include "ViewRenderer.h"

#include "native/ViewFeed.h"

#include <QObject>
#include <QPointF>
#include <QRect>
#include <QSize>

class QTimer;

namespace obc::nativeview {

class ViewControllerSink
{
public:
    virtual ~ViewControllerSink() = default;
    virtual native::ViewState viewState() const = 0;     // the state the last frame showed
    virtual QRect frameRectInView() const = 0;           // device pixels
    virtual void setInteraction(const ViewInteraction &i) = 0;
    virtual QSize devicePixels() const = 0;
    virtual void setCursorShape(Qt::CursorShape) {}
    virtual void pointerGrab(bool) {}
};

// One entry of GUI_SHORTCUT_ACTIONS (NV§4.5): a number, its key bindings
// ("{CTRL} {A}") and the description.
struct ShortcutAction {
    int number = 0;
    QList<QPair<QString, QString>> keys; // (mods, key)
    QString description;
};
// The scene editor's 53 actions / the renderer editor's 3 (NV§4.5).
const QList<ShortcutAction> &sceneEditorShortcuts();
const QList<ShortcutAction> &rendererEditorShortcuts();
// The answer of `EDITOR*n*GUI_SHORTCUT_ACTIONS GET`.
QString shortcutActionsList(bool rendererEditor);
// A Qt key in the original's notation (a letter / digit, or a Windows
// virtual-key code "0x25"); empty for keys that have none (modifiers alone).
QString shortcutKeyName(int qtKey, Qt::KeyboardModifiers modifiers);
// "CTRL ALT SHIFT" in that order (empty: none).
QString shortcutMods(Qt::KeyboardModifiers modifiers);

class ViewController : public QObject
{
    Q_OBJECT
public:
    struct Options {
        // SV§5.2: broadcast `EDITOR*n SHORTCUT {mods} {key} {PRESS|REPEAT|RELEASE}`
        // for the keys the view receives (and repeat held mode keys every 40 ms).
        bool shortcuts = true;
        // Broadcast FOCUS / FOCUS_LOST (NV§4.1).
        bool focus = true;
    };
    ViewController(native::ViewHost *host, ViewControllerSink *sink, QObject *parent = nullptr);
    ViewController(native::ViewHost *host, ViewControllerSink *sink, const Options &options, QObject *parent = nullptr);
    ~ViewController() override;

    void setHost(native::ViewHost *host) { m_host = host; }
    native::ViewHost *host() const { return m_host; }

    // Input in device pixels of the view (origin top-left).
    void mousePress(QPointF px, Qt::MouseButton button, Qt::MouseButtons held, Qt::KeyboardModifiers mods);
    void mouseMove(QPointF px, Qt::MouseButtons held, Qt::KeyboardModifiers mods);
    void mouseRelease(QPointF px, Qt::MouseButton button, Qt::MouseButtons held, Qt::KeyboardModifiers mods);
    void doubleClick(QPointF px, Qt::MouseButton button, Qt::KeyboardModifiers mods);
    void wheel(QPointF px, QPoint angleDelta, Qt::KeyboardModifiers mods);
    void leave();
    // Returns true when the view used the key itself (the manipulator modes).
    bool keyPress(int qtKey, Qt::KeyboardModifiers mods, bool autoRepeat);
    void keyRelease(int qtKey, Qt::KeyboardModifiers mods, bool autoRepeat);
    void focusIn();
    void focusOut();
    // Ends a drag in progress (the view goes away).
    void cancel();

    // `EDITOR*n*GUI_SHORTCUT_ACTIONS EXEC <n> PRESS|REPEAT|RELEASE` (NV§4.5 step 3).
    bool execShortcut(int action, const QString &phase);

    int gizmoMode() const { return m_mode; }
    // On Air: plugins get no mouse events (2DRibbon's Interactive Mode, PRB§8.1).
    void setOnAir(bool on) { m_onAir = on; }
    // The active control point of the edited 2DRibbon (0-based, PRB§7.2).
    int ribbonActivePoint() const { return m_ribbon.active; }

private:
    QString sceneLocation() const;
    void pickAt(QPointF pixel, bool toggle);
    void beginDrag(int axis, QPointF pixel);
    void dragTo(QPointF pixel);
    void flushDrag(bool final);
    void endDrag();
    void navigate(QPointF pixel, bool orbit);
    void holdDrag(QPointF pixel);
    // Orthogonal camera (RC§5, NV§4.4): the frustum scaled about its centre by `factor`
    // (< 1 = zoom in), and the Q / W rubberband zoom applied on release.
    void scaleFrustum(const render::CameraParams &cam, double factor);
    void rubberbandZoom(QPointF from, QPointF to, bool zoomIn);
    // V / C (NV§4.4): the camera moved (perspective: along its direction kept; orthogonal:
    // Position X/Y and the frustum, 16:9) so the scene's visible geometry fits the frame,
    // `withCameras` with the scene's other cameras. One undo step; nothing for an empty scene.
    void showWholeScene(bool withCameras);
    void updateHover(QPointF pixel);
    void cameraSet(const QString &property, const QString &value);
    void publishInteraction();
    void shortcut(const QString &mods, const QString &key, const QString &phase);
    void repeatHeld();
    // 2DRibbon Interactive Mode (PRB§8): whether the plugin takes the mouse now — the view's
    // Events mode is on, not On Air, and the edited container holds a 2DRibbon with Interactive
    // Mode on.
    bool ribbonArmed(qint64 *container = nullptr);
    void ribbonPress(qint64 container, QPointF pixel, Qt::MouseButton button, Qt::KeyboardModifiers mods);
    void ribbonDragTo(QPointF pixel, Qt::KeyboardModifiers mods);
    void ribbonFlush(bool final);
    void ribbonEnd();
    bool ribbonPointer(QPointF pixel, double out[2]);

    native::ViewHost *m_host;
    ViewControllerSink *m_sink;
    Options m_options;

    int m_mode = 0;          // GizmoMode
    int m_hoverAxis = -1;
    struct Drag {
        bool active = false, started = false;
        int axis = -1;
        qint64 container = 0;
        QPointF startPixel;
        double start[3] = {0, 0, 0};
        double value[3] = {0, 0, 0};
        bool pending = false;
        qint64 lastSendNs = 0;
        double world[16], parentWorld[16];
        QPointF screenAxis;
        double pxPerUnit = 1;
    } m_drag;
    struct Nav {
        bool active = false, orbit = false;
        QPointF last;
        // A left press on the background of an orthogonal view (NV§4.4): a pan once it moved
        // past the click threshold (one undo step), else a click that picks (clears) on release.
        bool background = false, started = false;
        QPointF origin;
    } m_nav;
    // A held-key camera mode (P / I / U, NV§4.4): its drag.
    struct Hold {
        int key = 0;          // Qt::Key_P / Key_I / Key_U / Key_O / Key_Q / Key_W, 0 = none
        bool dragging = false, started = false;
        Qt::MouseButton button = Qt::NoButton;
        QPointF last;
        QPointF origin;       // Q / W: where the rubberband started
    } m_hold;
    struct Ribbon {
        // The plugin's own state (PRB§8.2, shared by all instances): the active point, Shift, G.
        int active = 0;
        bool shift = false, g = false;
        // A gesture.
        bool dragging = false, started = false, width = false, blocked = false;
        Qt::MouseButton button = Qt::NoButton;
        qint64 container = 0;
        RibbonEdit state;
        double world[16];
        double last[2] = {0, 0};
        int xyFirst = -1, xyLast = -1, wFirst = -1, wLast = -1; // the points changed since the last flush
        qint64 lastSendNs = 0;
    } m_ribbon;
    bool m_onAir = false;
    QString m_heldKeyName;
    QString m_heldMods;
    QTimer *m_repeat = nullptr;
    QTimer *m_flush = nullptr;
};

} // namespace obc::nativeview
