// The program channel (specs/output/README.md O§3, timing.md OT, outputs.md
// OO§1–§2): three layers (back, main, front), each fed by its own ViewFeed
// from the interpreter, drawn on one program render thread at the master
// clock's ticks, composed into the program frame and handed to the outputs.
//
// Threads (OT§2): the control thread (the interpreter's) creates the channel,
// publishes model changes through publish() and adds / removes outputs; the
// render thread owns the QRhi, the layers, the compose pass and every output's
// GPU work, and waits only for the clock (or the master window's vblank) and,
// bounded by 2 ms, for the logic tick of the frame (OT§3.3).
#pragma once

#include "LayerRenderer.h"
#include "Output.h"
#include "ProgramClock.h"
#include "ProgramStats.h"
#include "VideoFormat.h"

#include <QImage>
#include <QLoggingCategory>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QWaitCondition>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QThread;
class QVulkanInstance;
class QOffscreenSurface;

namespace obc::native {
class ViewFeed;
} // namespace obc::native

namespace obc::program {

Q_DECLARE_LOGGING_CATEGORY(lcProgram)
Q_DECLARE_LOGGING_CATEGORY(lcClock)

enum class LayerId { Back = 0, Main = 1, Front = 2 };
constexpr int kLayers = 3;

struct ProgramSettings {
    VideoFormat format = *VideoFormat::fromId(QStringLiteral("1080I_5000_SMPTE274"));
    enum class Clock { Auto, Internal, Window } clock = Clock::Auto;
    QString clockWindow;            // window:<id>
    int samples = -1;               // MSAA as the editor's view / OffscreenRenderer (NF§5.4)
    qint64 warmupBudget = 8 << 20;  // texture bytes per frame while a taken scene warms (OT§4.4)
    int readyTimeoutMs = 5000;      // program.readyTimeout
    QString backend;                // "vulkan" | "gl" (empty: OBC_RHI, then Vulkan)
    QString device;                 // Vulkan physical device index (render.device)
    bool realtime = true;           // process.realtime = auto (OT§2.3)
    int logicWaitUs = 2000;         // the bounded wait for the frame's logic tick (OT§3.3)
    bool evaluateAhead = true;
    double presentPhase = 0.75;     // a hosted (non-master) window frame is presented at T_k + phase · P (0: at once)
    bool hostInWindow = true;       // record the program frame inside a non-master window's swapchain frame (pipelined; see ProgramChannel.cpp)      // layers evaluate tick k+1 on their worker while k draws (LayerRenderer)
};

// A transaction committed to the layer feeds and the first frame that shows it (OT§5.3).
struct FrameTag {
    qint64 frame = -1;
    quint64 transaction = 0;
};

class CaptureOutput;

class ProgramChannel : public QObject
{
    Q_OBJECT
public:
    explicit ProgramChannel(const ProgramSettings &settings, QObject *parent = nullptr);
    ~ProgramChannel() override;

    const ProgramSettings &settings() const { return m_settings; }
    VideoFormat format() const; // a copy: the render thread replaces it on setFormat
    // Control thread: a new program format while running (OO§2.2). Remove the
    // outputs first and reopen them after; layers and the tick count stay.
    bool setFormat(const VideoFormat &format, QString *error = nullptr);

    // The layer feeds (the interpreter's program views push into them).
    std::shared_ptr<native::ViewFeed> layerFeed(LayerId layer) const { return m_feeds[size_t(layer)]; }

    // Control thread. Creates the render thread and its QRhi; false when no
    // usable GPU / renderer (exit code 4 of obc-renderer).
    bool start(QString *error = nullptr);
    void stop();
    bool isRunning() const;
    QString backendName() const;
    QString deviceName() const;
    // The program's device traces rays: its reflections can be ray traced (render/RtDevice.h).
    bool rayTracingAvailable() const;
    // The Vulkan instance windows must use (null with OpenGL).
    QVulkanInstance *vulkanInstance() const;
    bool isOpenGL() const;
    // Metal (macOS): windows take a Metal surface.
    bool isMetal() const;

    // Runs `f` on the render thread between two frames and waits for it (at
    // most `timeoutMs`; false when it did not run in time). Outputs use it to
    // release swapchains before their window surface goes.
    bool runOnRenderThread(std::function<void()> f, int timeoutMs = 1000);

    // Outputs: open() them first (control thread), then add; remove before close().
    void addOutput(std::shared_ptr<Output> output);
    void removeOutput(const QString &id);
    QList<std::shared_ptr<Output>> outputs() const;
    // The internal capture consumer (PO-52 SNAPSHOT, PO§2.3, tests): always present.
    CaptureOutput &capture() const { return *m_capture; }

    // The journal (OT§5): `publish` runs the interpreter's publish (feed
    // commits) atomically with respect to the render thread's take of the
    // three feeds; returns the transaction number.
    quint64 publish(const std::function<void()> &publish);
    quint64 lastTransaction() const { return m_transaction.load(); }
    // The first program frame whose take contained `transaction` (OT§5.3); nullopt if not yet.
    std::optional<qint64> frameContaining(quint64 transaction) const;
    qint64 lastFrame() const { return m_lastFrame.load(); }
    bool isRendererReady() const { return m_lastFrame.load() >= 0; }

