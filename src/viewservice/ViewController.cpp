#include "ViewController.h"

#include "render/Camera.h"

#include <QTimer>

#include <algorithm>
#include <cmath>

namespace obc::nativeview {

using render::Mat4d;
using render::Vec3d;

namespace {

Mat4d toMat(const double m[16])
{
    Mat4d r;
    for (int i = 0; i < 16; ++i)
        r.m[size_t(i)] = m[i];
    return r;
}

QString num(double v)
{
    return QString::number(v, 'f', 6);
}

bool parse3(const QString &text, double out[3])
{
    const QStringList p = text.split(u' ', Qt::SkipEmptyParts);
    if (p.size() < 3)
        return false;
    for (int i = 0; i < 3; ++i)
        out[i] = p[i].toDouble();
    return true;
}

ShortcutAction act(int n, std::initializer_list<QPair<QString, QString>> keys, const char *text)
{
    ShortcutAction a;
    a.number = n;
    a.keys = keys;
    a.description = QString::fromLatin1(text);
    return a;
}

QString hex(int vk)
{
    return QStringLiteral("0x%1").arg(vk, 2, 16, QLatin1Char('0')).toUpper().replace(QLatin1String("0X"), QLatin1String("0x"));
}

} // namespace

// --- the shortcut tables (NV§4.5) ------------------------------------------------------------------------

const QList<ShortcutAction> &sceneEditorShortcuts()
{
    static const QList<ShortcutAction> list = [] {
        QList<ShortcutAction> l;
        const QString none;
        const QString ctrl = QStringLiteral("CTRL"), alt = QStringLiteral("ALT");
        l << act(1, {{none, QStringLiteral("R")}}, "Reset Camera");
        l << act(2, {{none, QStringLiteral("D")}}, "Reset Handles of Selected Path Points");
        l << act(3, {{ctrl, QStringLiteral("A")}}, "Select All");
        l << act(4, {{none, hex(0x28)}}, "Select Child Container");
        l << act(5, {{none, hex(0x27)}}, "Select Next Container");
        l << act(6, {{none, hex(0x26)}}, "Select Parent Container");
        l << act(7, {{none, hex(0x25)}}, "Select Previous Container");
        l << act(8, {{none, hex(0x20)}}, "Unselect");
        l << act(9, {{none, QStringLiteral("V")}}, "Show Whole Scene");
        l << act(10, {{none, QStringLiteral("C")}}, "Show Whole Scene and Camera");
        l << act(11, {{none, QStringLiteral("G")}}, "Grid");
        l << act(12, {{none, QStringLiteral("B")}}, "Bounding Box");
        l << act(13, {{alt, QStringLiteral("G")}}, "Grid Offset");
        l << act(14, {{none, QStringLiteral("S")}}, "Lasso");
        l << act(15, {{none, QStringLiteral("F")}}, "Single Object Selection");
        l << act(16, {{alt, QStringLiteral("S")}}, "Translate Selected");
        l << act(17, {{none, QStringLiteral("O")}}, "Orbit Mode");
        l << act(18, {{none, QStringLiteral("P")}}, "Position Mode");
        l << act(19, {{none, QStringLiteral("I")}}, "Rotation Mode");
        l << act(20, {{none, QStringLiteral("U")}}, "Zoom Mode");
        for (int i = 0; i < 10; ++i) {
            const QString digit = QString::number((i + 1) % 10);
            l << act(21 + i, {{none, digit}}, "Switch to Camera");
            l.last().description += QStringLiteral(" %1").arg(i + 1);
        }
        for (int i = 0; i < 10; ++i) {
            const QString digit = QString::number((i + 1) % 10);
            l << act(31 + i, {{alt, digit}}, "Copy View to Camera");
            l.last().description += QStringLiteral(" %1").arg(i + 1);
        }
        const int numpad[6] = {0x61, 0x62, 0x67, 0x64, 0x66, 0x68};
        const char *const views[6] = {"Back Camera", "Bottom Camera", "Front Camera", "Left Camera", "Right Camera", "Top Camera"};
        for (int i = 0; i < 6; ++i)
            l << act(41 + i, {{none, hex(numpad[i])}}, views[i]);
        l << act(47, {{none, QStringLiteral("T")}}, "Selected Container as Camera Target");
        l << act(48, {{none, QStringLiteral("Z")}, {ctrl, hex(0xBB)}}, "Zoom In");
        l << act(49, {{none, QStringLiteral("X")}, {ctrl, hex(0xBD)}}, "Zoom Out");
        l << act(50, {{none, QStringLiteral("Q")}}, "Rubberband Zoom In");
        l << act(51, {{none, QStringLiteral("W")}}, "Rubberband Zoom Out");
        l << act(52, {{none, hex(0x08)}, {none, hex(0x2E)}}, "Delete Object");
        l << act(53, {{none, hex(0x0D)}}, "Add Keyframe");
        return l;
    }();
    return list;
}

const QList<ShortcutAction> &rendererEditorShortcuts()
{
    static const QList<ShortcutAction> list = [] {
        QList<ShortcutAction> l;
        l << act(1, {{QStringLiteral("CTRL"), QStringLiteral("Q")}, {QString(), hex(0x1B)}}, "Off Air");
        l << act(2, {{QStringLiteral("CTRL"), QStringLiteral("F")}}, "Full Screen VGA Preview");
        l << act(3, {{QStringLiteral("CTRL"), QStringLiteral("P")}, {QStringLiteral("SHIFT"), hex(0x08)}}, "VGA Preview");
        return l;
    }();
    return list;
}

QString shortcutActionsList(bool rendererEditor)
{
    QStringList out;
    for (const ShortcutAction &a : rendererEditor ? rendererEditorShortcuts() : sceneEditorShortcuts()) {
        QStringList keys;
        for (const auto &k : a.keys)
            keys << QStringLiteral("{{%1} {%2}}").arg(k.first, k.second);
        out << QStringLiteral("{{%1} {%2} {%3}}").arg(a.number).arg(keys.join(u' '), a.description);
    }
    return out.join(u' ');
}

QString shortcutMods(Qt::KeyboardModifiers m)
{
    QStringList out;
    if (m & Qt::ControlModifier)
        out << QStringLiteral("CTRL");
    if (m & Qt::AltModifier)
        out << QStringLiteral("ALT");
    if (m & Qt::ShiftModifier)
        out << QStringLiteral("SHIFT");
    return out.join(u' ');
}

QString shortcutKeyName(int k, Qt::KeyboardModifiers m)
{
    if (m & Qt::KeypadModifier) {
        if (k >= Qt::Key_0 && k <= Qt::Key_9)
            return hex(0x60 + (k - Qt::Key_0));
        if (k == Qt::Key_Enter)
            return hex(0x0D);
    }
    if ((k >= Qt::Key_A && k <= Qt::Key_Z) || (k >= Qt::Key_0 && k <= Qt::Key_9))
        return QString(QChar(k));
    switch (k) {
    case Qt::Key_Backspace: return hex(0x08);
    case Qt::Key_Tab: return hex(0x09);
    case Qt::Key_Return:
    case Qt::Key_Enter: return hex(0x0D);
    case Qt::Key_Escape: return hex(0x1B);
    case Qt::Key_Space: return hex(0x20);
    case Qt::Key_PageUp: return hex(0x21);
    case Qt::Key_PageDown: return hex(0x22);
    case Qt::Key_End: return hex(0x23);
    case Qt::Key_Home: return hex(0x24);
    case Qt::Key_Left: return hex(0x25);
    case Qt::Key_Up: return hex(0x26);
    case Qt::Key_Right: return hex(0x27);
    case Qt::Key_Down: return hex(0x28);
    case Qt::Key_Insert: return hex(0x2D);
    case Qt::Key_Delete: return hex(0x2E);
    case Qt::Key_Plus:
    case Qt::Key_Equal: return hex(0xBB);
    case Qt::Key_Minus: return hex(0xBD);
    default: break;
    }
    if (k >= Qt::Key_F1 && k <= Qt::Key_F24)
        return hex(0x70 + (k - Qt::Key_F1));
    return {};
}

// --- the controller ------------------------------------------------------------------------------------

ViewController::ViewController(native::ViewHost *host, ViewControllerSink *sink, QObject *parent)
    : ViewController(host, sink, Options{}, parent)
{
}

ViewController::ViewController(native::ViewHost *host, ViewControllerSink *sink, const Options &options, QObject *parent)
    : QObject(parent), m_host(host), m_sink(sink), m_options(options)
{
    m_repeat = new QTimer(this);
    m_repeat->setInterval(40); // NV§4.4: a held mode key repeats every 40 ms
    connect(m_repeat, &QTimer::timeout, this, &ViewController::repeatHeld);
    m_flush = new QTimer(this);
    m_flush->setSingleShot(true);
    connect(m_flush, &QTimer::timeout, this, [this] {
        if (m_ribbon.dragging)
            ribbonFlush(false);
        else
            flushDrag(false);
    });
}

ViewController::~ViewController()
{
    cancel();
}

void ViewController::cancel()
{
    if (m_drag.active && m_host)
        endDrag();
    if (m_ribbon.dragging && m_host)
        ribbonEnd();
    if (m_hold.started && m_host)
        m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_END"));
    if (m_nav.background && m_nav.started && m_host)
        m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_END"));
    m_hold = Hold{};
    m_nav = Nav{};
    m_repeat->stop();
}

QString ViewController::sceneLocation() const
{
    const qint64 s = m_sink->viewState().scene;
    return s ? u'#' + QString::number(s) : QString();
}

void ViewController::publishInteraction()
{
    ViewInteraction i;
    i.mode = GizmoMode(m_mode);
    i.activeAxis = m_hoverAxis;
    i.ribbonActive = m_ribbon.active;
    i.ribbonShift = m_ribbon.shift;
    if (m_hold.dragging && (m_hold.key == Qt::Key_Q || m_hold.key == Qt::Key_W))
        i.rubberband = QRectF(m_hold.origin, m_hold.last).normalized();
    m_sink->setInteraction(i);
}

void ViewController::shortcut(const QString &mods, const QString &key, const QString &phase)
{
    if (!m_options.shortcuts || !m_host || key.isEmpty())
        return;
    m_host->broadcast(QStringLiteral("COMMAND %1 SHORTCUT {%2} {%3} {%4}").arg(m_host->editorLocation(), mods, key, phase));
}

bool ViewController::keyPress(int qtKey, Qt::KeyboardModifiers mods, bool autoRepeat)
{
    // 2DRibbon (PRB§8.2): Shift (the active marker turns green) and G (move all points) are
    // the plugin's while it takes the mouse; G then does not toggle the grid.
    if (qtKey == Qt::Key_Shift && !m_ribbon.shift) {
        m_ribbon.shift = true;
        publishInteraction();
    }
    if (qtKey == Qt::Key_G && !(mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) && (m_ribbon.g || ribbonArmed())) {
        m_ribbon.g = true;
        return true;
    }
    const QString key = shortcutKeyName(qtKey, mods);
    // A held mode key (O, P, I, U; Q, W rubberband zoom): the renderer repeats it itself (SV§5.2).
    const bool modeKey = !(mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
                      && (qtKey == Qt::Key_O || qtKey == Qt::Key_P || qtKey == Qt::Key_I || qtKey == Qt::Key_U
                          || qtKey == Qt::Key_Q || qtKey == Qt::Key_W);
    if (modeKey && autoRepeat)
        return true; // the 40 ms repeat timer speaks for the window system's auto-repeat
    shortcut(shortcutMods(mods), key, autoRepeat ? QStringLiteral("REPEAT") : QStringLiteral("PRESS"));
    if (modeKey) {
        m_heldKeyName = key;
        m_heldMods = shortcutMods(mods);
        if (m_options.shortcuts)
            m_repeat->start();
    }
    // The manipulator modes of the in-process view [I: N-Q8], kept for parity.
    int mode = -1;
    switch (qtKey) {
    case Qt::Key_W: mode = 0; break;
    case Qt::Key_E: mode = 1; break;
    case Qt::Key_R: mode = 2; break;
    default: break;
    }
    if (mode < 0 || mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return false;
    m_mode = mode;
    publishInteraction();
    return true;
}

void ViewController::keyRelease(int qtKey, Qt::KeyboardModifiers mods, bool autoRepeat)
{
    if (autoRepeat)
        return;
    if (qtKey == Qt::Key_Shift && m_ribbon.shift) {
        m_ribbon.shift = false;
        publishInteraction();
    }
    if (qtKey == Qt::Key_G && m_ribbon.g) {
        m_ribbon.g = false;
        return;
    }
    const QString key = shortcutKeyName(qtKey, mods);
    if (!key.isEmpty() && key == m_heldKeyName) {
        m_repeat->stop();
        m_heldKeyName.clear();
    }
    shortcut(shortcutMods(mods), key, QStringLiteral("RELEASE"));
}

void ViewController::repeatHeld()
{
    if (m_heldKeyName.isEmpty()) {
        m_repeat->stop();
        return;
    }
    shortcut(m_heldMods, m_heldKeyName, QStringLiteral("REPEAT"));
}

void ViewController::focusIn()
{
    if (m_options.focus && m_host)
        m_host->broadcast(QStringLiteral("COMMAND %1 FOCUS").arg(m_host->editorLocation()));
}

void ViewController::focusOut()
{
    m_repeat->stop();
    m_heldKeyName.clear();
    m_ribbon.g = false;
    if (m_ribbon.shift) {
        m_ribbon.shift = false;
        publishInteraction();
    }
    if (m_options.focus && m_host)
        m_host->broadcast(QStringLiteral("COMMAND %1 FOCUS_LOST").arg(m_host->editorLocation()));
}

bool ViewController::execShortcut(int action, const QString &phase)
{
    if (!m_host)
        return false;
    const bool press = phase == QLatin1String("PRESS");
    const bool release = phase == QLatin1String("RELEASE");
    const QString editor = m_host->editorLocation();
    switch (action) {
    case 8: // Unselect
        if (press && !m_sink->viewState().selection.isEmpty() && !sceneLocation().isEmpty()) {
            m_host->execute(sceneLocation() + QStringLiteral("*EDITED_OBJECTS SET {}"));
            m_host->broadcast(QStringLiteral("COMMAND NO_DELAY ANIMATOR SELECT_CHANGED"));
            m_host->broadcast(QStringLiteral("COMMAND ") + editor + QStringLiteral(" EDIT_NONE"));
        }
        return true;
    case 9: case 10: // V / C: show the whole scene (and the cameras), NV§4.4
        if (press)
            showWholeScene(action == 10);
        return true;
    case 11: // Grid
    case 12: { // Bounding box
        const QString prop = action == 11 ? QStringLiteral("*SHOW_GRID") : QStringLiteral("*SHOW_BB");
        if (press) {
            bool err = false;
            const QString v = m_host->execute(editor + prop + QStringLiteral(" GET"), &err).trimmed();
            if (!err)
                m_host->execute(editor + prop + QStringLiteral(" SET ") + (v == QLatin1String("1") ? u'0' : u'1'));
        }
        return true;
    }
    case 17: case 18: case 19: case 20: { // O / P / I / U held modes (NV§4.4)
        static const int keys[4] = {Qt::Key_O, Qt::Key_P, Qt::Key_I, Qt::Key_U};
        if (press)
            m_hold.key = keys[action - 17];
        else if (release && m_hold.key == keys[action - 17]) {
            if (m_hold.started)
                m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_END"));
            m_hold = Hold{};
        }
        return true;
    }
    case 50: case 51: { // Q / W held: rubberband zoom in / out, orthogonal cameras only (NV§4.4)
        const int key = action == 50 ? Qt::Key_Q : Qt::Key_W;
        if (press)
            m_hold.key = key;
        else if (release && m_hold.key == key) {
            const bool drawn = m_hold.dragging;
            m_hold = Hold{};
            if (drawn) {
                m_sink->pointerGrab(false);
                publishInteraction();
            }
        }
        return true;
    }
    case 48: case 49: { // Z / X: ZOOM by tan(ZOOM/2) × 0.6 (NV§4.4)
        if (!press && phase != QLatin1String("REPEAT"))
            return true;
        render::CameraParams cam;
        if (!m_host->camera(&cam))
            return true;
        if (cam.view == render::CameraParams::Orthogonal) {
            // Orthogonal: the frustum by the same factor (ZOOM has no effect there, RC§5) [I].
            scaleFrustum(cam, action == 48 ? 0.6 : 1 / 0.6);
            return true;
        }
        const double t = std::tan(render::radians(cam.fovy) / 2) * (action == 48 ? 0.6 : 1 / 0.6);
        const double fovy = std::clamp(2 * std::atan(t) * 180.0 / M_PI, 0.0001, 179.0);
        cameraSet(QStringLiteral("ZOOM"), num(fovy));
        return true;
    }
    default:
        break;
    }
    if (action >= 21 && action <= 30) {
        if (press && !sceneLocation().isEmpty())
            m_host->execute(sceneLocation() + QStringLiteral("*CURRENT_CAMERA SET %1").arg(action - 20));
        return true;
    }
    // Accepted; not available in OBC yet (QUESTIONS "Implementation notes S3").
    return action >= 1 && action <= 53;
}

void ViewController::mousePress(QPointF px, Qt::MouseButton button, Qt::MouseButtons held, Qt::KeyboardModifiers mods)
{
    Q_UNUSED(held);
    if (m_hold.key && m_hold.key != Qt::Key_O) {
        if (m_hold.key == Qt::Key_Q || m_hold.key == Qt::Key_W) {
            // The rubberband: left button, orthogonal cameras only (NV§4.4).
            render::CameraParams cam;
            if (button != Qt::LeftButton || !m_host || !m_host->camera(&cam) || cam.view != render::CameraParams::Orthogonal)
                return;
            m_hold.origin = px;
        }
        m_hold.dragging = true;
        m_hold.button = button;
        m_hold.last = px;
        m_sink->pointerGrab(true);
        return;
    }
    if (button == Qt::MiddleButton || (button == Qt::LeftButton && (mods & Qt::AltModifier))) {
        m_nav = {true, button == Qt::LeftButton, px};
        m_sink->pointerGrab(true);
        return;
    }
    // An edited 2DRibbon in Interactive Mode consumes the left and right buttons (PRB§8.1): no
    // pick, no manipulator. (Navigation — middle button, Alt + left, the held camera keys —
    // stays the view's: OBC keeps its own camera controls.)
    if (button == Qt::LeftButton || button == Qt::RightButton) {
        qint64 ribbon = 0;
        if (m_ribbon.dragging)
            return;
        if (ribbonArmed(&ribbon)) {
            ribbonPress(ribbon, px, button, mods);
            return;
        }
    }
    if (button != Qt::LeftButton)
        return;
    if (m_hoverAxis >= 0) {
        beginDrag(m_hoverAxis, px);
        if (m_drag.active)
            m_sink->pointerGrab(true);
        return;
    }
    // Orthogonal view: a left drag on the background pans (the guide's orthogonal view
    // controls, NV§4.4); the pick waits for the release so a click still clears the selection.
    render::CameraParams cam;
    if (m_host && m_host->camera(&cam) && cam.view == render::CameraParams::Orthogonal
        && !m_host->pick(px, m_sink->devicePixels())) {
        m_nav = Nav{};
        m_nav.active = true;
        m_nav.background = true;
        m_nav.last = m_nav.origin = px;
        m_sink->pointerGrab(true);
        return;
    }
    pickAt(px, mods & Qt::ControlModifier);
}

void ViewController::mouseMove(QPointF px, Qt::MouseButtons held, Qt::KeyboardModifiers mods)
{
    Q_UNUSED(held);
    if (m_ribbon.dragging) {
        ribbonDragTo(px, mods);
        return;
    }
    if (m_hold.dragging) {
        holdDrag(px);
        return;
    }
    if (m_nav.active) {
        if (m_nav.background && !m_nav.started) {
            // A click until the pointer leaves the threshold; then the pan starts from the press
            // point, so the scene follows the pointer exactly.
            if ((px - m_nav.origin).manhattanLength() < BackgroundDragThresholdPx || !m_host)
                return;
            m_nav.started = true;
            m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_START %1*CAMERA%2  &<Position>")
                                .arg(sceneLocation())
                                .arg(m_sink->viewState().camera));
        }
        navigate(px, m_nav.orbit);
        return;
    }
    if (m_drag.active) {
        dragTo(px);
        return;
    }
    if (ribbonArmed()) {
        // The manipulator does not act while the ribbon takes the mouse.
        if (m_hoverAxis >= 0) {
            m_hoverAxis = -1;
            m_sink->setCursorShape(Qt::ArrowCursor);
            publishInteraction();
        }
        return;
    }
    updateHover(px);
}

void ViewController::mouseRelease(QPointF px, Qt::MouseButton button, Qt::MouseButtons held, Qt::KeyboardModifiers mods)
{
    Q_UNUSED(held);
    if (m_ribbon.dragging) {
        if (button == m_ribbon.button) {
            ribbonEnd();
            m_sink->pointerGrab(false);
        }
        return;
    }
    if (m_hold.dragging && button == m_hold.button) {
        m_hold.dragging = false;
        m_sink->pointerGrab(false);
        if (m_hold.key == Qt::Key_Q || m_hold.key == Qt::Key_W) {
            rubberbandZoom(m_hold.origin, px, m_hold.key == Qt::Key_Q);
            publishInteraction();
        }
        return;
    }
    if (m_nav.active && (button == Qt::MiddleButton || button == Qt::LeftButton)) {
        const Nav nav = m_nav;
        m_nav = Nav{};
        m_sink->pointerGrab(false);
        if (nav.background && button == Qt::LeftButton) {
            if (!nav.started)
                pickAt(px, mods & Qt::ControlModifier); // a click: clears the selection
            else if (m_host) {
                m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_END"));
                m_host->broadcast(QStringLiteral("COMMAND CAMERALIST_EDITOR TRANSFORMATION"));
            }
        }
        return;
    }
    if (m_drag.active && button == Qt::LeftButton) {
        endDrag();
        m_sink->pointerGrab(false);
    }
}

void ViewController::doubleClick(QPointF px, Qt::MouseButton button, Qt::KeyboardModifiers mods)
{
    // As a second press (the window system sends press, release, double-click, release).
    mousePress(px, button, button, mods);
}

void ViewController::leave()
{
    if (m_hoverAxis >= 0 && !m_drag.active) {
        m_hoverAxis = -1;
        publishInteraction();
    }
}

void ViewController::pickAt(QPointF pixel, bool toggle)
{
    if (!m_host)
        return;
    const QString scene = sceneLocation();
    if (scene.isEmpty())
        return;
    const qint64 hit = m_host->pick(pixel, m_sink->devicePixels());
    QList<qint64> selection = m_sink->viewState().selection;
    if (toggle && hit) {
        // Ctrl+click toggles the container, the clicked one becomes primary [I: N-Q8].
        if (selection.contains(hit))
            selection.removeAll(hit);
        else
            selection.prepend(hit);
    } else {
        selection = hit ? QList<qint64>{hit} : QList<qint64>{};
    }
    QStringList locs;
    for (qint64 h : selection)
        locs << m_host->containerLocation(h);
    m_host->execute(scene + QStringLiteral("*EDITED_OBJECTS SET ") + (locs.isEmpty() ? QStringLiteral("{}") : locs.join(u' ')));
    m_host->broadcast(QStringLiteral("COMMAND NO_DELAY ANIMATOR SELECT_CHANGED"));
    m_host->broadcast(QStringLiteral("COMMAND NO_DELAY ANIMATOR SELECT_CHANGED"));
    if (selection.isEmpty())
        m_host->broadcast(QStringLiteral("COMMAND ") + m_host->editorLocation() + QStringLiteral(" EDIT_NONE"));
    else
        m_host->broadcast(QStringLiteral("COMMAND ") + m_host->editorLocation() + QStringLiteral(" EDIT_CONTAINER {")
                          + m_host->containerLocation(selection.first()) + u'}');
}

void ViewController::updateHover(QPointF pixel)
{
    if (!m_host)
        return;
    const native::ViewState st = m_sink->viewState();
    int axis = -1;
    if (st.showBoundingBoxes && !st.selection.isEmpty() && !st.cameraSelected && !m_host->isLocked(st.selection.first())) {
        render::CameraParams cam;
        double w[16], pw[16];
        if (m_host->camera(&cam) && m_host->worldMatrix(st.selection.first(), w) && m_host->parentWorldMatrix(st.selection.first(), pw)) {
            const Gizmo g = gizmoFor(cam, m_sink->frameRectInView(), toMat(w), toMat(pw), GizmoMode(m_mode));
            axis = gizmoHit(g, GizmoMode(m_mode), pixel);
        }
    }
    if (axis != m_hoverAxis) {
        m_hoverAxis = axis;
        m_sink->setCursorShape(axis >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
        publishInteraction();
    }
}

void ViewController::beginDrag(int axis, QPointF pixel)
{
    if (!m_host)
        return;
    const native::ViewState st = m_sink->viewState();
    if (st.selection.isEmpty())
        return;
    Drag d;
    d.active = true;
    d.axis = axis;
    d.container = st.selection.first();
    d.startPixel = pixel;
    render::CameraParams cam;
    if (!m_host->camera(&cam) || !m_host->worldMatrix(d.container, d.world) || !m_host->parentWorldMatrix(d.container, d.parentWorld))
        return;
    const Gizmo g = gizmoFor(cam, m_sink->frameRectInView(), toMat(d.world), toMat(d.parentWorld), GizmoMode(m_mode));
    if (!g.valid)
        return;
    QPointF sa = g.tips[size_t(axis)] - g.origin;
    const double l = std::hypot(sa.x(), sa.y());
    d.screenAxis = l > 0 ? sa / l : QPointF(1, 0);
    d.pxPerUnit = l / (GizmoLengthPx * g.unitsPerPixel);
    static const char *const props[3] = {"POSITION", "ROTATION", "SCALING"};
    const QString loc = m_host->containerLocation(d.container);
    bool err = false;
    const QString value = m_host->execute(loc + QStringLiteral("*TRANSFORMATION*") + QLatin1String(props[m_mode]) + QStringLiteral(" GET"), &err);
    if (err || !parse3(value, d.start))
        return;
    std::copy(d.start, d.start + 3, d.value);
    m_drag = d;
    ViewInteraction i;
    i.mode = GizmoMode(m_mode);
    i.activeAxis = axis;
    m_sink->setInteraction(i);
}

void ViewController::dragTo(QPointF pixel)
{
    Drag &d = m_drag;
    const QPointF delta = pixel - d.startPixel;
    const double along = delta.x() * d.screenAxis.x() + delta.y() * d.screenAxis.y(); // pixels along the handle
    if (!d.started && std::abs(along) < 1 && m_mode != 1)
        return;
    std::copy(d.start, d.start + 3, d.value);
    switch (GizmoMode(m_mode)) {
    case GizmoMode::Move: {
        // World movement along the parent axis, back in parent space (PARENT, P§3.1).
        const double units = along / d.pxPerUnit;
        const Mat4d pw = toMat(d.parentWorld);
        const Vec3d axisWorld = pw.mapVector({d.axis == 0 ? 1.0 : 0.0, d.axis == 1 ? 1.0 : 0.0, d.axis == 2 ? 1.0 : 0.0}).normalized();
        bool ok = false;
        const Vec3d local = pw.inverted(&ok).mapVector(axisWorld * units);
        if (!ok)
            return;
        d.value[0] += local.x;
        d.value[1] += local.y;
        d.value[2] += local.z;
        break;
    }
    case GizmoMode::Rotate:
        // Degrees from the drag distance [I: N-Q8].
        d.value[d.axis] += (delta.x() - delta.y()) * 0.5;
        break;
    case GizmoMode::Scale:
        d.value[d.axis] *= std::max(0.001, 1.0 + along / (GizmoLengthPx));
        break;
    }
    if (!d.started) {
        // One undo step per drag (P§2.2) [label I, M4-G1].
        static const char *const labels[3] = {"Move Container", "Rotate Container", "Scale Container"};
        m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_START ") + m_host->containerLocation(d.container)
                        + QStringLiteral("*TRANSFORMATION  &<") + QLatin1String(labels[m_mode]) + u'>');
        d.started = true;
    }
    d.pending = true;
    flushDrag(false);
}

void ViewController::flushDrag(bool final)
{
    Drag &d = m_drag;
    if (!d.pending || !m_host)
        return;
    const qint64 now = native::steadyNowNs();
    if (!final && now - d.lastSendNs < 33'000'000) { // ≤ 30 Hz (NV§4.2)
        if (!m_flush->isActive())
            m_flush->start(34);
        return;
    }
    static const char *const props[3] = {"POSITION", "ROTATION", "SCALING"};
    const QString loc = m_host->containerLocation(d.container);
    m_host->execute(loc + QStringLiteral("*TRANSFORMATION*") + QLatin1String(props[m_mode]) + QStringLiteral(" SET ") + num(d.value[0])
                    + u' ' + num(d.value[1]) + u' ' + num(d.value[2]));
    m_host->broadcast(QStringLiteral("COMMAND CONTAINER_EDITOR TRANSFORMATION ") + loc);
    d.lastSendNs = now;
    d.pending = false;
}

void ViewController::endDrag()
{
    m_flush->stop();
    if (m_drag.started) {
        flushDrag(true);
        m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_END"));
    }
    m_drag = Drag{};
    publishInteraction();
}

void ViewController::cameraSet(const QString &property, const QString &value)
{
    const QString scene = sceneLocation();
    if (scene.isEmpty() || !m_host)
        return;
    m_host->execute(scene + QStringLiteral("*CAMERA") + QString::number(m_sink->viewState().camera) + u'*' + property + QStringLiteral(" SET ") + value);
}

void ViewController::wheel(QPointF px, QPoint angleDelta, Qt::KeyboardModifiers mods)
{
    Q_UNUSED(px);
    Q_UNUSED(mods);
    // Zoom = the current camera's ZOOM angle [I: N-Q8]; no undo step.
    render::CameraParams cam;
    if (!m_host || !m_host->camera(&cam))
        return;
    const double steps = angleDelta.y() / 120.0;
    if (cam.view == render::CameraParams::Orthogonal) {
        // Orthogonal: the frustum (RC§5), no undo step either [I].
        scaleFrustum(cam, std::pow(0.9, steps));
        return;
    }
    const double fovy = std::clamp(cam.fovy * std::pow(0.9, steps), 0.5, 170.0);
    cameraSet(QStringLiteral("ZOOM"), num(fovy));
}

void ViewController::holdDrag(QPointF pixel)
{
    // NV§4.4: P = position (1 unit per pixel), I = direction (0.1° per pixel), U = zoom.
    render::CameraParams cam;
    if (!m_host || !m_host->camera(&cam))
        return;
    const QPointF delta = pixel - m_hold.last;
    m_hold.last = pixel;
    if (delta.isNull())
        return;
    if (m_hold.key == Qt::Key_Q || m_hold.key == Qt::Key_W) {
        publishInteraction(); // the rubberband follows the pointer; applied on release
        return;
    }
    const bool ortho = cam.view == render::CameraParams::Orthogonal;
    // Orthogonal: Direction is not a parameter of the view (ui §8), so I does nothing [I].
    if (ortho && m_hold.key == Qt::Key_I)
        return;
    if (!m_hold.started) {
        const char *label = m_hold.key == Qt::Key_P ? "Position" : m_hold.key == Qt::Key_I ? "Direction" : "Zoom";
        m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_START %1*CAMERA%2  &<%3>")
                            .arg(sceneLocation())
                            .arg(m_sink->viewState().camera)
                            .arg(QLatin1String(label)));
        m_hold.started = true;
    }
    if (m_hold.key == Qt::Key_P) {
        Vec3d p = cam.position;
        if (m_hold.button == Qt::LeftButton)
            p.x -= delta.x();
        else if (m_hold.button == Qt::RightButton)
            p.z -= delta.y();
        else if (m_hold.button == Qt::MiddleButton)
            p.y += delta.y();
        cameraSet(QStringLiteral("POSITION"), num(p.x) + u' ' + num(p.y) + u' ' + num(p.z));
    } else if (m_hold.key == Qt::Key_I) {
        if (m_hold.button == Qt::LeftButton)
            cameraSet(QStringLiteral("PAN"), num(cam.pan + delta.x() * 0.1));
        else if (m_hold.button == Qt::MiddleButton)
            cameraSet(QStringLiteral("TILT"), num(cam.tilt + delta.y() * 0.1));
    } else if (m_hold.key == Qt::Key_U && m_hold.button == Qt::LeftButton) {
        if (ortho)
            scaleFrustum(cam, std::exp(delta.y() * 0.01)); // up = in, 1 % per pixel [I]
        else
            cameraSet(QStringLiteral("ZOOM"), num(std::clamp(cam.fovy + delta.y() * 0.1, 0.0001, 179.0)));
    }
    m_host->broadcast(QStringLiteral("COMMAND CAMERALIST_EDITOR TRANSFORMATION"));
}

void ViewController::navigate(QPointF pixel, bool orbit)
{
    render::CameraParams cam;
    if (!m_host || !m_host->camera(&cam))
        return;
    const QPointF delta = pixel - m_nav.last;
    m_nav.last = pixel;
    const QRect frame = m_sink->frameRectInView();
    if (frame.isEmpty())
        return;
    const bool ortho = cam.view == render::CameraParams::Orthogonal;
    if (!orbit || ortho) {
        // Middle drag = pan in the camera plane, scaled at the z = 0 plane's distance [I].
        // Orthogonal: by the frustum, so the scene follows the pointer exactly; Alt + left
        // pans too (an orthogonal camera has no direction to orbit, ui §8) [I].
        const double dist = std::max(1.0, std::abs(cam.position.z));
        const double unitsPerPx = 2 * dist * std::tan(render::radians(cam.fovy) / 2) / frame.height();
        const double ux = ortho ? (cam.frustum[1] - cam.frustum[0]) / frame.width() : unitsPerPx;
        const double uy = ortho ? (cam.frustum[3] - cam.frustum[2]) / frame.height() : unitsPerPx;
        const Mat4d c2w = cam.cameraToWorld();
        const Vec3d move = c2w.mapVector({-delta.x() * ux, delta.y() * uy, 0});
        const Vec3d p = cam.position + move;
        cameraSet(QStringLiteral("POSITION"), num(p.x) + u' ' + num(p.y) + u' ' + num(p.z));
        return;
    }
    // Alt + left drag = orbit around the selection (or the origin) [I].
    Vec3d pivot;
    const native::ViewState st = m_sink->viewState();
    double w[16];
    if (!st.selection.isEmpty() && m_host->worldMatrix(st.selection.first(), w))
        pivot = toMat(w).mapPoint({0, 0, 0});
    const double dist = (cam.position - pivot).length();
    const double pan = cam.pan - delta.x() * 0.3;
    const double tilt = std::clamp(cam.tilt - delta.y() * 0.3, -89.0, 89.0);
    const Vec3d offset = (Mat4d::rotationY(pan) * Mat4d::rotationX(tilt)).mapVector({0, 0, dist});
    const Vec3d p = pivot + offset;
    cameraSet(QStringLiteral("POSITION"), num(p.x) + u' ' + num(p.y) + u' ' + num(p.z));
    cameraSet(QStringLiteral("PAN"), num(pan));
    cameraSet(QStringLiteral("TILT"), num(tilt));
}

void ViewController::scaleFrustum(const render::CameraParams &cam, double factor)
{
    const auto &f = cam.frustum;
    const double cx = (f[0] + f[1]) / 2, cy = (f[2] + f[3]) / 2;
    // At least 0.01 units across (a degenerate frustum has no inverse).
    const double hw = std::max(std::abs(f[1] - f[0]) / 2 * factor, 0.005);
    const double hh = std::max(std::abs(f[3] - f[2]) / 2 * factor, 0.005);
    const double sx = f[1] >= f[0] ? 1 : -1, sy = f[3] >= f[2] ? 1 : -1;
    cameraSet(QStringLiteral("FRUSTUM"), num(cx - sx * hw) + u' ' + num(cx + sx * hw) + u' ' + num(cy - sy * hh) + u' ' + num(cy + sy * hh));
}

void ViewController::rubberbandZoom(QPointF from, QPointF to, bool zoomIn)
{
    render::CameraParams cam;
    if (!m_host || !m_host->camera(&cam) || cam.view != render::CameraParams::Orthogonal)
        return;
    const QRect frame = m_sink->frameRectInView();
    const QRectF r = QRectF(from, to).normalized();
    // A click or a sliver is no rectangle (the original needs a drag, NV§4.4).
    if (frame.isEmpty() || r.width() < 4 || r.height() < 4)
        return;
    // The rectangle's share of the frame; the frustum keeps its aspect, so the larger share
    // decides (the whole rectangle stays visible after zooming in) [I].
    const double k = std::max(r.width() / frame.width(), r.height() / frame.height());
    const auto &f = cam.frustum;
    const double w = f[1] - f[0], h = f[3] - f[2];
    // The rectangle's centre relative to the frame centre, in camera-plane units.
    const double dx = ((r.center().x() - frame.x()) / frame.width() - 0.5) * w;
    const double dy = (0.5 - (r.center().y() - frame.y()) / frame.height()) * h;
    // In: the rectangle becomes the frame. Out: the frame shrinks into the rectangle, the old
    // centre landing on the rectangle's centre.
    const double factor = zoomIn ? k : 1 / k;
    const double ox = zoomIn ? dx : -dx / k, oy = zoomIn ? dy : -dy / k;
    const Vec3d p = cam.position + cam.cameraToWorld().mapVector({ox, oy, 0});
    const QString cameraLoc = QStringLiteral("%1*CAMERA%2").arg(sceneLocation()).arg(m_sink->viewState().camera);
    // One undo step for position and frustum (label as the U mode, NV§4.4).
    m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_START %1  &<Zoom>").arg(cameraLoc));
    cameraSet(QStringLiteral("POSITION"), num(p.x) + u' ' + num(p.y) + u' ' + num(p.z));
    scaleFrustum(cam, factor);
    m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_END"));
    m_host->broadcast(QStringLiteral("COMMAND CAMERALIST_EDITOR TRANSFORMATION"));
}

void ViewController::showWholeScene(bool withCameras)
{
    render::CameraParams cam;
    double lo[3], hi[3];
    if (!m_host || sceneLocation().isEmpty() || !m_host->camera(&cam) || !m_host->sceneBounds(withCameras, lo, hi))
        return; // an empty scene: nothing to show
    const Mat4d c2w = cam.cameraToWorld();
    const Vec3d right = c2w.mapVector({1, 0, 0}), up = c2w.mapVector({0, 1, 0}), back = c2w.mapVector({0, 0, 1});
    QList<Vec3d> corners;
    for (int i = 0; i < 8; ++i)
        corners << Vec3d{i & 1 ? hi[0] : lo[0], i & 2 ? hi[1] : lo[1], i & 4 ? hi[2] : lo[2]};
    // A margin of 5 % on each side, so the outline is not on the frame's edge [I].
    constexpr double margin = 1.1;
    Vec3d p = cam.position;
    QString frustum;
    if (cam.view == render::CameraParams::Orthogonal) {
        // The box's extent in the camera plane; Position X/Y moves to its centre, the frustum
        // (centred, 16:9 as the output frame) takes the larger share [I].
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (const Vec3d &c : std::as_const(corners)) {
            const Vec3d d = c - cam.position;
            x0 = std::min(x0, render::dot(d, right));
            x1 = std::max(x1, render::dot(d, right));
            y0 = std::min(y0, render::dot(d, up));
            y1 = std::max(y1, render::dot(d, up));
        }
        constexpr double aspect = 16.0 / 9.0;
        const double hh = std::max({(y1 - y0) / 2, (x1 - x0) / 2 / aspect, 0.005 * aspect}) * margin;
        const double hw = hh * aspect;
        p = cam.position + right * ((x0 + x1) / 2) + up * ((y0 + y1) / 2);
        frustum = num(-hw) + u' ' + num(hw) + u' ' + num(-hh) + u' ' + num(hh);
    } else {
        // Perspective: the direction is kept; the camera sits on the line through the box's
        // centre and moves back until every corner is inside the field of view and beyond
        // the near plane [I].
        const Vec3d centre{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
        const Vec3d forward = back * -1.0;
        const double ty = std::tan(render::radians(std::clamp(cam.fovy, 0.5, 179.0)) / 2) / margin;
        const double tx = ty * (cam.aspect > 0 ? cam.aspect : 16.0 / 9.0);
        double dist = 0;
        for (const Vec3d &c : std::as_const(corners)) {
            const Vec3d q = c - centre;
            const double along = render::dot(q, forward);
            dist = std::max({dist, std::abs(render::dot(q, right)) / tx - along, std::abs(render::dot(q, up)) / ty - along,
                             cam.nearPlane * margin - along});
        }
        p = centre - forward * dist;
    }
    const QString cameraLoc = QStringLiteral("%1*CAMERA%2").arg(sceneLocation()).arg(m_sink->viewState().camera);
    m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_START %1  &<%2>")
                        .arg(cameraLoc, withCameras ? QStringLiteral("Show Whole Scene and Camera") : QStringLiteral("Show Whole Scene")));
    cameraSet(QStringLiteral("POSITION"), num(p.x) + u' ' + num(p.y) + u' ' + num(p.z));
    if (!frustum.isEmpty())
        cameraSet(QStringLiteral("FRUSTUM"), frustum);
    m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_END"));
    m_host->broadcast(QStringLiteral("COMMAND CAMERALIST_EDITOR TRANSFORMATION"));
}

// --- 2DRibbon Interactive Mode (specs/plugins/2dribbon.md PRB§8) --------------------------------------

bool ViewController::ribbonArmed(qint64 *container)
{
    if (!m_host || m_onAir)
        return false;
    const native::ViewState st = m_sink->viewState();
    if (!st.handleEvents || !st.scene || st.cameraSelected || st.selection.isEmpty())
        return false;
    const QString loc = m_host->containerLocation(st.selection.first());
    bool err = false;
    if (m_host->execute(loc + QStringLiteral("*GEOM*TYPE GET"), &err).trimmed() != QLatin1String("2DRibbon") || err)
        return false;
    if (m_host->execute(loc + QStringLiteral("*GEOM*interactive GET"), &err).trimmed() != QLatin1String("1") || err)
        return false;
    if (container)
        *container = st.selection.first();
    return true;
}

bool ViewController::ribbonPointer(QPointF pixel, double out[2])
{
    render::CameraParams cam;
    if (!m_host->camera(&cam))
        return false;
    return ribbonLocalPoint(cam, m_sink->frameRectInView(), toMat(m_ribbon.world), m_ribbon.state, pixel, out);
}

void ViewController::ribbonPress(qint64 container, QPointF pixel, Qt::MouseButton button, Qt::KeyboardModifiers mods)
{
    Ribbon &r = m_ribbon;
    const QString loc = m_host->containerLocation(container);
    r.state = RibbonEdit::read([&](const QString &name, double fallback) {
        bool err = false;
        const QString v = m_host->execute(loc + QStringLiteral("*GEOM*") + name + QStringLiteral(" GET"), &err).trimmed();
        bool ok = false;
        const double x = v.toDouble(&ok);
        return err || !ok ? fallback : x;
    });
    r.container = container;
    r.shift = mods & Qt::ShiftModifier;
    double m[2];
    if (!m_host->worldMatrix(container, r.world) || !ribbonPointer(pixel, m)) {
        publishInteraction();
        return; // consumed; a miss (the far side of the globe) starts no gesture
    }
    // The nearest point becomes the active one: there is no pick radius (PRB§8.3).
    const int nearest = ribbonNearestPoint(r.state, m[0], m[1]);
    if (nearest < 0)
        return;
    r.active = nearest;
    r.dragging = true;
    r.started = false;
    r.button = button;
    r.width = button == Qt::RightButton;
    r.blocked = !r.width && r.state.slave; // Slave Mode disables the move (width editing still works)
    r.last[0] = m[0];
    r.last[1] = m[1];
    r.xyFirst = r.xyLast = r.wFirst = r.wLast = -1;
    m_sink->pointerGrab(true);
    publishInteraction();
}

void ViewController::ribbonDragTo(QPointF pixel, Qt::KeyboardModifiers mods)
{
    Ribbon &r = m_ribbon;
    const bool shift = mods & Qt::ShiftModifier;
    if (shift != r.shift) {
        r.shift = shift;
        publishInteraction();
    }
    double m[2];
    if (!m_host || !ribbonPointer(pixel, m))
        return;
    // The pointer's movement on the plane since the last event, in local units.
    const double dx = m[0] - r.last[0], dy = m[1] - r.last[1];
    r.last[0] = m[0];
    r.last[1] = m[1];
    if ((dx == 0 && dy == 0) || r.blocked)
        return;
    const QList<int> changed = r.width ? ribbonWidth(r.state, r.active, (dx + dy) / 2, shift)
                                       : ribbonMove(r.state, r.active, dx, dy, shift, r.g);
    if (changed.isEmpty())
        return;
    int &first = r.width ? r.wFirst : r.xyFirst, &last = r.width ? r.wLast : r.xyLast;
    for (int i : changed) {
        first = first < 0 ? i : std::min(first, i);
        last = std::max(last, i);
    }
    if (!r.started) {
        // One undo step per gesture, like the manipulator's drags (P§2.2).
        m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_START ") + m_host->containerLocation(r.container) + QStringLiteral("*GEOM  &<")
                        + (r.width ? QStringLiteral("Ribbon Width") : QStringLiteral("Move Control Points")) + u'>');
        r.started = true;
    }
    ribbonFlush(false);
}

