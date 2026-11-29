#include "NativeBackend.h"

#include "render/ReflectionsEngine.h"

#include "native/Memory.h"

#include "native/AssetStore.h"
#include "native/Interpreter.h"
#include "native/LiveInputControl.h"

#include "livein/ClipControl.h"
#include "livein/ClipPlayers.h"
#include "livein/LiveSources.h"
#include "native/ScriptBridge.h"
#include "native/Stage.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QImage>
#include <QPromise>
#include <QTimer>

#if defined(__linux__)
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#endif

namespace obc::native {

namespace {

SceneViewFactory &viewFactory()
{
    static SceneViewFactory f;
    return f;
}

QString escapeForLog(QString s)
{
    s.replace(u'\n', QStringLiteral("\\n"));
    return s;
}

constexpr int SliceMs = 4; // NF§3.2: the interpreter yields after 4 ms

// Native icons: our own SVGs only (NB§3.1); object thumbnails are rendered
// by the view when it exists (not yet: the SVG fallback is used).
class NativeIcons : public IconService
{
public:
    void requestIconPng(const QString &key, int w, int h, QObject *context, IconHandler handler) override
    {
        Q_UNUSED(key);
        Q_UNUSED(w);
        Q_UNUSED(h);
        if (!handler)
            return;
        QPointer<QObject> ctx = context;
        QTimer::singleShot(0, context ? context : qApp, [ctx, handler, hasCtx = context != nullptr] {
            if (!hasCtx || ctx)
                handler({}, QStringLiteral("no engine icon (native backend)"));
        });
    }
    bool isAvailable() const override { return false; }
};

// The Live channel sources in process (live-sources.md LS§4): the same keys as
// obc-renderer, without a configuration file.
class InProcessLiveControl : public LiveInputControl
{
public:
    std::optional<QString> get(const QString &key) override { return livein::keyGet(m_manager, key); }
    QString set(const QString &key, const QString &value) override { return livein::keySet(m_manager, key, value, nullptr); }

private:
    livein::LiveInputManager m_manager;
};

} // namespace

void NativeBackend::setSceneViewFactory(SceneViewFactory factory)
{
    viewFactory() = std::move(factory);
}

NativeBackend::NativeBackend(QObject *parent)
    : CommandBackend(parent)
    , m_interpreter(std::make_unique<Interpreter>())
    , m_client(std::make_unique<ClientContext>())
    , m_icons(std::make_unique<NativeIcons>())
{
    m_logging = qEnvironmentVariableIntValue("OBC_LOG_COMMANDS") != 0;
    m_interpreter->setLiveInputControl(std::make_shared<InProcessLiveControl>());
    // The Clip channel players in process (clip-players.md CP§4): the same keys as obc-renderer,
    // without a configuration file; OBC_CLIPIN_ROOT sets the clip root of a test.
    {
        auto players = std::make_shared<livein::ClipPlayerManager>();
        players->setPaths(livein::parseClipPaths(qEnvironmentVariable("OBC_CLIPIN_ROOT"), QString()));
        m_interpreter->setClipPlayerControl(std::make_shared<livein::ClipControl>(players));
    }
    connect(m_interpreter.get(), &Interpreter::broadcast, this, [this](const QString &payload) {
        if (m_processing)
            m_broadcasts.append(payload); // emitted before the reply of the running command (NB§1.2)
        else
            emitBroadcast(payload);       // asynchronous (image loads, playback, the view's input)
    });
    connect(m_interpreter.get(), &Interpreter::viewStatus, this, [this](int, const QString &text) { emit viewStatusChanged(text); });
}

NativeBackend::~NativeBackend()
{
    m_view.reset();
    m_queue.clear();
}

void NativeBackend::setAssetServer(gh::AssetServerClient *client)
{
    m_interpreter->setAssetStore(client ? AssetStore::forHub(client) : nullptr);
}

void NativeBackend::setAssetStore(std::shared_ptr<AssetStore> store)
{
    m_interpreter->setAssetStore(std::move(store));
}

BackendCapabilities NativeBackend::capabilities() const
{
    BackendCapabilities c;
    c.worldSpaceAlwaysValid = true;
    c.rendersWithoutView = true;
    c.pushesPlaybackState = true;
    c.pushesPropertyChanges = false;
    c.sharedWithOtherClients = false;
    c.hostsForeignWindow = false;
    c.hasScripting = true; // VizScript (specs/script/)
    c.canWriteEngineConfig = false;
    c.canMergeGeometry = true; // T-29, T-30 (merge-split-geometry.md)
    // OBC import extensions (fbx-import.md "OBC extensions"): the tokens obc-renderer reports.
    c.tokens << QStringLiteral("fbx-import-extensions") << QStringLiteral("obj-mtl-textures");
    // OBC export (obc-export.md OX§1).
    c.tokens << QStringLiteral("geom-obj-export") << QStringLiteral("scene-fbx-export");
    // Ray-traced reflections (render/v4/rt-reflections.md RTR§1): where the device can; in
    // process the engine is chosen by OBC_REFLECTIONS.
    if (render::rtReflectionsSupported())
        c.tokens << QStringLiteral("rt-reflections");
    c.tokens << QStringLiteral("reflections=") + render::reflectionsEngineName(render::rtReflectionsSupported() ? render::requestedReflections()
                                                                                                                   : render::ReflectionsEngine::Ssr);
    // Live channel sources (live-sources.md LS§4).
    c.tokens << QStringLiteral("live-inputs");
    if (livein::devicesAvailable())
        c.tokens << QStringLiteral("live-devices");
    // Clip channel players (clip-players.md CP§4).
    c.tokens << QStringLiteral("clip-channels");
    c.canUngroupSubscene = false;
    c.iconSource = BackendCapabilities::IconSource::OwnRendered;
    return c;
}

IconService *NativeBackend::icons()
{
    return m_icons.get();
}

void NativeBackend::preferLocalMemory()
{
    native::preferLocalMemory();
}

void NativeBackend::start()
{
    if (m_started)
        return;
    preferLocalMemory();
    // NB§2.3: the native handshake is local; the same reads as the engine's.
    m_info = EngineInfo{};
    auto get = [this](const QString &c) { return m_interpreter->run(c, *m_client); };
    QString v = get(QStringLiteral("MAIN VERSION")).payload;
    if (v.startsWith(QLatin1String("Version:")))
        v = v.mid(8).trimmed();
    m_info.version = v;
    m_info.startupMode = get(QStringLiteral("MAIN*STARTUP_MODE GET")).payload.trimmed();
    m_info.trioActive = false;
    m_info.onAir = false;
    m_info.dbGlobalTimeout = get(QStringLiteral("CONFIGURATION*DATABASE*GLOBAL_TIMEOUT GET")).payload.toInt();
    m_info.dbOpenServerTimeout = get(QStringLiteral("CONFIGURATION*DATABASE*OPENSERVER_TIMEOUT GET")).payload.toInt();
    m_info.dataRoot = get(QStringLiteral("CONFIGURATION*DATA_ROOT_DIRECTORY GET")).payload.trimmed();
    const QStringList w = ReplyParser::words(get(QStringLiteral("DATABASE STATUS")).payload);
    m_info.dbState = w.value(0);
    m_info.dbUser = w.value(1);
    m_info.dbServer = w.value(2);
    m_info.dbNamingHost = w.value(3);
    m_info.dbNamingPort = w.value(4).toInt();
    m_info.dbTimeout = w.value(5).toInt();
    m_info.dbFailover = get(QStringLiteral("CONFIGURATION*DATABASE*FAILOVER GET")).payload.trimmed();
    m_info.videoOutput = get(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT GET")).payload.trimmed();
    const QStringList size = ReplyParser::words(get(QStringLiteral("MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE GET")).payload);
    if (size.size() >= 2)
        m_info.outputSize = QSize(size[0].toInt(), size[1].toInt());
    m_info.outputInterlaced = get(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT_INTERLACED GET")).payload.trimmed() == QLatin1String("1");
    m_started = true;
    QTimer::singleShot(0, this, [this] {
        emit connected();
        emit handshakeFinished(m_info);
    });
}

bool NativeBackend::shutdown(ShutdownMode mode)
{
    Q_UNUSED(mode);
    // NB§2.2: the editor closed its scenes with the shared close sequence;
    // stop the view (render thread, GPU resources) and drain the queue.
    processPending(2000);
    m_view.reset();
    m_started = false;
    return true;
}

qint64 NativeBackend::send(const QString &command, ReplyHandler handler)
{
    Queued q;
    q.handler = std::move(handler);
    return enqueue(command, std::move(q));
}

qint64 NativeBackend::send(const QString &command, QObject *context, ReplyHandler handler)
{
    Queued q;
    q.handler = std::move(handler);
    q.context = context;
    q.hasContext = context != nullptr;
    return enqueue(command, std::move(q));
}

QFuture<EngineReply> NativeBackend::request(const QString &command)
{
    auto promise = std::make_shared<QPromise<EngineReply>>();
    QFuture<EngineReply> f = promise->future();
    promise->start();
    send(command, [promise](const EngineReply &r) {
        promise->addResult(r);
        promise->finish();
    });
    return f;
}

bool NativeBackend::post(const QString &command)
{
    const QString reason = refusalReason(command);
    if (!reason.isEmpty()) {
        qCCritical(lcNative).noquote() << "refused" << escapeForLog(command.left(200)) << ":" << reason;
        emit commandRefused(command, reason);
        return false;
    }
    if (!m_started)
        return false;
    Queued q;
    q.id = -1;
    q.command = command;
    log(u'>', QStringLiteral("-1 ") + command);
    m_queue.push_back(std::move(q));
    schedule();
    return true;
}

qint64 NativeBackend::enqueue(const QString &command, Queued q)
{
    q.command = command;
    const QString reason = refusalReason(command);
    if (!reason.isEmpty() || !m_started) {
        EngineReply r;
        r.id = -1;
        r.command = command;
        r.error = true;
        if (!reason.isEmpty()) {
            qCCritical(lcNative).noquote() << "refused" << escapeForLog(command.left(200)) << ":" << reason;
            emit commandRefused(command, reason);
            r.errorReason = QStringLiteral("refused: ") + reason;
        } else {
            r.transportError = true;
            r.errorReason = QStringLiteral("native backend not started");
        }
        if (q.handler)
            QTimer::singleShot(0, this, [q, r] {
                if (!q.hasContext || q.context)
                    q.handler(r);
            });
        return -1;
    }
    q.id = m_nextId++;
    q.queuedNs = steadyNowNs();
    log(u'>', QString::number(q.id) + u' ' + command);
    m_queue.push_back(std::move(q));
    schedule();
    return m_queue.back().id;
}

void NativeBackend::schedule()
{
    if (m_scheduled || m_waiting)
        return;
    m_scheduled = true;
    QMetaObject::invokeMethod(this, [this] {
        m_scheduled = false;
        processSlice();
    }, Qt::QueuedConnection);
}

void NativeBackend::emitBroadcast(const QString &payload)
{
    log(u'<', QStringLiteral("0 ") + payload);
    emit unsolicited(payload);
    if (payload.startsWith(QLatin1String("INFORMATION_END"))) {
        emit informationEnd();
    } else if (payload.startsWith(QLatin1String("INFORMATION"))) {
        emit information(payload.mid(int(qstrlen("INFORMATION"))).trimmed());
    } else if (payload.startsWith(QLatin1String("COMMAND"))) {
        emit engineCommand(payload.mid(int(qstrlen("COMMAND"))).trimmed());
    }
}

void NativeBackend::deliverBroadcasts()
{
    QList<QString> out;
    out.swap(m_broadcasts);
    for (const QString &b : out)
        emitBroadcast(b);
}

void NativeBackend::processSlice()
{
    if (m_waiting || m_processing)
        return;
    QElapsedTimer t;
    t.start();
    while (!m_queue.empty() && !m_waiting) {
        Queued q = std::move(m_queue.front());
        m_queue.pop_front();
        static const int slowWaitMs = qEnvironmentVariableIntValue("OBC_NATIVE_SLOW_MS");
        if (slowWaitMs > 0 && q.queuedNs && steadyNowNs() - q.queuedNs >= slowWaitMs * 1000000LL)
            qCInfo(lcNative).noquote() << "queued" << (steadyNowNs() - q.queuedNs) / 1000 << "us, queue" << m_queue.size()
                                       << "slice" << t.nsecsElapsed() / 1000 << "us:" << q.command.left(80);
        m_processing = true;
        QElapsedTimer one;
        one.start();
        Interpreter::Outcome o = m_interpreter->execute(q.command, *m_client);
        m_processing = false;
        // Slow commands (NF§3.2 budget), logged for profiling: OBC_NATIVE_SLOW_MS=<ms>.
        static const int slowMs = qEnvironmentVariableIntValue("OBC_NATIVE_SLOW_MS");
        if (slowMs > 0 && one.elapsed() >= slowMs)
            qCInfo(lcNative).noquote() << "slow command" << one.elapsed() << "ms:" << q.command.left(120);
        auto finish = [this, q](const Reply &rep) {
            deliverBroadcasts();
            if (q.id < 0) {
                if (rep.error)
                    qCDebug(lcNative).noquote() << "posted command failed:" << q.command << ":" << rep.reason;
                return;
            }
            const QString echo = q.command.startsWith(u'@') ? QStringLiteral("COMMAND") : q.command;
            EngineReply r;
            r.id = q.id;
            r.command = q.command;
            r.payload = rep.wire(echo);
            log(u'<', QString::number(q.id) + u' ' + r.payload);
            if (rep.error) {
                r.error = true;
                r.errorReason = rep.reason;
                emit errorReply(q.id, q.command, rep.reason);
            }
            if (q.handler && (!q.hasContext || q.context))
                q.handler(r);
        };
        if (o.async) {
            // Hub I/O: later commands wait (reply order, NB§1.2).
            m_waiting = true;
            QPointer<NativeBackend> self = this;
            o.async([self, finish](Reply rep) {
                if (!self)
                    return;
                finish(rep);
                self->m_waiting = false;
                self->schedule();
            });
            break;
        }
        finish(o.reply);
        if (t.elapsed() >= SliceMs)
            break;
    }
    QElapsedTimer pub;
    pub.start();
    m_interpreter->runtime().publish();
    pushState();
    static const int slowPublishMs = qEnvironmentVariableIntValue("OBC_NATIVE_SLOW_MS");
    if (slowPublishMs > 0 && pub.elapsed() >= slowPublishMs)
        qCInfo(lcNative).noquote() << "slow publish" << pub.elapsed() << "ms";
    if (!m_queue.empty() && !m_waiting)
        schedule();
}

void NativeBackend::pushState()
{
    // NB§1.4: the dirty flag per scene and the run state per director, when
    // they change; a timer follows running directors to their stop.
    Runtime &rt = m_interpreter->runtime();
    bool running = false;
    QSet<qint64> alive;
    for (Scene *s : rt.scenes()) {
        alive.insert(s->handle);
        auto known = m_pushed.find(s->handle);
        const bool fresh = known == m_pushed.end();
        Pushed &p = m_pushed[s->handle];
        BackendState st;
        st.scene = u'#' + QString::number(s->handle);
        if (fresh || p.dirty != s->dirty) {
            st.dirty = s->dirty;
            p.dirty = s->dirty;
        }
        for (const DirectorId &d : std::as_const(s->directors)) {
            const DirectorRun r = s->runs.value(d.handle);
            const double t = stage::directorTime(rt, *s, d.handle);
            bool on = false;
            if (r.direction != 0) {
                DirectorClock c;
                c.baseTime = r.time;
                c.baseNs = r.baseNs;
                c.direction = r.direction;
                c.stopAt = r.stopAt;
                c.fieldRate = rt.fieldRate;
                on = c.runningAt(rt.clock.nsecsElapsed());
            }
            running = running || on;
            const auto prev = p.directors.value(d.handle, {false, std::numeric_limits<double>::quiet_NaN()});
            if (prev.first != on || (!on && prev.second != t)) {
                st.directors.append({u'#' + QString::number(d.handle), on, t});
                p.directors.insert(d.handle, {on, t});
            }
        }
        if (st.dirty || !st.directors.isEmpty())
            emit stateChanged(st);
    }
    for (auto it = m_pushed.begin(); it != m_pushed.end();)
        it = alive.contains(it.key()) ? std::next(it) : m_pushed.erase(it);
    if (running && !m_stateTimer) {
        m_stateTimer = new QTimer(this);
        m_stateTimer->setInterval(20);
        connect(m_stateTimer, &QTimer::timeout, this, [this] {
            m_interpreter->runtime().publish();
            pushState();
        });
        m_stateTimer->start();
    } else if (!running && m_stateTimer) {
        m_stateTimer->deleteLater();
        m_stateTimer = nullptr;
    }
    updateTicks();
}

namespace {

// CPU time of the calling thread (ns; 0 where unknown): tells preemption
// apart from work in the tick measurements.
qint64 threadCpuNs()
{
#if defined(__linux__)
    timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return qint64(ts.tv_sec) * 1000000000 + ts.tv_nsec;
#endif
    return 0;
}

} // namespace

void NativeBackend::updateTicks()
{
    // VR§6.1: once per output field for the shown scenes with running
    // scripts. A precise timer a little faster than the field rate; a timeout
    // in the same field as the last tick does nothing.
    ScriptBridge &sb = m_interpreter->scripts();
    const bool want = sb.wantsTicks();
    if (want && !m_tickTimer) {
        m_tickTimer = new QTimer(this);
        m_tickTimer->setTimerType(Qt::PreciseTimer);
        m_tickTimer->setInterval(std::max(1, int(1000.0 / m_interpreter->runtime().fieldRate) - 1));
        connect(m_tickTimer, &QTimer::timeout, this, [this] {
            Runtime &rt = m_interpreter->runtime();
            const qint64 field = qint64(double(rt.clock.nsecsElapsed()) * 1e-9 * rt.fieldRate);
            if (field == m_lastField || m_processing)
                return;
            m_lastField = field;
            QElapsedTimer t;
            t.start();
            const qint64 cpu0 = threadCpuNs();
            ScriptBridge &scripts = m_interpreter->scripts();
            scripts.tick();      // steps 1–5
            rt.publish();        // step 6: the field's changes to the views
            scripts.addTickTime(t.nsecsElapsed(), threadCpuNs() - cpu0);
            deliverBroadcasts();
            pushState();
        });
        m_tickTimer->start();
    } else if (!want && m_tickTimer) {
        m_tickTimer->deleteLater();
        m_tickTimer = nullptr;
    }
}

void NativeBackend::processPending(int msecs)
{
    QElapsedTimer t;
    t.start();
    while ((!m_queue.empty() || m_waiting) && t.elapsed() < msecs) {
        if (!m_waiting)
            processSlice();
        if (m_waiting || !m_queue.empty())
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}

bool NativeBackend::flush(int msecs)
{
    processPending(msecs);
    return m_queue.empty() && !m_waiting;
}

void NativeBackend::log(QChar dir, const QString &line)
{
    if (!m_logging)
        return;
    const QString l = escapeForLog(line);
    qCInfo(lcNative).noquote() << dir << dir << l.left(400);
    emit commandLogged(dir, l);
}

SceneViewHandle NativeBackend::createSceneView(QWidget *parent)
{
    // NB§2.1: the view is EDITOR*1. Without a registered view implementation
    // (tools, tests) the view exists headless: its commands work, nothing draws.
    SceneViewHandle h;
    ViewHost *host = m_interpreter->viewHost(1, m_client.get());
    if (viewFactory())
        m_view = viewFactory()(parent, host, m_interpreter->viewFeed(1));
    h.widget = m_view ? m_view->widget() : nullptr;
    h.editorLocation = QStringLiteral("EDITOR*1");
    QTimer::singleShot(0, this, [this] { emit sceneViewReady(QStringLiteral("EDITOR*1")); });
    return h;
}

void NativeBackend::destroySceneView(const SceneViewHandle &view)
{
    Q_UNUSED(view);
    m_view.reset();
}

QImage NativeBackend::snapshotFrame(QSize size)
{
    return m_view && !size.isEmpty() ? m_view->grabScene(size) : QImage();
}

QImage NativeBackend::grabSceneFrame(bool withOverlays)
{
    return m_view ? m_view->grabFrame(withOverlays) : QImage();
}

} // namespace obc::native
