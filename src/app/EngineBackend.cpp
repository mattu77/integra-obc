#include "EngineBackend.h"

#include "ProcessLauncher.h"
#include "RemoteFiles.h"
#include "engine/SceneCloseSequence.h"
#include "platform/EngineHost.h"
#include "viewclient/SurfaceView.h"
#include "viewclient/ViewChannelClient.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QPointer>
#include <QFileInfo>
#include <QHostInfo>
#include <QTcpServer>
#include <QLoggingCategory>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace obc {

Q_LOGGING_CATEGORY(lcViz, "obc.engine.backend")

namespace {

// Plugin and object icons from the engine's binary port 6998 (NB§3.1, SG§8).
// The engine answers an unknown key with a fixed fallback picture (a gift
// box, R2j): learn it once per size from a key that cannot exist and hand
// such replies on as "no icon", so callers keep their own artwork.
class EngineIcons : public IconService
{
public:
    explicit EngineIcons(BinaryLink *link) : m_link(link) {}
    void requestIconPng(const QString &key, int w, int h, QObject *context, IconHandler handler) override
    {
        const QSize size(w, h);
        const quint64 id = (quint64(quint32(w)) << 32) | quint32(h);
        Probe &p = m_probes[id];
        if (p.known) {
            m_link->requestIconPng(key, w, h, context, filtered(p.fallback, std::move(handler)));
            return;
        }
        p.waiting.append({key, QPointer<QObject>(context), std::move(handler)});
        if (p.asked)
            return;
        p.asked = true;
        m_link->requestIconPng(QStringLiteral("OBC_NO_SUCH_ICON_7f3a"), w, h, m_link, [this, size, id](const QByteArray &png, const QString &) {
            Probe &q = m_probes[id];
            q.known = true;
            q.fallback = png;
            const QList<Waiting> waiting = std::exchange(q.waiting, {});
            for (const Waiting &wt : waiting)
                if (wt.context)
                    m_link->requestIconPng(wt.key, size.width(), size.height(), wt.context, filtered(q.fallback, wt.handler));
        });
    }
    bool isAvailable() const override { return m_link->isConnected(); }

private:
    struct Waiting {
        QString key;
        QPointer<QObject> context;
        IconHandler handler;
    };
    struct Probe {
        bool asked = false, known = false;
        QByteArray fallback;
        QList<Waiting> waiting;
    };
    static IconHandler filtered(const QByteArray &fallback, IconHandler handler)
    {
        return [fallback, handler = std::move(handler)](const QByteArray &png, const QString &error) {
            handler(!fallback.isEmpty() && png == fallback ? QByteArray() : png, error);
        };
    }
    BinaryLink *m_link;
    QHash<quint64, Probe> m_probes; // by (w << 32 | h)
};

QString &endpointHostRef()
{
    static QString host = qEnvironmentVariable("OBC_ENGINE_HOST", QStringLiteral("127.0.0.1"));
    return host;
}

quint16 &endpointPortRef()
{
    static quint16 port = quint16(qEnvironmentVariableIntValue("OBC_ENGINE_PORT") > 0 ? qEnvironmentVariableIntValue("OBC_ENGINE_PORT") : 6999);
    return port;
}

quint16 &endpointBinaryPortRef()
{
    static quint16 port = 0;
    return port;
}

EngineSelection &selectionRef()
{
    static EngineSelection s;
    return s;
}

// The launcher of the renderer this process owns (at most one, SL§4).
std::unique_ptr<ProcessLauncher> &ownedLauncher()
{
    static std::unique_ptr<ProcessLauncher> l;
    return l;
}

EngineBackend::HubLogin &hubLoginRef()
{
    static EngineBackend::HubLogin h;
    return h;
}

// Every backend (the private renderers' launchers get later logins too).
QList<EngineBackend *> &backendsRef()
{
    static QList<EngineBackend *> l;
    return l;
}

QString runtimeDir()
{
    QString d = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (d.isEmpty())
        d = QDir::tempPath();
    return d + QStringLiteral("/obc");
}

} // namespace

void EngineBackend::setSelection(const EngineSelection &selection)
{
    selectionRef() = selection;
    setEndpoint(selection.host, selection.port, selection.binaryPort);
}

const EngineSelection &EngineBackend::selection()
{
    return selectionRef();
}

bool EngineBackend::setHubLogin(const HubLogin &login)
{
    hubLoginRef() = login;
    if (login.user.isEmpty() || login.host.isEmpty() || login.password.isEmpty())
        return false;
    // SL§8: renderers this process spawned without a login (or with another one) get it
    // through their pipe now; ones spawned later get it at the spawn.
    ProcessLauncher::Hub hub;
    hub.user = login.user;
    hub.host = login.host;
    hub.port = login.port;
    hub.server = login.server;
    hub.password = login.password;
    bool sent = false;
    auto push = [&](ProcessLauncher *l) {
        if (!l || !l->running())
            return;
        QString error;
        if (l->sendHubLogin(hub, &error))
            sent = true;
        else
            qCWarning(lcViz).noquote() << "hub login not handed to renderer pid" << l->pid() << ":" << error;
    };
    push(ownedLauncher().get());
    for (EngineBackend *b : std::as_const(backendsRef()))
        push(b->m_privLauncher.get());
    hub.password.fill(u'\0');
    return sent;
}

QString EngineBackend::sessionFile(int instance)
{
    return runtimeDir() + QStringLiteral("/editor-session-%1").arg(instance);
}

void EngineBackend::setEndpoint(const QString &host, quint16 port, quint16 binaryPort)
{
    endpointHostRef() = host;
    endpointPortRef() = port;
    endpointBinaryPortRef() = binaryPort;
}

quint16 EngineBackend::endpointBinaryPort()
{
    return endpointBinaryPortRef() ? endpointBinaryPortRef() : quint16(endpointPortRef() - 1);
}

QString EngineBackend::endpointHost()
{
    return endpointHostRef();
}

quint16 EngineBackend::endpointPort()
{
    return endpointPortRef();
}

const EngineSelection &EngineBackend::sel() const
{
    return m_private ? m_privSel : selectionRef();
}

QString EngineBackend::epHost() const
{
    return m_private ? m_privHost : endpointHostRef();
}

quint16 EngineBackend::epPort() const
{
    return m_private ? m_privPort : endpointPortRef();
}

quint16 EngineBackend::epBinPort() const
{
    if (!m_private)
        return endpointBinaryPort();
    return m_privBin ? m_privBin : quint16(m_privPort - 1);
}

std::unique_ptr<ProcessLauncher> &EngineBackend::ownLauncher() const
{
    return m_private ? m_privLauncher : ownedLauncher();
}

void EngineBackend::setOwnEndpoint(const QString &host, quint16 port, quint16 binaryPort)
{
    if (!m_private) {
        setEndpoint(host, port, binaryPort);
        return;
    }
    m_privHost = host;
    m_privPort = port;
    m_privBin = binaryPort;
}

void EngineBackend::makePrivateRenderer(int instance)
{
    // SV§6.3: a renderer of its own (engine/launch = always: free ports, headless,
    // --mode edit), owned and ended by this backend; no session token file.
    m_private = true;
    m_privSel = selectionRef();
    m_privSel.launch = EngineSelection::Launch::Always;
    m_privSel.mode = EngineSelection::Mode::Spawn;
    m_privSel.instance = instance;
    m_privSel.ownedExternally = false;
    m_privSel.obcOnly = false;
    m_privSel.autoRestart = QStringLiteral("never");
    m_privHost = QStringLiteral("127.0.0.1");
    m_privPort = 0;
    m_privBin = 0;
}

