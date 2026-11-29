// The GUI channel of obc-renderer (specs/native/split/gui-channel.md SG,
// lifecycle.md SL): the CommandExecutor of the 6999 text server with the `gui`
// profile (the editor profile of the native interpreter plus the GUI-only
// commands of SG§3–§7), the BinaryExecutor of 6998 (icons, SG§8), the
// per-client contexts (undo instances, SEND_ANSWER, push flags, session
// token, owner flag, editors, the scenes it opened), the editors `EDITOR
// CREATE/INFO/CLOSE` and the `WINDOW_*` answers without surfaces (S1), the
// pushed state `0 OBC_STATE …` (SG§4), and the lifecycle of S2 (SL§4–§5):
// ownership claims, detached contexts of departed clients, the orphan timeout
// with the recovery files, `MAIN*OBC_SESSION ADOPT`, the console client of
// the input line (SC§5.1) and the console lines of SC§3. Program-channel
// locations (`RENDERER*…`, `EDITOR*1`, the on-air reads) are forwarded to the
// ProgramController. Interpreter thread only (SM§1.3).
#pragma once

#include "native/Interpreter.h"
#include "program/ProgramController.h"
#include "server/BinaryServer.h"
#include "server/CommandServer.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>

#include <functional>
#include <memory>

class QTimer;

namespace obc::viewservice {
class ViewService;
}

namespace obc::renderer {

class PostController;

struct GuiSettings {
    QString versionReply;             // after "Version: " (default 5.3.0.0 OBC <version>)
    QString allowExit = QStringLiteral("owner"); // gui.allowExit: owner | any | never (SG§7.2)
    qint64 ownerPid = 0;              // --owner-pid: the editor that may claim ownership (SL§4)
    QString hostName;                 // host=<hostname> capability (SL§9)
    QString configPath;               // CONFIGURATION*CFG_FILE_PATH GET: the renderer's obc-renderer.conf (OO§6.1)
    bool hasScripting = true;
    bool rtReflections = false;       // rt-reflections capability: the device traces reflections (render/v4/rt-reflections.md RTR§1)
    QString reflections = QStringLiteral("ssr"); // reflections=<engine in use>: ssr | raytraced
    bool editMode = true;             // SL§2.3: off air (the orphan timeout closes an owned renderer only off air)
    int orphanTimeoutS = 60;          // SL§5.3 (--orphan-timeout)
    QString recoveryDir;              // SL§5.3 step 4: $XDG_STATE_HOME/obc/recovery
    QString stagingDir;               // S6 (SP-Q8): uploads of remote editors, one folder per 6999 client
    std::function<void()> exitRequested;      // MAIN EXIT honoured / orphan timeout (exit 0)
    std::function<void(bool)> showCommands;   // MAIN SHOW_COMMANDS <0|1> (the console window, SC§4)
    std::function<void()> hubLogout;          // SL§5.3 step 4: the hub session logs out before the exit
    // S4 (SL§2.3, §7): the mode switch. `allowModeSwitch`: owner | any (gui.allowModeSwitch).
    QString allowModeSwitch = QStringLiteral("owner");
    // Opens / closes the outputs, sets IS_ON_AIR, throttles the views (SV§2.4). Empty: no
    // `onair-switch` capability (the S1–S3 behaviour).
    std::function<void(bool onAir)> setOnAir;
    // SL§7.2: `MAIN*OBC_OUTPUTS[*<id>] <verb> …` (the renderer's [output.*] sections). `owner`
    // says whether the client may change them.
    std::function<server::Answer(const QString &command, const QStringList &steps, const QString &verb, const QStringList &args, bool owner)> outputs;
    // config-output-formats.md: `CONFIGURATION*VIDEO*OUTPUT|VIDEO*ASPECT|FORMAT*ONAIR SET <value>`
    // from a GUI (the renderer applies and saves it). Empty: no `output-format` capability.
    std::function<server::Answer(const QString &command, const QString &key, const QString &value)> configSet;
    // OBC's own configuration keys (CONFIGURATION*OBC_REFLECTIONS GET: render.reflections, rt-reflections.md;
    // CONFIGURATION*OBC_SAVE_AS_VIZ GET: hub.saveAsViz as 0 | 1, vdb-container.md V§5.6).
    std::function<QString(const QString &key)> configGet;
    // Live channel sources (specs/render/live-sources.md LS§4): the `live-inputs` capability
    // (CONFIGURATION*OBC_LIVEIN… answered by the interpreter's LiveInputControl) and
    // `live-devices` (capture devices can be opened: libavdevice).
    bool liveInputs = false;
    bool liveDevices = false;
    // Clip channel players (specs/render/clip-players.md CP§4): the `clip-channels` capability
    // (CONFIGURATION*OBC_CLIPIN… answered by the interpreter's ClipPlayerControl).
    bool clipChannels = false;
};

class GuiController : public QObject, public server::CommandExecutor
{
    Q_OBJECT
public:
    GuiController(native::Interpreter &interpreter, program::ProgramController &program, const GuiSettings &settings,
                  QObject *parent = nullptr);
    ~GuiController() override;

    // The 6999 server (broadcasts and pushed state go through it).
    void setServer(server::CommandServer *server);
    // The 6998 executor (icons); its clients are listed by MAIN*OBC_CLIENTS GET.
    server::BinaryExecutor *binaryExecutor();
    void setBinaryServer(server::BinaryServer *server) { m_binary = server; }
    // The view channel (SV): surfaces for WINDOW_OPEN_ON_PARENT obcsurf:…, the
    // `view=surface` capability, GUI_SHORTCUT_ACTIONS EXEC. Interpreter thread.
    void setViewService(viewservice::ViewService *service);

