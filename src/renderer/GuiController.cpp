#include "GuiController.h"
#include "PostController.h"

#include "console/Console.h"
#include "codec/AssetPackage.h"
#include "native/Commands.h"
#include "native/Format.h"
#include "native/Model.h"
#include "native/Persistence.h"
#include "native/Runtime.h"
#include "native/Stage.h"
#include "native/Thumbnails.h"
#include "native/ViewFeed.h"
#include "viewservice/ViewController.h"
#include "viewservice/ViewService.h"
#include "pluginhost/PluginHost.h"
#include "render/MaterialPreview.h"
#include "render/Plugin.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLoggingCategory>
#include <QPainter>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QTimer>

#include <algorithm>
#include <limits>

namespace obc::renderer {

Q_LOGGING_CATEGORY(lcGui, "obc.gui")

using server::Answer;
namespace con = obc::console;

namespace {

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

using Outcome = server::CommandExecutor::Outcome;

Outcome okNow(const QString &payload = {})
{
    return Outcome{okAnswer(payload), {}};
}

Outcome errorNow(const QString &echo, const QString &reason)
{
    return Outcome{errorAnswer(echo, reason), {}};
}

// `SCENE*#123` → 123 (0 when the payload is no scene handle).
native::Handle handleOf(const QString &payload)
{
    const QString t = payload.trimmed();
    if (!t.startsWith(QLatin1String("SCENE*#")))
        return 0;
    return t.mid(7).toLongLong();
}

QString quoted(QString s)
{
    s.replace(u'\\', QStringLiteral("\\\\")).replace(u'"', QStringLiteral("\\\""));
    return u'"' + s + u'"';
}

} // namespace

// A command split as the engine reads it: `<location> <verb> [args]`.
struct GuiController::Cmd {
    QString text;
    QString location;
    QStringList steps;
    QString verb;
    QString rest;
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
};

struct GuiController::Client {
    native::ClientContext context;
    server::ClientInfo info;
    QString token;
    int sendAnswer = 126;
    int pushFlags = 0;
    bool owner = false;
    bool console = false;         // the console's input line (SC§5.1)
    qint64 pid = 0;               // MAIN*GUI*PID SET
    quint64 commands = 0;
    bool performanceGui = false;  // MAIN*DEBUG_CONTROL*RENDERINFO*PERFORMANCE_GUI_ACTIVE
    QList<native::Handle> scenes; // scenes this client created or loaded, still open (SL§5.4)
    qint64 detachedMs = 0;        // SL§5.3: when the connection ended (0: connected)
    // Pushed state (SG§4): what this client was told last.
    struct Pushed {
        bool dirty = false;
        QHash<qint64, QPair<bool, double>> directors; // running, time
    };
    QHash<qint64, Pushed> pushed;
    // PRINTLN rate limit: 200 lines/s per client with a skip line.
    qint64 printWindowMs = 0;
    int printed = 0;
    int skipped = 0;
};

// The 6998 side (SG§8, L§ "Thumbnails", R2j): plugin class icons from the
// bundles' SVGs rendered at w x h; object thumbnails, hub-asset icons and the
// fallback icon from native::ThumbnailService (material previews rendered off
// the control thread and answered later).
class GuiController::Icons : public server::BinaryExecutor
{
public:
    explicit Icons(native::Interpreter &in, GuiController *owner)
        : m_owner(owner), m_thumbs(std::make_unique<native::ThumbnailService>(in, [](const QString &key, int w, int h) { return classIcon(key, w, h); }))
    {
        // V4 material-definition previews on the GPU (PMT§5.1): a QRhi of their
        // own on a worker thread, never the program output's; the CPU fallback
        // without a backend (or with OBC_THUMBNAIL_GPU=0).
        render::MaterialPreviewRenderer::setEnabled(true);
    }
    void clientConnected(const server::ClientInfo &info) override
    {
        m_clients.insert(info.id, info);
        con::info(con::Kind::Connection, QStringLiteral("Client #%1 (gui 6998) connected from %2:%3").arg(info.id).arg(info.peer.toString()).arg(info.peerPort),
                  con::Channel::Binary, quint32(info.id));
    }
    void clientDisconnected(quint64 client) override
    {
        m_clients.remove(client);
        con::info(con::Kind::Connection, QStringLiteral("Client #%1 (gui 6998) closed its connection").arg(client), con::Channel::Binary, quint32(client));
    }
    std::function<void(IconDone)> iconPngLater(quint64, const QString &key, int w, int h) override
    {
        ++m_requests;
        native::ThumbnailService::Answer a = m_thumbs->request(key, w, h);
        if (a.later)
            return a.later;
        m_now = a.png;
        m_hasNow = true;
        return {};
    }
    QByteArray iconPng(quint64 client, const QString &key, int w, int h) override
    {
        if (m_hasNow) {
            m_hasNow = false;
            return std::exchange(m_now, {});
        }
        // Not reached through the server (iconPngLater runs first); kept for direct calls.
        native::ThumbnailService::Answer a = m_thumbs->request(key, w, h);
        Q_UNUSED(client);
        return a.png;
    }
    QByteArray request(quint64 client, const QString &command, bool *handled) override
    {
        // PR§4.4: the latest post frame (`OBC_POST_PREVIEW <maxW> <maxH> <since>`).
        if (command.trimmed().startsWith(QLatin1String("OBC_POST_PREVIEW"))) {
            *handled = true;
            const QStringList a = command.trimmed().split(u' ', Qt::SkipEmptyParts);
            return m_owner->m_post->preview(a.value(1).toInt(), a.value(2).toInt(), a.value(3, QStringLiteral("-2")).toLongLong());
        }
        // S6 (SP-Q8): the file transfer of remote editors.
        if (!command.trimmed().startsWith(QLatin1String("OBC_FILE "))) {
            *handled = false;
            return {};
        }
        *handled = true;
        ++m_requests;
        return m_owner->fileRequest(client, command);
    }
    QHash<quint64, server::ClientInfo> m_clients;
    quint64 m_requests = 0;

private:
    GuiController *m_owner;
    std::unique_ptr<native::ThumbnailService> m_thumbs;
    QByteArray m_now;
    bool m_hasNow = false;

