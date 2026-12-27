#include "ProgramController.h"

#include "Feedback.h"
#include "PreviewRenderer.h"

#include "native/AssetStore.h"
#include "native/Elements.h"
#include "native/Format.h"
#include "native/Runtime.h"
#include "native/ScriptBridge.h"
#include "native/Stage.h"
#include "script/Format.h"
#include "script/Host.h"
#include "server/ShmServer.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QHostInfo>
#include <QNetworkInterface>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QNetworkDatagram>
#include <QUdpSocket>
#include <QtEndian>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <cmath>

namespace obc::program {

Q_LOGGING_CATEGORY(lcController, "obc.program.controller")

using native::Handle;
using server::Answer;

namespace {

const char *const kLayerNames[kLayers] = {"BACK_LAYER", "MAIN_LAYER", "FRONT_LAYER"};
const char *const kSceneAliases[kLayers] = {"BACK_SCENE", "MAIN_SCENE", "FRONT_SCENE"};

QString notInObc()
{
    return QStringLiteral("not available in OBC");
}

Answer okAnswer(const QString &payload = {})
{
    return Answer{payload, false};
}

Answer errorAnswer(const QString &echo, const QString &reason)
{
    return Answer{server::errorPayload(echo, reason), true};
}

QString unquote(QString t)
{
    t = t.trimmed();
    if (t.size() >= 2 && t.startsWith(u'"') && t.endsWith(u'"'))
        t = t.mid(1, t.size() - 2);
    return t;
}

bool isReadOnlyVerb(const QString &v)
{
    static const QSet<QString> reads{QStringLiteral("GET"), QStringLiteral("HAS_ELEMENT"), QStringLiteral("IS_ON_AIR"),
                                     QStringLiteral("IS_RENDERER_READY"), QStringLiteral("VERSION"), QStringLiteral("INFO"),
                                     QStringLiteral("EXIST"), QStringLiteral("FOLDER_EXIST"), QStringLiteral("COMMAND_INFO"),
                                     QStringLiteral("COMMAND_EXIST"), QStringLiteral("IS_CHANGED"), QStringLiteral("GET_TICKCOUNT")};
    return reads.contains(v) || v.startsWith(QLatin1String("GET_"));
}

using Outcome = server::CommandExecutor::Outcome;

// Runs `op` at once; its answer is the outcome when it came synchronously,
// otherwise the outcome is asynchronous (the client waits, PO§2.2).
Outcome eager(const std::function<void(std::function<void(Answer)>)> &op)
{
    struct State {
        std::optional<Answer> answer;
        std::function<void(Answer)> done;
    };
    auto st = std::make_shared<State>();
    op([st](Answer a) {
        if (st->done)
            st->done(a);
        else
            st->answer = a;
    });
    if (st->answer)
        return {*st->answer, {}};
    Outcome o;
    o.async = [st](std::function<void(Answer)> done) {
        if (st->answer)
            done(*st->answer);
        else
            st->done = std::move(done);
    };
    return o;
}

// Polls `ready` every `intervalMs` on the calling thread's event loop until it
// holds or `timeoutMs` passed, then calls `done(ready)`.
void pollUntil(QObject *context, int intervalMs, int timeoutMs, std::function<bool()> ready, std::function<void(bool)> done)
{
    if (ready())
        return done(true);
    auto *timer = new QTimer(context);
    timer->setInterval(intervalMs);
    QElapsedTimer started;
    started.start();
    QObject::connect(timer, &QTimer::timeout, timer, [timer, started, timeoutMs, ready = std::move(ready), done = std::move(done)] {
        const bool ok = ready();
        if (!ok && started.elapsed() < timeoutMs)
            return;
        timer->stop();
        timer->deleteLater();
        done(ok);
    });
    timer->start();
}

// The scope of a session's preview copies (O5§4.2: preview.cloneScenes = false).
constexpr int kPreviewScope = 1 << 20;

} // namespace

// A command split as the engine reads it: `<location> <verb> [args]`.
struct ProgramController::Cmd {
    QString text;     // as received (after the id)
    QString location;
    QStringList steps;
    QString verb;
    QString rest;     // everything after "<verb> "
    QStringList args;

    static Cmd parse(const QString &command)
    {
        Cmd c;
        c.text = command;
        qsizetype i = 0;
        const qsizetype n = command.size();
        while (i < n && command[i].isSpace())
            ++i;
        qsizetype e = i;
        while (e < n && !command[e].isSpace())
            ++e;
        c.location = command.mid(i, e - i);
        c.steps = c.location.split(u'*');
        i = e;
        while (i < n && command[i].isSpace())
            ++i;
        e = i;
        while (e < n && !command[e].isSpace())
            ++e;
        c.verb = command.mid(i, e - i);
        i = e;
        while (i < n && command[i].isSpace())
            ++i;
        c.rest = command.mid(i);
        c.args = native::fmt::arguments(c.rest);
        return c;
    }
    // The command with a new location (the verb and arguments as received).
    QString withLocation(const QString &loc) const
    {
        QString out = loc;
        if (!verb.isEmpty())
            out += u' ' + verb;
        if (!rest.isEmpty())
            out += u' ' + rest;
        return out;
    }
};

ProgramController::ProgramController(native::Interpreter &interpreter, ProgramChannel &channel, const ControllerSettings &settings,
                                     QObject *parent)
    : QObject(parent), m_in(interpreter), m_channel(channel), m_settings(settings)
{
    m_uptime.start();
    if (m_settings.versionReply.isEmpty())
        m_settings.versionReply = QStringLiteral("5.3.0.0 OBC " OBC_APP_VERSION);
    native::Runtime &rt = m_in.runtime();
    applyFormat();
    // A scene save draws the scene's icons on the preview renderer and waits for them here,
    // on the interpreter's thread (the preview thread reads only the snapshot it is given).
    m_in.setSceneFrameRenderer([this](native::Scene &scene, QSize size) -> QImage {
        PreviewRequest r;
        r.layers = {previewLayer(scene.handle, {})};
        r.renderSize = m_channel.format().size;
        r.outputSize = size;
        r.samples = m_channel.settings().samples;
        r.iconParticleSteps = 5; // the Modern icon clock (particles.md §11.2 [V])
        auto promise = std::make_shared<std::promise<QImage>>();
        std::future<QImage> result = promise->get_future();
        r.done = [promise](QImage image, QString error) {
            if (image.isNull())
                qCWarning(lcController).noquote() << "scene icon not drawn:" << error;
            promise->set_value(image);
        };
        if (!previewRenderer()->submit(std::move(r)))
            return {};
        if (result.wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
            qCWarning(lcController) << "scene icon not drawn: the preview renderer did not answer";
            return {};
        }
        return result.get();
    });
    // The main layer's view first: the interpreter's MAIN_SCENE (scripts) is the first view.
    for (LayerId l : {LayerId::Main, LayerId::Back, LayerId::Front}) {
        native::Runtime::View &v = rt.ensureView(viewNumber(l));
        v.editor = false; // a program layer, not a GUI scene editor (no EDITOR*n broadcasts)
        v.feed = m_channel.layerFeed(l);
        v.stateDirty = true;
    }
    auto internal = std::make_shared<Client>();
    internal->context.name = QStringLiteral("obc-renderer");
    internal->context.profile = native::ClientContext::Profile::External;
    internal->info.name = internal->context.name;
    m_clients.insert(InternalClient, internal);
    m_previewContext.name = QStringLiteral("obc-renderer preview");
    m_previewContext.profile = native::ClientContext::Profile::External;
    m_previewContext.muxSession = kPreviewScope;
    m_previewContext.noScriptInit = m_settings.previewNoActions;

    // The logic tick (OT§3.3): the render thread asks for tick k after its
    // take of frame k − 1; one queued call at a time.
    auto pending = std::make_shared<std::atomic<qint64>>(-1);
    auto posted = std::make_shared<std::atomic<bool>>(false);
    QPointer<ProgramController> self = this;
    m_channel.setTickHandler([self, pending, posted](qint64 tick, qint64) {
        pending->store(tick);
        if (posted->exchange(true))
            return;
        QMetaObject::invokeMethod(self.data(), [self, pending, posted] {
            posted->store(false);
            if (self)
                self->onTick(pending->load());
        }, Qt::QueuedConnection);
    });
    // Interpreter broadcasts go to the clients that receive them (PO§2.5).
    connect(&m_in, &native::Interpreter::broadcast, this, [this](const QString &payload) {
        if (m_server)
            m_server->broadcast(payload);
    });
    publish();
}

ProgramController::~ProgramController()
{
    m_channel.setTickHandler({});
    m_in.setSceneFrameRenderer({});
    if (m_preview)
        m_preview->stop();
}

PreviewRenderer *ProgramController::previewRenderer()
{
    if (!m_preview)
        m_preview = std::make_unique<PreviewRenderer>(m_settings.previewGlSurface, m_channel.isOpenGL());
    return m_preview.get();
}

void ProgramController::addSessionServer(server::CommandServer *server)
{
    m_sessionServers.append(server);
}

void ProgramController::setGfxServers(const QList<server::CommandServer *> &servers)
{
    m_gfxServers.clear();
    for (server::CommandServer *s : servers)
        m_gfxServers.append(s);
}

QList<server::CommandServer *> ProgramController::sessionServers() const
{
    QList<server::CommandServer *> out;
    for (const auto &s : m_sessionServers)
        if (s)
            out << s.data();
    return out;
}

server::CommandServer *ProgramController::serverOf(const Client &c) const
{
    for (const auto &s : m_sessionServers)
        if (s && s->config().kind == c.info.kind && s->port() == c.info.serverPort)
            return s;
    for (const auto &s : m_gfxServers)
        if (s && s->config().kind == c.info.kind && s->port() == c.info.serverPort)
            return s;
    return m_server;
}

int ProgramController::viewNumber(LayerId layer)
{
    return 6101 + int(layer);
}

void ProgramController::setHubInfo(const QString &label, const QString &version)
{
    m_settings.hubLabel = label;
    m_settings.hubVersion = version;
}

Handle ProgramController::layerScene(LayerId layer) const
{
    return m_layers[size_t(layer)];
}

quint64 ProgramController::publish()
{
    native::Runtime &rt = m_in.runtime();
    // Layers whose scene was closed meanwhile (SCENE CLOSE FORCE, cleanup) are empty.
    for (int i = 0; i < kLayers; ++i)
        if (m_layers[size_t(i)] && !rt.scene(m_layers[size_t(i)]))
            setLayer(i, 0);
    for (const auto &se : std::as_const(m_sessions))
        for (native::Handle &h : se->layers)
            if (h && !rt.scene(h))
                h = 0;
    const quint64 tx = m_channel.publish([&rt] { rt.publish(); });
    // RENDERER CURRENT feedback waits for the frame that shows this transaction (O5§3.3).
    for (PendingFeedback &f : m_feedbackPending)
        if (!f.transaction)
            f.transaction = tx;
    return tx;
}

void ProgramController::onTick(qint64 tick)
{
    native::ScriptBridge &sb = m_in.scripts();
    // O5§1.3: the shared-memory writes received since the last tick, before OnExecPerField.
    const int shm = tick > m_lastLogicTick ? applyShm() : 0;
    const bool want = sb.wantsTicks();
    if (want && tick > m_lastLogicTick) {
        QElapsedTimer t;
        t.start();
        sb.tick(); // VR§6.1 steps 1–5
        const qint64 ticked = t.nsecsElapsed();
        publish(); // step 6: one transaction "logic k"
        sb.addTickTime(t.nsecsElapsed(), 0);
        static const bool trace = qEnvironmentVariableIntValue("OBC_PROGRAM_TRACE") != 0;
        if (trace && t.nsecsElapsed() > 4'000'000)
            qCInfo(lcController, "logic %lld: tick %.2f publish %.2f ms", static_cast<long long>(tick), ticked / 1e6,
                   (t.nsecsElapsed() - ticked) / 1e6);
    } else if (shm) {
        publish(); // callbacks of the writes may have changed the scene
    }
    m_lastLogicTick = tick;
    if (m_in.runDirectorActions(m_previewContext))
        publish(); // action keys the timelines passed (S§12.7)
    m_channel.setLogicActive(want);
    m_channel.logicCommitted(tick);
    if (m_feedback) {
        feedbackFlush();
        if (m_feedback->wants(Feedback::Director))
            feedbackDirectors();
    }
    // Shared sessions whose last connection closed: freed after the grace time (O5§5.2).
    if (!m_keyedSessions.isEmpty()) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QList<std::shared_ptr<Session>> gone;
        for (const auto &se : std::as_const(m_keyedSessions))
            if (se->kind == Session::Kind::Shared && se->refs == 0 && se->idleSinceMs >= 0 && now - se->idleSinceMs >= m_settings.sharedGraceMs)
                gone << se;
        for (const auto &se : gone)
            freeSession(*se);
    }
}

