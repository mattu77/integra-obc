// The in-process harness (specs/native/split/migration.md SM§4.3; test and
// tool support only, never linked by obc-editor): the native backend
// (specs/native/backend.md NB§n): the editor's command
// language answered in process by the native interpreter (obcnative), with
// the engine's reply ordering (NB§1.2): replies in request order through the
// event loop, never inside send(); the broadcasts a command causes before its
// reply; posted commands in order with the others.
#pragma once

#include "engine/CommandBackend.h"
#include "native/ViewFeed.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QPointer>

#include <deque>
#include <memory>

namespace obc::gh {
class AssetServerClient;
} // namespace obc::gh

namespace obc::native {

class AssetStore;
class Interpreter;
struct ClientContext;

class NativeBackend : public CommandBackend
{
    Q_OBJECT
public:
    explicit NativeBackend(QObject *parent = nullptr);
    ~NativeBackend() override;

    // The editor's own hub session loads and saves (NB§3.5); null = offline.
    void setAssetServer(gh::AssetServerClient *client);
    // Tests and tools: any store (an in-memory hub, MemoryAssetStore).
    void setAssetStore(std::shared_ptr<AssetStore> store);
    // The view implementation (src/app registers it; obcnative has no widgets).
    static void setSceneViewFactory(SceneViewFactory factory);
    // Real-time memory policy (VR§6, gate A11): the calling thread and the
    // threads it creates later allocate node-locally with an explicit policy,
    // which keeps the kernel's automatic NUMA balancing from unmapping the
    // interpreter's pages (each hinting fault costs microseconds; a scan made
    // single logic ticks 3–6× slower). The default placement is the same.
    // Call first thing in main(); start() calls it too. No-op off Linux.
    // (Forwards to native::preferLocalMemory(), native/Memory.h.)
    static void preferLocalMemory();

    Interpreter &interpreter() const { return *m_interpreter; }

    // CommandBackend
    QString displayName() const override { return QStringLiteral("Native renderer %1").arg(m_info.version.section(u' ', -1)); }
    qint64 send(const QString &command, ReplyHandler handler = {}) override;
    qint64 send(const QString &command, QObject *context, ReplyHandler handler) override;
    QFuture<EngineReply> request(const QString &command) override;
    bool post(const QString &command) override;
    int pendingCount() const override { return int(m_queue.size()); }
    bool flush(int msecs = 1000) override;
    bool isConnected() const override { return m_started; }
    void setLoggingEnabled(bool on) override { m_logging = on; }
    bool loggingEnabled() const override { return m_logging; }

    void start() override;
    bool shutdown(ShutdownMode mode = ShutdownMode::Quit) override;
    const EngineInfo &engineInfo() const override { return m_info; }
    bool handshakeDone() const override { return m_started; }
    BackendCapabilities capabilities() const override;

    SceneViewHandle createSceneView(QWidget *parent) override;
    void destroySceneView(const SceneViewHandle &view) override;
    QImage grabSceneFrame(bool withOverlays = false) override;
    QImage snapshotFrame(QSize size) override;
    IconService *icons() override;

    // Runs queued commands now until the queue is empty or `msecs` passed
    // (scripted runs and tests that drive the backend synchronously).
    void processPending(int msecs = 1000);

private:
    struct Queued {
        qint64 id = -1;      // -1: posted
        QString command;
        ReplyHandler handler;
        QPointer<QObject> context;
        bool hasContext = false;
        qint64 queuedNs = 0; // steady clock at enqueue (slow-command diagnostics)
    };
    qint64 enqueue(const QString &command, Queued q);
    void schedule();
    void processSlice();
    void deliverBroadcasts();
    void pushState(); // NB§1.4
    void updateTicks(); // VR§6: the per-field logic tick while a shown scene runs scripts
    void log(QChar dir, const QString &line);
    void emitBroadcast(const QString &payload);

    std::unique_ptr<Interpreter> m_interpreter;
    std::unique_ptr<ClientContext> m_client;
    std::deque<Queued> m_queue;
    QList<QString> m_broadcasts; // emitted by the interpreter for the running command
    bool m_scheduled = false;
    bool m_processing = false;
    bool m_waiting = false;      // the head command waits for an asynchronous result (hub I/O)
    bool m_started = false;
    bool m_logging = false;
    qint64 m_nextId = 1;
    EngineInfo m_info;
    std::unique_ptr<IconService> m_icons;
    std::unique_ptr<SceneViewControl> m_view;
    struct Pushed {
        bool dirty = false;
        QHash<qint64, QPair<bool, double>> directors; // running, time
    };
    QHash<qint64, Pushed> m_pushed; // per scene, what stateChanged said last
    QTimer *m_stateTimer = nullptr;  // while a director runs
    QTimer *m_tickTimer = nullptr;   // while a shown scene has running scripts
    qint64 m_lastField = -1;         // the field of the last logic tick
};

} // namespace obc::native