bool EngineBackend::ownsRenderer() const
{
    return (ownLauncher() && ownLauncher()->isReady()) || sel().ownedExternally;
}

ProcessLauncher *EngineBackend::launcher()
{
    if (!ownLauncher()) {
        ownLauncher() = std::make_unique<ProcessLauncher>();
        ProcessLauncher *l = ownLauncher().get();
        connect(l, &ProcessLauncher::ready, this, [this](quint16 gui, quint16 binary) {
            setOwnEndpoint(QStringLiteral("127.0.0.1"), gui, binary);
            setState(RendererState::Connecting, QStringLiteral("Renderer started (pid %1); connecting…").arg(ownLauncher()->pid()));
            connectNow();
        });
        connect(l, &ProcessLauncher::failed, this, [this](const QString &error) {
            qCWarning(lcViz).noquote() << "renderer start failed:" << error;
            ProcessLauncher *pl = ownLauncher().get();
            if (pl && pl->exitStatus() == QProcess::NormalExit && pl->exitCode() == 3) {
                // SL§3.3: exit code 3 = a GUI port is taken (another engine listens there).
                setState(RendererState::PortInUse, QStringLiteral("Port %1 is in use by another renderer.").arg(epPort()));
                return;
            }
            setState(RendererState::StartFailed, QStringLiteral("Renderer did not start: %1").arg(error.section(u'\n', 0, 0).left(300)));
        });
        connect(l, &ProcessLauncher::exited, this, [this](int, QProcess::ExitStatus, const QString &description) {
            if (m_shutdown)
                return;
            // SL§6.2: never a modal wait; the link's disconnect clears the models.
            m_backoff->stop(); // the process is gone: no reconnect attempts to it
            setState(RendererState::Stopped, QStringLiteral("Renderer stopped (%1)").arg(description));
            const QString policy = sel().autoRestart;
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (policy == QLatin1String("once") && now - m_lastRestartMs > 60000) {
                // SL§6.3: by itself once per 60 s; a second crash within 60 s asks (crash-loop guard).
                qCInfo(lcViz) << "engine/autoRestart = once: restarting the renderer";
                QTimer::singleShot(500, this, [this] { startRenderer(); });
            }
        });
    }
    return ownLauncher().get();
}

EngineBackend::EngineBackend(QObject *parent)
    : EngineLink(parent)
    , m_icons(std::make_unique<EngineIcons>(&m_binary))
{
    // The third argument of EDITOR CREATE is a *unique editor id*: creating
    // "SCENE_EDITOR_0" again returns the original GUI's editor. Use our own.
    m_editorName = qEnvironmentVariable("OBC_EDITOR_ID", QStringLiteral("OBC_SCENE_EDITOR_0"));
    backendsRef().append(this);
    connect(this, &EngineLink::connected, this, [this] {
        m_backoffS = 1;
        if (m_backoff)
            m_backoff->stop();
        startHandshake();
    });
    connect(this, &EngineLink::handshakeFinished, this, &EngineBackend::onHandshake);
    connect(this, &EngineLink::pushedState, this, &EngineBackend::onUnsolicited);
    connect(this, &EngineLink::engineCommand, this, &EngineBackend::onEngineCommand);
    connect(this, &EngineLink::disconnected, this, [this] {
        dropSurface();
        m_editor.clear();
        m_windowOpen = false;
        m_renderer.clear();
        m_rendererOurs = false;
        if (m_host)
            m_host->detachEditor();
        onLinkLost();
    });
    connect(this, &EngineLink::connectionError, this, [this](const QString &) {
        if (!isConnected())
            onLinkLost();
    });
    m_backoff = new QTimer(this);
    m_backoff->setSingleShot(true);
    connect(m_backoff, &QTimer::timeout, this, [this] {
        if (m_shutdown || isConnected())
            return;
        setState(RendererState::Reconnecting, QStringLiteral("Reconnecting to %1:%2…").arg(epHost()).arg(epPort()));
        connectNow();
    });
}

void EngineBackend::setState(RendererState state, const QString &text)
{
    m_state = state;
    emit rendererStateChanged(state, text);
}

void EngineBackend::connectNow()
{
    setAutoReconnect(false); // SL§6.2: our own back-off, never a nested wait
    connectToEngine(epHost(), epPort());
    if (!m_binary.isConnected())
        m_binary.connectToEngine(epHost(), epBinPort());
}

void EngineBackend::onLinkLost()
{
    if (m_shutdown || m_backoff->isActive())
        return;
    ProcessLauncher *l = ownLauncher().get();
    if (l && (l->running() || l->isReady())) {
        // A renderer we spawned. The launcher's exited() names the cause when the
        // process ended; a live renderer whose link failed is connected again.
        if (l->running()) {
            // Either the process is ending (its exit, a moment later, says why and
            // stops this retry) or it closed the link while alive: connect again.
            m_backoff->start(1000);
            return;
        }
        if (m_state != RendererState::Stopped)
            setState(RendererState::Stopped, QStringLiteral("Renderer stopped (%1)").arg(l->exitDescription()));
        return;
    }
    if (m_state == RendererState::Connecting || m_state == RendererState::NoRenderer) {
        // A connect (start-up, Retry, "Connect to it") that found nothing: SL§3.2 step 4.
        setState(RendererState::NoRenderer, QStringLiteral("No renderer on %1:%2").arg(epHost()).arg(epPort()));
        return;
    }
    onForeignLinkLost();
}

void EngineBackend::onForeignLinkLost()
{
    // SL§6.2: a non-owned renderer (or a live one that dropped the link):
    // automatic retries after 1, 2, 4 … 30 s.
    setState(RendererState::Stopped, QStringLiteral("Renderer disconnected (retry in %1 s)").arg(m_backoffS));
    m_backoff->start(m_backoffS * 1000);
    m_backoffS = std::min(30, m_backoffS * 2);
}

void EngineBackend::retryConnect()
{
    if (m_shutdown || isConnected())
        return;
    m_backoff->stop();
    m_backoffS = 1;
    setState(RendererState::Connecting, QStringLiteral("Connecting to %1:%2…").arg(epHost()).arg(epPort()));
    connectNow();
}

namespace {
bool standardPortsFree(int instance)
{
    const quint16 shift = instance > 1 ? quint16(10 * (instance - 1)) : 0;
    for (quint16 port : {quint16(6100), quint16(6999), quint16(6998)}) {
        // Both: on some platforms a wildcard bind succeeds next to a loopback listener.
        for (const QHostAddress &a : {QHostAddress(QHostAddress::Any), QHostAddress(QHostAddress::LocalHost)}) {
            QTcpServer probe;
            if (!probe.listen(a, quint16(port + shift)))
                return false;
        }
    }
    return true;
}
} // namespace