int ProgramController::applyShm()
{
    if (!m_shm || !m_shm->hasPending())
        return 0;
    const std::vector<server::ShmMessage> msgs = m_shm->take();
    vs::Host &host = m_in.scripts().host();
    native::Runtime &rt = m_in.runtime();
    const qint64 now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    int n = 0;
    for (const server::ShmMessage &m : msgs) {
        // A20: socket → map write latency (the last 4096 messages).
        if (m_shmLatencyNs.size() < 4096)
            m_shmLatencyNs.push_back(now - m.receivedNs);
        else
            m_shmLatencyNs[m_shmLatencyPos++ % 4096] = now - m.receivedNs;
        qint64 map = native::ScriptBridge::VizCommunicationMap;
        if (m.map == server::ShmMessage::Map::System)
            map = native::ScriptBridge::SystemMap;
        else if (m.map == server::ShmMessage::Map::Scene) {
            if (!rt.scene(m.scene)) {
                qCWarning(server::lcShm).noquote() << "SHM: no scene" << m.scene << "for" << QString::fromUtf8(m.key) << "(skipped)";
                continue;
            }
            map = m.scene;
        }
        switch (m.op) {
        case server::ShmMessage::Op::Set:
            host.mapSet(map, m.key, vs::Value::fromString(m.value)); // callbacks as for command writes (VR§4.5)
            break;
        case server::ShmMessage::Op::Create: {
            vs::SharedMap &sm = host.map(map);
            if (!sm.values.contains(m.key))
                sm.values.insert(m.key, vs::Value());
            break;
        }
        case server::ShmMessage::Op::Delete:
            host.mapDelete(map, m.key);
            break;
        }
        ++n;
    }
    return n;
}

ProgramController::Client &ProgramController::client(quint64 id)
{
    auto it = m_clients.find(id);
    if (it == m_clients.end()) {
        auto c = std::make_shared<Client>();
        c->context.name = QStringLiteral("6100:client%1").arg(id);
        c->context.profile = m_settings.profile;
        it = m_clients.insert(id, c);
    }
    return **it;
}

void ProgramController::clientConnected(const server::ClientInfo &info)
{
    Client &c = client(info.id);
    c.info = info;
    c.context.name = info.udp ? info.name : QStringLiteral("%1:%2:%3").arg(info.serverPort).arg(info.peer.toString()).arg(info.peerPort);
    if (info.kind == QLatin1String("Isolated") || info.kind == QLatin1String("Shared") || info.kind == QLatin1String("SharedFixed")
        || info.kind == QLatin1String("Preview"))
        openSession(c);
}

void ProgramController::clientDisconnected(quint64 id)
{
    auto it = m_clients.find(id);
    if (it == m_clients.end())
        return;
    if ((*it)->batch)
        publish(); // an open batch is closed with its client (PO§2.4)
    const std::shared_ptr<Session> se = (*it)->session;
    m_clients.erase(it);
    if (se)
        releaseSession(se);
}

// --- sessions (O5§5.2) -------------------------------------------------------------------------

void ProgramController::openSession(Client &c)
{
    const QString &kind = c.info.kind;
    Session::Kind k = kind == QLatin1String("Shared") ? Session::Kind::Shared
                    : kind == QLatin1String("SharedFixed") ? Session::Kind::Fixed
                    : kind == QLatin1String("Preview") ? Session::Kind::Preview
                                                       : Session::Kind::Isolated;
    QString key;
    if (k == Session::Kind::Shared || k == Session::Kind::Fixed)
        key = (k == Session::Kind::Shared ? QStringLiteral("shared:") : QStringLiteral("fixed:")) + c.info.peer.toString();
    std::shared_ptr<Session> se = key.isEmpty() ? nullptr : m_keyedSessions.value(key);
    if (!se) {
        if (int(m_sessions.size()) >= m_settings.maxSessions) {
            // O5§5.2: accepted, answered and closed.
            qCWarning(lcController).noquote() << c.context.name << ": mux.maxSessions" << m_settings.maxSessions << "reached - closed";
            c.refused = true;
            if (server::CommandServer *srv = serverOf(c))
                srv->closeClient(c.info.id, server::encodeReply("0", QStringLiteral("ERROR <> : too many sessions")));
            return;
        }
        se = std::make_shared<Session>();
        se->id = m_nextSession++;
        se->kind = k;
        se->key = key;
        se->previewContext.name = QStringLiteral("session %1 preview").arg(se->id);
        se->previewContext.profile = native::ClientContext::Profile::External;
        se->previewContext.muxSession = se->id + kPreviewScope;
        se->previewContext.noScriptInit = m_settings.previewNoActions;
        m_sessions.insert(se->id, se);
        if (!key.isEmpty())
            m_keyedSessions.insert(key, se);
        qCInfo(lcController).noquote() << "session" << se->id << kind << "for" << c.context.name;
    }
    ++se->refs;
    se->idleSinceMs = -1;
    c.session = se;
    c.context.muxSession = se->id;
}

void ProgramController::releaseSession(const std::shared_ptr<Session> &se)
{
    if (--se->refs > 0)
        return;
    switch (se->kind) {
    case Session::Kind::Isolated:
    case Session::Kind::Preview:
        freeSession(*se);
        break;
    case Session::Kind::Shared:
        se->idleSinceMs = QDateTime::currentMSecsSinceEpoch(); // freed after the grace time (onTick)
        break;
    case Session::Kind::Fixed:
        break; // never freed while the process runs
    }
}

void ProgramController::freeSession(Session &se)
{
    const int id = se.id;
    closeScope(id, nullptr);
    closeScope(id + kPreviewScope, nullptr);
    if (!se.key.isEmpty())
        m_keyedSessions.remove(se.key);
    qCInfo(lcController).noquote() << "session" << id << "freed";
    m_sessions.remove(id); // `se` may be gone after this
}

void ProgramController::closeScope(int scope, const std::array<native::Handle, kLayers> *keep)
{
    native::Runtime &rt = m_in.runtime();
    native::ClientContext &ctx = m_clients.value(InternalClient)->context;
    QList<Handle> close;
    for (native::Scene *s : rt.scenes())
        if (!s->isTemplate && s->muxSession == scope && (!keep || std::find(keep->begin(), keep->end(), s->handle) == keep->end()))
            close << s->handle;
    for (Handle h : std::as_const(close))
        if (rt.scene(h))
            m_in.run(QStringLiteral("SCENE CLOSE #%1").arg(h), ctx);
}

bool ProgramController::accessible(const Client &c, Handle h) const
{
    // A session reaches only its own scenes; the default session only its own (O5§5.2).
    native::Runtime &rt = m_in.runtime();
    const native::HandleRef *r = rt.ref(h);
    if (!r)
        return true; // the interpreter answers for unknown handles
    const Handle sh = r->scene ? r->scene : h;
    const native::Scene *s = rt.scene(sh);
    if (!s)
        return true; // pools (images, materials, …) are shared
    const native::Scene *owner = s->isTemplate && s->templateHost ? rt.scene(s->templateHost) : s;
    return !owner || owner->muxSession == scopeOf(c);
}