// The changed points go to the plugin through its command channel (`UpdateCommand SET UPDATE
// XY|W first last values…`, PRB§9.4): ordinary parameter SETs — the mesh rebuilds, the view
// redraws and the values are stored — one command per run of points instead of two per point.
void ViewController::ribbonFlush(bool final)
{
    Ribbon &r = m_ribbon;
    if ((r.xyFirst < 0 && r.wFirst < 0) || !m_host)
        return;
    const qint64 now = native::steadyNowNs();
    if (!final && now - r.lastSendNs < 33'000'000) { // ≤ 30 Hz, as the manipulator (NV§4.2)
        if (!m_flush->isActive())
            m_flush->start(34);
        return;
    }
    const QString loc = m_host->containerLocation(r.container);
    auto send = [&](int first, int last, bool width) {
        const int chunk = width ? 60 : 30; // under the parameter's 1024 characters
        for (int a = first; a <= last; a += chunk) {
            const int b = std::min(last, a + chunk - 1);
            QString text = QStringLiteral("UPDATE %1 %2 %3").arg(width ? QStringLiteral("W") : QStringLiteral("XY")).arg(a + 1).arg(b + 1);
            for (int i = a; i <= b; ++i) {
                const ribbon::RibbonPoint &p = r.state.points[size_t(i)];
                text += width ? u' ' + num(p.w) : u' ' + num(p.x) + u' ' + num(p.y);
            }
            m_host->execute(loc + QStringLiteral("*GEOM*UpdateCommand SET ") + text);
        }
    };
    if (r.xyFirst >= 0)
        send(r.xyFirst, r.xyLast, false);
    if (r.wFirst >= 0)
        send(r.wFirst, r.wLast, true);
    r.xyFirst = r.xyLast = r.wFirst = r.wLast = -1;
    r.lastSendNs = now;
    // The editor's parameter page re-reads its values (the X / Y / W fields): OBC refreshes the
    // panel, which the original does not (PRB§8.6).
    m_host->broadcast(QStringLiteral("COMMAND PLUGIN_EDITOR RECOMPUTE"));
}

void ViewController::ribbonEnd()
{
    m_flush->stop();
    if (m_ribbon.started) {
        ribbonFlush(true);
        m_host->execute(QStringLiteral("@UNDOREDO REMEMBER_END"));
    }
    m_ribbon.dragging = false;
    m_ribbon.started = false;
    m_ribbon.blocked = false;
    publishInteraction();
}

} // namespace obc::nativeview
