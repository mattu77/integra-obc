// One layer of the program channel on the render thread (specs/output/
// outputs.md OO§2.4, timing.md OT§4.4): the layer's scene mirror built on a
// worker from the feed's Structure deltas and then updated in place (the
// native view's scene path, without overlays or composite), evaluated at the
// tick's time T_k, and drawn by render::SceneRenderer into the layer's own
// colour target — the same pass and options as OffscreenRenderer, so a layer
// image equals the offscreen image of the same scene state and time.
//
// Readiness (OT§4.4): a new scene replaces the layer's content only when its
// mirror is built and every texture is resident; meanwhile the old content
// stays and the new scene is warmed with a per-frame upload budget.
#pragma once

#include "native/ViewFeed.h"
#include "render/Renderer.h"

#include <QHash>
#include <QMutex>
#include <QThreadPool>

#include <atomic>
#include <memory>

class QRhi;
class QRhiCommandBuffer;
class QRhiTexture;

namespace obc::native {
class SceneMirror;
} // namespace obc::native

namespace obc::program {

// A mirror built on a worker (shared with the CUE cache).
struct MirrorBuild {
    std::atomic<bool> done{false};
    qint64 scene = 0;
    quint64 revision = 0;
    std::unique_ptr<native::SceneMirror> mirror;
    render::EvaluatedScene evaluated; // the warm-up evaluation (the base of the first fast update)
    int camera = 1;
    bool evaluatedOk = false;
    qint64 builtNs = 0;
    ~MirrorBuild();
};

// Mirrors built ahead of a take (CUE, PO-21), adopted by the first layer
// whose Structure delta has the same scene and revision.
class MirrorCache
{
public:
    std::shared_ptr<MirrorBuild> build(std::shared_ptr<const native::SceneSource> source, int camera);
    std::shared_ptr<MirrorBuild> adopt(qint64 scene, quint64 revision);
    void expire(qint64 nowNs, qint64 maxAgeNs);
    int size() const;

private:
    mutable QMutex m_mutex;
    QList<std::shared_ptr<MirrorBuild>> m_builds;
};

struct LayerFrameStats {
    double applyMs = 0, evalMs = 0, recordMs = 0;
    bool scenePass = false;
    bool warming = false;
    bool adopted = false;  // a new scene's first frame on this layer (pipelines, mesh uploads: QUESTIONS O-I9)
    bool early = false;    // the evaluation made ahead on the worker was used
    bool hadAhead = false; // one was waiting
};

class LayerRenderer
{
public:
    struct Options {
        int samples = -1;            // as OffscreenRenderer (-1: 1 for V3, the largest ≤ 8 for V4)
        qint64 warmupBudget = 8 << 20; // texture bytes per frame while a new scene warms
        qint64 readyTimeoutNs = 5'000'000'000; // switch anyway after this (OT§4.4)
        // Evaluate the next tick on the layer's own worker while the GPU draws
        // this one (the times of T_{k+1} are known): the render thread then only
        // records. Deltas between the two discard the early evaluation.
        bool evaluateAhead = true;
        qint64 periodNs = 16'666'667;
        // The layer draws Image channels: the main layer only (image-channels.md IC§4.8).
        bool imageChannels = true;
    };
    LayerRenderer(QRhi *rhi, MirrorCache *cache, const Options &options);
    ~LayerRenderer();

    bool isValid() const;
    // The render loop's estimate of how long a frame takes from the end of the layers'
    // recording to its completion (the last frame's GPU wait): the early evaluation
    // aims at the tick the next frame will actually have (InternalClock skips ticks).
    void setTailEstimate(qint64 ns) { m_tailNs = ns; }
    QString error() const { return m_error; }

    // Render thread: the deltas taken from the layer's feed for this frame.
    void apply(QList<native::ViewDelta> deltas);
    // Render thread: evaluates at `tickNs` and records the scene pass when the
    // image changes (running directors, deltas, warm-up). `size` = program size.
    bool frame(QRhiCommandBuffer *cb, QSize size, qint64 tickNs, LayerFrameStats *stats);
    void frameSubmitted();
    // Render thread: a new program format (size via frame(), rate here); redraws.
    void reformat(qint64 periodNs);

    // The layer image of the last frame (null when the layer is empty).
    QRhiTexture *texture() const;
    bool isV4() const;
    bool hasContent() const;
    qint64 scene() const; // the scene shown (0 = none)
    bool warming() const { return m_incoming != nullptr; }
    // The image as OffscreenRenderer returns it (tests): a read-back of the layer target.
    render::SceneRenderer &sceneRenderer() { return *m_scene; }

private:
    struct Ahead;
    void launchAhead(qint64 tickNs);
    // Waits for the early evaluation; `keep`: it is used for `tickNs`, else its
    // result only becomes the base of the next update.
    bool joinAhead(qint64 tickNs = -1);
    void startBuild(std::shared_ptr<const native::SceneSource> source);
    void applyDelta(const native::ViewDelta &d);
    bool evaluate(native::SceneMirror &mirror, render::EvaluatedScene &out, bool &haveEvaluated, bool full,
                  const QList<native::DirectorClock> &clocks, int camera, QHash<QString, double> &times, qint64 tickNs);
    void adoptIncoming();

    QSize m_outputSize{1920, 1080}; // the program format's frame (frame()'s size)
    MirrorCache *m_cache;
    Options m_options;
    std::unique_ptr<render::SceneRenderer> m_scene;
    QString m_error;

    // Shown.
    std::unique_ptr<native::SceneMirror> m_mirror;
    render::EvaluatedScene m_evaluated;
    bool m_haveEvaluated = false;
    bool m_fullEvaluation = true;
    bool m_dirty = true;
    bool m_wasRunning = false;
    int m_settle = 0; // further scene passes of a still frame that reads its history (SSR, R4P§2)
    bool m_hasImage = false;
    // Building / warming.
    std::shared_ptr<MirrorBuild> m_build;                    // on a worker
    std::shared_ptr<const native::SceneSource> m_nextSource; // the structure after it
    std::shared_ptr<const native::SceneSource> m_startSource; // to start at the end of this take
    QList<native::ViewDelta> m_afterBuild;                   // object deltas for the mirror being built
    std::shared_ptr<MirrorBuild> m_incoming;                 // built, warming its textures
    qint64 m_incomingSinceNs = 0;
    int m_incomingBestPending = 0, m_incomingStalled = 0;
    render::EvaluatedScene m_incomingEvaluated;
    bool m_incomingHaveEvaluated = false;

    // The latest view state and clocks from the feed (the scene the layer is
    // switching to), and those of the scene shown until the switch.
    native::ViewState m_view;
    QHash<qint64, QList<native::DirectorClock>> m_clocks; // per scene
    QHash<qint64, int> m_camera;                           // per scene (CURRENT_CAMERA)
    QHash<QString, double> m_shownTimes, m_incomingTimes;

    std::shared_ptr<Ahead> m_ahead;
    qint64 m_tailNs = 0; // the render loop's estimate of the time from this frame's record to its completion
    std::unique_ptr<QThreadPool> m_evalPool;
};

} // namespace obc::program