server::Answer ProgramController::run(const QString &command, int timeoutMs)
{
    Outcome o = execute(InternalClient, command);
    if (!o.async)
        return o.answer;
    auto result = std::make_shared<std::optional<Answer>>();
    QEventLoop loop;
    o.async([result, &loop](Answer a) {
        *result = a;
        loop.quit();
    });
    if (!*result) {
        QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return result->value_or(Answer{server::errorPayload(command, QStringLiteral("timeout")), true});
}

// --- dispatch ------------------------------------------------------------------------------

server::CommandExecutor::Outcome ProgramController::execute(quint64 clientId, const QString &command)
{
    std::shared_ptr<Client> keep = m_clients.value(clientId);
    if (!keep) {
        client(clientId);
        keep = m_clients.value(clientId);
    }
    Client &c = *keep;
    const Cmd cmd = Cmd::parse(command);
    const bool frameQuery = cmd.location == QLatin1String("MAIN*ONAIR*COMMAND_FRAME") || cmd.location == QLatin1String("MAIN*ONAIR*FRAME");
    const bool read = isReadOnlyVerb(cmd.verb);
    if (c.batch && QDateTime::currentMSecsSinceEpoch() - c.batchSinceMs > 1000) {
        c.batch = false; // a batch left open is closed after 1 s (PO§2.4)
        publish();
    }
    // After the command: one journal transaction (OT§5.2), unless it only read
    // or a batch of this client is open.
    auto finish = [this, keep, read, frameQuery] {
        if (frameQuery)
            return;
        if (read) {
            keep->lastTransaction = m_channel.lastTransaction();
            return;
        }
        if (!keep->batch)
            keep->lastTransaction = publish();
    };
    Outcome o = dispatch(c, cmd);
    if (o.async) {
        auto inner = std::move(o.async);
        o.async = [inner, finish](std::function<void(Answer)> done) {
            inner([finish, done](Answer a) {
                finish();
                done(a);
            });
        };
        return o;
    }
    finish();
    return o;
}

server::CommandExecutor::Outcome ProgramController::runInterpreter(Client &c, const QString &command, const QString &echo, bool rootOnly)
{
    const QString root = Cmd::parse(echo).location;
    auto toAnswer = [echo, rootOnly, root](const native::Reply &r) {
        if (!r.error)
            return okAnswer(r.payload);
        QString reason = r.reason;
        // PO§2.2 [V]: an unknown verb on a one-word location names the location.
        if (rootOnly && reason.startsWith(QLatin1String("invalid command")))
            reason = QStringLiteral("invalid command ") + root;
        return errorAnswer(echo, reason);
    };
    native::Interpreter::Outcome o = m_in.execute(command, c.context);
    Outcome out;
    if (o.async) {
        auto async = o.async;
        out.async = [async, toAnswer](std::function<void(Answer)> done) {
            async([toAnswer, done](native::Reply r) { done(toAnswer(r)); });
        };
        return out;
    }
    out.answer = toAnswer(o.reply);
    return out;
}

server::CommandExecutor::Outcome ProgramController::dispatch(Client &c, const Cmd &cmd)
{
    const QString &root = cmd.steps.first();
    const QString &echo = cmd.text;
    if (cmd.location.isEmpty())
        return {errorAnswer(echo, QStringLiteral("invalid command ")), {}};
    if (c.refused)
        return {errorAnswer(echo, QStringLiteral("too many sessions")), {}};
    if (root == QLatin1String("peak_get_icon"))
        return peakGetIcon(c, cmd); // PO§2.3, O5§4.3 (no id: Request::bare)
    // O5§5.2: an isolated session suppresses bounding-box commands.
    if (c.session && c.session->kind == Session::Kind::Isolated
        && (cmd.location.contains(QLatin1String("BOUNDING_BOX")) || cmd.verb.contains(QLatin1String("BOUNDING_BOX"))))
        return {okAnswer(), {}};
    if (cmd.location == QLatin1String("VERSION") && cmd.verb.isEmpty())
        return {okAnswer(QStringLiteral("Version: ") + m_settings.versionReply), {}}; // F02 [V]: "MAIN VERSION" without an id
    if (root == QLatin1String("MAIN"))
        return mainGroup(c, cmd);
    if (root == QLatin1String("CONFIGURATION"))
        return configurationGroup(c, cmd);
    if (root == QLatin1String("VERSIONS")) {
        if (cmd.verb == QLatin1String("GET") && cmd.args.value(0) == QLatin1String("ALL"))
            return {okAnswer(QStringLiteral("VIZ Version: %1\nOBC Version: %2\n").arg(m_settings.versionReply, QStringLiteral(OBC_APP_VERSION))), {}};
        if (cmd.verb == QLatin1String("GET"))
            return {okAnswer(QStringLiteral("Version: ") + m_settings.versionReply), {}};
        return {errorAnswer(echo, QStringLiteral("invalid command ") + cmd.verb), {}};
    }
    if (root == QLatin1String("RENDERER"))
        return rendererGroup(c, cmd);
    if (root == QLatin1String("EDITOR")) {
        // EDITOR*1 is the renderer (PO§3.3); there are no other editors.
        if (cmd.steps.size() >= 2 && cmd.steps[1] == QLatin1String("1")) {
            QStringList steps = cmd.steps.mid(2);
            steps.prepend(QStringLiteral("RENDERER"));
            Cmd alias = Cmd::parse(cmd.withLocation(steps.join(u'*')));
            alias.text = cmd.text;
            return rendererGroup(c, alias);
        }
        if (cmd.location == QLatin1String("EDITOR") && cmd.verb == QLatin1String("INFO"))
            return {okAnswer(), {}};
        return {errorAnswer(echo, notInObc()), {}};
    }
    for (int i = 0; i < kLayers; ++i)
        if (root == QLatin1String(kSceneAliases[i])) {
            const Handle h = layersOf(c)[size_t(i)];
            if (!h && cmd.steps.value(1) == QLatin1String("GFX"))
                return {errorAnswer(echo, QStringLiteral("no scene in layer")), {}}; // GFX§8.3 [I]
            if (!h)
                return {errorAnswer(echo, QStringLiteral(" at location <%1>").arg(root)), {}};
            QStringList steps = cmd.steps;
            steps[0] = u'#' + QString::number(h);
            return runInterpreter(c, cmd.withLocation(steps.join(u'*')), echo, false);
        }
    if (root == QLatin1String("THIS_SCENE"))
        return {errorAnswer(echo, QStringLiteral(" at location <THIS_SCENE>")), {}};
    if (root == QLatin1String("SCENE"))
        return sceneGroup(c, cmd);
    if ((root.startsWith(u'<') || root.startsWith(u'#')) && cmd.verb == QLatin1String("CUE") && cmd.steps.size() == 1)
        return cue(c, cmd, root, {});
    if (root.startsWith(u'#')) {
        bool okH = false;
        const Handle h = root.mid(1).toLongLong(&okH);
        if (okH && !accessible(c, h))
            return {errorAnswer(echo, QStringLiteral("invalid location")), {}}; // another session's scene (O5§5.2)
    }
    if (root.startsWith(u'<') && cmd.steps.size() >= 1) {
        // A loaded scene by uuid stands for its handle; other assets go to the interpreter.
        if (const Handle h = loadedByUuid(root, scopeOf(c))) {
            QStringList steps = cmd.steps;
            steps[0] = u'#' + QString::number(h);
            return runInterpreter(c, cmd.withLocation(steps.join(u'*')), echo, false);
        }
    }
    if (root == QLatin1String("POOLS") || (cmd.steps.size() == 1 && cmd.verb == QLatin1String("CLEANUP")
                                           && (root == QLatin1String("IMAGE") || root == QLatin1String("GEOM") || root == QLatin1String("MATERIAL")
                                               || root == QLatin1String("FONT") || root == QLatin1String("MATERIAL_DEFINITION")))) {
        if (cmd.verb == QLatin1String("CLEANUP")) {
            if (root == QLatin1String("POOLS"))
                cleanup(c);
            return {okAnswer(), {}};
        }
        return runInterpreter(c, cmd.text, echo, cmd.steps.size() == 1);
    }
    if (root == QLatin1String("KEY"))
        return {errorAnswer(echo, QStringLiteral("not available in OBC native backend")), {}}; // NC E-01 (A21)
    // Command feedback (O5§3): no longer class E (gap G-F1).
    if (root == QLatin1String("FEEDBACK") || root == QLatin1String("FEEDBACKUNICAST")) {
        if (!m_feedback)
            return {errorAnswer(echo, notInObc()), {}};
        return m_feedback->command(cmd.steps, cmd.verb, cmd.args, echo, this);
    }
    if (root == QLatin1String("VIZ_COMMUNICATION") || (root == QLatin1String("GLOBAL") && cmd.location == QLatin1String("GLOBAL*MAP"))) {
        if (std::optional<Outcome> o = vizCommunication(c, cmd))
            return *o;
    }
    // Class E on 6100 (PO§4.7).
    static const QSet<QString> classE{QStringLiteral("RENDER_TO_DISK"), QStringLiteral("POSTRENDERER"), QStringLiteral("UNREAL"),
                                      QStringLiteral("VIZONE"), QStringLiteral("TC")};
    if (classE.contains(root))
        return {errorAnswer(echo, notInObc()), {}};
    return runInterpreter(c, cmd.text, echo, cmd.steps.size() == 1);
}

server::CommandExecutor::Outcome ProgramController::mainGroup(Client &c, const Cmd &cmd)
{
    const QString &loc = cmd.location;
    const QString &v = cmd.verb;
    const QString &echo = cmd.text;
    const bool get = v == QLatin1String("GET");
    auto ok = [](const QString &p = {}) { return Outcome{okAnswer(p), {}}; };
    auto refuse = [&echo] { return Outcome{errorAnswer(echo, notInObc()), {}}; };
    if (loc == QLatin1String("MAIN")) {
        if (v == QLatin1String("VERSION"))
            return ok(QStringLiteral("Version: ") + m_settings.versionReply);
        if (v == QLatin1String("IS_ON_AIR"))
            return ok(m_settings.onAir ? QStringLiteral("1") : QStringLiteral("0"));
        if (v == QLatin1String("IS_RENDERER_READY"))
            return ok(m_channel.isRendererReady() ? QStringLiteral("1") : QStringLiteral("0"));
        if (v == QLatin1String("GET_TICKCOUNT"))
            return ok(QString::number(m_uptime.elapsed()));
        if (v == QLatin1String("EXIST"))
            return ok(QStringLiteral("1"));
        if (v == QLatin1String("EXIT")) {
            if (!m_settings.allowExit)
                return refuse(); // OD7
            if (m_settings.exitRequested)
                QTimer::singleShot(0, this, [f = m_settings.exitRequested] { f(); });
            return ok();
        }
        if (v == QLatin1String("ON_AIR")) // `1` / `ON` (the GUI's form, OA§1.5): obc-renderer is on air
            return cmd.args.value(0) == QLatin1String("1") || cmd.args.value(0) == QLatin1String("ON") ? ok() : refuse();
        if (v == QLatin1String("SWITCH_EXTERNAL"))
            return ok();
        if (v == QLatin1String("SWITCH_EDIT") || v == QLatin1String("SWITCH_POST") || v == QLatin1String("RESTART") || v == QLatin1String("zipped")
            || v == QLatin1String("ALLOCATE") || v == QLatin1String("PERFORMANCE_TEST") || v == QLatin1String("ICONIFY")
            || v == QLatin1String("START_GUI") || v == QLatin1String("TCP_CONNECT"))
            return refuse();
        if (v == QLatin1String("SEND_ANSWER")) {
            // PO§2.5: the COMMAND (32) and INFO (8) bits switch the id-0 messages on for this client.
            c.sendAnswer = cmd.args.value(0).toInt();
            if (server::CommandServer *srv = serverOf(c))
                srv->setClientBroadcasts(c.info.id, (c.sendAnswer & (32 | 8)) != 0);
            return ok();
        }
        if (v == QLatin1String("WAIT_ON_BGL"))
            return ok();
    }
    if (cmd.steps.size() >= 2 && cmd.steps[1] == QLatin1String("CONFIGURATION")) {
        // MAIN*CONFIGURATION*… is the configuration (F21 [V]).
        Cmd alias = Cmd::parse(cmd.withLocation(cmd.steps.mid(1).join(u'*')));
        alias.text = cmd.text;
        return configurationGroup(c, alias);
    }
    if (loc == QLatin1String("MAIN*ONAIR")) {
        if (v == QLatin1String("GET_ONAIR"))
            return ok(m_settings.onAir ? QStringLiteral("ONAIR") : QStringLiteral("OFFAIR"));
        if (v == QLatin1String("GET_INFO"))
            return ok(onAirInfo());
        if (v == QLatin1String("GET_PEER_INFO"))
            return ok(peerInfo());
    }
    if (loc == QLatin1String("MAIN*ONAIR*FRAME") && get)
        return ok(QString::number(m_channel.lastFrame()));
    if (loc == QLatin1String("MAIN*ONAIR*COMMAND_FRAME") && get)
        return commandFrame(c, cmd);
    if (loc == QLatin1String("MAIN*ONAIR*STATISTICS") && get)
        return ok(statistics());
    if (loc == QLatin1String("MAIN*BATCH")) {
        if (v == QLatin1String("START")) {
            c.batch = true;
            c.batchSinceMs = QDateTime::currentMSecsSinceEpoch();
            return ok();
        }
        if (v == QLatin1String("STOP")) {
            c.batch = false;
            return ok(); // finish() publishes the batch as one transaction
        }
    }
    if (loc == QLatin1String("MAIN*MUX"))
        return muxGroup(c, cmd);
    if (loc == QLatin1String("MAIN*SYSTEM_GLOBALS*STILL_PREVIEW_REQUESTED") && get) // O5§6 (location: O5-Q9)
        return ok(m_preview && m_preview->pending() > 0 ? QStringLiteral("1") : QStringLiteral("0"));
    if (loc == QLatin1String("MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE") && get)
        return ok(QStringLiteral("%1 %2").arg(m_channel.format().size.width()).arg(m_channel.format().size.height()));
    if (loc == QLatin1String("MAIN*SYSTEM_GLOBALS*OUTPUT_POS") && get)
        return ok(QStringLiteral("0 0"));
    if (loc == QLatin1String("MAIN*HARDWARE*VIDEO_OUTPUT") && (get || v == QLatin1String("GET_EX")))
        return ok(QStringLiteral("VIDEO_HARDWARE_DEFAULT"));
    if (loc.startsWith(QLatin1String("MAIN*CLIP_TRANSFER")))
        return refuse();
    return runInterpreter(c, cmd.text, echo, cmd.steps.size() == 1);
}

server::CommandExecutor::Outcome ProgramController::configurationGroup(Client &c, const Cmd &cmd)
{
    const QString key = cmd.steps.mid(1).join(u'*');
    const QString &v = cmd.verb;
    const QString &echo = cmd.text;
    // GFX§8.4: the Communication rows OBC implements are set, applied and saved by the renderer.
    if (v == QLatin1String("SET") && key.startsWith(QLatin1String("COMMUNICATION*")) && m_settings.communicationSet)
        return {m_settings.communicationSet(echo, key.mid(14), cmd.rest.trimmed()), {}};
    // OBC is configured by file and command line (OO§6); nothing else is written from a control port.
    if (v == QLatin1String("SET") || v == QLatin1String("SAVE") || v == QLatin1String("LOAD") || v == QLatin1String("RESET"))
        return {errorAnswer(echo, notInObc()), {}};
    if (v == QLatin1String("GET")) {
        const VideoFormat f = m_channel.format();
        // config-output-formats.md §1.
        if (key == QLatin1String("VIDEO*OUTPUT"))
            return {okAnswer(f.keyword()), {}};
        if (key == QLatin1String("VIDEO*OUTPUT_INTERLACED"))
            return {okAnswer(f.interlaced ? QStringLiteral("1") : QStringLiteral("0")), {}};
        if (key == QLatin1String("VIDEO*ASPECT"))
            return {okAnswer(QString::number(f.aspect, 'g', 7)), {}};
        if (key == QLatin1String("VIDEO*USER_DEFINED"))
            return {okAnswer(QStringLiteral("%1 %2 %3 %4 %5")
                                 .arg(f.size.width())
                                 .arg(f.size.height())
                                 .arg(f.clockRate.toDouble(), 0, 'f', 2)
                                 .arg(f.offset.x())
                                 .arg(f.offset.y())),
                    {}};
        if (key == QLatin1String("VIDEO*SUPPORTED_FORMATS"))
            return {okAnswer(VideoFormat::supportedFormats()), {}};
        if (key == QLatin1String("REFRESH_RATE"))
            return {okAnswer(QString::number(1.0 / f.clockRate.toDouble(), 'g', 7)), {}};
        if (key == QLatin1String("FORMAT*ONAIR"))
            return {okAnswer(m_settings.onAirFormat), {}};
        if (key == QLatin1String("COMMUNICATION*SERVICE"))
            return {okAnswer(QString::number(m_settings.port)), {}};
        if (key == QLatin1String("COMMUNICATION*GFX_CHANNEL_TCP_PORT")) // GFX§8.4
            return {okAnswer(m_settings.comm.gfxPort < 0 ? QStringLiteral("NONE") : QString::number(m_settings.comm.gfxPort)), {}};
        if (key == QLatin1String("COMMUNICATION*SUPER_CHANNEL_TCP_PORT"))
            return {okAnswer(QStringLiteral("NONE")), {}}; // no Super Channels in OBC
        if (key.startsWith(QLatin1String("COMMUNICATION*"))) {
            // O5§7.2: from the effective configuration, the engine's value forms.
            const CommunicationSettings &k = m_settings.comm;
            auto port = [](int p) { return p < 0 ? QStringLiteral("NONE") : QString::number(p); };
            static const QHash<QString, int> names{
                {QStringLiteral("SMM_TCP_SERVICE"), 1}, {QStringLiteral("SMM_UDP_SERVICE"), 2}, {QStringLiteral("SMM_MULTICAST_SERVICE"), 3},
                {QStringLiteral("SMM_MULTICAST_ADDRESS"), 4}, {QStringLiteral("SMM_THREAD_COUNT"), 5}, {QStringLiteral("SMM_LOG_MODE"), 6},
                {QStringLiteral("ENABLE_UDP_MULTICAST"), 7}, {QStringLiteral("MULTICAST_IP"), 8}, {QStringLiteral("UDP_MULTICAST_PORT"), 9},
                {QStringLiteral("MUX_TCP_ISOLATED_PORT"), 10}, {QStringLiteral("MUX_TCP_SHARED_PORT"), 11}, {QStringLiteral("MUX_TCP_FIXED_PORT"), 12},
                {QStringLiteral("PREVIEW_TCP_PORT"), 13}, {QStringLiteral("COMMAND_FEEDBACK_VERSION"), 14},
                {QStringLiteral("PENDING_OPERATIONS_TIMING"), 15}, {QStringLiteral("PROCESS_COMMANDS_ALWAYS"), 16},
                {QStringLiteral("COMMAND_EXECUTION_FIELD_DOMINANCE"), 16}, {QStringLiteral("ONAIR_INFO_INTERVAL"), 16},
                {QStringLiteral("SMM_ENABLE_STARTUP_POLL"), 16}, {QStringLiteral("SMM_MASTER_ENGINE"), 17},
                {QStringLiteral("SMM_MASTER_ENGINE_SERVICE"), 17}, {QStringLiteral("SMM_MASTER_ENGINE_PORT"), 17}};
            switch (names.value(key.mid(14), 0)) {
            case 1: return {okAnswer(port(k.shmTcp)), {}};
            case 2: return {okAnswer(port(k.shmUdp)), {}};
            case 3: return {okAnswer(port(k.shmMulticast)), {}};
            case 4: return {okAnswer(k.shmMulticastAddress), {}};
            case 5: return {okAnswer(QString::number(k.shmThreads)), {}};
            case 6: return {okAnswer(QString::number(k.shmLogMode)), {}};
            case 7: return {okAnswer(QString::number(k.udpMode)), {}};
            case 8: return {okAnswer(k.multicastIp), {}};
            case 9: return {okAnswer(QString::number(k.udpPort < 0 ? int(m_settings.port) : k.udpPort)), {}};
            case 10: return {okAnswer(port(k.muxIsolated)), {}};
            case 11: return {okAnswer(port(k.muxShared)), {}};
            case 12: return {okAnswer(port(k.muxFixed)), {}};
            case 13: return {okAnswer(port(k.preview)), {}};
            case 14: return {okAnswer(k.feedbackVersion), {}};
            case 15: return {okAnswer(QStringLiteral("AFTER_RENDERING")), {}};
            case 16: return {okAnswer(QStringLiteral("0")), {}};
            case 17: return {okAnswer(QStringLiteral("NONE")), {}};
            default: break;
            }
        }
        if (key == QLatin1String("COMMUNICATION*EXTERNAL_COMMANDS_ARE_ANSI_ENCODED"))
            return {okAnswer(QStringLiteral("0")), {}};
        if (key == QLatin1String("VIDEO*SOFTWARE_IO_MODE"))
            return {okAnswer(QStringLiteral("NONE")), {}};
    }
    return runInterpreter(c, cmd.withLocation(cmd.steps.join(u'*')), echo, cmd.steps.size() == 1);
}

server::CommandExecutor::Outcome ProgramController::rendererGroup(Client &c, const Cmd &cmd)
{
    const QString &echo = cmd.text;
    const QString &v = cmd.verb;
    auto ok = [](const QString &p = {}) { return Outcome{okAnswer(p), {}}; };
    auto refuse = [&echo] { return Outcome{errorAnswer(echo, notInObc()), {}}; };
    int layer = int(LayerId::Main);
    bool explicitLayer = false, middle = false;
    QStringList sub = cmd.steps.mid(1);
    if (!sub.isEmpty()) {
        for (int i = 0; i < kLayers; ++i)
            if (sub.first() == QLatin1String(kLayerNames[i])) {
                layer = i;
                explicitLayer = true;
            }
        if (sub.first() == QLatin1String("MIDDLE_LAYER"))
            explicitLayer = middle = true;
        if (explicitLayer)
            sub.removeFirst();
    }
    const Handle h = middle ? 0 : layersOf(c)[size_t(layer)];
    const QString layerName = middle ? QStringLiteral("MIDDLE_LAYER") : QString::fromLatin1(kLayerNames[layer]);
    // A session's layer state is its own; program state is never changed from a session (O5§5.2).
    auto layerActive = [this, &c, layer] { return c.session ? c.session->active[size_t(layer)] : m_channel.layerActive(LayerId(layer)); };
    auto setLayerActive = [this, &c, layer](bool on) {
        if (c.session)
            c.session->active[size_t(layer)] = on;
        else
            m_channel.setLayerActive(LayerId(layer), on);
    };
    if (sub.isEmpty()) {
        // Commands on the renderer / a layer (PO§4.3).
        if (v == QLatin1String("SET_OBJECT")) {
            const QString ref = cmd.args.value(0);
            if (middle) {
                m_middleObject = ref == QLatin1String("NULL") ? QString() : unquote(ref);
                return ok();
            }
            return setObject(c, cmd, layer, ref);
        }
        if (v == QLatin1String("GET_OBJECT")) {
            if (middle)
                return ok();
            return ok(h ? u'#' + QString::number(h) : QString());
        }
        if (v == QLatin1String("GET_OBJECT_LOCATION_PATH")) {
            if (!h)
                return ok();
            return runInterpreter(c, QStringLiteral("#%1*LOCATION_PATH GET").arg(h), echo, false);
        }
        if (v == QLatin1String("GET_OBJECT_INFO"))
            return ok(h ? QStringLiteral("{#%1} {0} {}").arg(h) : QString());
        if (v == QLatin1String("GET_ACTIVE"))
            return ok(h && layerActive() ? QStringLiteral("1") : QStringLiteral("0"));
        if (v == QLatin1String("SET_ACTIVE")) {
            if (!middle)
                setLayerActive(cmd.args.value(0, QStringLiteral("1")) != QLatin1String("0"));
            return ok();
        }
        if (!explicitLayer) {
            if (v == QLatin1String("SNAPSHOT"))
                return snapshot(c, cmd);
            if (v == QLatin1String("PREVIEW"))
                return preview(c, cmd);
            if (v == QLatin1String("PREVIEW_SIZE")) {
                // O5§4.1: the ANSWER size; -1 -1 = the program size; 1…4096 each.
                bool okW = false, okH = false;
                const int w = cmd.args.value(0).toInt(&okW), hh = cmd.args.value(1).toInt(&okH);
                if (!okW || !okH || !((w == -1 && hh == -1) || (w >= 1 && w <= 4096 && hh >= 1 && hh <= 4096)))
                    return {errorAnswer(echo, QStringLiteral("Preview dimensions out of range")), {}};
                if (c.session)
                    c.session->previewSize = QSize(w, hh);
                else
                    m_previewSize = QSize(w, hh);
                return ok();
            }
            if (v == QLatin1String("SET_KEY")) {
                if (c.session)
                    return ok(); // program state: not from a session
                m_key = cmd.args.value(0) != QLatin1String("0");
                if (m_settings.setKeyPreview)
                    m_settings.setKeyPreview(m_key);
                return ok();
            }
        }
        return refuse(); // SET_CAMERA, DROP*, PICK*, window commands, injects (PO-55, PO-53)
    }
    const QString prop = sub.join(u'*');
    if (!explicitLayer) {
        const bool get = v == QLatin1String("GET"), set = v == QLatin1String("SET");
        if (c.session && set && (prop == QLatin1String("KEY") || prop == QLatin1String("UPDATE") || prop == QLatin1String("VGA_PREVIEW")))
            return ok(); // program state: not from a session (O5§5.2)
        if (prop == QLatin1String("KEY")) {
            if (get)
                return ok(m_key ? QStringLiteral("1") : QStringLiteral("0"));
            if (set) {
                m_key = cmd.args.value(0) != QLatin1String("0");
                if (m_settings.setKeyPreview)
                    m_settings.setKeyPreview(m_key);
                return ok();
            }
        }
        if (prop == QLatin1String("UPDATE")) {
            if (get)
                return ok(m_channel.updateEnabled() ? QStringLiteral("1") : QStringLiteral("0"));
            if (set) {
                m_channel.setUpdateEnabled(cmd.args.value(0) != QLatin1String("0"));
                return ok();
            }
        }
        if (prop == QLatin1String("VGA_PREVIEW")) {
            if (get)
                return ok(m_settings.windowsVisible && m_settings.windowsVisible() ? QStringLiteral("1") : QStringLiteral("0"));
            if (set) {
                if (m_settings.setWindowsVisible)
                    m_settings.setWindowsVisible(cmd.args.value(0) != QLatin1String("0"));
                return ok();
            }
        }
        if (prop == QLatin1String("FORMAT*ACTIVE_FORMAT") && get)
            return ok(QStringLiteral("default"));
        if (prop == QLatin1String("FORMAT*REQUESTED_FORMAT")) {
            if (get)
                return ok(QStringLiteral("default"));
            return refuse(); // scene-format adaptation is not supported (PO-51)
        }
        if (sub.first() == QLatin1String("SIMULATE_INPUT"))
            return refuse();
    } else if (prop == QLatin1String("LAYER_VISIBLE")) {
        if (v == QLatin1String("GET"))
            return ok(layerActive() ? QStringLiteral("1") : QStringLiteral("0"));
        if (v == QLatin1String("SET")) {
            if (!middle)
                setLayerActive(cmd.args.value(0) != QLatin1String("0"));
            return ok();
        }
    }
    // The layer stands for its scene (PO-46).
    if (!h && sub.first() == QLatin1String("GFX"))
        return {errorAnswer(echo, QStringLiteral("no scene in layer")), {}}; // GFX§8.3 [I]
    if (!h)
        return {errorAnswer(echo, explicitLayer ? QStringLiteral(" at location <%1>").arg(layerName) : QStringLiteral(" at location <<FUNC>>")),
                {}};
    return runInterpreter(c, cmd.withLocation(QStringLiteral("#%1*").arg(h) + prop), echo, false);
}

server::CommandExecutor::Outcome ProgramController::sceneGroup(Client &c, const Cmd &cmd)
{
    const QString &v = cmd.verb;
    const QString &echo = cmd.text;
    if (cmd.steps.size() == 1) {
        if (v == QLatin1String("LOAD") || v == QLatin1String("LOADBGL")) {
            const QString ref = cmd.args.value(0);
            QPointer<ProgramController> self = this;
            Client *cp = &c;
            Outcome o = eager([self, cp, ref, echo](std::function<void(Answer)> done) {
                self->resolveScene(*cp, ref, [done, echo](Handle h, QString err) {
                    done(h ? okAnswer(u'#' + QString::number(h)) : errorAnswer(echo, err));
                });
            });
            if (v == QLatin1String("LOADBGL") && o.async) {
                o.async([](Answer) {}); // replies at once; the load continues (PO-22)
                return {okAnswer(), {}};
            }
            return o;
        }
        if (v == QLatin1String("CLOSE")) {
            const Handle target = findLoaded(c, cmd.args.value(0));
            if (!target) {
                bool okH = false;
                const QString a = unquote(cmd.args.value(0));
                const Handle h = (a.startsWith(QLatin1String("SCENE*#")) ? a.mid(7) : a.startsWith(u'#') ? a.mid(1) : QString()).toLongLong(&okH);
                if (okH && !accessible(c, h))
                    return {errorAnswer(echo, QStringLiteral("invalid location")), {}};
                return runInterpreter(c, cmd.text, echo, false);
            }
            auto &layers = layersOf(c);
            if (std::find(layers.begin(), layers.end(), target) != layers.end()) {
                if (cmd.args.value(1) != QLatin1String("FORCE"))
                    return {okAnswer(), {}}; // in use: ignored (PO-24)
                for (int i = 0; i < kLayers; ++i)
                    if (layers[size_t(i)] == target)
                        setLayer(c, i, 0);
            }
            return runInterpreter(c, QStringLiteral("SCENE CLOSE #%1").arg(target), echo, false);
        }
        if (v == QLatin1String("CLEANUP")) {
            cleanup(c);
            return {okAnswer(), {}};
        }
        if (v == QLatin1String("CACHE_CLEANUP")) {
            m_pathCache.clear();
            return {okAnswer(), {}};
        }
        if (v == QLatin1String("RELOAD")) {
            const QString ref = cmd.args.value(0);
            QPointer<ProgramController> self = this;
            Client *cp = &c;
            return eager([self, cp, ref, echo](std::function<void(Answer)> done) {
                self->resolveScene(*cp, ref, [self, cp, echo, done](Handle h, QString err) {
                    if (!h)
                        return done(errorAnswer(echo, err));
                    Outcome o = self->runInterpreter(*cp, QStringLiteral("SCENE RELOAD #%1").arg(h), echo, false);
                    if (o.async)
                        o.async(done);
                    else
                        done(o.answer);
                });
            });
        }
        // `SCENE <scene> <verb> …` (the o03 vector's form): the scene reference as the verb.
        if (v.startsWith(u'<') || v.contains(u'/')) {
            Cmd alias = Cmd::parse(QStringLiteral("SCENE*%1 %2").arg(v, cmd.rest));
            alias.text = cmd.text;
            return sceneGroup(c, alias);
        }
        return runInterpreter(c, cmd.text, echo, true);
    }
    // SCENE*<ref>[*…] <verb>: a hub path or a uuid loads the scene first.
    const QString ref = cmd.steps[1];
    const QStringList tail = cmd.steps.mid(2);
    if (v == QLatin1String("CUE") && tail.isEmpty())
        return cue(c, cmd, QStringLiteral("SCENE*") + ref, {});
    if (ref.startsWith(u'#')) {
        if (!accessible(c, ref.mid(1).toLongLong()))
            return {errorAnswer(echo, QStringLiteral("invalid location")), {}};
        return runInterpreter(c, cmd.text, echo, false);
    }
    QPointer<ProgramController> self = this;
    Client *cp = &c;
    const Cmd copy = cmd;
    return eager([self, cp, ref, tail, copy](std::function<void(Answer)> done) {
        self->resolveScene(*cp, QStringLiteral("SCENE*") + ref, [self, cp, tail, copy, done](Handle h, QString err) {
            if (!h)
                return done(errorAnswer(copy.text, err));
            QStringList steps = tail;
            steps.prepend(u'#' + QString::number(h));
            Outcome o = self->runInterpreter(*cp, copy.withLocation(steps.join(u'*')), copy.text, false);
            if (o.async)
                o.async(done);
            else
                done(o.answer);
        });
    });
}

// --- layers, cue, cleanup ----------------------------------------------------------------------

void ProgramController::setLayer(int layer, Handle scene)
{
    native::Runtime &rt = m_in.runtime();
    const bool changed = m_layers[size_t(layer)] != scene;
    m_layers[size_t(layer)] = scene;
    if (native::Runtime::View *v = rt.view(viewNumber(LayerId(layer)))) {
        v->scene = scene;
        v->stateDirty = true;
    }
    if (changed && m_feedback && m_feedback->wants(Feedback::Renderer))
        feedbackLayer(layer, scene);
}

void ProgramController::setLayer(Client &c, int layer, Handle scene)
{
    if (c.session)
        c.session->layers[size_t(layer)] = scene; // never drawn (O5§5.2)
    else
        setLayer(layer, scene);
}

void ProgramController::autoStart(native::Scene &s)
{
    // Directors flagged AUTO_START start when the scene is first shown (NR§3 / A§3.3 [I]).
    native::ClientContext &ctx = m_clients.value(InternalClient)->context;
    for (const native::DirectorId &d : std::as_const(s.directors)) {
        const native::Reply r = m_in.run(QStringLiteral("#%1*AUTO_START GET").arg(d.handle), ctx);
        if (!r.error && r.payload == QLatin1String("1"))
            m_in.run(QStringLiteral("#%1 START").arg(d.handle), ctx);
    }
}

server::CommandExecutor::Outcome ProgramController::setObject(Client &c, const Cmd &cmd, int layer, const QString &refIn)
{
    const QString ref = unquote(refIn);
    if (ref.isEmpty() || ref == QLatin1String("NULL")) {
        setLayer(c, layer, 0);
        return {okAnswer(), {}};
    }
    QPointer<ProgramController> self = this;
    Client *cp = &c;
    const QString echo = cmd.text;
    return eager([self, cp, ref, layer, echo](std::function<void(Answer)> done) {
        self->resolveScene(*cp, ref, [self, cp, layer, echo, done](Handle h, QString err) {
            if (!h)
                return done(errorAnswer(echo, err));
            native::Scene *s = self->m_in.runtime().scene(h);
            if (!s)
                return done(errorAnswer(echo, QStringLiteral("invalid location")));
            const auto &layers = self->layersOf(*cp);
            const bool shown = std::find(layers.begin(), layers.end(), h) != layers.end();
            self->setLayer(*cp, layer, h);
            if (!shown)
                self->autoStart(*s);
            done(okAnswer(s->uuid.isEmpty() ? native::fmt::nullUuid() : s->uuid));
        });
    });
}

server::CommandExecutor::Outcome ProgramController::cue(Client &c, const Cmd &cmd, const QString &sceneRef, const QString &)
{
    QPointer<ProgramController> self = this;
    const QString echo = cmd.text;
    Client *cp = &c;
    return eager([self, cp, sceneRef, echo](std::function<void(Answer)> done) {
        self->resolveScene(*cp, sceneRef, [self, cp, echo, done](Handle h, QString err) {
            native::Scene *s = h ? self->m_in.runtime().scene(h) : nullptr;
            if (!s)
                return done(errorAnswer(echo, err.isEmpty() ? QStringLiteral("invalid location") : err));
            if (cp->session)
                return done(okAnswer()); // a session's scenes are never drawn by the program: loaded is ready
            // Ready to draw (PO-21): the mirror (plugin host, meshes, text,
            // images) built off the render thread, adopted by the take.
            std::shared_ptr<MirrorBuild> b = self->m_channel.cue(self->m_in.runtime().sceneSource(*s), s->currentCamera);
            pollUntil(self.data(), 2, 60000, [b] { return b->done.load(); }, [done](bool) { done(okAnswer()); });
        });
    });
}

void ProgramController::cleanup(Client &c)
{
    // Free what is not on a layer (PO-25): the scenes of the client's session
    // (and its preview copies); their images go with them.
    closeScope(scopeOf(c), &layersOf(c));
    closeScope(scopeOf(c) + kPreviewScope, nullptr);
}

Handle ProgramController::layerAlias(const Client &c, const QString &tokenIn, bool *isAlias) const
{
    const auto &layers = layersOf(c);
    QString t = unquote(tokenIn);
    if (t.startsWith(QLatin1String("EDITOR*1*")))
        t = QStringLiteral("RENDERER*") + t.mid(9);
    if (isAlias)
        *isAlias = true;
    for (int i = 0; i < kLayers; ++i) {
        if (t == QLatin1String(kSceneAliases[i]) || t == QStringLiteral("RENDERER*") + QLatin1String(kLayerNames[i]))
            return layers[size_t(i)];
    }
    if (t == QLatin1String("RENDERER"))
        return layers[size_t(LayerId::Main)];
    if (isAlias)
        *isAlias = false;
    return 0;
}

Handle ProgramController::findLoaded(const Client &c, const QString &refIn) const
{
    // A scene already in memory (no load): handle, uuid, alias or hub path — of the client's session.
    bool alias = false;
    const Handle a = layerAlias(c, refIn, &alias);
    if (alias)
        return a;
    QString ref = unquote(refIn);
    if (ref.startsWith(QLatin1String("SCENE*")))
        ref = ref.mid(6);
    if (ref.startsWith(u'#')) {
        const Handle h = ref.mid(1).toLongLong();
        return m_in.runtime().scene(h) && accessible(c, h) ? h : 0;
    }
    const int scope = scopeOf(c);
    if (ref.startsWith(u'<'))
        return loadedByUuid(ref, scope);
    QString path = ref.startsWith(u'/') ? ref : u'/' + ref;
    if (const QString uuid = m_pathCache.value(path); !uuid.isEmpty())
        return loadedByUuid(uuid, scope);
    for (native::Scene *s : m_in.runtime().scenes())
        if (!s->isTemplate && s->muxSession == scope && !s->name.isEmpty()
            && (s->folder == QLatin1String("/") ? u'/' + s->name : s->folder + u'/' + s->name) == path)
            return s->handle;
    return 0;
}

Handle ProgramController::loadedByUuid(const QString &text, int scope) const
{
    bool ok = false;
    const codec::AssetId id = codec::AssetId::parse(text, &ok);
    if (!ok)
        return 0;
    const QString uuid = id.toEngineString(true);
    for (native::Scene *s : m_in.runtime().scenes())
        if (!s->isTemplate && s->uuid == uuid && s->muxSession == scope)
            return s->handle;
    return 0;
}

void ProgramController::resolveScene(Client &c, const QString &refIn, std::function<void(Handle, QString)> then)
{
    resolveScene(c, c.context, refIn, std::move(then));
}

void ProgramController::resolveScene(Client &c, native::ClientContext &ctx, const QString &refIn, std::function<void(Handle, QString)> then)
{
    QString ref = unquote(refIn);
    bool alias = false;
    const Handle a = layerAlias(c, ref, &alias);
    if (alias)
        return then(a, a ? QString() : QStringLiteral("invalid location"));
    if (ref.startsWith(QLatin1String("SCENE*")))
        ref = ref.mid(6);
    if (ref.startsWith(u'#')) {
        const Handle h = ref.mid(1).toLongLong();
        native::Scene *s = h ? m_in.runtime().scene(h) : nullptr;
        if (s && !accessible(c, h))
            s = nullptr; // another session's scene (O5§5.2)
        return then(s ? h : 0, s ? QString() : QStringLiteral("invalid location"));
    }
    QPointer<ProgramController> self = this;
    native::ClientContext *cp = &ctx;
    const QString shownRef = ref.startsWith(u'<') ? ref : QStringLiteral("SCENE*") + (ref.startsWith(u'/') ? ref.mid(1) : ref);
    auto loadUuid = [self, cp, then, shownRef](const QString &uuid) {
        if (!self)
            return;
        if (const Handle h = self->loadedByUuid(uuid, cp->muxSession))
            return then(h, {});
        // O5§3.3 LOADING: begin / end of a scene load.
        Feedback *fb = self->m_feedback && self->m_feedback->wants(Feedback::Loading) ? self->m_feedback : nullptr;
        if (fb)
            fb->send(Feedback::Loading, QStringLiteral("LOADING BEGIN SCENE %1").arg(shownRef).toUtf8());
        native::Interpreter::Outcome o = self->m_in.execute(QStringLiteral("SCENE LOAD %1").arg(uuid), *cp);
        auto finish = [self, then, fb, shownRef](const native::Reply &r) {
            if (fb && self) {
                const Handle h = r.error ? 0 : native::Handle(r.payload.mid(1).toLongLong());
                const QString path = h ? self->scenePath(h) : shownRef;
                fb->send(Feedback::Loading, QStringLiteral("LOADING END SCENE %1").arg(path).toUtf8());
                qint64 freeKiB = 0;
                QFile mem(QStringLiteral("/proc/meminfo"));
                if (mem.open(QIODevice::ReadOnly))
                    for (const QByteArray &line : mem.readAll().split('\n'))
                        if (line.startsWith("MemAvailable:"))
                            freeKiB = line.mid(13).trimmed().split(' ').value(0).toLongLong();
                fb->send(Feedback::Loading, QStringLiteral("%1 MEMORY %2").arg(path).arg(freeKiB).toUtf8());
            }
            if (r.error)
                return then(0, r.reason);
            then(native::Handle(r.payload.mid(1).toLongLong()), {});
        };
        if (o.async)
            o.async(finish);
        else
            finish(o.reply);
    };
    if (ref.startsWith(u'<')) {
        bool ok = false;
        const codec::AssetId id = codec::AssetId::parse(ref, &ok);
        if (!ok)
            return then(0, QStringLiteral("invalid location"));
        return loadUuid(id.toEngineString(true));
    }
    // A hub path (PO§4.8), cached path → uuid.
    QString path = ref;
    if (!path.startsWith(u'/'))
        path.prepend(u'/');
    if (const QString cached = m_pathCache.value(path); !cached.isEmpty())
        return loadUuid(cached);
    native::AssetStore *store = m_in.assetStore();
    if (!store || !store->isOnline())
        return then(0, QStringLiteral("not logged in to the asset server"));
    store->findFile(path, 48, [self, path, loadUuid, then, store](std::optional<codec::AssetId> id) {
        if (!self)
            return;
        if (!id) {
            // Local asset folders (--asset-dir): a bare name anywhere [I].
            if (auto *mem = dynamic_cast<native::MemoryAssetStore *>(store)) {
                const QString name = path.section(u'/', -1);
                for (const codec::AssetId &x : mem->ids())
                    if (const auto *f = mem->file(x); f && f->item.type == 48 && QString::fromUtf8(f->item.name) == name) {
                        id = x;
                        break;
                    }
            }
        }
        if (!id)
            return then(0, QStringLiteral("could not load scene"));
        const QString uuid = id->toEngineString(true);
        self->m_pathCache.insert(path, uuid);
        loadUuid(uuid);
    });
}

// --- information ------------------------------------------------------------------------------

QString ProgramController::onAirInfo() const
{
    // PO-05: labels padded to 14 columns as recorded.
    auto line = [](const char *label, const QString &value) { return QString::fromLatin1(label).leftJustified(14, u' ') + value + u'\n'; };
    QStringList ips;
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        if (!(i.flags() & QNetworkInterface::IsUp) || (i.flags() & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                ips << QStringLiteral("%1 (%2)").arg(i.name(), e.ip().toString());
    }
    auto layer = [this](int i) -> QString {
        const Handle h = m_layers[size_t(i)];
        if (!h)
            return QStringLiteral("Empty");
        native::Scene *s = m_in.runtime().scene(h);
        if (!s)
            return QStringLiteral("Empty");
        if (s->name.isEmpty())
            return QStringLiteral("SCENE*#%1").arg(h);
        QString folder = s->folder;
        if (folder.startsWith(u'/'))
            folder.remove(0, 1);
        return QStringLiteral("SCENE*") + (folder.isEmpty() ? s->name : folder + u'/' + s->name);
    };
    const qint64 minutes = m_uptime.elapsed() / 60000;
    QString out;
    out += line("Hostname:", QHostInfo::localHostName());
    out += line("IP Address:", ips.join(QStringLiteral(", ")));
    out += line("Port:", QString::number(m_settings.port));
    out += line("GH-Server:", m_settings.hubLabel.isEmpty() ? QStringLiteral("not connected")
                                                            : m_settings.hubLabel + QStringLiteral("  Version: ") + m_settings.hubVersion);
    out += u'\n';
    out += line("Back Layer:", layer(0));
    out += line("Middle Layer:", layer(1));
    out += line("Front Layer:", layer(2));
    out += u'\n';
    out += line("Uptime:", QStringLiteral("%1 days %2 hours %3 minutes")
                               .arg(minutes / 1440, 2, 10, QLatin1Char('0'))
                               .arg((minutes / 60) % 24, 2, 10, QLatin1Char('0'))
                               .arg(minutes % 60, 2, 10, QLatin1Char('0')));
    return out;
}

QString ProgramController::peerInfo() const
{
    // PO-06; the MUX / preview kinds Isolated(50007), Shared(50008), SharedFixed(50009), Preview(50010) (O5§5.2).
    QStringList groups;
    QList<server::CommandServer *> servers;
    if (m_server)
        servers << m_server.data();
    for (const auto &s : m_sessionServers)
        if (s)
            servers << s.data();
    for (const auto &s : m_gfxServers) // the GFX ports (gfx-channels.md GFX§8.3): kind Gfx<n>
        if (s)
            servers << s.data();
    for (server::CommandServer *srv : std::as_const(servers))
        for (const server::ClientInfo &i : srv->clients())
            groups << QStringLiteral("{%1 {} %2 %3(%4)}").arg(i.peer.toString()).arg(i.peerPort).arg(srv->config().kind).arg(i.serverPort);
    return groups.isEmpty() ? QString() : groups.join(u' ') + u'\n';
}

QString ProgramController::statistics() const
{
    // OO§6.4: one key=value per line, over the last ~10 s of frames.
    quint64 cursor = m_channel.stats().written() > 600 ? m_channel.stats().written() - 600 : 0;
    const QList<TickRecord> recs = m_channel.stats().readSince(&cursor);
    const RunMetrics m = RunMetrics::of(recs, m_channel.format().periodNs() / 1e6);
    QStringList lines;
    lines << QStringLiteral("format=%1").arg(m_channel.format().id) << QStringLiteral("clock=%1").arg(m_channel.clockSource())
          << QStringLiteral("frame=%1").arg(m_channel.lastFrame()) << QStringLiteral("fps=%1").arg(m.fps, 0, 'f', 3)
          << QStringLiteral("interval_p50_ms=%1").arg(m.interval.p50, 0, 'f', 3)
          << QStringLiteral("interval_p99_ms=%1").arg(m.interval.p99, 0, 'f', 3)
          << QStringLiteral("interval_max_ms=%1").arg(m.interval.max, 0, 'f', 3)
          << QStringLiteral("dropped_total=%1").arg(m_channel.droppedFrames()) << QStringLiteral("late=%1").arg(m.late)
          << QStringLiteral("logic_late=%1").arg(m.logicLate) << QStringLiteral("render_cpu_p99_ms=%1").arg(m.cpu.p99, 0, 'f', 3)
          << QStringLiteral("gpu_p99_ms=%1").arg(m.gpu.p99, 0, 'f', 3)
          << QStringLiteral("clients=%1").arg(m_server ? m_server->clientCount() : 0);
    // O5: sessions (§5.2), UDP sources (§2.2), shared memory (§1), feedback (§3), previews (§4).
    int sessionScenes = 0;
    for (native::Scene *sc : m_in.runtime().scenes())
        sessionScenes += !sc->isTemplate && sc->muxSession != 0 ? 1 : 0;
    QHash<QString, int> byKind;
    for (const auto &srv : m_sessionServers)
        if (srv)
            byKind[srv->config().kind] += srv->clientCount();
    lines << QStringLiteral("sessions=%1").arg(m_sessions.size()) << QStringLiteral("sessionScenes=%1").arg(sessionScenes)
          << QStringLiteral("clients_isolated=%1").arg(byKind.value(QStringLiteral("Isolated")))
          << QStringLiteral("clients_shared=%1").arg(byKind.value(QStringLiteral("Shared")))
          << QStringLiteral("clients_sharedfixed=%1").arg(byKind.value(QStringLiteral("SharedFixed")))
          << QStringLiteral("clients_preview=%1").arg(byKind.value(QStringLiteral("Preview")))
          << QStringLiteral("udp_sources=%1").arg(m_server ? m_server->udpSourceCount() : 0);
    if (m_shm) {
        const server::ShmServer::Counters k = m_shm->counters();
        std::vector<qint64> lat = m_shmLatencyNs;
        std::sort(lat.begin(), lat.end());
        const double p99 = lat.empty() ? 0 : double(lat[std::min(lat.size() - 1, size_t(double(lat.size()) * 0.99))]) / 1e6;
        lines << QStringLiteral("shm_messages=%1 malformed=%2 partial_dropped=%3").arg(k.messages).arg(k.malformed).arg(k.partialDropped)
              << QStringLiteral("shm_latency_p99_ms=%1").arg(p99, 0, 'f', 3);
    }
    if (m_feedback) {
        const Feedback::Counters k = m_feedback->counters();
        lines << QStringLiteral("feedback_clients=%1 sent=%2 dropped=%3").arg(k.clients).arg(k.sent).arg(k.dropped);
    }
    if (m_preview)
        lines << QStringLiteral("previews=%1 pending=%2").arg(m_preview->rendered()).arg(m_preview->pending());
    for (const auto &o : m_channel.outputs()) {
        const OutputStatus s = o->status();
        lines << QStringLiteral("output.%1=%2 delivered=%3 dropped=%4").arg(o->id(), OutputStatus::stateName(s.state)).arg(s.framesDelivered).arg(s.framesDropped);
    }
    return lines.join(u'\n') + u'\n';
}

server::CommandExecutor::Outcome ProgramController::commandFrame(Client &c, const Cmd &)
{
    // OT§5.3: the program frame in which this client's previous command first
    // became visible; waits up to 3 periods (and a little more) for it.
    const quint64 tx = c.lastTransaction;
    QPointer<ProgramController> self = this;
    const int waitMs = int(4 * m_channel.format().periodNs() / 1'000'000) + 20;
    return eager([self, tx, waitMs](std::function<void(Answer)> done) {
        ProgramChannel *ch = &self->m_channel;
        pollUntil(self.data(), 1, waitMs, [ch, tx] { return ch->frameContaining(tx).has_value(); }, [ch, tx, done](bool) {
            const std::optional<qint64> f = ch->frameContaining(tx);
            done(okAnswer(f ? QString::number(*f) : QStringLiteral("-1")));
        });
    });
}

namespace {

// PO-52: a file under snapshot.directory (relative names; `..` and absolute
// paths outside it are refused). Empty when not allowed.
QString safePath(const QString &dir, const QString &file)
{
    if (file.isEmpty() || dir.isEmpty())
        return {};
    const QString base = QDir::cleanPath(QFileInfo(dir).absoluteFilePath());
    const QString target = QDir::cleanPath(QFileInfo(file).isAbsolute() ? file : base + u'/' + file);
    if (!target.startsWith(base + u'/'))
        return {};
    return target;
}

bool writeImage(const QImage &img, const QString &target, bool rgb)
{
    QDir().mkpath(QFileInfo(target).absolutePath());
    const QString suffix = QFileInfo(target).suffix().toLower();
    if (suffix == QLatin1String("tga") || suffix == QLatin1String("targa"))
        return PreviewRenderer::writeTga(img, target);
    const QImage out = rgb ? img.convertToFormat(QImage::Format_RGB888) : img;
    return out.save(target, "PNG");
}

Answer rawAnswer(QByteArray bytes, bool always = true)
{
    Answer a;
    a.raw = std::move(bytes);
    a.isRaw = true;
    a.forceSend = always;
    a.payload = QStringLiteral("<binary %1 bytes>").arg(a.raw.size());
    return a;
}

} // namespace

server::CommandExecutor::Outcome ProgramController::snapshot(Client &c, const Cmd &cmd)
{
    // PO-52: `RENDERER SNAPSHOT <file> RGBA|RGB [-1 -1]`, files only under snapshot.directory.
    const QString echo = cmd.text;
    const QString file = unquote(cmd.args.value(0));
    const bool rgb = cmd.args.value(1) == QLatin1String("RGB");
    const QString target = safePath(m_settings.snapshotDirectory, file);
    if (target.isEmpty())
        return {errorAnswer(echo, QStringLiteral("invalid path")), {}};
    QPointer<ProgramController> self = this;
    if (c.session) {
        // A session's layers render on the preview thread (O5§5.2).
        QList<PreviewLayer> layers;
        for (Handle h : c.session->layers)
            if (h)
                layers << previewLayer(h, {});
        return eager([self, layers, target, rgb, echo](std::function<void(Answer)> done) {
            self->renderPreview(layers, {}, [target, rgb, echo, done](QImage img, QString err) {
                if (img.isNull())
                    return done(errorAnswer(echo, err));
                done(writeImage(img, target, rgb) ? okAnswer() : errorAnswer(echo, QStringLiteral("cannot write file")));
            });
        });
    }
    return eager([self, target, rgb, echo](std::function<void(Answer)> done) {
        CaptureOutput *cap = &self->m_channel.capture();
        const bool was = cap->isEnabled();
        if (!was)
            cap->setEnabled(true, 1);
        // Drawn on demand (off air), the frames start with this capture: a few pass first.
        const qint64 want = self->m_channel.lastFrame() + 1 + (!was && self->m_channel.renderOnDemand() ? ProgramChannel::kOnDemandSettleFrames : 0);
        // The next program frame, read back by the capture consumer (no stall
        // of the render thread); the file is written here, off the render thread.
        pollUntil(self.data(), 2, 2000, [cap, want] {
            qint64 f = -1;
            return !cap->latest(&f).isNull() && f >= want; }, [cap, was, target, rgb, echo, done](bool got) {
            QImage img = got ? cap->latest() : QImage();
            if (!was)
                cap->setEnabled(false);
            if (img.isNull())
                return done(errorAnswer(echo, QStringLiteral("no program frame")));
            if (!writeImage(img, target, rgb))
                return done(errorAnswer(echo, QStringLiteral("cannot write file")));
            done(okAnswer());
        });
    });
}

// --- previews (O5§4) ---------------------------------------------------------------------------

PreviewLayer ProgramController::previewLayer(Handle scene, const QList<QPair<QString, double>> &pairs)
{
    PreviewLayer l;
    native::Runtime &rt = m_in.runtime();
    native::Scene *s = rt.scene(scene);
    if (!s)
        return l;
    // The preview copy: an immutable snapshot of the scene now (the program's
    // instance is never touched) and the director times of this moment.
    l.source = rt.sceneSource(*s);
    l.contentRevision = s->contentRevision;
    l.camera = s->currentCamera;
    const qint64 now = rt.clock.nsecsElapsed();
    for (const native::DirectorClock &ck : native::stage::clocks(rt, *s))
        l.times.insert(ck.path, ck.timeAt(now));
    if (!pairs.isEmpty()) {
        const QList<native::stage::DirNode> tree = native::stage::directors(*s);
        for (const auto &p : pairs) {
            if (p.first == QLatin1String("ALL")) {
                for (const native::stage::DirNode &d : tree)
                    if (d.depth > 0)
                        l.times.insert(d.path, p.second);
                continue;
            }
            QString name = p.first;
            if (name.startsWith(u'$'))
                name.remove(0, 1);
            if (const native::stage::DirNode *d = native::stage::directorByName(tree, name))
                l.times.insert(d->path, p.second);
            else
                qCInfo(lcController).noquote() << "PREVIEW: no director" << p.first << "in" << s->name << "(ignored)";
        }
    }
    return l;
}

QSize ProgramController::previewSizeOf(const Client &c) const
{
    const QSize s = c.session ? c.session->previewSize : m_previewSize;
    return s.width() > 0 && s.height() > 0 ? s : m_channel.format().size;
}

void ProgramController::applyFormat()
{
    const VideoFormat f = m_channel.format();
    native::Runtime &rt = m_in.runtime();
    rt.fieldRate = f.clockRate.toDouble();
    rt.frameRate = f.frameRate.toDouble();
    rt.outputSize = f.size;
    rt.outputAspect = f.aspect > 0 ? f.aspect : double(f.size.width()) / std::max(1, f.size.height());
    for (auto it = rt.views.begin(); it != rt.views.end(); ++it)
        it->stateDirty = true;
}

void ProgramController::renderPreview(QList<PreviewLayer> layers, QSize outputSize, std::function<void(QImage, QString)> done)
{
    PreviewRequest r;
    r.layers = std::move(layers);
    r.renderSize = m_channel.format().size;
    r.outputSize = outputSize;
    r.samples = m_channel.settings().samples;
    r.done = std::move(done);
    r.context = this;
    std::function<void(QImage, QString)> fail = r.done;
    if (!previewRenderer()->submit(std::move(r)))
        fail({}, QStringLiteral("preview queue full"));
}

server::CommandExecutor::Outcome ProgramController::preview(Client &c, const Cmd &cmd)
{
    // O5§4.1: RENDERER PREVIEW <scene> <output> [<director> <time> …]
    const QString &echo = cmd.text;
    if (cmd.args.size() < 2)
        return {errorAnswer(echo, QStringLiteral("Missing %1 argument").arg(2 - cmd.args.size())), {}};
    const QString sceneRef = unquote(cmd.args.value(0));
    const QString output = unquote(cmd.args.value(1));
    QList<QPair<QString, double>> pairs;
    for (qsizetype i = 2; i + 1 < cmd.args.size(); i += 2) {
        bool okT = false;
        const double t = cmd.args.value(i + 1).toDouble(&okT);
        if (!okT)
            return {errorAnswer(echo, QStringLiteral("invalid argument ") + cmd.args.value(i + 1)), {}};
        pairs << qMakePair(cmd.args.value(i), t);
    }
    const bool answer = output == QLatin1String("ANSWER");
    if (output == QLatin1String("VIDEO"))
        return {errorAnswer(echo, notInObc()), {}};
    QString target;
    if (answer) {
        if (c.info.udp)
            return {errorAnswer(echo, QStringLiteral("not supported on this port")), {}};
    } else {
        target = safePath(m_settings.snapshotDirectory, output);
        if (target.isEmpty())
            return {errorAnswer(echo, QStringLiteral("invalid path")), {}};
    }
    const QSize outSize = answer ? previewSizeOf(c) : QSize(); // files: the program size (O5§4.1)
    QPointer<ProgramController> self = this;
    auto finish = [answer, target, echo](std::function<void(Answer)> done) {
        return [answer, target, echo, done](QImage img, QString err) {
            if (img.isNull())
                return done(answer ? rawAnswer(PreviewRenderer::errorBlock(err)) : errorAnswer(echo, err));
            if (answer)
                return done(rawAnswer(PreviewRenderer::answerBlock(img)));
            done(writeImage(img, target, false) ? okAnswer() : errorAnswer(echo, QStringLiteral("cannot write file")));
        };
    };
    if (sceneRef == QLatin1String("CURRENT")) {
        // The program (or the session's layers) as it is now: all layers or the main one.
        QList<PreviewLayer> layers;
        const auto &ls = layersOf(c);
        for (int i = 0; i < kLayers; ++i)
            if (ls[size_t(i)] && (m_settings.previewCurrentAllLayers || i == int(LayerId::Main)))
                layers << previewLayer(ls[size_t(i)], pairs);
        return eager([self, layers, outSize, finish](std::function<void(Answer)> done) { self->renderPreview(layers, outSize, finish(done)); });
    }
    // A scene: preview.cloneScenes copies the requesting session's instance;
    // otherwise a private preview instance of the session is loaded (cached
    // until the session ends or SCENE CLEANUP).
    native::ClientContext *ctx = m_settings.previewCloneScenes ? &c.context : (c.session ? &c.session->previewContext : &m_previewContext);
    Client *cp = &c;
    const std::shared_ptr<Session> keep = c.session; // its preview scope outlives an asynchronous load
    return eager([self, cp, ctx, keep, sceneRef, pairs, outSize, finish, echo](std::function<void(Answer)> done) {
        self->resolveScene(*cp, *ctx, sceneRef, [self, pairs, outSize, finish, done, echo](Handle h, QString err) {
            if (!self)
                return;
            if (!h)
                return done(errorAnswer(echo, err.isEmpty() ? QStringLiteral("invalid location") : err));
            self->renderPreview({self->previewLayer(h, pairs)}, outSize, finish(done));
        });
    });
}

server::CommandExecutor::Outcome ProgramController::peakGetIcon(Client &c, const Cmd &cmd)
{
    // PO§2.3, O5§4.3. `cmd.location` is "peak_get_icon".
    const QStringList a = native::fmt::arguments(cmd.text.mid(cmd.location.size()).trimmed());
    QPointer<ProgramController> self = this;
    if (a.value(0) == QLatin1String("CAPTURE")) {
        const bool png = a.contains(QStringLiteral("PNG"));
        auto block = [png](const QImage &img) { return png ? PreviewRenderer::answerBlockPng(img) : PreviewRenderer::answerBlock(img); };
        if (c.session) {
            QList<PreviewLayer> layers;
            for (Handle h : c.session->layers)
                if (h)
                    layers << previewLayer(h, {});
            return eager([self, layers, block](std::function<void(Answer)> done) {
                self->renderPreview(layers, {}, [block, done](QImage img, QString err) {
                    done(rawAnswer(img.isNull() ? PreviewRenderer::errorBlock(err) : block(img)));
                });
            });
        }
        // The last completed program frame through the capture consumer (OO§1.3).
        return eager([self, block](std::function<void(Answer)> done) {
            CaptureOutput *cap = &self->m_channel.capture();
            const bool was = cap->isEnabled();
            qint64 have = -1;
            if (was && !cap->latest(&have).isNull())
                return done(rawAnswer(block(cap->latest())));
            cap->setEnabled(true, 1);
            const qint64 want = self->m_channel.lastFrame() + 1 + (self->m_channel.renderOnDemand() ? ProgramChannel::kOnDemandSettleFrames : 0);
            pollUntil(self.data(), 2, 2000, [cap, want] {
                qint64 f = -1;
                return !cap->latest(&f).isNull() && f >= want; }, [cap, was, block, done](bool got) {
                const QImage img = got ? cap->latest() : QImage();
                if (!was)
                    cap->setEnabled(false);
                done(rawAnswer(img.isNull() ? PreviewRenderer::errorBlock(QStringLiteral("no program frame")) : block(img)));
            });
        });
    }
    // `peak_get_icon <location> <w> <h>`: int16 BE width, height, RGB top-down;
    // an unknown location → 0 × 0. A loaded scene gets a rendered icon [I].
    const int w = std::clamp(a.value(1).toInt(), 0, 4096), h = std::clamp(a.value(2).toInt(), 0, 4096);
    auto icon = [](const QImage &img) {
        QByteArray out;
        const QImage rgb = img.isNull() ? QImage() : img.convertToFormat(QImage::Format_RGB888);
        const quint16 W = qToBigEndian(quint16(rgb.width())), H = qToBigEndian(quint16(rgb.height()));
        out.append(reinterpret_cast<const char *>(&W), 2);
        out.append(reinterpret_cast<const char *>(&H), 2);
        for (int y = 0; y < rgb.height(); ++y)
            out.append(reinterpret_cast<const char *>(rgb.constScanLine(y)), rgb.width() * 3);
        return out;
    };
    const Handle scene = findLoaded(c, a.value(0));
    if (!scene || w <= 0 || h <= 0)
        return {rawAnswer(icon({})), {}};
    PreviewLayer l = previewLayer(scene, {});
    return eager([self, l, w, h, icon](std::function<void(Answer)> done) {
        self->renderPreview({l}, QSize(w, h), [icon, done](QImage img, QString) { done(rawAnswer(icon(img))); });
    });
}

// --- VIZ_COMMUNICATION (O5§1.2) -------------------------------------------------------------------

std::optional<server::CommandExecutor::Outcome> ProgramController::vizCommunication(Client &, const Cmd &cmd)
{
    const QString &echo = cmd.text;
    const QString &v = cmd.verb;
    const bool mapLoc = cmd.location == QLatin1String("VIZ_COMMUNICATION*MAP") || cmd.location == QLatin1String("GLOBAL*MAP");
    const qint64 mapHandle = cmd.location == QLatin1String("GLOBAL*MAP") ? native::ScriptBridge::SystemMap : native::ScriptBridge::VizCommunicationMap;
    vs::Host &host = m_in.scripts().host();
    auto dumpLines = [&host](qint64 map) {
        QStringList lines;
        if (host.hasMap(map)) {
            const vs::SharedMap &m = host.map(map);
            QList<QByteArray> keys = m.values.keys();
            std::sort(keys.begin(), keys.end());
            for (const QByteArray &k : std::as_const(keys))
                lines << QString::fromUtf8(k + '=' + vs::mapString(m.values.value(k)));
        }
        return lines;
    };
    if ((mapLoc || cmd.location == QLatin1String("VIZ_COMMUNICATION")) && v == QLatin1String("DUMP_SMM")) {
        for (const QString &l : dumpLines(mapHandle))
            qCInfo(server::lcShm).noquote() << l;
        return Outcome{okAnswer(), {}};
    }
    if ((mapLoc || cmd.location == QLatin1String("VIZ_COMMUNICATION")) && v == QLatin1String("DUMP_SMM_TOFILE")) {
        const QString target = safePath(m_settings.snapshotDirectory, unquote(cmd.args.value(0)));
        if (target.isEmpty())
            return Outcome{errorAnswer(echo, QStringLiteral("invalid path")), {}};
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile f(target);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return Outcome{errorAnswer(echo, QStringLiteral("cannot write file")), {}};
        for (const QString &l : dumpLines(mapHandle))
            f.write(l.toUtf8() + '\n');
        return Outcome{okAnswer(), {}};
    }
    if (cmd.location != QLatin1String("VIZ_COMMUNICATION"))
        return std::nullopt;
    if (v == QLatin1String("RESTART_SMM_SERVICE")) {
        const QString which = cmd.args.value(0).toUpper();
        if (m_shm) {
            using L = server::ShmServer::Listener;
            if (which == QLatin1String("TCP"))
                m_shm->restart(L::Tcp);
            else if (which == QLatin1String("UDP"))
                m_shm->restart(L::Udp);
            else if (which == QLatin1String("MULTICAST"))
                m_shm->restart(L::Multicast);
            else
                return Outcome{errorAnswer(echo, QStringLiteral("invalid argument ") + cmd.args.value(0)), {}};
        }
        return Outcome{okAnswer(), {}}; // not configured: nothing to restart
    }
    if (v == QLatin1String("SYNCHRONIZE_TO") || v == QLatin1String("SYNCHRONIZE_SMMTCP") || v == QLatin1String("SYNCHRONIZE_UDP")) {
        // SHM Synchronization [D]: send this engine's whole map to another engine,
        // on a worker; reply at once. `<host> <port>` (String, Int [V], O5-Q6); the other order is accepted.
        QString host = cmd.args.value(0), portText = cmd.args.value(1);
        bool okP = false;
        int port = portText.toInt(&okP);
        if (!okP) {
            std::swap(host, portText);
            port = portText.toInt(&okP);
        }
        if (!okP || port <= 0 || port > 65535 || host.isEmpty())
            return Outcome{errorAnswer(echo, QStringLiteral("invalid argument")), {}};
        QList<QPair<QByteArray, QByteArray>> items;
        if (host.isEmpty() || !m_in.scripts().host().hasMap(native::ScriptBridge::VizCommunicationMap))
            return Outcome{okAnswer(), {}};
        const vs::SharedMap &m = m_in.scripts().host().map(native::ScriptBridge::VizCommunicationMap);
        for (auto it = m.values.cbegin(); it != m.values.cend(); ++it)
            items << qMakePair(it.key(), vs::mapString(it.value()));
        const int mode = v == QLatin1String("SYNCHRONIZE_TO") ? 0 : v == QLatin1String("SYNCHRONIZE_SMMTCP") ? 1 : 2;
        QThread *t = QThread::create([items, host, port, mode] {
            if (mode == 2) {
                QUdpSocket u;
                for (const auto &kv : items) {
                    const QByteArray value = server::shm::escape(kv.second);
                    if (value.size() <= 65000) {
                        u.writeDatagram(kv.first + '|' + value + '\0', QHostAddress(host), quint16(port));
                        continue;
                    }
                    const int count = int(value.size() / 65000 + 1);
                    for (int i = 0; i < count; ++i) {
                        const QByteArray msg = "SharedMemoryMap_SetPartialValue|" + kv.first + '|' + QByteArray::number(i) + '|'
                                             + QByteArray::number(count) + '|' + value.mid(qsizetype(i) * 65000, 65000) + '\0';
                        u.writeDatagram(msg, QHostAddress(host), quint16(port));
                        u.waitForReadyRead(2000); // the receiver acknowledges every chunk
                        while (u.hasPendingDatagrams())
                            u.receiveDatagram();
                    }
                }
                return;
            }
            QTcpSocket s;
            s.connectToHost(host, quint16(port));
            if (!s.waitForConnected(3000)) {
                qCWarning(server::lcShm).noquote() << "SYNCHRONIZE: cannot connect to" << host << port;
                return;
            }
            for (const auto &kv : items) {
                if (mode == 1) {
                    s.write(kv.first + '|' + server::shm::escape(kv.second) + '\0');
                } else {
                    QByteArray value = kv.second;
                    value.replace('"', "\\\"");
                    s.write("-1 VIZ_COMMUNICATION*MAP SET_STRING_ELEMENT " + kv.first + " \"" + value + "\"" + '\0');
                }
            }
            s.flush();
            s.waitForBytesWritten(5000);
            s.disconnectFromHost();
            if (s.state() != QAbstractSocket::UnconnectedState)
                s.waitForDisconnected(1000);
        });
        connect(t, &QThread::finished, t, &QObject::deleteLater);
        t->start();
        return Outcome{okAnswer(), {}};
    }
    return std::nullopt;
}

// --- MAIN*MUX (O5§5.2) ---------------------------------------------------------------------------

server::CommandExecutor::Outcome ProgramController::muxGroup(Client &c, const Cmd &cmd)
{
    const QString &echo = cmd.text;
    if (cmd.verb != QLatin1String("GET_LAYER_FROM_MAIN_SESSION"))
        return runInterpreter(c, cmd.text, echo, false);
    int layer = int(LayerId::Main);
    const QString arg = cmd.args.value(0, QStringLiteral("MAIN_LAYER"));
    bool found = false;
    for (int i = 0; i < kLayers; ++i)
        if (arg == QLatin1String(kLayerNames[i])) {
            layer = i;
            found = true;
        }
    if (!found)
        return {errorAnswer(echo, QStringLiteral("invalid argument ") + arg), {}};
    if (!c.session)
        return {okAnswer(), {}}; // the main session itself: nothing to copy
    const Handle src = m_layers[size_t(layer)];
    if (!src) {
        c.session->layers[size_t(layer)] = 0;
        return {okAnswer(), {}};
    }
    // A copy of the program layer's scene in its current state (director times included).
    QString why;
    const Handle copy = m_in.cloneScene(src, c.context, &why);
    if (!copy)
        return {errorAnswer(echo, why), {}};
    const Handle old = c.session->layers[size_t(layer)];
    c.session->layers[size_t(layer)] = copy;
    // The session's previous copy of this layer goes when nothing else shows it.
    if (old && old != copy && std::find(c.session->layers.begin(), c.session->layers.end(), old) == c.session->layers.end()) {
        if (const native::Scene *o = m_in.runtime().scene(old); o && o->uuid.isEmpty())
            m_in.run(QStringLiteral("SCENE CLOSE #%1").arg(old), m_clients.value(InternalClient)->context);
    }
    return {okAnswer(), {}};
}

// --- command feedback (O5§3.3) ---------------------------------------------------------------------

QString ProgramController::scenePath(Handle h) const
{
    native::Scene *s = m_in.runtime().scene(h);
    if (!s)
        return {};
    if (s->name.isEmpty())
        return QStringLiteral("SCENE*#%1").arg(h);
    QString folder = s->folder;
    if (folder.startsWith(u'/'))
        folder.remove(0, 1);
    return QStringLiteral("SCENE*") + (folder.isEmpty() ? s->name : folder + u'/' + s->name);
}

void ProgramController::feedbackLayer(int layer, Handle scene)
{
    // RENDERER CURRENT <layer> <<uuid>> <<name>> <<path>>: sent at the frame that shows it.
    QByteArray text;
    if (native::Scene *s = scene ? m_in.runtime().scene(scene) : nullptr) {
        QString uuid = s->uuid;
        if (uuid.startsWith(u'<') && uuid.endsWith(u'>'))
            uuid = uuid.mid(1, uuid.size() - 2);
        text = QStringLiteral("RENDERER CURRENT %1 <%2> <%3> <%4>").arg(layer).arg(uuid, s->name, scenePath(scene)).toUtf8();
    } else {
        text = QStringLiteral("RENDERER CURRENT %1 <> <> <>").arg(layer).toUtf8();
    }
    m_feedbackPending.append({0, text, QDateTime::currentMSecsSinceEpoch()});
}

void ProgramController::feedbackFlush()
{
    if (m_feedbackPending.isEmpty())
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    while (!m_feedbackPending.isEmpty()) {
        const PendingFeedback &f = m_feedbackPending.first();
        // In order: the first one not yet on air holds the rest (a renderer
        // that shows nothing for 500 ms does not hold them for ever).
        if (!f.transaction || (!m_channel.frameContaining(f.transaction) && now - f.sinceMs < 500))
            break;
        m_feedback->send(Feedback::Renderer, f.text);
        m_feedbackPending.removeFirst();
    }
}

void ProgramController::feedbackDirectors()
{
    // DIRECTOR <scene> <director> START_…|CONTINUE_…|END_…|STOP_POINT_… <t> (O5§3.3):
    // transitions of the directors of the program layers' scenes, seen at the logic tick.
    native::Runtime &rt = m_in.runtime();
    const qint64 now = rt.clock.nsecsElapsed();
    QHash<Handle, DirectorSeen> seen;
    QSet<Handle> scenes;
    for (Handle sh : m_layers) {
        native::Scene *s = sh ? rt.scene(sh) : nullptr;
        if (!s || scenes.contains(sh))
            continue;
        scenes.insert(sh);
        const QList<native::stage::DirNode> tree = native::stage::directors(*s);
        for (const native::stage::DirNode &d : tree) {
            if (d.depth == 0)
                continue;
            const native::DirectorRun r = s->runs.value(d.handle);
            native::DirectorClock ck;
            ck.baseTime = r.time;
            ck.baseNs = r.baseNs;
            ck.direction = r.direction;
            ck.stopAt = r.stopAt;
            ck.fieldRate = rt.fieldRate;
            DirectorSeen now1{r.direction, r.baseNs, ck.runningAt(now), r.stopAt};
            const auto old = m_directorsSeen.constFind(d.handle);
            const bool known = old != m_directorsSeen.constEnd();
            const QString dirName = d.namePath.isEmpty() ? QStringLiteral("$root") : d.namePath;
            auto emitText = [&](const QString &what, double t, const QString &stop = QString()) {
                const QString text = stop.isNull() ? QStringLiteral("DIRECTOR %1 %2 %3 %4").arg(s->name, dirName, what).arg(t, 0, 'f', 2)
                                                   : QStringLiteral("DIRECTOR %1 %2 %3 <%4> %5").arg(s->name, dirName, what, stop).arg(t, 0, 'f', 2);
                m_feedback->send(Feedback::Director, text.toUtf8());
            };
            double len = -1;
            bool inf = false;
            auto length = [&] {
                if (len < 0)
                    len = native::stage::directorLength(rt, *s, d, &inf) + native::stage::offsetChain(tree, d);
                return len;
            };
            // Reached its stop since the last tick: still flagged running past stopAt, or
            // settled by a read (direction 0 at the old stop time).
            if (known && old->running && !now1.running && !std::isnan(old->stopAt)) {
                const bool sameRun = r.direction != 0 && old->baseNs == r.baseNs;
                const bool settled = r.direction == 0 && std::fabs(r.time - old->stopAt) < 1e-6;
                if (sameRun || settled) {
                    const int dir = old->direction;
                    const double at = old->stopAt;
                    const bool end = dir > 0 ? (std::fabs(at - length()) < 1e-6 && !inf) : std::fabs(at) < 1e-6;
                    const QString dirWord = dir > 0 ? QStringLiteral("FORWARD") : QStringLiteral("REVERSE");
                    if (end) {
                        emitText(QStringLiteral("END_") + dirWord, at);
                    } else {
                        QString stopName = QStringLiteral("");
                        const double off = native::stage::offsetChain(tree, d);
                        if (const native::Element *ev = native::el::path(d.dir, {0x042A, 0x02CE, 0x02AE}))
                            for (const native::Element &e : ev->children)
                                if (std::fabs(native::stage::keyTime(&e) + off - at) < 1e-6)
                                    stopName = native::el::getString(native::el::kid(&e, 0x05BF));
                        emitText(QStringLiteral("STOP_POINT_") + dirWord, at, stopName);
                    }
                }
            }
            // A director first seen running was started since the last tick when its run began
            // after it (a scene taken and started within one tick).
            const bool startedUnseen = !known && r.direction != 0 && r.baseNs >= m_directorsTickNs;
            if (startedUnseen || (known && r.direction != 0 && (old->direction != r.direction || old->baseNs != r.baseNs))) {
                const bool fromStart = r.direction > 0 ? std::fabs(r.time) < 1e-6 : (std::fabs(r.time - length()) < 1e-6 && !inf);
                emitText(QStringLiteral("%1_%2").arg(fromStart ? QStringLiteral("START") : QStringLiteral("CONTINUE"),
                                                      r.direction > 0 ? QStringLiteral("FORWARD") : QStringLiteral("REVERSE")),
                         r.time);
            }
            seen.insert(d.handle, now1);
        }
    }
    m_directorsSeen = std::move(seen);
    m_directorsTickNs = now;
}

// --- information (sessions) ---------------------------------------------------------------------

} // namespace obc::program