void EngineBackend::spawnRenderer()
{
    // SL§3.3: the hub login goes through a pipe, never the command line.
    const EngineSelection &sel = this->sel();
    ProcessLauncher::Spawn sp;
    sp.renderer = sel.renderer;
    sp.instance = sel.instance;
    sp.extraArgs = sel.args;
    const bool automated = qEnvironmentVariable("QT_QPA_PLATFORM") == QLatin1String("offscreen") || qEnvironmentVariableIntValue("OBC_SPAWN_HEADLESS") > 0;
    sp.headless = automated || m_private; // the user's own renderer keeps its console window and GPU view (SC§2)
    // The user's renderer takes the standard ports (6100 for control clients, 6999 / 6998 for
    // the editor, shifted by 10(n − 1) for instance n) whenever they are free, so control
    // programs find it at the same port every time; free ports only when another renderer
    // holds them, and always for private / automated (test) renderers.
    sp.freePorts = m_private || automated
                || ((sel.launch == EngineSelection::Launch::Always || m_spawnedOnce) && !standardPortsFree(sel.instance));
    const HubLogin &hub = hubLoginRef();
    sp.hub.password = hub.password;
    sp.hub.user = hub.user;
    sp.hub.host = hub.host;
    sp.hub.port = hub.port;
    sp.hub.server = hub.server;
    m_spawnedOnce = true;
    m_lastRestartMs = QDateTime::currentMSecsSinceEpoch();
    setState(RendererState::Starting, QStringLiteral("Starting renderer…"));
    QString error;
    if (!launcher()->start(sp, &error))
        setState(RendererState::StartFailed, QStringLiteral("Renderer did not start: %1").arg(error));
}

void EngineBackend::startRenderer()
{
    if (m_shutdown)
        return;
    m_backoff->stop();
    m_restartPending = isConnected() || m_state == RendererState::Stopped;
    if (isConnected())
        disconnectFromEngine();
    spawnRenderer();
}

QString EngineBackend::rendererDiagnostics() const
{
    if (!ownLauncher())
        return {};
    QString out = QStringLiteral("%1\nlog: %2\n%3").arg(ownLauncher()->exitDescription(), ProcessLauncher::defaultLogFile(sel().instance), ownLauncher()->lastOutput());
    // SL§6.1: the renderer's crash log of this run, when its crash handler wrote one.
    const QString crash = ProcessLauncher::latestCrashLog(sel().instance, m_lastRestartMs);
    if (!crash.isEmpty()) {
        QFile f(crash);
        if (f.open(QIODevice::ReadOnly))
            out = QStringLiteral("crash log: %1\n%2\n\n%3").arg(crash, QString::fromUtf8(f.read(16000)), out);
    }
    return out;
}

qint64 EngineBackend::rendererPid() const
{
    return ownLauncher() ? ownLauncher()->pid() : 0;
}

void EngineBackend::toggleShowCommands()
{
    // SC§4: exactly the original GUI's toggle, with a reply id.
    m_showCommands = !m_showCommands;
    send(QStringLiteral("MAIN SHOW_COMMANDS %1").arg(m_showCommands ? 1 : 0), this, [](const EngineReply &) {});
}

QList<RecoverableScene> EngineBackend::parseSceneList(const QString &payload)
{
    QList<RecoverableScene> out;
    static const QRegularExpression re(QStringLiteral("\\{(#\\d+) (<[^>]*>) \"((?:[^\"\\\\]|\\\\.)*)\" ([01])\\}"));
    auto it = re.globalMatch(payload);
    while (it.hasNext()) {
        const auto m = it.next();
        RecoverableScene r;
        r.handle = m.captured(1);
        r.uuid = m.captured(2) == QLatin1String("<>") ? QString() : m.captured(2);
        r.name = m.captured(3);
        r.name.replace(QStringLiteral("\\\""), QStringLiteral("\"")).replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
        r.dirty = m.captured(4) == QLatin1String("1");
        out << r;
    }
    return out;
}

void EngineBackend::refreshSessionToken(const BackendCapabilities &caps)
{
    // SL§5.4: the token of this connection goes to $XDG_RUNTIME_DIR/obc/editor-session-<n>;
    // an older token found there is offered to the renderer first (ADOPT).
    if (caps.tokens.isEmpty() || m_private)
        return; // the original engine has no sessions; a private renderer keeps none
    const QString file = sessionFile(sel().instance);
    QString old;
    if (!m_sessionChecked && sel().mode == EngineSelection::Mode::Connect) {
        QFile f(file);
        if (f.open(QIODevice::ReadOnly))
            old = QString::fromUtf8(f.readAll()).trimmed();
    }
    m_sessionChecked = true;
    auto store = [this, file] {
        send(QStringLiteral("MAIN*OBC_SESSION GET"), this, [file](const EngineReply &r) {
            if (!r.ok())
                return;
            const QString token = r.trimmed().section(u' ', 0, 0);
            QDir().mkpath(QFileInfo(file).absolutePath());
            QFile f(file);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
                f.write(token.toUtf8() + '\n');
            }
        });
    };
    if (old.isEmpty()) {
        store();
        return;
    }
    send(QStringLiteral("MAIN*OBC_SESSION ADOPT %1").arg(old), this, [this, store](const EngineReply &r) {
        if (r.ok()) {
            const QList<RecoverableScene> scenes = parseSceneList(r.payload);
            qCInfo(lcViz) << "adopted the previous editor session:" << scenes.size() << "scene(s)";
            if (!scenes.isEmpty())
                emit recoverableScenes(scenes);
        }
        store();
    });
}

EngineBackend::~EngineBackend()
{
    backendsRef().removeAll(this);
}

void EngineBackend::setEngineHost(EngineHost *host)
{
    m_host = host;
    if (!m_host)
        return;
    connect(m_host, &EngineHost::ready, this, [this](const QString &) { openEditorWindow(); });
    connect(m_host, &EngineHost::statusMessage, this, &CommandBackend::statusMessage);
    // A host that cannot come up (obchost.exe missing, no X11): the scene
    // editor works without a view, as in S1 / tests, instead of waiting for
    // a window that never opens.
    connect(m_host, &EngineHost::failed, this, [this](const QString &why) {
        qCWarning(lcViz).noquote() << "view host failed:" << why;
        m_hostStarted = false;
        if (!m_editor.isEmpty() && !m_windowOpen)
            emit sceneViewReady(m_editor);
    });
}

BackendCapabilities EngineBackend::capabilities() const
{
    // SG§3.1: the engine's tokens (NB§1.3's Viz column when it reports none);
    // the icon source also depends on the binary link being up.
    BackendCapabilities c = EngineLink::capabilities();
    if (c.iconSource == BackendCapabilities::IconSource::Engine6998 && !m_binary.isConnected())
        c.iconSource = BackendCapabilities::IconSource::OwnSvg;
    return c;
}

bool EngineBackend::canSwitchOnAir() const
{
    return capabilities().hasToken(QStringLiteral("onair-switch"));
}

bool EngineBackend::canPost() const
{
    return capabilities().hasToken(QStringLiteral("post"));
}

bool EngineBackend::mayModeSwitch() const
{
    return canSwitchOnAir() && (ownsRenderer() || capabilities().tokenValue(QStringLiteral("modeswitch")) == QLatin1String("any"));
}

