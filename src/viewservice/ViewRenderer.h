// The render-thread side of the native Scene Editor view (specs/native/
// view.md NV§1–§3, performance.md NF§2): takes the ViewFeed transactions at
// frame start, keeps a SceneMirror (built on a worker after a Structure
// delta, then updated in place from Container / Camera / Light / Globals
// deltas), evaluates animation from the director clocks on this thread,
// records the scene pass with render::SceneRenderer into the scene texture
// and composites it with the overlays into the output target (a swapchain
// or an offscreen texture). Owned and used by one render thread; the
// setters marked "any thread" are the only cross-thread entry points.
#pragma once

#include "ViewGeometry.h"

#include "native/ViewFeed.h"
#include "render/Renderer.h"

#include <QHash>
#include <QImage>
#include <QMutex>
#include <QString>
#include <QWaitCondition>

#include <atomic>
#include <functional>
#include <memory>

class QRhi;
class QRhiBuffer;
class QRhiCommandBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderPassDescriptor;
class QRhiRenderTarget;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiTexture;

namespace obc::native {
class SceneMirror;
} // namespace obc::native

namespace obc::nativeview {

// Interaction state of the GUI thread that the overlays draw (NV§4.2).
struct ViewInteraction {
    GizmoMode mode = GizmoMode::Move;
    int activeAxis = -1;      // hovered or dragged handle
    bool gizmoAllowed = true; // the primary selection is not locked
    // 2DRibbon (PRB§7.2): the active control point (0-based; point 1 until one is picked) and
    // whether Shift is held (the active marker turns green).
    int ribbonActive = 0;
    bool ribbonShift = false;
    // Q / W rubberband zoom of an orthogonal camera (NV§4.4): the dragged rectangle in
    // view pixels, empty when none.
    QRectF rubberband;
};

struct FrameStats {
    double cpuMs = 0;     // the whole frame() on the render thread
    double applyMs = 0;   // delta application (incl. mirror swaps)
    double evalMs = 0;    // animation, function pass, evaluation
    double recordMs = 0;  // scene pass + composite recording
    double animMs = 0, settleMs = 0, evaluateMs = 0, scenePassMs = 0; // details of evalMs / recordMs
    int items = 0;        // draw items
    bool scenePass = false; // the scene texture was re-rendered
    int pendingUploads = 0;
    quint64 transaction = 0; // the last feed transaction this frame contains
};

class ViewRenderer
{
public:
    ViewRenderer(QRhi *rhi, std::shared_ptr<native::ViewFeed> feed);
    ~ViewRenderer();

    bool isValid() const;
    QString error() const { return m_error; }

    // Render thread: whether a frame is needed now (feed transactions, running
    // directors, a pending mirror build or grab, changed interaction or size).
    bool wantsFrame(qint64 nowNs);
    // Records one frame on `cb` into `target` of `pixels` device pixels.
    // `targetTexture` is the target's colour texture for an offscreen target,
    // or null for a swapchain (then grabs read the back buffer).
    bool frame(QRhiCommandBuffer *cb, QRhiRenderTarget *target, QRhiTexture *targetTexture, QSize pixels, qint64 nowNs);
    // After the frame was submitted: resource eviction, grab completion,
    // the feed's edit-to-photon stamp.
    void frameSubmitted(qint64 nowNs);
    FrameStats lastStats() const { return m_stats; }
    // Render thread: whether a grab waits (the loop then finishes the frame
    // on the GPU so that the read-back completes at once).
    bool grabPending() const;

