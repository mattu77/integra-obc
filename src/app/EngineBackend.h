// The editor's one engine adapter (specs/native/split/migration.md SM§2,
// backend.md NB§2): any engine on the 6999 text link — the original Viz
// Engine and obc-renderer — through EngineLink + BinaryLink, with the
// differences between engines read only from the capabilities the engine
// reports (SG§3.1; an error = the Viz defaults). It holds everything that
// exists because the editor shows the engine's view: the RENDERER editor on
// a hidden obchost window (Viz), EDITOR CREATE SCENE, the window commands and
// the map watchdog, the crash-safe window teardown, the bulk-update guard
// around loads, the CONFIG startup-mode check, the 6998 icons, the engine's
// path mapping, the pushed state of SG§4, the renderer it spawned (SL§3) with
// its crash bar and restart (SL§6), the session token and the recovery of a
// detached context (SL§5.4). The editor itself talks only to CommandBackend.
#pragma once

#include "EngineSelection.h"
#include "engine/BinaryLink.h"
#include "engine/EngineLink.h"
#include "platform/EngineHost.h"

#include <QHash>
#include <QImage>
#include <QPointer>
#include <QString>

#include <memory>

class QTimer;
class QWidget;

namespace obc::viewclient {
class SurfaceView;
class ViewChannelClient;
}

namespace obc {

class EngineHost;
class ProcessLauncher;
class RemoteFiles;

// A scene a detached renderer context had open (SL§5.4, `MAIN*OBC_SESSION ADOPT`).
struct RecoverableScene {
    QString handle; // "#123"
    QString uuid;   // "<…>" or empty (never saved)
    QString name;
    bool dirty = false;
};

class EngineBackend : public EngineLink
{
    Q_OBJECT
public:
    explicit EngineBackend(QObject *parent = nullptr);
    ~EngineBackend() override;

    // Where start() connects or what it spawns (SL§3.1–§3.3): the selection made
    // in main() before the QApplication (probe, launch policy, binary, instance).
    // The binary port is port − 1 unless given (a spawned renderer reports both in READY).
    static void setSelection(const EngineSelection &selection);
    static const EngineSelection &selection();
    // SL§8: the editor's hub login handed to spawned renderers through a pipe
    // (set by main() from the asset-server settings / OBC_GH_PASSWORD, and by the
    // main window after a login; in memory only). A complete login also goes at once
    // to the running renderers this process spawned (ProcessLauncher::sendHubLogin);
    // true when at least one has it now.
    struct HubLogin {
        QString user, host, server, password;
        quint16 port = 0;
    };
    static bool setHubLogin(const HubLogin &login);
    static void setEndpoint(const QString &host, quint16 port, quint16 binaryPort = 0);
    static QString endpointHost();
    static quint16 endpointPort();
    static quint16 endpointBinaryPort();
    // A renderer this process spawned (SL§3.3) or was started by (`--renderer-owned-by-me`,
    // SL§3.4): the backend owns it, claims ownership in the handshake and ends it on
    // shutdown (`-1 MAIN EXIT`, the capability-gated exception of SM§2.3).
    bool ownsRenderer() const;
    // SV§6.3 (the OBC Renderer Preview dock): this backend spawns and owns a private
    // obc-renderer of its own (launch always, free ports, `instance` for its log,
    // config and view socket) instead of the process-wide selection. Call before start().
    void makePrivateRenderer(int instance);
    bool isPrivateRenderer() const { return m_private; }