    // The capability line of MAIN*OBC_CAPABILITIES GET (SG§3.1).
    QString capabilities() const;
    bool hasOwner() const { return m_owner != 0; }
    bool onAir() const { return m_program.onAir(); }
    quint64 ownerClient() const { return m_owner; }
    bool orphaned() const { return m_orphaned; }
    // SL§3.4: the editor started by --with-editor may claim ownership.
    void setOwnerPid(qint64 pid) { m_settings.ownerPid = pid; }

    // SC§5.1: a command of the console's input line, executed as the console
    // client (profile gui, owner rights); `done` is called with the answer.
    // Interpreter thread (the window invokes it through the event loop).
    static constexpr quint64 ConsoleClient = quint64(1) << 50;
    void runConsoleCommand(const QString &command, bool silent, std::function<void(const QString &answer, bool error)> done);

    // The console's state header (SC§5.3) — rebuilt when clients or scenes change.
    QStringList stateHeader() const;

    // S6 (QUESTIONS SP-Q8): `OBC_FILE …` on 6998, the file transfer for remote editors'
    // imports and archives. `binaryClient` is the 6998 connection; the request names a
    // 6999 session token whose connection must come from the same address.
    QByteArray fileRequest(quint64 binaryClient, const QString &command);

    // CommandExecutor (6999).
    Outcome execute(quint64 client, const QString &command) override;
    void clientConnected(const server::ClientInfo &info) override;
    void clientDisconnected(quint64 client) override;
    void passDone() override;

signals:
    void stateChanged(); // clients / scenes / ownership changed (the console header)

private:
    struct Client;
    struct Cmd;
    class Icons;
    friend class Icons;
    using Answer = server::Answer;

    Client &client(quint64 id);
    Outcome fromInterpreter(Client &c, const QString &command, const QString &echo);
    Outcome forward(Client &c, const QString &command);
    Outcome mainGroup(Client &c, const Cmd &cmd);
    Outcome editorGroup(Client &c, const Cmd &cmd);
    Outcome editorWindow(Client &c, const Cmd &cmd, int number);
    Outcome sceneGroup(Client &c, const Cmd &cmd);
    Outcome adopt(Client &c, const Cmd &cmd);
    Outcome switchMode(Client &c, bool onAir, const QString &echo);
    QString editorInfo() const;
    QString clientsList() const;
    // S6 (SC§8): `MAIN*OBC_CONSOLE SUBSCRIBE|UNSUBSCRIBE|GET`, the console mirror.
    Outcome consoleMirror(Client &c, const Cmd &cmd);
    void pumpConsole();
    // S6: the staging folder of a 6999 client (SP-Q8).
    QString stagingDirOf(const Client &c) const;
    void dropStaging(const Client &c);
    int lowestFreeEditor() const;
    void closeEditorsOf(Client &c);
    void pushState();
    void sendState(Client &c, const QString &line);
    void onScriptOutput(const QString &owner, const QString &text);
    void setOwner(Client *c, qint64 pid);
    void startOrphanTimer();
    void orphanTimeout();
    QStringList writeRecoveryFiles();
    QString sceneList(const QList<native::Handle> &handles) const;
    static QString newToken();

    native::Interpreter &m_in;
    program::ProgramController &m_program;
    GuiSettings m_settings;
    QPointer<server::CommandServer> m_server;
    server::BinaryServer *m_binary = nullptr;
    viewservice::ViewService *m_view = nullptr;
    std::unique_ptr<Icons> m_icons;
    QHash<quint64, std::shared_ptr<Client>> m_clients;
    // SL§5.3 step 2: contexts of departed clients, kept for the orphan timeout (ADOPT moves them).
    QList<std::shared_ptr<Client>> m_detached;
    quint64 m_owner = 0;          // the owner client (0: none)
    bool m_orphaned = false;      // the owner left (adoption allowed, SL§4)
    bool m_showCommands = false;
    struct Editor {
        int number = 0;
        quint64 client = 0;
        bool render = false;      // RENDER_EDITOR (a further program view) vs SCENE_EDITOR
        QString id;               // the unique editor id string (stored, not a key)
    };
    QList<Editor> m_editors;      // besides the built-in EDITOR*1
    QTimer *m_stateTimer = nullptr;
    QTimer *m_orphanTimer = nullptr;
    QElapsedTimer m_uptime;
    bool m_exiting = false;
    // S6 console mirror (SC§8): per subscribed client, the next store line and the rate limit.
    struct ConsoleSub {
        quint64 client = 0;
        int minLevel = 2;            // console::Level
        quint32 kinds = 0xffffffffu; // bit per console::Kind
        quint64 next = 0;            // the next line index of the console store
        qint64 windowMs = 0;
        int sent = 0;
        quint64 skipped = 0;
    };
    QList<ConsoleSub> m_consoleSubs;
    QTimer *m_consoleTimer = nullptr;
    // S6 uploads in progress (OBC_FILE PUT … END).
    struct Upload;
    QHash<quint64, std::shared_ptr<Upload>> m_uploads;
    // Post rendering (specs/output/post.md PR).
    std::unique_ptr<PostController> m_post;
    int lowestEditorOf(quint64 client) const;
    quint64 m_nextUpload = 0;
};

} // namespace obc::renderer