    // Any thread.
    void setInteraction(const ViewInteraction &i);
    // On Air: the editing overlays of plugins are not drawn (2DRibbon, PRB§7.1).
    void setOnAir(bool on);
    // Upload budget per frame (bytes, NF§2.3); 0 = unlimited.
    void setUploadBudget(qint64 bytes) { m_uploadBudget = bytes; }
    // Grabs of the next presented frame; without overlays the scene frame
    // alone at the frame rectangle's size (equal to OffscreenRenderer's image
    // for the same evaluated scene). The frame is taken once the mirror, the
    // feed and every texture are resident. requestGrab() then poll takeGrab()
    // (true once the image is there; null when nothing is shown).
    // A non-empty `sceneSize` (no overlays) renders the scene frame at that size
    // for the grab (the Snap button, SV§8) and keeps the key in V3 frames' alpha;
    // the view returns to its own size on the next frame.
    void requestGrab(bool withOverlays, QSize sceneSize = {});
    bool takeGrab(QImage *image);
    // "Approximate: …" reasons of the shown frame (NV§6.3); empty for exact scenes.
    QString statusLine() const;
    // The view state last applied (the GUI thread reads selection / camera).
    native::ViewState viewState() const;
    // Where the last frame placed the scene frame in the view (device pixels).
    QRect frameRectInView() const;
    // Called by the render thread loop when the target was resized.
    void markDirty() { m_dirty = true; }

private:
    struct Build;
    void applyDeltas(qint64 nowNs);
    void applyDelta(const native::ViewDelta &d);
    void startBuild(std::shared_ptr<const native::SceneSource> source);
    static void retire(std::unique_ptr<native::SceneMirror> mirror);
    bool evaluate(qint64 nowNs);
    void buildOverlays(QSize pixels, QRect frame);
    bool createPipelines(QRhiRenderPassDescriptor *rp, int samples);

    QRhi *m_rhi;
    std::shared_ptr<native::ViewFeed> m_feed;
    std::unique_ptr<render::SceneRenderer> m_scene;
    QString m_error;

    std::unique_ptr<native::SceneMirror> m_mirror;
    std::shared_ptr<Build> m_build;          // a mirror being built on a worker
    std::shared_ptr<const native::SceneSource> m_nextSource; // the structure after it
    QList<native::ViewDelta> m_afterBuild;   // object deltas for the mirror being built
    native::ViewState m_view;
    QList<native::DirectorClock> m_clocks;
    QHash<QString, double> m_times;
    quint64 m_transaction = 0;
    bool m_dirty = true;       // the scene must be re-evaluated and its pass re-rendered
    bool m_overlayDirty = true;
    bool m_wasRunning = false;
    bool m_particles = false; // the shown scene simulates particles on the wall clock
    int m_settle = 0;          // further scene passes of a still frame that reads its history (SSR, R4P§2)
    bool m_continuous = false; // the scene pass reseeds its noise every frame (SSR, TAA): a still view keeps drawing
    QSize m_lastPixels;
    QRect m_lastFrame;
    render::EvaluatedScene m_evaluated;
    bool m_haveEvaluated = false;
    bool m_fullEvaluation = true; // something besides the clocks changed
    OverlayGeometry m_overlay;
    qint64 m_uploadBudget = 4 << 20;
    FrameStats m_stats, m_detail;

    // GPU resources of the composite and overlay passes.
    QRhiRenderPassDescriptor *m_rp = nullptr;
    int m_samples = 1;
    QRhiGraphicsPipeline *m_compositePs = nullptr, *m_linePs = nullptr, *m_triPs = nullptr;
    QRhiBuffer *m_quad = nullptr, *m_compositeUbuf = nullptr, *m_overlayUbuf = nullptr, *m_overlayVbuf = nullptr;
    quint32 m_overlayVbufSize = 0;
    QRhiSampler *m_sampler = nullptr;
    QRhiShaderResourceBindings *m_compositeSrb = nullptr, *m_overlaySrb = nullptr;
    QRhiTexture *m_srbTexture = nullptr;
    QRhiTexture *m_dummy = nullptr;
    bool m_quadUploaded = false;

    // Cross-thread state.
    mutable QMutex m_mutex;
    ViewInteraction m_interaction;
    bool m_interactionChanged = true;
    bool m_onAir = false;
    native::ViewState m_publishedView;
    QRect m_publishedFrame;
    QString m_status;
    struct Grab {
        bool overlays = false;
        QSize size;
        bool requested = false, recorded = false, done = false;
        QImage image;
    };
    Grab m_grab;
    std::unique_ptr<struct QRhiReadbackResult> m_grabRead;
    bool m_grabReadIsScene = false;
    bool m_grabKeepAlpha = false;
    QSize m_lastSceneSize;     // the size the scene pass last rendered at
};

} // namespace obc::nativeview