QString EngineBackend::guardReason(const QString &command) const
{
    // SM§2.3: `MAIN SWITCH_EXTERNAL|SWITCH_EDIT|ON_AIR …` and the original GUI's
    // `RENDERER*POST_MODE SET 0` (OA§1.5) are allowed toward an engine that reports
    // `onair-switch`; toward every other engine (Viz.exe) they stay refused.
    if (canSwitchOnAir()) {
        QString c = command.trimmed();
        while (c.startsWith(u'@'))
            c.remove(0, 1);
        c = c.toUpper();
        static const QRegularExpression modeSwitch(QStringLiteral(R"(^MAIN\s*[ *]\s*(SWITCH_EXTERNAL|SWITCH_EDIT|ON_AIR)(\s|$))"));
        static const QRegularExpression postZero(QStringLiteral(R"(^RENDERER\s*\*\s*POST_MODE\s+SET\s+0\s*$)"));
        if (modeSwitch.match(c).hasMatch() || postZero.match(c).hasMatch())
            return {};
    }
    // PR§2–§3: post mode and RENDER_TO_DISK RECORD / STOP reach only an engine that
    // reports `post` (obc-renderer); toward Viz.exe they stay refused (E§0).
    if (canPost()) {
        static const QRegularExpression post(QStringLiteral(R"(^\s*@*\s*(RENDERER\s*\*\s*POST_MODE\s+SET\s+[01]|RENDER_TO_DISK\s+(RECORD|STOP))(\s|$))"),
                                              QRegularExpression::CaseInsensitiveOption);
        if (post.match(command).hasMatch() && !command.contains(QChar(0)) && !command.contains(u'\n'))
            return {};
    }
    // config-output-formats.md §3.4: the Output Formats SETs reach only an engine
    // that applies them itself (`output-format`, obc-renderer); never Viz.exe.
    if (capabilities().hasToken(QStringLiteral("output-format"))) {
        static const QRegularExpression formatSet(
            QStringLiteral(R"(^\s*@*\s*CONFIGURATION\s*\*\s*(VIDEO\s*\*\s*OUTPUT|VIDEO\s*\*\s*ASPECT|FORMAT\s*\*\s*ONAIR)\s+SET\s)"),
            QRegularExpression::CaseInsensitiveOption);
        if (formatSet.match(command).hasMatch() && !command.contains(QChar(0)) && !command.contains(u'\n'))
            return {};
    }
    // gfx-channels.md GFX§8.4: the Communication rows reach only an engine that applies and saves
    // them itself (`config=communication`, obc-renderer); never Viz.exe.
    if (capabilities().hasToken(QStringLiteral("config=communication")) && isCommunicationWrite(command))
        return {};
    return refusalReason(command);
}

viewclient::SurfaceView *EngineBackend::createProgramMonitor(QWidget *parent, QSize initialPixels)
{
    // SV§6.2: a surface with the ONAIR flag (SURFACE_CREATE bit 0) bound to EDITOR*1; the
    // renderer fills it from the program's capture, every program frame (view.programMonitorFps).
    if (m_monitor)
        return m_monitor;
    if (!m_viewClient || !m_viewClient->isOpen())
        return nullptr;
    viewclient::SurfaceView::Options o;
    o.flags = 1;
    o.initialSize = initialPixels;
    auto *view = new viewclient::SurfaceView(m_viewClient.get(), parent, o);
    m_monitor = view;
    m_monitorOpen = false;
    auto open = [this, view] {
        if (m_monitor != view || m_monitorOpen)
            return;
        const QString token = view->token();
        if (token.isEmpty())
            return;
        const QSize px = view->devicePixels();
        post(QStringLiteral("EDITOR*1 WINDOW_OPEN_ON_PARENT %1 %2 %3").arg(token).arg(std::max(1, px.width())).arg(std::max(1, px.height())));
        m_monitorOpen = true;
    };
    connect(view, &viewclient::SurfaceView::tokenReady, this, open);
    open();
    return view;
}

void EngineBackend::destroyProgramMonitor()
{
    if (!m_monitor)
        return;
    if (m_monitorOpen && isConnected())
        post(QStringLiteral("EDITOR*1 WINDOW_CLOSE"));
    m_monitorOpen = false;
    delete m_monitor.data();
    m_monitor = nullptr;
}

viewclient::SurfaceView *EngineBackend::programMonitor() const
{
    return m_monitor.data();
}

IconService *EngineBackend::icons()
{
    return m_icons.get();
}

qint64 EngineBackend::send(const QString &command, ReplyHandler handler)
{
    const qint64 tee = ++m_teeSeq;
    emit commandTee(tee, command, true);
    return EngineLink::send(command, [this, tee, handler](const EngineReply &r) {
        emit replyTee(tee, r);
        if (handler)
            handler(r);
    });
}

qint64 EngineBackend::send(const QString &command, QObject *context, ReplyHandler handler)
{
    const qint64 tee = ++m_teeSeq;
    emit commandTee(tee, command, true);
    // The tee sees the reply even when `context` is gone; the handler does not.
    QPointer<QObject> ctx = context;
    const bool hasContext = context != nullptr;
    return EngineLink::send(command, [this, tee, ctx, hasContext, handler](const EngineReply &r) {
        emit replyTee(tee, r);
        if (handler && (!hasContext || ctx))
            handler(r);
    });
}

bool EngineBackend::post(const QString &command)
{
    emit commandTee(++m_teeSeq, command, false);
    return EngineLink::post(command);
}

void EngineBackend::start()
{
    // SL§3.2: connect to what answered the probe, spawn a renderer when nothing
    // did (launch auto / always), or show "No renderer" (launch never). The view
    // host (obchost under Wine) starts only once the engine reports that it
    // draws into a foreign window (onHandshake).
    switch (sel().mode) {
    case EngineSelection::Mode::Spawn:
        spawnRenderer();
        return;
    case EngineSelection::Mode::None:
        setState(RendererState::NoRenderer, QStringLiteral("No renderer on %1:%2").arg(epHost()).arg(epPort()));
        return;
    case EngineSelection::Mode::Connect:
        break;
    }
    setState(RendererState::Connecting, QStringLiteral("Connecting to %1:%2…").arg(epHost()).arg(epPort()));
    connectNow();
}

void EngineBackend::onHandshake(const EngineInfo &info)
{
    if (!m_binary.isConnected())
        m_binary.connectToEngine(this->host(), epBinPort());
    const BackendCapabilities caps = capabilities();
    // SL§3.2 step 5: a renderer of another major.minor is used but marked.
    m_versionNote.clear();
    const QString rv = EngineSelection::majorMinor(caps.tokenValue(QStringLiteral("version")));
    if (!rv.isEmpty() && rv != EngineSelection::majorMinor(QStringLiteral(OBC_VERSION)))
        m_versionNote = QStringLiteral("OBC Renderer %1 — editor %2").arg(rv, EngineSelection::majorMinor(QStringLiteral(OBC_VERSION)));
    setState(RendererState::Running, m_versionNote.isEmpty() ? QStringLiteral("Connected to %1").arg(displayName()) : m_versionNote);
    // S6 (SL§9): a renderer on another machine (its host= is not ours).
    {
        const QString host = caps.tokenValue(QStringLiteral("host"));
        m_remote = qEnvironmentVariableIntValue("OBC_RENDERER_REMOTE") > 0
                || (!host.isEmpty() && host.compare(QHostInfo::localHostName(), Qt::CaseInsensitive) != 0);
        if (m_remote && caps.tokens.contains(QStringLiteral("file-transfer"))) {
            if (!m_files)
                m_files = std::make_unique<RemoteFiles>(&m_binary, [this](QObject *context, std::function<void(const QString &)> done) {
                    send(QStringLiteral("MAIN*OBC_SESSION GET"), context, [done](const EngineReply &r) {
                        done(r.ok() ? r.trimmed().section(u' ', 0, 0) : QString());
                    });
                });
            m_files->reset(); // a new connection has a new staging folder
        }
        if (m_remote)
            qCInfo(lcViz).noquote() << "remote renderer" << host << "at" << epHost() << ": encoded view, file transfer"
                                    << (m_files ? "on" : "not offered");
        if (m_consoleMirror && caps.tokens.contains(QStringLiteral("console-mirror")))
            post(QStringLiteral("MAIN*OBC_CONSOLE SUBSCRIBE %1 all").arg(m_consoleLevel));
    }
    refreshSessionToken(caps);
    if (m_restartPending) {
        m_restartPending = false;
        emit rendererRestarted();
    }
    // SL§4: the ownership claim, the original GUI's own command. Sent to an
    // engine that reports how it treats MAIN EXIT (an OBC renderer); toward
    // other engines only on request (OBC_REGISTER_GUI_PID), as before.
    if (!caps.tokenValue(QStringLiteral("exit")).isEmpty() || qEnvironmentVariableIntValue("OBC_REGISTER_GUI_PID"))
        post(QStringLiteral("MAIN*GUI*PID SET %1").arg(QCoreApplication::applicationPid()));
    // SG§4: pushed state, opt-in per client.
    if (caps.pushesPlaybackState)
        post(QStringLiteral("MAIN*OBC_PUSH SET 31"));
    if (info.startupMode.compare(QLatin1String("CONFIG"), Qt::CaseInsensitive) == 0) {
        // No editors can be created in this mode; we do not retry (NB§2.3, G1).
        m_configMode = true;
        emit sceneViewFailed(QStringLiteral(
            "The Renderer cannot host editors (startup mode CONFIG).\n"
            "Restart the Renderer in its normal mode; OBC Editor does not retry."));
        return;
    }
    m_configMode = false;
    if (m_host && caps.hostsForeignWindow && !m_hostStarted) {
        m_hostStarted = true;
        m_host->start();
    }
    m_surfaceMode = caps.hasToken(QStringLiteral("view=surface"));
    if (m_surfaceMode) {
        dropSurface(); // a restarted renderer: a new channel and surface (SL§6.3)
        setupSurface();
    } else if (!caps.hostsForeignWindow) {
        emit viewStatusChanged(QStringLiteral("No view surface: %1 draws no editor view").arg(displayName()));
    }
    if (m_viewRequested)
        ensureRenderer();
}