    static QImage classIcon(const QString &key, int w, int h)
    {
        // The text geometries are built in: no module, so no bundle icon (same drawing as icons/text.svg).
        static const QByteArray textIcon = QByteArrayLiteral(
            R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#c9cdd2" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M3 5V3h10v2"/><path d="M8 3v10"/><path d="M6 13h4"/></svg>)");
        // The V3 material and the material definitions are built in as well: drawings in native.qrc.
        QString material;
        if (key == QLatin1String("MATERIAL"))
            material = QStringLiteral(":/obcnative/icons/Material.svg");
        else if (key.startsWith(QLatin1String("MATERIAL_DEFINITION*RenderSystemMaterial")))
            material = QStringLiteral(":/obcnative/icons/") + key.section(u'*', 1) + QStringLiteral(".svg");
        else if (key.startsWith(QLatin1String("BUILT_IN*IMAGE*LIVE")))
            material = QStringLiteral(":/obcnative/icons/LiveChannel.svg"); // live-inputs.md LI§2.2: OBC's own drawing
        else if (key == QLatin1String("BUILT_IN*GEOM*RECT") || key == QLatin1String("BUILT_IN*GEOM*QUAD"))
            material = key == QLatin1String("BUILT_IN*GEOM*RECT") ? QStringLiteral(":/obcnative/icons/Rect.svg")
                                                                   : QStringLiteral(":/obcnative/icons/Quad.svg"); // built-ins: OBC's own drawings, unlike Rectangle
        else if (key.startsWith(QLatin1String("BUILT_IN*IMAGE*CLIP")))
            material = QStringLiteral(":/obcnative/icons/ClipChannel.svg"); // clip-channels.md CL§1.1: OBC's own drawing
        const bool text = key == QLatin1String("BUILT_IN*GEOM*TEXT") || key == QLatin1String("BUILT_IN*GEOM*CLASSIC_TEXT");
        const QString path = text ? QString() : !material.isEmpty() ? material : iconPathFor(key, true);
        if (!text && path.isEmpty())
            return {};
        QSvgRenderer svg;
        if (text)
            svg.load(textIcon);
        else
            svg.load(path);
        if (!svg.isValid())
            return {};
        QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        svg.render(&p);
        p.end();
        return img;
    }

    static QString iconPathFor(const QString &key, bool quiet = false)
    {
        // The modules need the render library's host interfaces before they load.
        pluginhost::PluginHost &host = render::pluginHost();
        const QString name = key.contains(u'*') ? key.section(u'*', -1) : key;
        const auto classes = host.allClasses();
        for (const pluginhost::ClassRecord *c : classes) {
            if (c->catalogId() == key || c->name == key || c->name == name || c->aliases.contains(key))
                return c->iconPath;
        }
        if (!quiet)
            qCInfo(lcGui).noquote() << "6998: no icon for" << key << "(" << classes.size() << "plugin classes from" << host.searchPath().join(u':') << ")";
        return {};
    }
};

GuiController::GuiController(native::Interpreter &interpreter, program::ProgramController &program, const GuiSettings &settings,
                             QObject *parent)
    : QObject(parent), m_in(interpreter), m_program(program), m_settings(settings), m_icons(std::make_unique<Icons>(interpreter, this))
{
    m_uptime.start();
    if (m_settings.versionReply.isEmpty())
        m_settings.versionReply = QStringLiteral("5.3.0.0 OBC " OBC_APP_VERSION);
    if (m_settings.hostName.isEmpty())
        m_settings.hostName = QStringLiteral("localhost");
    if (m_settings.recoveryDir.isEmpty())
        m_settings.recoveryDir = con::Log::defaultStateDir() + QStringLiteral("/recovery");
    // Every id-0 message of the interpreter reaches every GUI client (SG§2.2 rule 5),
    // at the moment it is emitted: before the reply of the command that caused it.
    connect(&m_in, &native::Interpreter::broadcast, this, [this](const QString &payload) {
        if (m_server)
            m_server->broadcast(payload);
    });
    connect(&m_in, &native::Interpreter::scriptOutput, this, &GuiController::onScriptOutput);
    m_orphanTimer = new QTimer(this);
    m_orphanTimer->setSingleShot(true);
    connect(m_orphanTimer, &QTimer::timeout, this, &GuiController::orphanTimeout);
    m_post = std::make_unique<PostController>(m_in, m_program.channel(), m_program.settings().previewGlSurface, !m_settings.editMode);
    if (!m_settings.configPath.isEmpty())
        m_post->setTemplateDir(QFileInfo(m_settings.configPath).absolutePath() + QStringLiteral("/post-templates")); // PR§3.4
}

GuiController::~GuiController() = default;

int GuiController::lowestEditorOf(quint64 client) const
{
    int best = 0;
    for (const Editor &e : m_editors)
        if (e.client == client && !e.render && (best == 0 || e.number < best))
            best = e.number;
    return best;
}

void GuiController::setViewService(viewservice::ViewService *service)
{
    m_view = service;
    if (m_view)
        for (auto it = m_clients.cbegin(); it != m_clients.cend(); ++it)
            if (it.key() != ConsoleClient) {
                m_view->setClientToken(it.key(), (*it)->token);
                m_view->setClientPeer(it.key(), (*it)->info.peer.toString());
            }
}

void GuiController::setServer(server::CommandServer *server)
{
    m_server = server;
}

server::BinaryExecutor *GuiController::binaryExecutor()
{
    return m_icons.get();
}

QString GuiController::newToken()
{
    QString t;
    for (int i = 0; i < 4; ++i)
        t += QStringLiteral("%1").arg(QRandomGenerator::system()->generate(), 8, 16, QLatin1Char('0'));
    return t;
}

GuiController::Client &GuiController::client(quint64 id)
{
    auto it = m_clients.find(id);
    if (it == m_clients.end()) {
        auto c = std::make_shared<Client>();
        c->context.name = QStringLiteral("gui:client%1").arg(id);
        c->context.profile = native::ClientContext::Profile::Editor;
        c->token = newToken();
        c->info.id = id;
        if (id == ConsoleClient) {
            c->console = true;
            c->owner = true; // SC§5.1: the operator at the renderer's keyboard
            c->context.name = QStringLiteral("console");
        }
        it = m_clients.insert(id, c);
        if (m_view && id != ConsoleClient)
            m_view->setClientToken(id, c->token); // SV§3.3: HELLO binds to this client
    }
    return **it;
}

void GuiController::clientConnected(const server::ClientInfo &info)
{
    Client &c = client(info.id);
    c.info = info;
    c.context.name = QStringLiteral("gui:%1:%2").arg(info.peer.toString()).arg(info.peerPort);
    if (m_view)
        m_view->setClientPeer(info.id, info.peer.toString()); // S6: a TCP view HELLO must come from here
    // SC§3 `connection`: the original's two lines.
    con::info(con::Kind::Connection, QStringLiteral("Incoming connection from %1:%2 to localhost:%3").arg(info.peer.toString()).arg(info.peerPort).arg(info.serverPort),
              con::Channel::Gui, quint32(info.id));
    con::info(con::Kind::Connection, QStringLiteral("Client #%1 (gui 6999) connected from %2:%3").arg(info.id).arg(info.peer.toString()).arg(info.peerPort),
              con::Channel::Gui, quint32(info.id));
    emit stateChanged();
}

void GuiController::clientDisconnected(quint64 id)
{
    auto it = m_clients.find(id);
    if (it == m_clients.end())
        return;
    std::shared_ptr<Client> keep = *it;
    Client &c = *keep;
    m_post->clientGone(id);
    closeEditorsOf(c);
    if (m_view)
        m_view->removeClient(id); // its view connections and surfaces (a program monitor too) go with it
    // S6: its console mirror and staging folder (uploads of a remote editor) go with it.
    m_consoleSubs.erase(std::remove_if(m_consoleSubs.begin(), m_consoleSubs.end(), [id](const ConsoleSub &s) { return s.client == id; }),
                        m_consoleSubs.end());
    dropStaging(c);
    con::info(con::Kind::Connection,
              QStringLiteral("Client #%1 (gui 6999%2) closed its connection (peer closed)").arg(id).arg(c.owner ? QStringLiteral(", owner") : QString()),
              con::Channel::Gui, quint32(id));
    m_clients.erase(it);
    // SL§5.3 step 2: the context stays detached for the orphan timeout (ADOPT moves it).
    c.detachedMs = QDateTime::currentMSecsSinceEpoch();
    if (c.owner || !c.scenes.isEmpty() || !c.context.undoInstances.isEmpty())
        m_detached.append(keep);
    if (c.owner) {
        m_owner = 0;
        m_orphaned = true;
        c.owner = true; // remembered in the detached context
        startOrphanTimer();
    }
    // Detached contexts older than the timeout are forgotten.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (qsizetype i = 0; i < m_detached.size();)
        if (m_detached[i].get() != &c && now - m_detached[i]->detachedMs > qint64(std::max(1, m_settings.orphanTimeoutS)) * 1000)
            m_detached.removeAt(i);
        else
            ++i;
    emit stateChanged();
}

void GuiController::startOrphanTimer()
{
    // SL§5.3 steps 3–5: only an owned renderer (started by an editor) that is
    // off air exits; on air or standalone nothing happens.
    if (!m_settings.ownerPid || !m_settings.editMode || m_program.onAir())
        return;
    if (m_settings.orphanTimeoutS <= 0)
        return; // 0: never (QUESTIONS, S2 notes)
    con::info(con::Kind::System, QStringLiteral("owner left: waiting %1 s for an editor to adopt this renderer (process.orphanTimeout)").arg(m_settings.orphanTimeoutS));
    m_orphanTimer->start(m_settings.orphanTimeoutS * 1000);
}

QStringList GuiController::writeRecoveryFiles()
{
    // SL§5.3 step 4: dirty scenes as local .vdb closures (no hub write, OD3).
    QStringList written;
    native::ClientContext ctx;
    ctx.name = QStringLiteral("recovery");
    native::Commands cmd(m_in, ctx);
    QDir().mkpath(m_settings.recoveryDir);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmmss"));
    for (native::Scene *s : m_in.runtime().scenes()) {
        if (!s->dirty || !s->session || s->isTemplate)
            continue;
        QStringList notSaved;
        const codec::AssetItem item = native::persist::buildItem(cmd, *s, &notSaved);
        QString name = s->name.isEmpty() ? QStringLiteral("scene-%1").arg(s->handle) : s->name;
        name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]")), QStringLiteral("_"));
        const QString path = QStringLiteral("%1/%2-%3.vdb").arg(m_settings.recoveryDir, stamp, name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            con::error(con::Kind::Scene, QStringLiteral("recovery: cannot write %1").arg(path));
            continue;
        }
        f.write(codec::vdbFromItem(item));
        f.close();
        written << path;
        con::info(con::Kind::Scene, QStringLiteral("recovery: #%1 %2 written to %3%4").arg(s->handle).arg(name, path,
                                                                                               notSaved.isEmpty() ? QString() : QStringLiteral(" (not saved: %1)").arg(notSaved.join(QStringLiteral(", ")))));
    }
    return written;
}

void GuiController::orphanTimeout()
{
    if (m_owner || m_exiting || !m_orphaned)
        return; // adopted in time
    m_exiting = true;
    con::info(con::Kind::System, QStringLiteral("orphan timeout: no editor adopted this renderer within %1 s; closing").arg(m_settings.orphanTimeoutS));
    writeRecoveryFiles();
    // Every scene is closed without saving; locks are released (SL§5.3 step 4).
    native::ClientContext ctx;
    ctx.name = QStringLiteral("orphan-timeout");
    QList<native::Scene *> scenes = m_in.runtime().scenes();
    for (native::Scene *s : std::as_const(scenes)) {
        if (!s->session || s->isTemplate)
            continue;
        const native::Handle h = s->handle;
        const QString uuid = s->uuid;
        const QString name = s->name;
        const native::Reply r = m_in.run(QStringLiteral("SCENE CLOSE \"#%1\" DEFAULT").arg(h), ctx);
        con::info(con::Kind::Scene, QStringLiteral("closed #%1 %2 without saving%3").arg(h).arg(name, r.error ? QStringLiteral(" (%1)").arg(r.reason) : QString()));
        if (!uuid.isEmpty()) {
            const native::Reply u = m_in.run(QStringLiteral("DATABASE UNLOCK %1").arg(uuid), ctx);
            if (!u.error)
                con::info(con::Kind::Scene, QStringLiteral("unlocked %1").arg(uuid));
        }
    }
    m_detached.clear();
    if (m_settings.hubLogout) {
        m_settings.hubLogout();
        con::info(con::Kind::Hub, QStringLiteral("logged out"));
    }
    con::info(con::Kind::System, QStringLiteral("orphan timeout: exit 0"));
    if (m_settings.exitRequested)
        QTimer::singleShot(0, this, [f = m_settings.exitRequested] { f(); });
}

void GuiController::closeEditorsOf(Client &c)
{
    // SG§5.1: an editor belongs to the client that created it and goes with it.
    for (qsizetype i = 0; i < m_editors.size();) {
        if (m_editors[i].client == c.info.id) {
            if (m_view)
                m_view->unbindEditor(m_editors[i].number); // the controller before its ViewHost
            m_in.closeView(m_editors[i].number);
            m_editors.removeAt(i);
        } else {
            ++i;
        }
    }
}

QString GuiController::capabilities() const
{
    QStringList t;
    t << QStringLiteral("product=OBC_Renderer") << QStringLiteral("version=" OBC_APP_VERSION) << QStringLiteral("world-space")
      << QStringLiteral("renders-without-view") << QStringLiteral("push-state") << QStringLiteral("per-client-undo")
      << QStringLiteral("director-selection");
    if (m_settings.hasScripting)
        t << QStringLiteral("scripting");
    t << QStringLiteral("icons=rendered") << QStringLiteral("renderer-editor")
      << QStringLiteral("exit=") + m_settings.allowExit << QStringLiteral("console") << QStringLiteral("config=obc") << QStringLiteral("paths=local") << QStringLiteral("merge-geometry") << QStringLiteral("fbx-import-extensions") << QStringLiteral("obj-mtl-textures")
      << QStringLiteral("geom-obj-export") << QStringLiteral("scene-fbx-export") // obc-export.md OX§1
      << QStringLiteral("host=") + m_settings.hostName;
    // Ray-traced reflections (render/v4/rt-reflections.md RTR§1, an OBC extension): the token only
    // where the device can; the engine in use (the setting render.reflections, after a restart).
    if (m_settings.rtReflections)
        t << QStringLiteral("rt-reflections");
    if (m_settings.outputs)
        t << QStringLiteral("saved-by"); // V§5.6: MAIN*OBC_SAVED_BY GET <uuid>
        t << QStringLiteral("save-as-viz"); // V§5.6: CONFIGURATION*OBC_SAVE_AS_VIZ (hub.saveAsViz)
        t << QStringLiteral("video-output"); // OO§5.6: MAIN*OBC_OUTPUTS with stream signal / ENCODERS
    t << QStringLiteral("reflections=") + m_settings.reflections;
    if (m_view)
        t << QStringLiteral("view=surface") << QStringLiteral("view-socket=") + m_view->socketPath();
    if (m_view && m_view->tcpPort())
        t << QStringLiteral("view-port=%1").arg(m_view->tcpPort()); // S6: the encoded stream over TCP (SV§9)
    // S6 additions: the console mirror (SC§8) and the 6998 file transfer (SP-Q8).
    t << QStringLiteral("console-mirror");
    if (m_binary && !m_settings.stagingDir.isEmpty())
        t << QStringLiteral("file-transfer");
    if (m_settings.configSet)
        t << QStringLiteral("output-format"); // config-output-formats.md: the format SETs are applied
    if (m_settings.setOnAir)
        t << QStringLiteral("onair-switch") << QStringLiteral("modeswitch=") + m_settings.allowModeSwitch;
    t << QStringLiteral("post"); // PR§2–§3: RENDERER*POST_MODE and RENDER_TO_DISK
    // GFX channels (gfx-channels.md GFX§8.3): rendered, and the Communication rows' SETs (GFX§8.4).
    t << QStringLiteral("gfx-channels") << QStringLiteral("config=communication");
    // Live channel sources (live-sources.md LS§4, an OBC extension).
    if (m_settings.liveInputs)
        t << QStringLiteral("live-inputs");
    if (m_settings.liveInputs && m_settings.liveDevices)
        t << QStringLiteral("live-devices");
    // Clip channel players (clip-players.md CP§4, an OBC extension).
    if (m_settings.clipChannels)
        t << QStringLiteral("clip-channels");
    // Not yet: merge-geometry, ungroup-subscene (NC T-29, SU-08).
    return t.join(u' ');
}

QStringList GuiController::stateHeader() const
{
    QStringList out;
    out << QStringLiteral("mode: %1").arg(m_program.onAir() ? QStringLiteral("ON AIR") : QStringLiteral("EDIT"));
    out << QStringLiteral("uptime: %1 s").arg(m_uptime.elapsed() / 1000);
    static const char *const layers[] = {"back", "main", "front"};
    for (int i = 0; i < 3; ++i) {
        const native::Handle h = m_program.layerScene(program::LayerId(i));
        out << QStringLiteral("%1 layer: %2").arg(QLatin1String(layers[i]), h ? QStringLiteral("#%1").arg(h) : QStringLiteral("-"));
    }
    QStringList scenes;
    for (native::Scene *s : m_in.runtime().scenes())
        if (s->session && !s->isTemplate)
            scenes << QStringLiteral("#%1 %2%3").arg(s->handle).arg(s->name.isEmpty() ? QStringLiteral("(unsaved)") : s->name, s->dirty ? QStringLiteral("*") : QString());
    out << QStringLiteral("open scenes (%1): %2").arg(scenes.size()).arg(scenes.join(QStringLiteral(", ")));
    out << QStringLiteral("gui clients: %1, owner: %2%3").arg(m_clients.size() - (m_clients.contains(ConsoleClient) ? 1 : 0))
               .arg(m_owner ? QStringLiteral("#%1").arg(m_owner) : QStringLiteral("none"), m_orphaned ? QStringLiteral(" (orphaned)") : QString());
    out << QStringLiteral("detached contexts: %1").arg(m_detached.size());
    return out;
}

// --- dispatch ----------------------------------------------------------------------------------

server::CommandExecutor::Outcome GuiController::execute(quint64 clientId, const QString &command)
{
    std::shared_ptr<Client> keep = m_clients.value(clientId);
    if (!keep) {
        client(clientId);
        keep = m_clients.value(clientId);
    }
    Client &c = *keep;
    ++c.commands;
    const Cmd cmd = Cmd::parse(command);
    if (cmd.location.isEmpty())
        return errorNow(cmd.text, QStringLiteral("invalid command "));
    const QString &root = cmd.steps.first();
    if (root == QLatin1String("MAIN"))
        return mainGroup(c, cmd);
    if (root == QLatin1String("EDITOR"))
        return editorGroup(c, cmd);
    if (root == QLatin1String("SCENE") && cmd.steps.size() == 1)
        return sceneGroup(c, cmd);
    if (cmd.location == QLatin1String("RENDERER*POST_MODE")) // PR§2 (the original GUI also sends SET 0 around its mode switch, OA§1.5)
        return m_post->postModeCommand(c.info.id, cmd.verb, cmd.args, cmd.text);
    if (root == QLatin1String("RENDER_TO_DISK")) // PR§3
        return m_post->command(c.info.id, cmd.steps.mid(1), cmd.verb, cmd.args, cmd.text, lowestEditorOf(c.info.id));
    if (root == QLatin1String("RENDERER") || root == QLatin1String("MAIN_SCENE") || root == QLatin1String("BACK_SCENE")
        || root == QLatin1String("FRONT_SCENE"))
        return forward(c, command); // the program channel's layers (PO§3.3)
    // gfx-channels.md GFX§8.4: the Communication rows, read and set by the program's controller.
    if (root == QLatin1String("CONFIGURATION") && cmd.steps.value(1) == QLatin1String("COMMUNICATION")
        && (cmd.verb == QLatin1String("SET") || cmd.verb == QLatin1String("GET")))
        return forward(c, command);
    if (root == QLatin1String("CONFIGURATION") && cmd.verb == QLatin1String("SET") && m_settings.configSet) {
        const QString key = cmd.steps.mid(1).join(u'*');
        if (key == QLatin1String("VIDEO*OUTPUT") || key == QLatin1String("VIDEO*ASPECT") || key == QLatin1String("FORMAT*ONAIR")
            || key == QLatin1String("OBC_REFLECTIONS") || key == QLatin1String("OBC_SAVE_AS_VIZ"))
            return Outcome{m_settings.configSet(cmd.text, key, cmd.rest.trimmed()), {}};
    }
    if (root == QLatin1String("CONFIGURATION") && cmd.verb == QLatin1String("GET")) {
        const QString key = cmd.steps.mid(1).join(u'*');
        static const QStringList program{QStringLiteral("VIDEO*OUTPUT"), QStringLiteral("VIDEO*OUTPUT_INTERLACED"),
                                         QStringLiteral("VIDEO*ASPECT"), QStringLiteral("VIDEO*USER_DEFINED"),
                                         QStringLiteral("VIDEO*SUPPORTED_FORMATS"), QStringLiteral("REFRESH_RATE"),
                                         QStringLiteral("FORMAT*ONAIR")};
        if (program.contains(key))
            return forward(c, command); // the program format (SG§3.3, config-output-formats.md §1)
        if ((key == QLatin1String("OBC_REFLECTIONS") || key == QLatin1String("OBC_SAVE_AS_VIZ")) && m_settings.configGet)
            return okNow(m_settings.configGet(key)); // OBC's keys: the configured reflection engine, hub.saveAsViz
        if (key == QLatin1String("CFG_FILE_PATH"))
            return okNow(m_settings.configPath); // the renderer's own configuration file (config=obc, OO§6.1)
    }
    if (root == QLatin1String("CONSOLE")) {
        // SC§5.1: the engine commands CONSOLE CLEAR | FLUSH | REDIRECT do what the console's own commands do.
        con::Log &log = con::Log::instance();
        if (cmd.verb == QLatin1String("CLEAR")) {
            log.clear();
            return okNow();
        }
        if (cmd.verb == QLatin1String("FLUSH")) {
            log.flushFiles();
            return okNow();
        }
        if (cmd.verb == QLatin1String("REDIRECT")) {
            const QString target = cmd.args.value(0);
            QString e;
            if (target.isEmpty() || target.compare(QLatin1String("CONSOLE"), Qt::CaseInsensitive) == 0)
                log.setCopyFile(QString());
            else if (!log.setCopyFile(target, &e))
                return errorNow(cmd.text, e);
            return okNow();
        }
        return errorNow(cmd.text, QStringLiteral("invalid command ") + cmd.verb);
    }
    return fromInterpreter(c, command, command);
}

server::CommandExecutor::Outcome GuiController::fromInterpreter(Client &c, const QString &command, const QString &echoIn)
{
    // The echo rule of the native backend (NC§1.3): meta commands echo "COMMAND".
    const QString echo = echoIn.startsWith(u'@') ? QStringLiteral("COMMAND") : echoIn;
    auto toAnswer = [echo](const native::Reply &r) { return r.error ? errorAnswer(echo, r.reason) : okAnswer(r.payload); };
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

server::CommandExecutor::Outcome GuiController::forward(Client &c, const QString &command)
{
    // The ProgramController keeps its own client contexts; GUI clients get an
    // id space of their own there (the 6100 ids start at 1 too).
    return m_program.execute((quint64(1) << 40) + c.info.id, command);
}

server::CommandExecutor::Outcome GuiController::sceneGroup(Client &c, const Cmd &cmd)
{
    // SC§3 `scene` lines and the per-client scene list (SL§5.4) around the
    // interpreter's SCENE commands.
    const QString &v = cmd.verb;
    const bool opens = v == QLatin1String("LOAD") || v == QLatin1String("NEW");
    const bool closes = v == QLatin1String("CLOSE");
    const qint64 started = QDateTime::currentMSecsSinceEpoch();
    const QString what = cmd.args.value(0);
    if (v == QLatin1String("LOAD"))
        con::info(con::Kind::Scene, QStringLiteral(" ==> SCENE*%1").arg(what), con::Channel::Gui, quint32(c.info.id));
    Outcome o = fromInterpreter(c, cmd.text, cmd.text);
    std::weak_ptr<Client> weak = m_clients.value(c.info.id);
    QPointer<GuiController> self = this;
    const quint32 clientId = quint32(c.info.id);
    auto after = [self, weak, clientId, opens, closes, v, what, started](const Answer &a) {
        if (!self || a.error)
            return;
        const qint64 ms = QDateTime::currentMSecsSinceEpoch() - started;
        if (opens) {
            const native::Handle h = handleOf(a.payload);
            if (h) {
                if (auto cl = weak.lock())
                    if (!cl->scenes.contains(h))
                        cl->scenes.append(h);
                con::info(con::Kind::Scene,
                          v == QLatin1String("LOAD") ? QStringLiteral(" ==> SCENE*%1 loaded in %2 ms (#%3)").arg(what).arg(ms).arg(h)
                                                     : QStringLiteral("new scene #%1").arg(h),
                          con::Channel::Gui, clientId);
            }
        } else if (closes) {
            const native::Handle h = QString(what).remove(u'#').toLongLong();
            for (const auto &cp : std::as_const(self->m_clients))
                cp->scenes.removeAll(h);
            for (const auto &cp : std::as_const(self->m_detached))
                cp->scenes.removeAll(h);
            con::info(con::Kind::Scene, QStringLiteral("closed #%1").arg(h), con::Channel::Gui, clientId);
        } else if (v == QLatin1String("SAVE") || v == QLatin1String("SAVE_AS")) {
            con::info(con::Kind::Scene, QStringLiteral("%1 %2 in %3 ms%4").arg(v == QLatin1String("SAVE") ? QStringLiteral("saved") : QStringLiteral("saved as"),
                                                                             what).arg(ms).arg(v == QLatin1String("SAVE_AS") ? u' ' + a.payload.trimmed() : QString()),
                      con::Channel::Gui, clientId);
        } else if (v == QLatin1String("RELOAD")) {
            con::info(con::Kind::Scene, QStringLiteral("reloaded %1 in %2 ms").arg(what).arg(ms), con::Channel::Gui, clientId);
        }
        emit self->stateChanged();
    };
    if (o.async) {
        auto inner = o.async;
        o.async = [inner, after](std::function<void(Answer)> done) {
            inner([after, done](Answer a) {
                after(a);
                done(a);
            });
        };
        return o;
    }
    after(o.answer);
    return o;
}

void GuiController::setOwner(Client *c, qint64 pid)
{
    if (m_owner)
        if (auto o = m_clients.value(m_owner))
            o->owner = false;
    if (!c) {
        m_owner = 0;
        return;
    }
    c->owner = true;
    c->pid = pid;
    m_owner = c->info.id;
    m_orphaned = false;
    m_orphanTimer->stop();
    con::info(con::Kind::Connection, QStringLiteral("Client #%1 (pid %2) is the owner of this renderer").arg(c->info.id).arg(pid), con::Channel::Gui,
              quint32(c->info.id));
    emit stateChanged();
}

server::CommandExecutor::Outcome GuiController::adopt(Client &c, const Cmd &cmd)
{
    // SL§5.4: `MAIN*OBC_SESSION ADOPT <old token>` moves a detached context to
    // this connection (undo instances, push flags, ownership) and answers the
    // scenes it had open: `{<#S> <uuid> "<name>" <dirty>} …`.
    const QString token = cmd.args.value(0);
    qsizetype at = -1;
    for (qsizetype i = 0; i < m_detached.size(); ++i)
        if (m_detached[i]->token == token)
            at = i;
    if (at < 0)
        return errorNow(cmd.text, QStringLiteral("unknown session"));
    const std::shared_ptr<Client> old = m_detached.takeAt(at);
    c.context.undoInstances = old->context.undoInstances;
    // The runtime keys undo instances by client name: they move to the new connection's name.
    {
        auto &instances = m_in.runtime().instances;
        const QString oldPrefix = old->context.name + QChar(0x1f), newPrefix = c.context.name + QChar(0x1f);
        QStringList keys;
        for (auto it = instances.cbegin(); it != instances.cend(); ++it)
            if (it.key().startsWith(oldPrefix))
                keys << it.key();
        for (const QString &k : keys)
            instances.insert(newPrefix + k.mid(oldPrefix.size()), instances.take(k));
    }
    c.pushFlags = old->pushFlags;
    c.pushed.clear();
    QList<native::Handle> scenes;
    for (native::Handle h : std::as_const(old->scenes))
        if (m_in.runtime().scene(h) && !c.scenes.contains(h))
            scenes << h;
    c.scenes += scenes;
    if (old->owner && c.info.peer.isLoopback() && !m_owner)
        setOwner(&c, old->pid);
    con::info(con::Kind::Connection, QStringLiteral("Client #%1 adopted session %2… (%3 scenes%4)").arg(c.info.id).arg(token.left(4)).arg(scenes.size()).arg(c.owner ? QStringLiteral(", owner") : QString()),
              con::Channel::Gui, quint32(c.info.id));
    emit stateChanged();
    return okNow(sceneList(scenes));
}

server::CommandExecutor::Outcome GuiController::switchMode(Client &c, bool on, const QString &echo)
{
    // SL§2.3: the owner (the console has owner rights) or anyone with gui.allowModeSwitch = any.
    if (!c.owner && m_settings.allowModeSwitch != QLatin1String("any"))
        return errorNow(echo, QStringLiteral("on air controlled by this renderer's configuration"));
    if (on == m_program.onAir())
        return okNow(); // already there: nothing changes
    if (on && !m_program.layerScene(program::LayerId::Main)) {
        // SL§7.2 step 4: the original's renderer main layer mirrors the GUI's scene editor
        // (EDITOR*n*MAIN_LAYER). OBC keeps that mirror at the moment it matters: an empty main
        // layer takes the scene of the switching client's first scene editor.
        native::Handle scene = 0;
        QList<Editor> sorted = m_editors;
        std::sort(sorted.begin(), sorted.end(), [](const Editor &a, const Editor &b) { return a.number < b.number; });
        for (const Editor &e : std::as_const(sorted))
            if (e.client == c.info.id && !e.render)
                if (const native::Runtime::View *view = m_in.runtime().view(e.number); view && view->scene) {
                    scene = view->scene;
                    break;
                }
        if (scene) {
            Outcome take = forward(c, QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*#%1").arg(scene));
            if (take.async)
                take.async([](Answer) {});
            con::info(con::Kind::OnAir, QStringLiteral("RENDERER*MAIN_LAYER ← SCENE*#%1 (the scene editor of client #%2)").arg(scene).arg(c.info.id),
                      con::Channel::Gui, quint32(c.info.id));
        }
    }
    m_settings.editMode = !on;
    if (on)
        m_post->postModeCommand(c.info.id, QStringLiteral("SET"), {QStringLiteral("0")}, QString()); // PR§2: post mode ends on air
    m_post->setOnAir(on);
    m_settings.setOnAir(on);
    con::info(con::Kind::OnAir, QStringLiteral("mode %1 (client #%2%3)").arg(on ? QStringLiteral("ON AIR") : QStringLiteral("EDIT")).arg(c.info.id)
                                    .arg(c.console ? QStringLiteral(", console") : QString()),
              con::Channel::Gui, quint32(c.info.id));
    for (const auto &cp : std::as_const(m_clients))
        if (cp->pushFlags & 8)
            sendState(*cp, QStringLiteral("ONAIR %1").arg(on ? 1 : 0));
    emit stateChanged();
    return okNow();
}

QString GuiController::sceneList(const QList<native::Handle> &handles) const
{
    QStringList items;
    for (native::Handle h : handles)
        if (const native::Scene *s = m_in.runtime().scene(h))
            items << QStringLiteral("{#%1 %2 %3 %4}").arg(h).arg(s->uuid.isEmpty() ? QStringLiteral("<>") : s->uuid, quoted(s->name)).arg(s->dirty ? 1 : 0);
    return items.join(u' ');
}

server::CommandExecutor::Outcome GuiController::mainGroup(Client &c, const Cmd &cmd)
{
    const QString &loc = cmd.location;
    const QString &v = cmd.verb;
    const QString &echo = cmd.text;
    const bool get = v == QLatin1String("GET");
    if (loc == QLatin1String("MAIN")) {
        if (v == QLatin1String("VERSION"))
            return okNow(QStringLiteral("Version: ") + m_settings.versionReply);
        if (v == QLatin1String("IS_ON_AIR"))
            return okNow(m_program.onAir() ? QStringLiteral("1") : QStringLiteral("0"));
        if (v == QLatin1String("EXIT")) {
            // SG§7.2: the owner (default), anyone (`any`) or nobody (`never`).
            const bool allowed = m_settings.allowExit == QLatin1String("any") || (m_settings.allowExit == QLatin1String("owner") && c.owner);
            if (!allowed)
                return errorNow(echo, m_settings.allowExit == QLatin1String("never") ? notInObc() : QStringLiteral("not the owner of this renderer"));
            con::info(con::Kind::System, QStringLiteral("MAIN EXIT from client #%1%2: shutting down").arg(c.info.id).arg(c.console ? QStringLiteral(" (console)") : QString()),
                      con::Channel::Gui, quint32(c.info.id));
            m_exiting = true;
            if (m_settings.exitRequested)
                QTimer::singleShot(0, this, [f = m_settings.exitRequested] { f(); });
            return okNow();
        }
        if (v == QLatin1String("SHOW_COMMANDS")) {
            m_showCommands = cmd.args.value(0) != QLatin1String("0");
            con::info(con::Kind::System, QStringLiteral("show commands %1 (client #%2)").arg(m_showCommands ? QStringLiteral("on") : QStringLiteral("off")).arg(c.info.id),
                      con::Channel::Gui, quint32(c.info.id));
            if (m_settings.showCommands)
                m_settings.showCommands(m_showCommands);
            return okNow();
        }
        if (v == QLatin1String("SEND_ANSWER")) {
            // PO§2.5 flags, per client: COMMAND (32) and INFO (8) switch the id-0 messages.
            c.sendAnswer = cmd.args.value(0).toInt();
            if (m_server)
                m_server->setClientBroadcasts(c.info.id, (c.sendAnswer & (32 | 8)) != 0);
            return okNow();
        }
        if (m_settings.setOnAir && (v == QLatin1String("SWITCH_EXTERNAL") || v == QLatin1String("SWITCH_EDIT") || v == QLatin1String("ON_AIR"))) {
            // SL§2.3 / SG§7.1: `MAIN ON_AIR ON|1|OFF|0` (the original GUI's form), `MAIN
            // SWITCH_EXTERNAL [SHOW|HIDDEN] [<backup>]` (backup accepted and ignored, SD8),
            // `MAIN SWITCH_EDIT [SHOW|HIDDEN]`.
            bool on = v == QLatin1String("SWITCH_EXTERNAL");
            if (v == QLatin1String("ON_AIR")) {
                const QString a = cmd.args.value(0).toUpper();
                if (a == QLatin1String("ON") || a == QLatin1String("1"))
                    on = true;
                else if (a == QLatin1String("OFF") || a == QLatin1String("0"))
                    on = false;
                else
                    return errorNow(echo, QStringLiteral("invalid parameter "));
            }
            return switchMode(c, on, echo);
        }
        if (v == QLatin1String("SWITCH_EXTERNAL") || v == QLatin1String("SWITCH_EDIT") || v == QLatin1String("ON_AIR")
            || v == QLatin1String("SWITCH_POST") || v == QLatin1String("RESTART") || v == QLatin1String("START_GUI"))
            return errorNow(echo, notInObc());
        if (v == QLatin1String("CLOG")) {
            // SC§5.1: a snapshot to <path> or the default name.
            const QString path = con::Log::instance().writeSnapshot(cmd.args.value(0));
            if (path.isEmpty())
                return errorNow(echo, QStringLiteral("cannot write the snapshot"));
            con::info(con::Kind::System, QStringLiteral("snapshot written to %1").arg(path), con::Channel::Gui, quint32(c.info.id));
            return okNow();
        }
    }
    if (loc == QLatin1String("MAIN*OBC_CAPABILITIES")) {
        if (get)
            return okNow(capabilities());
        return errorNow(echo, QStringLiteral("invalid command ") + v);
    }
    if (loc == QLatin1String("MAIN*OBC_SESSION")) {
        if (get)
            return okNow(QStringLiteral("%1 %2").arg(c.token).arg(c.info.id));
        if (v == QLatin1String("ADOPT"))
            return adopt(c, cmd);
        return errorNow(echo, QStringLiteral("invalid command ") + v);
    }
    if (loc == QLatin1String("MAIN*OBC_PUSH")) {
        if (v == QLatin1String("SET")) {
            c.pushFlags = cmd.args.value(0).toInt();
            c.pushed.clear(); // the first push after opting in reports everything
            if (c.pushFlags & 8)
                sendState(c, QStringLiteral("ONAIR %1").arg(m_program.onAir() ? 1 : 0));
            return okNow();
        }
        if (get)
            return okNow(QString::number(c.pushFlags));
        return errorNow(echo, QStringLiteral("invalid command ") + v);
    }
    if (loc == QLatin1String("MAIN*OBC_OUTPUTS") || loc.startsWith(QLatin1String("MAIN*OBC_OUTPUTS*"))) {
        if (!m_settings.outputs)
            return errorNow(echo, notInObc());
        return Outcome{m_settings.outputs(echo, cmd.steps.mid(2), v, cmd.args, c.owner), {}};
    }
    if (loc == QLatin1String("MAIN*DEBUG_CONTROL*RENDERINFO*PERFORMANCE_GUI_ACTIVE")) {
        // OA§1.5: the original GUI's Performance Monitor switch. Accepted and remembered;
        // OBC's On Air panel reads MAIN*ONAIR*STATISTICS instead of the 1 Hz broadcast (SL§7.3).
        if (v == QLatin1String("SET")) {
            c.performanceGui = cmd.args.value(0) != QLatin1String("0");
            return okNow();
        }
        if (get)
            return okNow(c.performanceGui ? QStringLiteral("1") : QStringLiteral("0"));
        return errorNow(echo, QStringLiteral("invalid command ") + v);
    }
    if (loc == QLatin1String("MAIN*OBC_CLIENTS")) {
        if (get)
            return okNow(clientsList());
        return errorNow(echo, QStringLiteral("invalid command ") + v);
    }
    if (loc == QLatin1String("MAIN*OBC_CONSOLE"))
        return consoleMirror(c, cmd);
    if (loc == QLatin1String("MAIN*GUI*PID")) {
        if (v == QLatin1String("SET")) {
            // SL§4: the ownership claim. Accepted on loopback when the pid is the
            // --owner-pid, or when the renderer is orphaned; 0 from the owner releases.
            const qint64 pid = cmd.args.value(0).toLongLong();
            const bool loopback = c.info.peer.isLoopback();
            if (pid == 0 && c.owner && !c.console) {
                c.owner = false;
                m_owner = 0;
                con::info(con::Kind::Connection, QStringLiteral("Client #%1 released ownership").arg(c.info.id), con::Channel::Gui, quint32(c.info.id));
                emit stateChanged();
            } else if (pid > 0 && loopback && !c.owner && ((m_settings.ownerPid && pid == m_settings.ownerPid) || (m_orphaned && !m_owner))) {
                setOwner(&c, pid);
            } else if (pid > 0) {
                c.pid = pid; // "tells engine its process id": remembered, nothing else
            }
            return okNow();
        }
        return errorNow(echo, QStringLiteral("invalid command ") + v);
    }
    if (loc == QLatin1String("MAIN*ONAIR") || loc.startsWith(QLatin1String("MAIN*ONAIR*")) || loc.startsWith(QLatin1String("MAIN*SYSTEM_GLOBALS"))
        || loc.startsWith(QLatin1String("MAIN*HARDWARE")) || loc == QLatin1String("MAIN*BATCH"))
        return forward(c, cmd.text);
    return fromInterpreter(c, cmd.text, echo);
}

// --- editors (SG§5) ----------------------------------------------------------------------------

int GuiController::lowestFreeEditor() const
{
    int n = 2;
    for (;;) {
        bool used = false;
        for (const Editor &e : m_editors)
            used = used || e.number == n;
        if (!used)
            return n;
        ++n;
    }
}

QString GuiController::editorInfo() const
{
    // SG§5.1 [V form]: `nr:<n> type=<…>` per editor, later lines prefixed by one space, final \n.
    QStringList lines{QStringLiteral("nr:1 type=<RENDER_EDITOR>")};
    QList<Editor> sorted = m_editors;
    std::sort(sorted.begin(), sorted.end(), [](const Editor &a, const Editor &b) { return a.number < b.number; });
    for (const Editor &e : sorted)
        lines << QStringLiteral("nr:%1 type=<%2>").arg(e.number).arg(e.render ? QStringLiteral("RENDER_EDITOR") : QStringLiteral("SCENE_EDITOR"));
    return lines.join(QStringLiteral("\n ")) + u'\n';
}

server::CommandExecutor::Outcome GuiController::editorGroup(Client &c, const Cmd &cmd)
{
    const QString &echo = cmd.text;
    const QString &v = cmd.verb;
    if (cmd.location == QLatin1String("EDITOR")) {
        if (v == QLatin1String("INFO"))
            return okNow(editorInfo());
        if (v == QLatin1String("CREATE")) {
            const QString kind = cmd.args.value(0);
            if (kind == QLatin1String("DOPESHEET"))
                return errorNow(echo, notInObc());
            if (kind != QLatin1String("SCENE") && kind != QLatin1String("RENDERER"))
                return errorNow(echo, QStringLiteral("invalid parameter "));
            Editor e;
            e.number = lowestFreeEditor();
            e.client = c.info.id;
            e.render = kind == QLatin1String("RENDERER");
            e.id = cmd.args.value(1);
            native::Runtime::View &view = m_in.runtime().ensureView(e.number);
            view.editor = !e.render;
            if (e.render) {
                // A further program view mirrors the main layer (PO§3.3 row EDITOR*1).
                view.scene = m_program.layerScene(program::LayerId::Main);
                view.stateDirty = true;
            }
            m_editors.append(e);
            qCInfo(lcGui).noquote() << QStringLiteral("client #%1 created EDITOR*%2 (%3 \"%4\")").arg(c.info.id).arg(e.number).arg(kind, e.id);
            return okNow(QStringLiteral("EDITOR*%1").arg(e.number));
        }
        return errorNow(echo, QStringLiteral("invalid command ") + v);
    }
    bool numeric = false;
    const int number = cmd.steps.value(1).toInt(&numeric);
    if (!numeric)
        return errorNow(echo, QStringLiteral("invalid location"));
    if (cmd.steps.size() == 2) {
        // Commands on the editor itself: the window commands and CLOSE (SG§5.2).
        if (v == QLatin1String("WINDOW_OPEN_ON_PARENT") || v == QLatin1String("WINDOW_REPARENT") || v == QLatin1String("WINDOW_RESIZE")
            || v == QLatin1String("WINDOW_CLOSE") || v == QLatin1String("GET_WINDOW_INFO") || v == QLatin1String("CLOSE")
            || v == QLatin1String("SNAPSHOT"))
            return editorWindow(c, cmd, number);
    }
    if (cmd.steps.size() == 3 && cmd.steps[2] == QLatin1String("GUI_SHORTCUT_ACTIONS")) {
        // NV§4.5 / SV§5.2: the list, and the actions the editor maps SHORTCUT broadcasts to.
        bool known = number == 1;
        for (const Editor &e : m_editors)
            known = known || e.number == number;
        if (!known)
            return errorNow(echo, QStringLiteral("invalid location"));
        if (v == QLatin1String("GET"))
            return okNow(nativeview::shortcutActionsList(number == 1));
        if (v == QLatin1String("EXEC")) {
            bool okN = false;
            const int action = cmd.args.value(0).toInt(&okN);
            const QString phase = cmd.args.value(1, QStringLiteral("PRESS")).toUpper();
            if (!okN || (phase != QLatin1String("PRESS") && phase != QLatin1String("REPEAT") && phase != QLatin1String("RELEASE")))
                return errorNow(echo, QStringLiteral("invalid parameter "));
            if (m_view)
                m_view->execShortcut(number, action, phase);
            return okNow();
        }
        return errorNow(echo, QStringLiteral("invalid command ") + v);
    }
    if (number == 1) {
        // The renderer editor: an alias of RENDERER for view commands (SG§5.1).
        QStringList steps = cmd.steps.mid(2);
        steps.prepend(QStringLiteral("RENDERER"));
        QString alias = steps.join(u'*');
        if (!v.isEmpty())
            alias += u' ' + v;
        if (!cmd.rest.isEmpty())
            alias += u' ' + cmd.rest;
        Outcome o = forward(c, alias);
        if (!o.async && o.answer.error) // the echo names what the client sent
            o.answer = errorAnswer(echo, o.answer.payload.section(QLatin1String(" > : "), 1));
        return o;
    }
    bool known = false;
    for (const Editor &e : m_editors)
        known = known || e.number == number;
    if (!known)
        return errorNow(echo, QStringLiteral("invalid location"));
    return fromInterpreter(c, cmd.text, echo); // NC§24 / NV§2 view commands
}

server::CommandExecutor::Outcome GuiController::editorWindow(Client &c, const Cmd &cmd, int number)
{
    const QString &echo = cmd.text;
    const QString &v = cmd.verb;
    Editor *editor = nullptr;
    for (Editor &e : m_editors)
        if (e.number == number)
            editor = &e;
    if (number != 1 && !editor)
        return errorNow(echo, QStringLiteral("invalid location"));
    if (v == QLatin1String("CLOSE")) {
        if (number == 1)
            return errorNow(echo, notInObc()); // never EDITOR*1 (SG§5.1)
        if (m_view)
            m_view->unbindEditor(number);
        m_in.closeView(number);
        for (qsizetype i = 0; i < m_editors.size(); ++i)
            if (m_editors[i].number == number)
                m_editors.removeAt(i--);
        return okNow();
    }
    // SG§5.2: the window commands with surfaces of the view channel (SV§2.2).
    if (v == QLatin1String("WINDOW_OPEN_ON_PARENT") || v == QLatin1String("WINDOW_REPARENT")) {
        const QString handle = cmd.args.value(0);
        if (!m_view || !handle.startsWith(QLatin1String("obcsurf:")))
            return errorNow(echo, QStringLiteral("invalid window handle"));
        const QString err = m_view->bindSurface(handle, c.info.id, number, m_in.viewHost(number, number == 1 ? nullptr : &c.context), m_in.viewFeed(number));
        if (!err.isEmpty())
            return errorNow(echo, err);
        if (v == QLatin1String("WINDOW_OPEN_ON_PARENT")) {
            const int w = cmd.args.value(1).toInt(), h = cmd.args.value(2).toInt();
            if (native::Runtime::View *view = m_in.runtime().view(number); view && w > 0 && h > 0)
                view->pixels = QSize(w, h);
        }
        return okNow();
    }
    if (v == QLatin1String("WINDOW_RESIZE")) {
        const int w = cmd.args.value(0).toInt(), h = cmd.args.value(1).toInt();
        if (native::Runtime::View *view = m_in.runtime().view(number); view && w > 0 && h > 0)
            view->pixels = QSize(w, h);
        return okNow();
    }
    if (v == QLatin1String("WINDOW_CLOSE")) {
        if (m_view)
            m_view->unbindEditor(number);
        return okNow();
    }
    if (v == QLatin1String("GET_WINDOW_INFO")) {
        quint32 surface = 0;
        QSize size;
        if (m_view && m_view->editorSurface(number, &surface, &size))
            return okNow(QStringLiteral("%1 %2 %3").arg(surface).arg(size.width()).arg(size.height()));
        return errorNow(echo, QStringLiteral("Window is not initialized"));
    }
    if (v == QLatin1String("SNAPSHOT"))
        return errorNow(echo, notInObc()); // the view frame comes with the view service (S3)
    return errorNow(echo, QStringLiteral("invalid command ") + v);
}

// --- the console client (SC§5.1) ----------------------------------------------------------------

void GuiController::runConsoleCommand(const QString &command, bool silent, std::function<void(const QString &, bool)> done)
{
    Client &c = client(ConsoleClient);
    const qint64 start = QDateTime::currentMSecsSinceEpoch();
    Outcome o = execute(ConsoleClient, command);
    auto finish = [command, silent, done, start](const Answer &a) {
        con::CommandEvent e;
        e.channel = con::Channel::Console;
        e.client = 0;
        e.id = silent ? QStringLiteral("-1") : QStringLiteral("console");
        e.silent = silent;
        e.request = command;
        e.reply = a.payload;
        e.error = a.error;
        e.durationUs = (QDateTime::currentMSecsSinceEpoch() - start) * 1000;
        e.internal = true;
        e.origin = QStringLiteral("console");
        con::traceCommand(e);
        if (a.error)
            con::commandFailed(con::Channel::Console, 0, command, a.payload.section(QLatin1String(" > : "), 1));
        if (done)
            done(a.payload, a.error);
    };
    Q_UNUSED(c);
    if (o.async) {
        o.async(finish);
        return;
    }
    finish(o.answer);
}

// --- clients and pushed state ------------------------------------------------------------------

QString GuiController::clientsList() const
{
    // SG§6: `<client> <channel> <ip>:<port> <since ISO-8601> <commands> <owner>` per line.
    QStringList lines;
    auto row = [&](quint64 id, const char *channel, const server::ClientInfo &i, quint64 commands, bool owner) {
        lines << QStringLiteral("%1 %2 %3:%4 %5 %6 %7")
                     .arg(id)
                     .arg(QLatin1String(channel))
                     .arg(i.peer.toString())
                     .arg(i.peerPort)
                     .arg(QDateTime::fromMSecsSinceEpoch(i.connectedMs).toString(Qt::ISODate))
                     .arg(commands)
                     .arg(owner ? 1 : 0);
    };
    if (m_server)
        for (const server::ClientInfo &i : m_server->clients())
            if (auto c = m_clients.value(i.id))
                row(i.id, "6999", i, c->commands, c->owner);
    for (auto it = m_icons->m_clients.cbegin(); it != m_icons->m_clients.cend(); ++it)
        row(it.key(), "6998", it.value(), 0, false);
    if (server::CommandServer *s = m_program.server())
        for (const server::ClientInfo &i : s->clients())
            row(i.id, "6100", i, 0, false);
    // O5§5.2: the MUX / still-preview connections, by kind (the On Air footer counts them).
    for (server::CommandServer *s : m_program.sessionServers()) {
        const QByteArray kind = s->config().kind.toLatin1();
        for (const server::ClientInfo &i : s->clients())
            row(i.id, kind.constData(), i, 0, false);
    }
    if (auto c = m_clients.value(ConsoleClient))
        lines << QStringLiteral("%1 console local %2 %3 1").arg(ConsoleClient).arg(QDateTime::fromMSecsSinceEpoch(m_uptime.elapsed() > 0 ? QDateTime::currentMSecsSinceEpoch() - m_uptime.elapsed() : 0).toString(Qt::ISODate)).arg(c->commands);
    return lines.isEmpty() ? QString() : lines.join(u'\n') + u'\n';
}

void GuiController::sendState(Client &c, const QString &line)
{
    if (m_server && !c.console)
        m_server->sendTo(c.info.id, QStringLiteral("OBC_STATE ") + line);
}

void GuiController::passDone()
{
    // One journal transaction per pass (as the in-process backend publishes per
    // slice), then the pushed state of SG§4 for the clients that opted in.
    m_program.publish();
    pushState();
}

void GuiController::pushState()
{
    native::Runtime &rt = m_in.runtime();
    bool running = false;
    bool anyOptIn = false;
    for (const auto &cp : std::as_const(m_clients)) {
        Client &c = *cp;
        if (!(c.pushFlags & (1 | 2)))
            continue;
        anyOptIn = true;
        QSet<qint64> alive;
        for (native::Scene *s : rt.scenes()) {
            alive.insert(s->handle);
            const bool fresh = !c.pushed.contains(s->handle);
            Client::Pushed &p = c.pushed[s->handle];
            const QString scene = u'#' + QString::number(s->handle);
            if ((c.pushFlags & 2) && (fresh || p.dirty != s->dirty)) {
                p.dirty = s->dirty;
                sendState(c, QStringLiteral("DIRTY %1 %2").arg(scene).arg(s->dirty ? 1 : 0));
            }
            if (!(c.pushFlags & 1))
                continue;
            for (const native::DirectorId &d : std::as_const(s->directors)) {
                const native::DirectorRun r = s->runs.value(d.handle);
                const double t = native::stage::directorTime(rt, *s, d.handle);
                bool on = false;
                if (r.direction != 0) {
                    native::DirectorClock clock;
                    clock.baseTime = r.time;
                    clock.baseNs = r.baseNs;
                    clock.direction = r.direction;
                    clock.stopAt = r.stopAt;
                    clock.fieldRate = rt.fieldRate;
                    on = clock.runningAt(rt.clock.nsecsElapsed());
                }
                running = running || on;
                const auto prev = p.directors.value(d.handle, {false, std::numeric_limits<double>::quiet_NaN()});
                if (prev.first != on || (!on && prev.second != t)) {
                    p.directors.insert(d.handle, {on, t});
                    sendState(c, QStringLiteral("DIRECTOR %1 #%2 %3 %4").arg(scene).arg(d.handle).arg(on ? QStringLiteral("RUNNING") : QStringLiteral("STOP")).arg(t));
                }
            }
        }
        for (auto it = c.pushed.begin(); it != c.pushed.end();)
            it = alive.contains(it.key()) ? std::next(it) : c.pushed.erase(it);
    }
    if (running && anyOptIn && !m_stateTimer) {
        m_stateTimer = new QTimer(this);
        m_stateTimer->setInterval(20);
        connect(m_stateTimer, &QTimer::timeout, this, [this] { pushState(); });
        m_stateTimer->start();
    } else if ((!running || !anyOptIn) && m_stateTimer) {
        m_stateTimer->deleteLater();
        m_stateTimer = nullptr;
    }
}

void GuiController::onScriptOutput(const QString &owner, const QString &text)
{
    // SC§3 `script`: every Println goes to the console; SG§4 PRINTLN to the
    // clients that opted in, never coalesced, 200 lines/s per client with a skip line.
    con::log(con::Kind::Script, con::Level::Info, QStringLiteral("%1: %2").arg(owner, text), con::Channel::Script);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QString quotedText = text;
    quotedText.replace(u'\\', QStringLiteral("\\\\")).replace(u'"', QStringLiteral("\\\"")).replace(u'\n', QStringLiteral("\\n"));
    for (const auto &cp : std::as_const(m_clients)) {
        Client &c = *cp;
        if (!(c.pushFlags & 16))
            continue;
        if (now - c.printWindowMs >= 1000) {
            if (c.skipped > 0)
                sendState(c, QStringLiteral("PRINTLN %1 0 \"… %2 lines skipped\"").arg(owner).arg(c.skipped));
            c.printWindowMs = now;
            c.printed = 0;
            c.skipped = 0;
        }
        if (c.printed >= 200) {
            ++c.skipped;
            continue;
        }
        ++c.printed;
        sendState(c, QStringLiteral("PRINTLN %1 0 \"%2\"").arg(owner, quotedText));
    }
}

// --- S6: the console mirror (SC§8) ---------------------------------------------------------------

namespace {

int levelFromName(const QString &name)
{
    static const char *names[] = {"trace", "debug", "info", "warning", "error", "critical", "command"};
    for (int i = 0; i < 7; ++i)
        if (name.compare(QLatin1String(names[i]), Qt::CaseInsensitive) == 0)
            return i;
    // The one-letter forms of the prefix (SC§3).
    if (name.size() == 1) {
        const char c = name[0].toUpper().toLatin1();
        for (int i = 0; i < 7; ++i)
            if (con::levelLetter(con::Level(i)) == c)
                return i;
    }
    return -1;
}

QString mirrorText(const QString &line)
{
    // `"<line>"` with \ and " escaped and line breaks as \n (one message per line).
    QString t = line;
    t.replace(u'\\', QStringLiteral("\\\\")).replace(u'"', QStringLiteral("\\\"")).replace(u'\n', QStringLiteral("\\n")).replace(u'\r', QString());
    return u'"' + t + u'"';
}

} // namespace

GuiController::Outcome GuiController::consoleMirror(Client &c, const Cmd &cmd)
{
    // `-1 MAIN*OBC_CONSOLE SUBSCRIBE <level> <kinds>` (kinds: `all` or a comma list of SC§3
    // kind names); `UNSUBSCRIBE`; `GET` → `<level> <kinds>` or empty. The lines arrive as
    // `0 OBC_CONSOLE <kind> <level> "<line>"`, at most 200 per second with a skip marker.
    const QString &v = cmd.verb;
    auto existing = std::find_if(m_consoleSubs.begin(), m_consoleSubs.end(), [&c](const ConsoleSub &s) { return s.client == c.info.id; });
    if (v == QLatin1String("SUBSCRIBE")) {
        if (c.console)
            return errorNow(cmd.text, QStringLiteral("the console window shows the console"));
        const QString levelWord = cmd.args.value(0, QStringLiteral("info"));
        const int level = levelFromName(levelWord);
        if (level < 0)
            return errorNow(cmd.text, QStringLiteral("invalid parameter "));
        quint32 kinds = 0;
        const QString kindWord = cmd.args.value(1, QStringLiteral("all"));
        if (kindWord.compare(QLatin1String("all"), Qt::CaseInsensitive) == 0) {
            kinds = 0xffffffffu;
        } else {
            for (const QString &k : kindWord.split(u',', Qt::SkipEmptyParts)) {
                bool found = false;
                for (int i = 0; i <= int(con::Kind::Console); ++i)
                    if (k.trimmed().compare(QLatin1String(con::kindName(con::Kind(i))), Qt::CaseInsensitive) == 0) {
                        kinds |= 1u << i;
                        found = true;
                    }
                if (!found)
                    return errorNow(cmd.text, QStringLiteral("invalid parameter "));
            }
        }
        ConsoleSub sub;
        sub.client = c.info.id;
        sub.minLevel = level;
        sub.kinds = kinds;
        // The last 200 lines first (the window's recent past), then everything new.
        con::Log &log = con::Log::instance();
        const quint64 end = log.firstLineIndex() + quint64(log.lineCount());
        sub.next = end > 200 ? std::max(log.firstLineIndex(), end - 200) : log.firstLineIndex();
        if (existing != m_consoleSubs.end())
            *existing = sub;
        else
            m_consoleSubs.append(sub);
        if (!m_consoleTimer) {
            m_consoleTimer = new QTimer(this);
            m_consoleTimer->setInterval(50);
            connect(m_consoleTimer, &QTimer::timeout, this, &GuiController::pumpConsole);
        }
        m_consoleTimer->start();
        QTimer::singleShot(0, this, &GuiController::pumpConsole);
        return okNow();
    }
    if (v == QLatin1String("UNSUBSCRIBE")) {
        if (existing != m_consoleSubs.end())
            m_consoleSubs.erase(existing);
        if (m_consoleSubs.isEmpty() && m_consoleTimer)
            m_consoleTimer->stop();
        return okNow();
    }
    if (v == QLatin1String("GET")) {
        if (existing == m_consoleSubs.end())
            return okNow();
        QStringList kinds;
        for (int i = 0; i <= int(con::Kind::Console); ++i)
            if (existing->kinds & (1u << i))
                kinds << QLatin1String(con::kindName(con::Kind(i)));
        return okNow(QStringLiteral("%1 %2").arg(QLatin1String(con::levelName(con::Level(existing->minLevel))),
                                                 existing->kinds == 0xffffffffu ? QStringLiteral("all") : kinds.join(u',')));
    }
    return errorNow(cmd.text, QStringLiteral("invalid command ") + v);
}

void GuiController::pumpConsole()
{
    if (!m_server || m_consoleSubs.isEmpty())
        return;
    con::Log &log = con::Log::instance();
    const quint64 first = log.firstLineIndex();
    const quint64 end = first + quint64(log.lineCount());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    constexpr int kRate = 200; // lines per second and client (SC§8)
    for (ConsoleSub &sub : m_consoleSubs) {
        if (sub.next < first) {
            sub.skipped += first - sub.next; // scrolled out of the store (or `clear`)
            sub.next = first;
        }
        if (now - sub.windowMs >= 1000) {
            if (sub.skipped)
                m_server->sendTo(sub.client, QStringLiteral("OBC_CONSOLE console warning %1")
                                                 .arg(mirrorText(QStringLiteral("[… %1 lines skipped …]").arg(sub.skipped))));
            sub.skipped = 0;
            sub.sent = 0;
            sub.windowMs = now;
        }
        while (sub.next < end) {
            const QList<con::Line> lines = log.lines(sub.next, int(std::min<quint64>(end - sub.next, 256)));
            if (lines.isEmpty())
                break;
            for (const con::Line &l : lines) {
                ++sub.next;
                if (int(l.level) < sub.minLevel && l.level != con::Level::Command)
                    continue;
                if (!(sub.kinds & (1u << int(l.kind))))
                    continue;
                if (sub.sent >= kRate) {
                    ++sub.skipped;
                    continue;
                }
                ++sub.sent;
                m_server->sendTo(sub.client, QStringLiteral("OBC_CONSOLE %1 %2 %3")
                                                 .arg(QLatin1String(con::kindName(l.kind)), QLatin1String(con::levelName(l.level)), mirrorText(con::formatLine(l))));
            }
        }
    }
}

// --- S6: the file transfer on 6998 (QUESTIONS SP-Q8) -----------------------------------------------

struct GuiController::Upload {
    quint64 client = 0;  // the 6999 client
    quint64 binary = 0;  // the 6998 connection
    QString path;        // the final path
    std::unique_ptr<QFile> file; // <path>.part
    qint64 size = 0, written = 0;
    QCryptographicHash hash{QCryptographicHash::Sha256};
};

QString GuiController::stagingDirOf(const Client &c) const
{
    if (m_settings.stagingDir.isEmpty())
        return {};
    return QStringLiteral("%1/client%2-%3").arg(m_settings.stagingDir).arg(c.info.id).arg(c.token.left(8));
}

void GuiController::dropStaging(const Client &c)
{
    for (auto it = m_uploads.begin(); it != m_uploads.end();)
        it = (*it)->client == c.info.id ? m_uploads.erase(it) : std::next(it);
    const QString dir = stagingDirOf(c);
    if (!dir.isEmpty() && QFileInfo::exists(dir)) {
        QDir(dir).removeRecursively();
        con::info(con::Kind::Connection, QStringLiteral("Client #%1: staging folder removed").arg(c.info.id), con::Channel::Binary, quint32(c.info.id));
    }
}

QByteArray GuiController::fileRequest(quint64 binaryClient, const QString &command)
{
    // `OBC_FILE PUT <token> "<name>" <size>` → `<transfer> "<path>"`
    // `OBC_FILE DATA <transfer> <offset> <base64>` → `OK <written>`
    // `OBC_FILE END <transfer> [<sha256 hex>]` → `OK "<path>"`
    // `OBC_FILE STAGE <token> "<name>"` → `"<path>"` (a path for the renderer to write)
    // `OBC_FILE STAT <token> "<path>"` → `<size>`
    // `OBC_FILE GET <token> "<path>" <offset> <length ≤ 60000>` → the bytes
    // `OBC_FILE DELETE <token> "<path>"` → `OK`
    // Errors: `ERROR <reason>`. Paths are the staging folder's only (never other files).
    const Cmd cmd = Cmd::parse(command);
    const QString verb = cmd.verb;
    const QStringList a = cmd.args;
    auto error = [](const QString &why) { return QStringLiteral("ERROR %1").arg(why).toUtf8(); };
    const server::ClientInfo binInfo = m_icons->m_clients.value(binaryClient);
    // The 6999 client of a token, from the address of this 6998 connection.
    auto clientOf = [&](const QString &token) -> Client * {
        if (token.size() < 16)
            return nullptr;
        for (const auto &c : std::as_const(m_clients))
            if (c->token == token && !c->console && c->info.peer == binInfo.peer)
                return c.get();
        return nullptr;
    };
    auto insideStaging = [this](const Client &c, const QString &path) {
        const QString dir = QDir::cleanPath(stagingDirOf(c));
        const QString p = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
        return !dir.isEmpty() && p.startsWith(dir + u'/') && !p.contains(QLatin1String("/../"));
    };
    auto safeName = [](QString n) {
        n = QFileInfo(n).fileName();
        n.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._ +-]")), QStringLiteral("_"));
        if (n.isEmpty() || n == QLatin1String(".") || n == QLatin1String(".."))
            n = QStringLiteral("file");
        return n.left(200);
    };
    if (m_settings.stagingDir.isEmpty())
        return error(QStringLiteral("file transfer is off"));
    if (verb == QLatin1String("PUT") || verb == QLatin1String("STAGE")) {
        Client *c = clientOf(a.value(0));
        if (!c)
            return error(QStringLiteral("invalid session token"));
        const QString name = safeName(a.value(1));
        const QString sub = QStringLiteral("%1/%2%3").arg(stagingDirOf(*c), verb == QLatin1String("PUT") ? QStringLiteral("u") : QStringLiteral("s")).arg(++m_nextUpload);
        if (!QDir().mkpath(sub))
            return error(QStringLiteral("cannot create %1").arg(sub));
        const QString path = sub + u'/' + name;
        if (verb == QLatin1String("STAGE")) {
            con::info(con::Kind::Connection, QStringLiteral("Client #%1: staging path %2").arg(c->info.id).arg(path), con::Channel::Binary, quint32(c->info.id));
            return quoted(path).toUtf8();
        }
        bool ok = false;
        const qint64 size = a.value(2).toLongLong(&ok);
        if (!ok || size < 0 || size > (qint64(4) << 30))
            return error(QStringLiteral("invalid size (0 … 4 GiB)"));
        auto up = std::make_shared<Upload>();
        up->client = c->info.id;
        up->binary = binaryClient;
        up->path = path;
        up->size = size;
        up->file = std::make_unique<QFile>(path + QStringLiteral(".part"));
        if (!up->file->open(QIODevice::WriteOnly | QIODevice::Truncate))
            return error(QStringLiteral("cannot write %1").arg(path));
        const quint64 id = m_nextUpload;
        m_uploads.insert(id, up);
        con::info(con::Kind::Connection, QStringLiteral("Client #%1: upload of %2 (%3 bytes) to %4").arg(c->info.id).arg(name).arg(size).arg(path),
                  con::Channel::Binary, quint32(c->info.id));
        return QStringLiteral("%1 %2").arg(id).arg(quoted(path)).toUtf8();
    }
    if (verb == QLatin1String("DATA") || verb == QLatin1String("END")) {
        const quint64 id = a.value(0).toULongLong();
        std::shared_ptr<Upload> up = m_uploads.value(id);
        if (!up || up->binary != binaryClient)
            return error(QStringLiteral("no such transfer"));
        if (verb == QLatin1String("DATA")) {
            const qint64 offset = a.value(1).toLongLong();
            if (offset != up->written)
                return error(QStringLiteral("offset %1, expected %2").arg(offset).arg(up->written));
            const QByteArray bytes = QByteArray::fromBase64(a.value(2).toLatin1());
            if (up->written + bytes.size() > up->size)
                return error(QStringLiteral("more data than announced"));
            if (up->file->write(bytes) != bytes.size()) {
                m_uploads.remove(id);
                return error(QStringLiteral("write failed (disk full?)"));
            }
            up->hash.addData(bytes);
            up->written += bytes.size();
            return QStringLiteral("OK %1").arg(up->written).toUtf8();
        }
        m_uploads.remove(id);
        up->file->close();
        const QString part = up->file->fileName();
        if (up->written != up->size) {
            QFile::remove(part);
            return error(QStringLiteral("%1 of %2 bytes received").arg(up->written).arg(up->size));
        }
        const QString want = a.value(1).toLower();
        if (!want.isEmpty() && want != QString::fromLatin1(up->hash.result().toHex())) {
            QFile::remove(part);
            return error(QStringLiteral("checksum mismatch"));
        }
        QFile::remove(up->path);
        if (!QFile::rename(part, up->path))
            return error(QStringLiteral("cannot finish %1").arg(up->path));
        return (QStringLiteral("OK ") + quoted(up->path)).toUtf8();
    }
    if (verb == QLatin1String("STAT") || verb == QLatin1String("GET") || verb == QLatin1String("DELETE")) {
        // GET answers bytes only: an error is an empty answer (the editor knows the size from STAT).
        const bool get = verb == QLatin1String("GET");
        Client *c = clientOf(a.value(0));
        if (!c)
            return get ? QByteArray() : error(QStringLiteral("invalid session token"));
        const QString path = a.value(1);
        if (!insideStaging(*c, path))
            return get ? QByteArray() : error(QStringLiteral("not a staging path of this session"));
        const QFileInfo fi(path);
        if (verb == QLatin1String("DELETE")) {
            QFile::remove(path);
            QDir().rmdir(fi.absolutePath()); // the u<k> / s<k> folder when empty
            return QByteArrayLiteral("OK");
        }
        if (!fi.isFile())
            return get ? QByteArray() : error(QStringLiteral("no such file"));
        if (!get)
            return QByteArray::number(fi.size());
        const qint64 offset = a.value(2).toLongLong();
        const qint64 length = std::clamp<qint64>(a.value(3).toLongLong(), 0, 60000);
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || !f.seek(offset))
            return {};
        return f.read(length);
    }
    return error(QStringLiteral("unknown OBC_FILE request"));
}

} // namespace obc::renderer