    // The logic tick (OT§3.3): called on the render thread right after the
    // journal take of frame k with k + 1, the tick whose logic should run now.
    void setTickHandler(std::function<void(qint64 tick, qint64 tickNs)> handler);
    // Control thread: whether logic ticks run (scripts / running directors) and
    // that the logic of `tick` has been committed.
    void setLogicActive(bool on) { m_logicActive = on; }
    void logicCommitted(qint64 tick) { m_logicDone = tick; }

    // RENDERER*UPDATE (PO-48), layer visibility (PO-44).
    void setUpdateEnabled(bool on) { m_update = on; }
    bool updateEnabled() const { return m_update; }
    // On demand (an editor's renderer off air): the layers are drawn only while an output
    // takes the frames (a window, a stream, the capture of a program monitor or SNAPSHOT);
    // the clock, the frame count and the layers' scenes keep running. Unwatched frames would
    // only load the GPU the editor's views draw with.
    void setRenderOnDemand(bool on) { m_onDemand = on; }
    bool renderOnDemand() const { return m_onDemand; }
    // Frames a consumer that just began to watch lets pass before it takes one: effects that
    // read the frames before (SSR, its accumulation) have settled by then.
    static constexpr int kOnDemandSettleFrames = 8;
    void setLayerActive(LayerId layer, bool on) { m_layerActive[size_t(layer)] = on; }
    bool layerActive(LayerId layer) const { return m_layerActive[size_t(layer)]; }

    // CUE (PO-21): builds the scene's mirror ahead of a take; done() when ready.
    std::shared_ptr<MirrorBuild> cue(std::shared_ptr<const native::SceneSource> source, int camera);

    // Measurements.
    StatsRing &stats() { return m_stats; }
    const StatsRing &stats() const { return m_stats; }
    QString clockSource() const;
    quint64 droppedFrames() const { return m_dropped.load(); }

    // Tests: run one tick of the internal clock now (no waiting); only before start().
    // (Not used by obc-renderer.)

signals:
    void clockSourceChanged(const QString &source);

private:
    class RenderThread;
    friend class RenderThread;
    void post(std::function<void()> f);

    ProgramSettings m_settings;
    std::array<std::shared_ptr<native::ViewFeed>, kLayers> m_feeds;
    std::unique_ptr<RenderThread> m_thread;
    std::shared_ptr<CaptureOutput> m_capture;
    QVulkanInstance *m_vulkan = nullptr;
    bool m_metal = false; // set in start(): the render thread creates a Metal QRhi
    std::unique_ptr<QOffscreenSurface> m_fallbackSurface;
    MirrorCache m_cache;

    mutable QMutex m_outputsMutex;
    QList<std::shared_ptr<Output>> m_outputs; // control-thread view

    QMutex m_journal;
    std::atomic<quint64> m_transaction{0};
    std::function<void(qint64, qint64)> m_tickHandler;
    std::atomic<bool> m_logicActive{false};
    std::atomic<qint64> m_logicDone{-1};
    std::atomic<bool> m_update{true};
    std::atomic<bool> m_onDemand{false};
    std::array<std::atomic<bool>, kLayers> m_layerActive{true, true, true};
    std::atomic<qint64> m_lastFrame{-1};
    std::atomic<quint64> m_dropped{0};

    mutable QMutex m_tagMutex;
    std::array<FrameTag, 4096> m_tags{};
    quint64 m_tagCount = 0;

    StatsRing m_stats;
    mutable QMutex m_infoMutex;
    QString m_backendName, m_deviceName, m_clockSource;
    bool m_rayTracing = false;
};

// The capture consumer (OO§1.3): RGBA8 read-backs of program frames, the
// latest and optionally the last `keep` frames by number (tests, SNAPSHOT).
class CaptureOutput : public Output
{
public:
    QString id() const override { return QStringLiteral("capture"); }
    QString kind() const override { return QStringLiteral("capture"); }
    Clocking clocking() const override { return Clocking::Paced; }
    OutputRequest request(const VideoFormat &) const override;
    bool open(const VideoFormat &, QString *) override { return true; }
    void close() override {}
    bool active() const override { return isEnabled(); }
    void record(QRhiCommandBuffer *, const ProgramFrameGpu &) override {}
    void deliver(std::shared_ptr<const OutputFrame> frame) override;
    OutputStatus status() const override;

    // Any thread. Read-backs run only while enabled (they cost a copy per frame).
    void setEnabled(bool on, int keep = 1);
    // The program monitor's hold (SV§6.2), apart from setEnabled's (tests, SNAPSHOT).
    void setMonitorWanted(bool on);
    bool isEnabled() const { return m_enabled.load() || m_monitor.load(); }
    // The latest captured frame (RGBA8888, top-down) and its number; null if none.
    QImage latest(qint64 *frame = nullptr) const;
    // A kept frame by number (null if not kept).
    QImage frame(qint64 number) const;
    // Waits (event loop not needed) until a frame ≥ `number` was captured.
    bool waitFor(qint64 number, int timeoutMs) const;
    QList<qint64> keptFrames() const;
    // Called on the delivering thread after each captured frame, outside the
    // capture's lock (the program monitor wakes its view thread, SV§6.2).
    void setFrameListener(std::function<void()> listener);

    static QImage toImage(const OutputFrame &f);

private:
    mutable QMutex m_mutex;
    mutable QWaitCondition m_cond;
    std::atomic<bool> m_enabled{false};
    std::atomic<bool> m_monitor{false};
    int m_keep = 1;
    QList<std::shared_ptr<const OutputFrame>> m_frames;
    quint64 m_delivered = 0;
    std::function<void()> m_listener;
};

} // namespace obc::program