void EngineBackend::onUnsolicited(const QString &payload)
{
    if (payload.startsWith(QLatin1String("OBC_CONSOLE "))) {
        // S6 (SC§8): `OBC_CONSOLE <kind> <level> "<line>"` (\, \" and \n escaped).
        const QString kind = payload.section(u' ', 1, 1);
        const QString level = payload.section(u' ', 2, 2);
        QString text;
        const qsizetype q = payload.indexOf(u'"');
        for (qsizetype i = q + 1; q >= 0 && i < payload.size(); ++i) {
            const QChar c = payload[i];
            if (c == u'\\' && i + 1 < payload.size()) {
                const QChar n = payload[++i];
                text += n == u'n' ? QChar(u'\n') : n;
                continue;
            }
            if (c == u'"')
                break;
            text += c;
        }
        emit consoleLine(kind, level, text);
        return;
    }
    BackendState st;
    QString owner, text;
    if (!parsePushedState(payload, &st, &owner, &text))
        return;
    if (!owner.isEmpty()) {
        emit scriptOutput(owner, text);
        return;
    }
    if (!st.scene.isEmpty())
        emit stateChanged(st);
}

bool EngineBackend::parsePushedState(const QString &payload, BackendState *out, QString *printlnOwner, QString *printlnText)
{
    // SG§4 forms: DIRECTOR <#S> <#d> <RUNNING|STOP> <time>, DIRTY <#S> <0|1>,
    // CHANGED <#S> {<loc> …}, ONAIR <0|1>, PRINTLN <#owner> <colour> "<text>".
    QString p = payload;
    if (p.startsWith(QLatin1String("OBC_STATE ")))
        p = p.mid(10);
    const QString kind = p.section(u' ', 0, 0);
    if (kind == QLatin1String("DIRECTOR")) {
        const QStringList w = p.split(u' ', Qt::SkipEmptyParts);
        if (w.size() < 5)
            return false;
        out->scene = w[1];
        BackendState::Director d;
        d.handle = w[2];
        d.running = w[3] == QLatin1String("RUNNING");
        d.time = w[4].toDouble();
        out->directors.append(d);
        return true;
    }
    if (kind == QLatin1String("DIRTY")) {
        const QStringList w = p.split(u' ', Qt::SkipEmptyParts);
        if (w.size() < 3)
            return false;
        out->scene = w[1];
        out->dirty = w[2] == QLatin1String("1");
        return true;
    }
    if (kind == QLatin1String("CHANGED")) {
        out->scene = p.section(u' ', 1, 1);
        const QString rest = p.section(u' ', 2);
        for (const ReplyValue &v : ReplyParser::parse(rest))
            if (v.isList())
                for (const ReplyValue &item : v.items)
                    out->changedObjects << item.toString();
            else
                out->changedObjects << v.toString();
        return !out->scene.isEmpty();
    }
    if (kind == QLatin1String("ONAIR"))
        return true; // S4: the On Air mode over the wire
    if (kind == QLatin1String("PRINTLN")) {
        if (!printlnOwner || !printlnText)
            return false;
        *printlnOwner = p.section(u' ', 1, 1);
        QString t = p.section(u' ', 3);
        if (t.size() >= 2 && t.startsWith(u'"') && t.endsWith(u'"'))
            t = t.mid(1, t.size() - 2);
        t.replace(QStringLiteral("\\n"), QStringLiteral("\n")).replace(QStringLiteral("\\\""), QStringLiteral("\"")).replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
        *printlnText = t;
        return true;
    }
    return false;
}

SceneViewHandle EngineBackend::createSceneView(QWidget *parent)
{
    SceneViewHandle h;
    m_viewRequested = true;
    // One holder for either view: the embedded engine window (Viz.exe, RH) or the
    // renderer's surface (SV§2), chosen by the engine's capabilities. Without a host
    // and without a surface engine in sight there is no widget (the dock's placeholder).
    const bool surfaceExpected = sel().mode == EngineSelection::Mode::Spawn || sel().hasCapability(QStringLiteral("view=surface"))
                              || capabilities().hasToken(QStringLiteral("view=surface"));
    if (!m_host && !surfaceExpected) {
        if (handshakeDone() && !m_configMode && m_editor.isEmpty())
            ensureRenderer();
        return h;
    }
    auto *holder = new QWidget(parent);
    auto *layout = new QVBoxLayout(holder);
    layout->setContentsMargins(0, 0, 0, 0);
    m_viewHolder = holder;
    if (m_host && !surfaceExpected) {
        m_hostContainer = m_host->createViewContainer(holder);
        if (m_hostContainer)
            layout->addWidget(m_hostContainer);
    }
    h.widget = holder;
    if (m_surfaceMode && !m_surfaceView)
        setupSurface();
    // The editor location follows once the engine has an editor with a window
    // (sceneViewReady); started from the handshake.
    if (handshakeDone() && !m_configMode && m_editor.isEmpty())
        ensureRenderer();
    return h;
}

FileTransfer *EngineBackend::fileTransfer()
{
    return m_remote && m_files && isConnected() ? m_files.get() : nullptr;
}

void EngineBackend::setConsoleMirror(bool on, const QString &level)
{
    // S6 (SC§8): subscribed now and again after every handshake while on.
    const bool was = m_consoleMirror;
    m_consoleMirror = on;
    m_consoleLevel = level.isEmpty() ? QStringLiteral("info") : level;
    if (!handshakeDone() || !capabilities().tokens.contains(QStringLiteral("console-mirror")))
        return;
    if (on)
        post(QStringLiteral("MAIN*OBC_CONSOLE SUBSCRIBE %1 all").arg(m_consoleLevel));
    else if (was)
        post(QStringLiteral("MAIN*OBC_CONSOLE UNSUBSCRIBE"));
}

void EngineBackend::consoleCommand(const QString &command, std::function<void(const QString &, bool)> done)
{
    // The mirror dock's input line: the command through this 6999 connection (the editor's
    // guard applies, as for every command the editor sends).
    send(command, this, [done](const EngineReply &r) {
        if (done)
            done(r.ok() ? r.payload : (r.errorReason.isEmpty() ? r.payload : r.errorReason), !r.ok());
    });
}