    // SL§3.2, §6: what the editor shows about the renderer process.
    // StartFailed: the spawn did not reach READY (SL§3.2 step 3: an error with the renderer's
    // last console lines); PortInUse: it exited with code 3, the GUI port belongs to another
    // engine (SL§3.3: [Connect to it] [Start OBC Renderer on other ports]).
    enum class RendererState { Connecting, Starting, Running, NoRenderer, Stopped, Reconnecting, StartFailed, PortInUse };
    RendererState rendererState() const { return m_state; }
    // "Retry" (SL§3.2 step 4) / "Reconnect" (SL§6.2): connect again now.
    void retryConnect();
    // "Start renderer" / "Restart renderer" (SL§3.2 step 4, SL§6.3): spawn (again) and connect.
    void startRenderer();
    // The renderer's last log lines / exit description for the crash bar.
    QString rendererDiagnostics() const;
    // The pid of the renderer we spawned (0: none).
    qint64 rendererPid() const;
    // S4 On Air over the wire (SL§7): the engine reports `onair-switch`; this editor may
    // switch it (it owns the renderer, or the renderer says `modeswitch=any`).
    bool canSwitchOnAir() const;
    bool canPost() const; // PR§2: the engine renders post (obc-renderer `post`)
    bool mayModeSwitch() const;
    // SA22 "Quit and keep on air": the shutdown releases ownership (`-1 MAIN*GUI*PID SET 0`),
    // sends no MAIN EXIT and leaves a spawned renderer running (SL§5.2).
    void setKeepRendererOnQuit(bool keep) { m_keepRenderer = keep; }
    bool keepRendererOnQuit() const { return m_keepRenderer; }
    // SV§6.2: the program monitor surface bound to EDITOR*1 (flag ONAIR); null without a view channel.
    viewclient::SurfaceView *createProgramMonitor(QWidget *parent, QSize initialPixels = QSize(640, 360));
    void destroyProgramMonitor();
    viewclient::SurfaceView *programMonitor() const;
    // SC§4: the Show Commands toggle (`MAIN SHOW_COMMANDS 1|0`, with a reply id).
    void toggleShowCommands();
    bool showCommandsOn() const { return m_showCommands; }
    // SL§3.2 step 5: "" or "OBC Renderer 0.4 — editor 0.5".
    QString versionNote() const { return m_versionNote; }
    // S6 (SL§9): the renderer runs on another machine — its `host=` differs from ours
    // (OBC_RENDERER_REMOTE=1 forces it, for tests on one machine). Selects the encoded
    // view stream (SV§9), the file transfer and the console mirror; no ownership by spawn.
    bool rendererIsRemote() const { return m_remote; }
    // S6: connect to another renderer (the "Connect to Renderer…" dialog): ends a renderer
    // this editor owns, then connects to host:port (the binary port is port − 1).
    void connectTo(const QString &host, quint16 port);
    // S6 (SC§8): the console mirror (`MAIN*OBC_CONSOLE SUBSCRIBE|UNSUBSCRIBE`); kept across reconnects.
    void setConsoleMirror(bool on, const QString &level = QStringLiteral("info"));
    bool consoleMirrorOn() const { return m_consoleMirror; }
    // Runs a console input line's command on 6999 (the mirror dock's input line).
    void consoleCommand(const QString &command, std::function<void(const QString &answer, bool error)> done);
    // SL§5.4: where this instance keeps its session token.
    static QString sessionFile(int instance);
    // Parses the ADOPT reply `{<#S> <uuid> "<name>" <dirty>} …`.
    static QList<RecoverableScene> parseSceneList(const QString &payload);

    // The render host embedding the engine's window (created by the main
    // window before the backend starts; owned by the caller). It is started
    // only when the engine reports a window to host (capabilities).
    void setEngineHost(EngineHost *host);
    EngineHost *engineHost() const { return m_host; }
    BinaryLink *binary() { return &m_binary; }

    // Parses `EDITOR INFO`: "nr:1 type=<RENDER_EDITOR>" lines -> (number, type).
    static QList<QPair<int, QString>> parseEditorInfo(const QString &payload);
    // Parses one `OBC_STATE …` payload (SG§4) into a state change; false for other lines.
    static bool parsePushedState(const QString &payload, BackendState *out, QString *printlnOwner = nullptr, QString *printlnText = nullptr);

    // CommandBackend
    void start() override;
    bool shutdown(ShutdownMode mode = ShutdownMode::Quit) override;
    BackendCapabilities capabilities() const override;
    SceneViewHandle createSceneView(QWidget *parent) override;
    // SV§8: with a surface view, the renderer's frame through GRAB.
    QImage grabSceneFrame(bool withOverlays = false) override;
    QImage snapshotFrame(QSize size) override;
    // SV: the surface view of an OBC renderer (null with Viz.exe / before the handshake).
    viewclient::SurfaceView *surfaceView() const;
    // Parses `GUI_SHORTCUT_ACTIONS GET` into "<mods>|<key>" → action number (NV§4.5 step 1).
    static QHash<QString, int> parseShortcutActions(const QString &payload);
    void destroySceneView(const SceneViewHandle &view) override;
    void ensureViewVisible() override;
    QString viewDescription() const override;
    void beginBulkUpdate() override;
    void endBulkUpdate() override;
    // Showing a scene marks it changed on an engine that needs a view to show
    // it (QUESTIONS M6-I1); an engine that renders without a view does not.
    bool showMarksSceneChanged() const override { return !capabilities().rendersWithoutView; }
    bool foreignClientsPresent() const override { return m_foreignGui && !capabilities().perClientUndo; }
    IconService *icons() override;
    // S6 (SL§9): uploads / downloads for a remote renderer (null for a local one).
    FileTransfer *fileTransfer() override;

protected:
    // SM§2.3: the mode switch commands pass the guard toward an engine with `onair-switch`.
    QString guardReason(const QString &command) const override;
public:

    // Every command sent to the engine (the OBC Renderer Preview's tee, NV§7).
    qint64 send(const QString &command, ReplyHandler handler = {}) override;
    qint64 send(const QString &command, QObject *context, ReplyHandler handler) override;
    bool post(const QString &command) override;

    QString editorLocation() const { return m_editor; }
    QString rendererLocation() const { return m_renderer; }
    bool engineInConfigMode() const { return m_configMode; }

signals:
    void viewDescriptionChanged(); // viewDescription() has a new text
    // `tee` numbers the command; replyTee() carries its reply (not for posts).
    void commandTee(qint64 tee, const QString &command, bool expectsReply);
    void replyTee(qint64 tee, const obc::EngineReply &reply);
    // VizScript Println pushed by the renderer (SG§4): the holder's owner and the text.
    void scriptOutput(const QString &owner, const QString &text);
    // SL§3.2 / SL§6.2: the renderer process state for the engine indicator and the crash bar.
    void rendererStateChanged(obc::EngineBackend::RendererState state, const QString &text);
    // SL§5.4: a detached context was adopted; these scenes can be recovered.
    void recoverableScenes(const QList<obc::RecoverableScene> &scenes);
    // SL§6.3: a restarted renderer finished its handshake (offer to reopen scenes).
    void rendererRestarted();
    // S6 (SC§8): one mirrored console line (`0 OBC_CONSOLE <kind> <level> "<line>"`).
    void consoleLine(const QString &kind, const QString &level, const QString &text);

private:
    // The selection, endpoint and launcher of this backend (the process-wide ones,
    // or its own after makePrivateRenderer()).
    const EngineSelection &sel() const;
    QString epHost() const;
    quint16 epPort() const;
    quint16 epBinPort() const;
    std::unique_ptr<ProcessLauncher> &ownLauncher() const;
    void setOwnEndpoint(const QString &host, quint16 port, quint16 binaryPort);
    void onHandshake(const EngineInfo &info);
    void onUnsolicited(const QString &payload);
    void spawnRenderer();
    void connectNow();
    void onLinkLost();
    void onForeignLinkLost();
    void setState(RendererState state, const QString &text);
    void refreshSessionToken(const BackendCapabilities &caps);
    ProcessLauncher *launcher();
    void ensureRenderer();
    void ensureRendererCreate();
    void openRenderer(const QString &editor, const QString &hwnd);
    void waitForRenderer(const QString &editor, int attempt);
    void createEditor(int attempt = 0);
    void openEditorWindow();
    // SV§2.2: the surface path (an engine with `view=surface`).
    void setupSurface();
    void openSurfaceWindow();
    void dropSurface();
    void onEngineCommand(const QString &payload);

    BinaryLink m_binary;
    std::unique_ptr<IconService> m_icons;
    QPointer<EngineHost> m_host;
    bool m_hostStarted = false;
    bool m_viewRequested = false;
    QString m_editorName;
    QString m_editor;
    QString m_renderer;
    bool m_rendererOurs = false;
    bool m_foreignGui = false;
    bool m_configMode = false;
    bool m_windowOpen = false;
    bool m_shutdown = false;
    qint64 m_teeSeq = 0;
    RendererState m_state = RendererState::Connecting;
    QTimer *m_backoff = nullptr;   // SL§6.2: reconnect after 1, 2, 4 … 30 s
    int m_backoffS = 1;
    bool m_restartPending = false; // the next handshake completes a restart
    bool m_spawnedOnce = false;
    qint64 m_lastRestartMs = 0;
    bool m_showCommands = false;
    QString m_versionNote;
    bool m_sessionChecked = false;
    // SV: the view channel and the Scene Editor's surface.
    QPointer<QWidget> m_viewHolder;
    QPointer<QWidget> m_hostContainer;
    std::unique_ptr<viewclient::ViewChannelClient> m_viewClient;
    QPointer<viewclient::SurfaceView> m_surfaceView;
    bool m_surfaceMode = false;
    QHash<QString, int> m_shortcuts;
    QPointer<viewclient::SurfaceView> m_monitor;
    bool m_monitorOpen = false;
    bool m_keepRenderer = false;
    bool m_private = false;
    EngineSelection m_privSel;
    QString m_privHost;
    quint16 m_privPort = 0, m_privBin = 0;
    mutable std::unique_ptr<ProcessLauncher> m_privLauncher;
    // S6.
    bool m_remote = false;
    std::unique_ptr<RemoteFiles> m_files;
    bool m_consoleMirror = false;
    QString m_consoleLevel = QStringLiteral("info");
};

} // namespace obc
