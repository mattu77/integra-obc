// The contract between the native interpreter (GUI thread) and a native
// Scene Editor view (render thread): immutable scene sources, per-object
// deltas applied between frames, the view state, the director clocks, and
// the host interface the view calls back into (specs/native/view.md NV§n,
// performance.md NF§2).
//
// Ownership: the interpreter produces SceneSource / ViewDelta values; they are
// immutable once pushed (shared pointers to const elements), so the render
// thread reads them without locks. Edits between two frames collapse into one
// delta per (object, aspect) (NF§2.2); a frame applies only committed
// transactions, so it never shows half of one command.
#pragma once

#include "codec/AssetId.h"
#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"
#include "render/V4Settings.h"

#include <algorithm>

#include <QImage>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QPointF>
#include <QSize>
#include <QString>
#include <QStringList>

#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>

class QWidget;

namespace obc::render {
struct CameraParams;
} // namespace obc::render

namespace obc::native {

// The steady clock both threads use for director clocks and edit-to-photon
// timestamps (std::chrono::steady_clock, ns).
inline qint64 steadyNowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Everything a mirror needs to build a scene from scratch (NF§2.3: built once
// per load / structural transaction, then updated from deltas).
struct SceneSource {
    qint64 scene = 0;       // the scene handle
    quint64 revision = 0;   // structural revision (grows)
    bool v4 = true;         // RENDERENGINE_VERSION
    // The stream root (id 0) with the 0690 document, the container tree
    // (07C0) assembled, every channel in place: what a save would write.
    std::shared_ptr<const codec::Element> root;
    QList<codec::AssetId> references;  // link list 2 for the 0004 indices of `root`
    QList<qint64> containerHandles;    // pre-order: the k-th 0300 of `root` has this handle
    QList<codec::AssetItem> assets;    // referenced items (images, geometry) resolved so far
    render::V4Settings v4Settings;     // the scene's V4 settings (native/V4Scene.h)
    QHash<int, codec::AssetId> channelImages; // the hub images its Image channels show (image-channels.md IC§4.2)
    // Function plugins switched off in this session, as they were just before: what their last run
    // computed for the drawing is made again from this when a mirror is built (PL§3.5).
    struct FrozenFunction {
        qint64 container = 0;
        QString name;
        std::shared_ptr<const codec::Element> plugin; // 04E1
    };
    QList<FrozenFunction> frozen;
    QString vizVersion; // the Viz version that last wrote the loaded scene (SceneDocument::vizVersion)
    // Producers may assemble the root lazily instead (NF§2.2: a large tree is
    // put together on the consumer's worker, not on the interpreter thread):
    // `assemble` runs once, on the first rootElement().
    std::function<codec::Element()> assemble;
    std::shared_ptr<const codec::Element> rootElement() const;

    struct Lazy {
        QMutex mutex;
        std::shared_ptr<const codec::Element> root;
    };
    std::shared_ptr<Lazy> lazy = std::make_shared<Lazy>(); // shared by copies
};

// A director's clock as a pure function of the steady clock (NR§7.4): both
// threads compute the same time from the same parameters.
struct DirectorClock {
    QString path;          // director index path of the channels (S§12.3 02C0): "0", "1/0"
    qint64 handle = 0;
    double baseTime = 0;   // director time at baseNs
    qint64 baseNs = 0;     // steadyNowNs() time base
    int direction = 0;     // 0 stopped, +1 forward, −1 reverse
    double stopAt = std::numeric_limits<double>::quiet_NaN(); // the next stop point / end in the direction
    double fieldRate = 50; // fields per second of the output format (time snaps to fields while running)

    double timeAt(qint64 nowNs) const
    {
        if (direction == 0)
            return baseTime;
        double dt = double(nowNs - baseNs) * 1e-9;
        if (fieldRate > 0)
            dt = std::floor(dt * fieldRate + 1e-9) / fieldRate;
        double t = baseTime + direction * dt;
        if (!std::isnan(stopAt) && ((direction > 0 && t >= stopAt) || (direction < 0 && t <= stopAt)))
            t = stopAt;
        return t;
    }
    bool runningAt(qint64 nowNs) const
    {
        if (direction == 0)
            return false;
        if (std::isnan(stopAt))
            return true;
        const double t = timeAt(nowNs);
        return direction > 0 ? t < stopAt : t > stopAt;
    }
};

// The view's state (NV§2): which scene, camera, toggles, selection, hover.
struct ViewState {
    qint64 scene = 0;         // shown on the main layer; 0 = empty view (grid only)
    int camera = 1;           // CURRENT_CAMERA, 1-based
    QList<qint64> selection;  // EDITED_OBJECTS containers, primary first
    bool cameraSelected = false; // EDITED_OBJECTS is a camera (draws nothing extra)
    qint64 hover = 0;         // DROP highlight (NV§4.3)
    bool showPostprocessing = false, showCameras = false, showLights = false, defaultLighting = false;
    bool showTitleArea = false, showSafeArea = false, showBoundingBoxes = false, wireframe = false, showGrid = false;
    bool showKey = false; // <V>*KEY: the frame's key signal as grey instead of the fill (NV§2)
    bool handleEvents = false; // <V>*HANDLE_EVENTS: the scene editor's Events ("E") mode — mouse events go to plugins (2DRibbon, PRB§8.1)
    QSize outputSize{1920, 1080}; // the program format's pixels
    double outputAspect = 0;      // its display aspect (0: the pixel ratio)
    double fieldRate = 50;
    // The frame's shape: the height with the display aspect's width (anamorphic
    // formats such as 720 × 576 at 16:9 show 1024 × 576).
    QSize displaySize() const
    {
        if (outputAspect <= 0 || outputSize.height() <= 0)
            return outputSize;
        return QSize(std::max(1, int(outputSize.height() * outputAspect + 0.5)), outputSize.height());
    }
};

// The value-only change of one container (ViewDelta::Values): its stored
// transformation vectors and alpha, as decoded (S§7, S§9.3).
struct ContainerValues {
    qint64 container = 0;
    std::array<float, 3> position{}, rotation{}, scaling{1, 1, 1}, center{};
    float alpha = -1; // the 0302 value 0..1; -1: no alpha
};

// A numeric geometry plugin parameter of one container (ViewDelta::Values):
// the raw payload of its stored value element (S§8.5).
struct ParamValue {
    qint64 container = 0;
    QString name;
    QByteArray payload;
};

struct ViewDelta {
    enum Kind {
        Container, // one container's 0300 element changed (properties, transformation, its channels)
        Values,    // transformation / alpha values of many containers (script writes per field, VR§6.2); never collapsed
        Camera,    // scene camera `index` (0-based, 0270)
        Light,     // scene light `index` (0-based, 05E0)
        Globals,   // the 06B0 globals and document scalars (background, near/far, render engine)
        Structure, // rebuild from `source` (tree structure, load, reload, scene switch, stage structure)
        Clocks,    // director clocks of the shown scene
        View,      // view state
    };
    Kind kind = Container;
    qint64 scene = 0;
    qint64 container = 0;
    int index = 0;
    std::shared_ptr<const codec::Element> element;
    std::shared_ptr<const SceneSource> source;
    QList<DirectorClock> clocks;
    ViewState view;
    QList<ContainerValues> values; // Values
    QList<ParamValue> params;      // Values
    std::shared_ptr<const render::V4Settings> v4; // Globals: the scene's V4 settings (native/V4Scene.h)
    // Container: the scene's link list 2 and resolved items (implicitly
    // shared copies); a mirror adds what it lacks (an image assigned after
    // its build, SceneMirror::syncReferences).
    QList<codec::AssetId> references;
    QList<codec::AssetItem> assets;
    // Globals: the hub images the scene's Image channels show (image-channels.md IC§4.2).
    QHash<int, codec::AssetId> channelImages;
};

// A thread-safe queue of delta transactions from the interpreter thread to
// one view's render thread (NF§2.2).
class ViewFeed
{
public:
    // Interpreter thread: add to the open transaction / close it.
    void push(ViewDelta delta);
    quint64 commit(qint64 nowNs = 0); // returns the transaction number (edit-to-photon tagging)
    // Render thread: every committed transaction since the last take(), in
    // order, with deltas of the same (kind, scene, object) collapsed to the last.
    QList<ViewDelta> take(quint64 *lastTransaction = nullptr);
    // Render thread: a frame containing `transaction` was presented.
    void presented(quint64 transaction, qint64 nowNs);
    // Benchmark: edit-to-photon latencies (ns) recorded since the last call.
    QList<qint64> takeLatencies();
    // Render thread: called (on the committing thread, outside the lock) after
    // every commit, so that an idle view wakes up without polling.
    void setWakeUp(std::function<void()> wakeUp);
    // Render thread: something committed and not yet taken.
    bool hasPending();
    // Any thread: the number of the last committed transaction (benchmarks).
    quint64 lastCommitted();

private:
    QMutex m_mutex;
    QList<ViewDelta> m_open;
    QList<ViewDelta> m_committed;
    quint64 m_lastCommitted = 0;
    quint64 m_lastPresented = 0;
    QList<QPair<quint64, qint64>> m_commitTimes; // transaction, commit time
    QList<qint64> m_latencies;
    std::function<void()> m_wakeUp;
};

// What a view calls into the backend; GUI (interpreter) thread only.
class ViewHost
{
public:
    virtual ~ViewHost() = default;
    virtual QString editorLocation() const = 0; // "EDITOR*1"
    // Executes a command as the backend's own client, with its broadcasts,
    // as the engine handles input in its window (NV§4). Returns the reply.
    virtual QString execute(const QString &command, bool *error = nullptr) = 0;
    // An id-0 message to the editor ("COMMAND CONTAINER_EDITOR TRANSFORMATION #c").
    virtual void broadcast(const QString &payload) = 0;
    // CPU-side queries on the interpreter thread (NF§2.4).
    virtual qint64 pick(QPointF devicePixel, QSize viewPixels) = 0;      // front-most pickable container, 0 = none
    virtual bool unproject(QPointF devicePixel, QSize viewPixels, double out[3]) = 0; // point on z = 0
    virtual bool camera(render::CameraParams *out) = 0;                   // the view's current camera
    virtual bool worldMatrix(qint64 container, double out[16]) = 0;      // column-major
    virtual bool parentWorldMatrix(qint64 container, double out[16]) = 0;
    virtual bool boundingBox(qint64 container, double min[3], double max[3]) = 0; // subtree box in its own space
    // The world-space box of the shown scene's visible geometry (active containers, NV§4.4
    // "show whole scene"); `withCameras`: with the positions of the scene's other cameras
    // (`C`). False for an empty scene.
    virtual bool sceneBounds(bool withCameras, double min[3], double max[3])
    {
        Q_UNUSED(withCameras);
        Q_UNUSED(min);
        Q_UNUSED(max);
        return false;
    }
    virtual bool isLocked(qint64 container) = 0;
    virtual QString containerLocation(qint64 container) const = 0; // "#123"
    // The view's info line (NV§6.3).
    virtual void setViewStatus(const QString &text) = 0;
    // The view's size in device pixels (DROP / UNPROJECT from the editor use it).
    virtual void viewResized(QSize /*devicePixels*/) {}
};

// The view widget, implemented outside obcnative (no widgets here, N§3).
class SceneViewControl
{
public:
    virtual ~SceneViewControl() = default;
    virtual QWidget *widget() const = 0;
    // The last presented frame; without overlays it is the scene frame alone
    // (fidelity tests, NV§6; self-tests, NB§4). Waits up to `timeoutMs` for a
    // first frame and for all GPU resources to be resident.
    virtual QImage grabFrame(bool withOverlays, int timeoutMs = 5000) = 0;
    // The scene frame rendered at `size` (the Snap button, SV§8), key in alpha.
    virtual QImage grabScene(QSize size, int timeoutMs = 10000) { Q_UNUSED(size); Q_UNUSED(timeoutMs); return {}; }
};

using SceneViewFactory = std::function<std::unique_ptr<SceneViewControl>(QWidget *parent, ViewHost *host,
                                                                         std::shared_ptr<ViewFeed> feed)>;

} // namespace obc::native