void EngineBackend::connectTo(const QString &host, quint16 port)
{
    // S6: another renderer. A renderer this editor owns is ended first (as on quit, SL§5.1).
    if (m_shutdown)
        return;
    m_backoff->stop();
    const bool owned = ownsRenderer();
    if (isConnected()) {
        if (owned)
            postUnguarded(QStringLiteral("MAIN EXIT"));
        disconnectFromEngine();
    }
    m_binary.disconnectFromEngine();
    if (ownLauncher()) {
        // Its exit must not look like a crash of the renderer we use now (SL§6).
        ProcessLauncher *l = ownLauncher().release();
        l->disconnect(this);
        QTimer::singleShot(0, l, [l] {
            l->finish(10000);
            l->deleteLater();
        });
    }
    setOwnEndpoint(host, port, quint16(port - 1));
    m_backoffS = 1;
    setState(RendererState::Connecting, QStringLiteral("Connecting to %1:%2…").arg(host).arg(port));
    connectNow();
}

viewclient::SurfaceView *EngineBackend::surfaceView() const
{
    return m_surfaceView.data();
}

QImage EngineBackend::grabSceneFrame(bool withOverlays)
{
    if (m_surfaceView)
        return m_surfaceView->grabFrame(withOverlays);
    return EngineLink::grabSceneFrame(withOverlays);
}

QImage EngineBackend::snapshotFrame(QSize size)
{
    if (!m_surfaceView || size.isEmpty())
        return {};
    return m_surfaceView->grabFrame(false, 20000, size);
}

void EngineBackend::setupSurface()
{
    // SV§2.2 step 1: the view channel (bound to this 6999 connection by its session
    // token, SG§3.2) and a surface for the Scene Editor dock.
    if (!m_viewHolder || m_surfaceView)
        return;
    const QString path = capabilities().tokenValue(QStringLiteral("view-socket"));
    const quint16 viewPort = quint16(capabilities().tokenValue(QStringLiteral("view-port")).toUInt());
    send(QStringLiteral("MAIN*OBC_SESSION GET"), this, [this, path, viewPort](const EngineReply &r) {
        if (!r.ok() || !m_viewHolder || m_surfaceView || !m_surfaceMode)
            return;
        const QString token = r.trimmed().section(u' ', 0, 0);
        auto client = std::make_unique<viewclient::ViewChannelClient>();
        QString error;
        const QString forced = qEnvironmentVariable("OBC_VIEW_TRANSPORT");
        // S6 (SV§3.3 rule 4, SV§9): a remote renderer's view comes as the encoded stream over
        // its TCP view port; locally the socket, falling back to TCP when it is not reachable.
        bool ok = false;
        if (m_remote) {
            if (!viewPort)
                error = QStringLiteral("the remote renderer offers no view port (view.port)");
            else
                ok = client->openTcp(epHost(), viewPort, token, &error);
        } else {
            ok = client->open(path, token, &error, forced);
            if (!ok && viewPort) {
                qCInfo(lcViz).noquote() << "view socket" << path << "not reachable (" << error << "): the encoded stream over TCP";
                ok = client->openTcp(epHost(), viewPort, token, &error);
            }
        }
        if (!ok) {
            qCWarning(lcViz).noquote() << "view channel:" << error;
            emit viewStatusChanged(QStringLiteral("No view: the renderer's view channel is not reachable (%1)").arg(error));
            return;
        }
        m_viewClient = std::move(client);
        connect(m_viewClient.get(), &viewclient::ViewChannelClient::disconnected, this, [](const QString &why) {
            qCInfo(lcViz).noquote() << "view channel closed:" << why;
        });
        auto *view = new viewclient::SurfaceView(m_viewClient.get(), m_viewHolder);
        m_viewHolder->layout()->addWidget(view);
        if (m_hostContainer)
            m_hostContainer->hide();
        m_surfaceView = view;
        connect(view, &viewclient::SurfaceView::tokenReady, this, [this] { openSurfaceWindow(); });
        connect(view, &viewclient::SurfaceView::transportChanged, this, &EngineBackend::viewDescriptionChanged);
        connect(view, &viewclient::SurfaceView::surfaceResized, this, [this](QSize px) {
            // SG§5.2: the same size on 6999 for DROP / UNPROJECT (once per editor frame, SV§2.5).
            if (m_windowOpen && !m_editor.isEmpty())
                post(QStringLiteral("%1 WINDOW_RESIZE %2 %3").arg(m_editor).arg(px.width()).arg(px.height()));
        });
        connect(view, &viewclient::SurfaceView::statusChanged, this, &CommandBackend::viewStatusChanged);
        view->show();
        emit viewStatusChanged(QString());
    });
}

void EngineBackend::openSurfaceWindow()
{
    // SV§2.2 step 2: the sequence sent to Viz.exe, with the token as the handle.
    if (!m_surfaceView || m_editor.isEmpty() || m_windowOpen)
        return;
    const QString token = m_surfaceView->token();
    if (token.isEmpty())
        return;
    const QSize px = m_surfaceView->devicePixels();
    post(QStringLiteral("%1 WINDOW_OPEN_ON_PARENT %2 %3 %4 MAIN").arg(m_editor, token).arg(px.width()).arg(px.height()));
    post(QStringLiteral("%1 WINDOW_REPARENT %2").arg(m_editor, token));
    post(QStringLiteral("%1 WINDOW_RESIZE %2 %3").arg(m_editor).arg(px.width()).arg(px.height()));
    m_windowOpen = true;
    // NV§4.5 step 1: the view's key table, for the SHORTCUT broadcasts.
    send(QStringLiteral("%1*GUI_SHORTCUT_ACTIONS GET").arg(m_editor), this, [this](const EngineReply &r) {
        if (r.ok())
            m_shortcuts = parseShortcutActions(r.payload);
    });
}

void EngineBackend::dropSurface()
{
    delete m_monitor.data(); // its channel goes with the main view's (a restart makes a new one)
    m_monitor = nullptr;
    m_monitorOpen = false;
    delete m_surfaceView.data();
    m_surfaceView = nullptr;
    m_viewClient.reset();
    m_shortcuts.clear();
}

QHash<QString, int> EngineBackend::parseShortcutActions(const QString &payload)
{
    // {{<n>} {{{<mods>} {<key>}} …} {<description>}} …
    auto groups = [](const QString &text) {
        QStringList out;
        int depth = 0, start = -1;
        for (int i = 0; i < text.size(); ++i) {
            if (text[i] == u'{') {
                if (depth++ == 0)
                    start = i + 1;
            } else if (text[i] == u'}') {
                if (--depth == 0 && start >= 0)
                    out << text.mid(start, i - start);
                if (depth < 0)
                    depth = 0;
            }
        }
        return out;
    };
    QHash<QString, int> map;
    for (const QString &entry : groups(payload)) {
        const QStringList parts = groups(entry);
        if (parts.size() < 2)
            continue;
        bool ok = false;
        const int n = parts[0].trimmed().toInt(&ok);
        if (!ok)
            continue;
        for (const QString &binding : groups(parts[1])) {
            const QStringList mk = groups(binding);
            if (mk.size() == 2)
                map.insert(mk[0].trimmed() + u'|' + mk[1].trimmed(), n);
        }
    }
    return map;
}

void EngineBackend::onEngineCommand(const QString &payload)
{
    // SV§5.2 / NV§4.5 step 3: `EDITOR*n SHORTCUT {<mods>} {<key>} {PRESS|REPEAT|RELEASE}` of our
    // editor → `-1 EDITOR*n*GUI_SHORTCUT_ACTIONS EXEC <action> <phase>` (the same code serves Viz.exe).
    if (m_editor.isEmpty() || !payload.startsWith(m_editor + QStringLiteral(" SHORTCUT ")))
        return;
    static const QRegularExpression re(QStringLiteral("^\\S+ SHORTCUT \\{([^}]*)\\} \\{([^}]*)\\} \\{(PRESS|REPEAT|RELEASE)\\}"));
    const auto m = re.match(payload);
    if (!m.hasMatch())
        return;
    const int action = m_shortcuts.value(m.captured(1).trimmed() + u'|' + m.captured(2).trimmed(), 0);
    if (action > 0)
        post(QStringLiteral("%1*GUI_SHORTCUT_ACTIONS EXEC %2 %3").arg(m_editor).arg(action).arg(m.captured(3)));
}

void EngineBackend::destroySceneView(const SceneViewHandle &view)
{
    Q_UNUSED(view);
    m_viewRequested = false;
}

void EngineBackend::ensureViewVisible()
{
    if (m_host && m_hostStarted)
        m_host->ensureViewMapped();
}

QString EngineBackend::viewDescription() const
{
    if (m_surfaceView)
        return QStringLiteral("renderer surface (%1)").arg(m_surfaceView->transportName().isEmpty() ? QStringLiteral("connecting") : m_surfaceView->transportName());
    if (!m_hostStarted)
        return handshakeDone() ? QStringLiteral("no view surface yet (S3)") : QStringLiteral("connecting…");
    return m_host ? m_host->description() : QStringLiteral("no render host");
}

void EngineBackend::beginBulkUpdate()
{
    // The original's guard around a load (NB§2.4); an OBC renderer accepts them as no-ops.
    post(QStringLiteral("GLOBAL*IGNORE_GUI_REBUILD SET 1"));
    post(QStringLiteral("SCENE_EDITOR*UPDATE SET 0"));
    post(QStringLiteral("RENDERER*UPDATE SET 0"));
}

void EngineBackend::endBulkUpdate()
{
    post(QStringLiteral("GLOBAL*IGNORE_GUI_REBUILD SET 0"));
    post(QStringLiteral("SCENE_EDITOR*UPDATE SET 1"));
    post(QStringLiteral("RENDERER*UPDATE SET 1"));
}

QList<QPair<int, QString>> EngineBackend::parseEditorInfo(const QString &payload)
{
    QList<QPair<int, QString>> out;
    static const QRegularExpression re(QStringLiteral("nr:\\s*(\\d+)\\s+type=<([^>]*)>"));
    auto it = re.globalMatch(payload);
    while (it.hasNext()) {
        const auto m = it.next();
        out.append({m.captured(1).toInt(), m.captured(2)});
    }
    return out;
}

void EngineBackend::ensureRenderer()
{
    // SG§5.1: an engine with a built-in renderer editor needs no host window
    // for it; the scene editor is created right away.
    if (capabilities().rendererEditor) {
        m_renderer = QStringLiteral("EDITOR*1");
        m_rendererOurs = false;
        createEditor();
        return;
    }
    // A fresh engine refuses EDITOR CREATE SCENE until a RENDERER editor is
    // instantiated (it queues the call). The original GUI creates the RENDERER
    // first and opens it ONAIR on a small window; we do the same on a hidden
    // obchost window, unless a renderer with a window exists already.
    send(QStringLiteral("EDITOR INFO"), this, [this](const EngineReply &r) {
        const auto editors = r.ok() ? parseEditorInfo(r.payload) : QList<QPair<int, QString>>{};
        if (editors.isEmpty()) {
            qCInfo(lcViz) << "EDITOR INFO lists no editors";
            return ensureRendererCreate();
        }
        auto remaining = std::make_shared<int>(int(editors.size()));
        auto rendererWithWindow = std::make_shared<QString>();
        auto foreignWindows = std::make_shared<int>(0);
        for (const auto &e : editors) {
            const QString loc = QStringLiteral("EDITOR*%1").arg(e.first);
            const QString type = e.second;
            send(loc + QStringLiteral(" GET_WINDOW_INFO"), this,
                 [this, loc, type, remaining, rendererWithWindow, foreignWindows](const EngineReply &w) {
                     const bool hasWindow = w.ok() && !w.trimmed().isEmpty();
                     if (hasWindow && type.contains(QLatin1String("RENDER")))
                         *rendererWithWindow = loc;
                     else if (hasWindow && loc != m_editor)
                         ++*foreignWindows;
                     if (--*remaining > 0)
                         return;
                     m_foreignGui = *foreignWindows > 0;
                     if (m_foreignGui)
                         qCInfo(lcViz) << "another client has" << *foreignWindows
                                       << "editor window(s): undo instances are left alone";
                     if (!rendererWithWindow->isEmpty()) {
                         m_renderer = *rendererWithWindow;
                         m_rendererOurs = false;
                         qCInfo(lcViz) << "renderer" << m_renderer << "already has a window";
                         createEditor();
                     } else {
                         ensureRendererCreate();
                     }
                 });
        }
    });
}

void EngineBackend::ensureRendererCreate()
{
    if (!m_host || !m_hostStarted) {
        emit statusMessage(QStringLiteral("No render host: cannot create the engine's RENDERER editor"));
        createEditor();
        return;
    }
    emit statusMessage(QStringLiteral("Creating the engine's renderer…"));
    m_host->createHiddenWindow(QStringLiteral("R"), QSize(100, 30), this, [this](const QString &hwnd) {
        if (hwnd.isEmpty()) {
            emit statusMessage(QStringLiteral("Cannot create the hidden window for the engine's RENDERER editor"));
            createEditor();
            return;
        }
        send(QStringLiteral("EDITOR CREATE RENDERER RENDERER"), this, [this, hwnd](const EngineReply &r) {
            static const QRegularExpression re(QStringLiteral("^EDITOR\\*\\d+$"));
            const QString editor = reply::toText(r).value_or(QString());
            if (!re.match(editor).hasMatch()) {
                emit statusMessage(QStringLiteral("EDITOR CREATE RENDERER failed: %1")
                                       .arg(r.errorReason.isEmpty() ? r.payload : r.errorReason));
                createEditor();
                return;
            }
            send(editor + QStringLiteral(" GET_WINDOW_INFO"), this, [this, editor, hwnd](const EngineReply &w) {
                if (w.ok() && !w.trimmed().isEmpty()) {
                    // Someone else's renderer: never take it over.
                    m_renderer = editor;
                    m_rendererOurs = false;
                    createEditor();
                    return;
                }
                openRenderer(editor, hwnd);
            });
        });
    });
}

void EngineBackend::openRenderer(const QString &editor, const QString &hwnd)
{
    // Spec: the original opens EDITOR*1 on a 100x30 window with ONAIR.
    post(QStringLiteral("%1 WINDOW_OPEN_ON_PARENT %2 100 30 ONAIR").arg(editor, hwnd));
    post(QStringLiteral("%1 WINDOW_REPARENT %2").arg(editor, hwnd));
    m_renderer = editor;
    m_rendererOurs = true;
    qCInfo(lcViz) << "created renderer" << editor << "on hidden window" << hwnd;
    waitForRenderer(editor, 0);
}

void EngineBackend::waitForRenderer(const QString &editor, int attempt)
{
    // Create the scene editor only once the renderer reports a window, so the
    // engine never queues our EDITOR CREATE SCENE.
    send(editor + QStringLiteral(" GET_WINDOW_INFO"), this, [this, editor, attempt](const EngineReply &w) {
        if (w.ok() && !w.trimmed().isEmpty()) {
            createEditor();
            return;
        }
        if (attempt >= 20) {
            emit statusMessage(QStringLiteral("The engine's renderer %1 did not come up: %2").arg(editor, w.errorReason));
            createEditor();
            return;
        }
        QTimer::singleShot(250, this, [this, editor, attempt] { waitForRenderer(editor, attempt + 1); });
    });
}

void EngineBackend::createEditor(int attempt)
{
    if (attempt > 0 && qEnvironmentVariableIntValue("OBC_EDITOR_REUSE_ONLY")) {
        // Test runs against a shared engine: never create a second scene editor.
        emit sceneViewFailed(QStringLiteral("The scene editor %1 is in use (OBC_EDITOR_REUSE_ONLY): not creating another").arg(m_editorName));
        return;
    }
    const QString name = attempt == 0
                             ? m_editorName
                             : QStringLiteral("%1_%2_%3").arg(m_editorName).arg(QCoreApplication::applicationPid()).arg(attempt);
    send(QStringLiteral("EDITOR CREATE SCENE %1").arg(name), this, [this, attempt, name](const EngineReply &r) {
        static const QRegularExpression editorRe(QStringLiteral("^EDITOR\\*\\d+$"));
        if (!r.ok() || !editorRe.match(r.trimmed()).hasMatch()) {
            const QString why = r.errorReason.isEmpty() ? r.payload : r.errorReason;
            if (why.contains(QLatin1String("RENDERER must be instantiated")))
                emit sceneViewFailed(QStringLiteral("The engine has no RENDERER editor yet and queued our scene editor.\n%1").arg(why));
            else
                emit sceneViewFailed(QStringLiteral("Cannot create scene editor: %1").arg(why));
            return;
        }
        const QString editor = r.trimmed(); // "EDITOR*N"
        // EDITOR CREATE may hand back an existing editor (see QUESTIONS.md).
        // An editor that already has a window belongs to another client
        // (e.g. the original GUI): never take it over.
        send(QStringLiteral("%1 GET_WINDOW_INFO").arg(editor), this, [this, attempt, editor, name](const EngineReply &w) {
            if (w.ok() && !w.trimmed().isEmpty()) {
                qCWarning(lcViz) << "EDITOR CREATE" << name << "returned" << editor
                                 << "which already has a window:" << w.trimmed() << "- trying another id";
                if (attempt < 4)
                    createEditor(attempt + 1);
                else
                    emit sceneViewFailed(QStringLiteral("Could not obtain a free scene editor from the engine"));
                return;
            }
            m_editor = editor;
            qCInfo(lcViz) << "scene editor" << m_editor << "(id" << name << ")";
            if (m_surfaceMode) {
                emit sceneViewReady(m_editor);
                openSurfaceWindow(); // now, or when the surface has its token
                return;
            }
            if (m_host && m_hostStarted && m_host->isReady())
                openEditorWindow();
            else if (!m_host || !m_hostStarted)
                emit sceneViewReady(m_editor); // no window to open: the editor works without a view (S1 / tests)
        });
    });
}

void EngineBackend::openEditorWindow()
{
    if (m_editor.isEmpty() || !m_host || !m_hostStarted || !m_host->isReady() || m_windowOpen)
        return;
    const QString hwnd = m_host->nativeHandleForEngine();
    const QSize px = m_host->viewPixelSize();
    // The original GUI opens its main scene editor with the MAIN flag.
    const QString flag = qEnvironmentVariable("OBC_EDITOR_WINDOW_FLAG", QStringLiteral("MAIN"));
    post(QStringLiteral("%1 WINDOW_OPEN_ON_PARENT %2 %3 %4 %5").arg(m_editor, hwnd).arg(px.width()).arg(px.height()).arg(flag));
    post(QStringLiteral("%1 WINDOW_REPARENT %2").arg(m_editor, hwnd));
    post(QStringLiteral("%1 WINDOW_RESIZE %2 %3").arg(m_editor).arg(px.width()).arg(px.height()));
    m_windowOpen = true;
    m_host->attachEditor(this, m_editor);
    emit sceneViewReady(m_editor);
}

bool EngineBackend::shutdown(ShutdownMode mode)
{
    if (m_shutdown)
        return true;
    m_shutdown = true;
    setAutoReconnect(false);
    bool released = !m_windowOpen;
    if (m_backoff)
        m_backoff->stop();
    if (!m_private)
        QFile::remove(sessionFile(sel().instance)); // SL§5.4: a clean quit leaves no token
    if (isConnected()) {
        // The editor closed its scenes already (layer NULL, close, unlock, pop,
        // barrier). Only now the window teardown (engine-command-link.md step 4):
        // WINDOW_CLOSE without an id, GET_WINDOW_INFO with one; never
        // EDITOR*N CLOSE, never the RENDERER or its persistent host window.
        // Disconnect: the editor's close sequence timed out; keep the windows.
        if (mode == ShutdownMode::Quit && m_windowOpen && !m_editor.isEmpty()) {
            SceneCloseSequence::Plan plan;
            plan.barrier = false;
            plan.closeWindowOf = m_editor;
            SceneCloseSequence::Waiting waiting = SceneCloseSequence::defaultWaiting();
            waiting.giveUpMs = 30000;
            waiting.onSlow = [](const QString &cmd, int waitedMs) {
                qCWarning(lcViz).noquote() << "window teardown: the engine has not answered" << cmd << "for"
                                           << waitedMs / 1000 << "s; still waiting";
            };
            const SceneCloseSequence::Result r = SceneCloseSequence::runBlocking(this, plan, waiting);
            released = r == SceneCloseSequence::Result::Done;
            if (!released)
                qCWarning(lcViz) << "window teardown did not complete (engine did not answer): keeping our windows alive";
        }
        // SL§5.1 step 3 / SM§2.3: the renderer we spawned is ours to end, when it
        // says so (exit=owner|any); every other engine is only left.
        const QString exitRule = capabilities().tokenValue(QStringLiteral("exit"));
        if (m_keepRenderer) {
            // SL§5.2 "Quit and keep on air": ownership released, no MAIN EXIT; the renderer
            // becomes standalone and keeps every output running.
            qCInfo(lcViz) << "quit: keeping the renderer on air (ownership released, no MAIN EXIT)";
            post(QStringLiteral("MAIN*GUI*PID SET 0"));
        } else if (ownsRenderer() && (exitRule == QLatin1String("owner") || exitRule == QLatin1String("any"))) {
            qCInfo(lcViz) << "quit: MAIN EXIT to the renderer we own";
            postUnguarded(QStringLiteral("MAIN EXIT"));
        } else {
            qCInfo(lcViz) << "quit: the renderer is not ours; only disconnecting";
        }
        flush(2000);
        dropSurface(); // SV§2.2 step 3: SURFACE_DESTROY after the window teardown
        disconnectFromEngine();
    }
    if (ownLauncher() && m_keepRenderer) {
        ownLauncher()->detach(); // SL§3.3: left running on purpose, re-parented to init
        ownLauncher().reset();
    }
    if (ownLauncher()) {
        // SL§5.1 step 3: up to 10 s for the exit, then SIGTERM, then SIGKILL (the launcher logs the step).
        ownLauncher()->finish(10000);
        ownLauncher().reset();
    }
    if (m_host)
        m_host->shutdown(!released);
    return released;
}

} // namespace obc
