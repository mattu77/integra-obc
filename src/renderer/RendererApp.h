// obc-renderer's process (specs/output/outputs.md OO§6, specs/native/split/):
// the native interpreter with its asset store (hub login or a local folder),
// the program channel, the 6100 server, the GUI channel 6999 / 6998 (SG), the
// start mode (SL§2.3), the READY line (SG§1), the outputs, scenes loaded at
// start, the statistics line, SIGTERM / SIGINT / SIGHUP, the benchmark mode
// (OX§5.5), the renderer console (SC) and `--with-editor` (SL§3.4).
//
// Threads (SM§1.3): the interpreter, the program controller, the servers and
// the GUI controller live on the interpreter thread (this object moves there
// in start()); the main thread keeps the QApplication, the console window and
// the creation of output windows. The public methods run on the main thread
// and hand their work to the interpreter thread through the event loops.
#pragma once

#include "program/VideoFormat.h"
#include "RendererConfig.h"
#include "gh/AssetServerClient.h"

#include "server/CommandServer.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QObject>
#include <QSize>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

class QThread;
class QSocketNotifier;
class QOffscreenSurface;

namespace obc::gh {
class AssetServerClient;
}
namespace obc::native {
class AssetStore;
class Interpreter;
}
namespace obc::program {
class Feedback;
class ProgramChannel;
class ProgramController;
}
namespace obc::server {
class BinaryServer;
class CommandServer;
class ShmServer;
}
namespace obc::output {
class StreamOutput;
class DisplayOutput;
class WindowOutput;
}
namespace obc::viewservice {
class ViewService;
}
namespace obc::livein {
class LiveInputManager;
class ClipPlayerManager;
class ClipControl;
}
namespace obc::console {
class ConsoleWindow;
class Commands;
}

namespace obc::renderer {

class GuiController;

struct LaunchOptions {
    QString configPath;      // the file actually read ("" = none)
    int instance = 1;
    bool headless = false;
    // The split (specs/native/split/lifecycle.md SL§2.2).
    int readyFd = -1;        // --ready-fd: where the READY line goes (-1: stdout)
    int hubPasswordFd = -1;  // --hub-password-fd
    int hubLoginFd = -1;     // --hub-login-fd: later LOGIN lines from the editor (may equal hubPasswordFd)
    qint64 ownerPid = 0;     // --owner-pid
    bool console = true;     // --console / --no-console: the console window (SC§2.1)
    bool consoleStdin = true; // --console-stdin / --no-console-stdin (SC§7; default: when stdin is a TTY)
    bool consoleStdinForced = false; // --console-stdin given (Windows: also a pipe, or the parent's console)
    QString withEditor;      // --with-editor[=<args>] (SL§3.4); "-" = not asked
    QStringList loads;       // --load <layer>:<scene>
    bool start = false;      // --start
    // Benchmark (OX§5.5).
    bool bench = false;
    QString benchScene;
    QString benchPhase = QStringLiteral("P2");
    int benchSeconds = 60;
    int benchWarmup = 3;
    QString benchOut;
    int captureFrames = 0;   // keep the last N program frames read back (tests)
    QString docShots;        // --doc-shots <dir>: the manual's pictures of the console window, then exit
};

class RendererApp : public QObject
{
    Q_OBJECT
public:
    RendererApp(const RendererConfig &config, const LaunchOptions &options, QObject *parent = nullptr);
    ~RendererApp() override;

    // Main thread. Brings everything up on the interpreter thread; returns 0
    // when running, else the exit code of OO§6.2.
    int start();
    // Main thread. Clean shutdown (OO§6.3): stop accepting, finish the frame, close outputs and scenes, log out.
    void shutdown();
    // Main thread. SIGHUP (OO§6.5): output sections added / removed / changed are applied.
    void reload();
    // Any thread. SIGTERM / SIGINT: ends the start-up loops (hub login retries) too; the
    // caller quits the application (OO§6.3).
    void requestStop() { m_stopRequested = true; }
    bool stopRequested() const { return m_stopRequested; }

    // Interpreter-thread objects (tests and the benchmark use them from that thread).
    program::ProgramChannel *channel() const { return m_channel.get(); }
    program::ProgramController *controller() const { return m_controller.get(); }
    server::CommandServer *server() const { return m_server.get(); }
    GuiController *gui() const { return m_gui.get(); }
    server::CommandServer *guiServer() const { return m_guiServer.get(); }
    server::BinaryServer *binaryServer() const { return m_binaryServer.get(); }
    viewservice::ViewService *viewService() const { return m_viewService.get(); }
    bool editMode() const { return m_editMode; }
    int exitCode() const { return m_exitCode; }
    console::ConsoleWindow *consoleWindow() const { return m_console.get(); }

private:
    // Interpreter thread.
    int startCore();
    void shutdownCore();
    void reloadCore();
    int connectAssets();
    // SL§8: the editor's later logins through the --hub-login-fd pipe (a reader thread,
    // the login itself asynchronous on the interpreter thread).
    void startHubLoginPipe();
    void onHubLoginLine(const QByteArray &line);
    void finishHubLogin(quint64 seq, bool ok, const QString &why, const QString &user, bool fromEditor);
    // OO§6.2: a start-up login that failed is retried in the background (not fatal).
    void beginHubLogin(const gh::GhServerConfig &cfg, const QString &user, const QString &password, bool fromEditor);
    void retryHubLogin();
    void stopHubRetry();
    static constexpr int kHubRetrySeconds = 5;
    int startGui();
    void startO5Ports(const server::ServerConfig &external);
    server::ServerConfig externalConfig() const; // the 6100 server's configuration
    // A port key whose value is its default moves with the instance: + step × (n − 1).
    int instancePort(const char *key, int def, int step) const;
    // GFX§8.3, §8.4: the GFX ports (returns the first port, −1 off) and the apply-at-once of the
    // Communication rows (CONFIGURATION*COMMUNICATION*<KEY> SET).
    int startGfxPorts(const server::ServerConfig &external);
    void restartCommunication(bool external);
    server::Answer communicationCommand(const QString &echo, const QString &key, const QString &value);
    void startViews();
    void installConsoleHooks();
    void announceReady();
    void openOutputs(const QStringList &ids);
    void closeOutput(const QString &id);
    // S4 (SL§2.3, §7.2): the mode switch from the GUI channel and MAIN*OBC_OUTPUTS.
    void setOnAirCore(bool on);
    QStringList enabledOutputs() const;
    server::Answer outputsCommand(const QString &echo, const QStringList &steps, const QString &verb, const QStringList &args, bool owner);
    server::Answer formatCommand(const QString &echo, const QString &key, const QString &value);
    bool applyProgramFormat(const program::VideoFormat &format, QString *error);
    QString outputState(const QString &id) const;
    void loadScenes();
    // Live channel sources (specs/render/live-sources.md): from the [livein.<n>] sections.
    void startLiveInputs();
    void applyLiveInputs(const RendererConfig &config);
    friend class RendererLiveControl;
    // The Clip channel players (clip-players.md CP§4): [clipin] keys, the interpreter's control.
    void startClipPlayers();
    void applyClipPlayers(const RendererConfig &config);
    void startStats();
    void runBench();
    void logBanner();
    void publishState();
    void installTimings();
    void requestExit();
    // Main thread.
    int callCore(std::function<int()> step);
    void runOnMain(std::function<void()> fn);
    void setupConsole();
    void startEditor();
    void saveDocShots(); // RendererDocShots.cpp

    RendererConfig m_config;
    LaunchOptions m_options;
    QThread *m_thread = nullptr;
    QObject *m_main = nullptr; // a main-thread context for runOnMain()
    QSize m_screenPixels;
    std::unique_ptr<gh::AssetServerClient> m_hub;
    std::unique_ptr<gh::AssetServerClient> m_hubPending; // a pipe login in progress
    quint64 m_hubLoginSeq = 0;
    struct HubRetry {
        bool active = false;
        gh::GhServerConfig cfg;
        QString user;
        QString password; // memory only, cleared on success, an editor login or shutdown
        QString lastWhy;
        QElapsedTimer since;
    } m_hubRetry;
    struct LoginPipe {
        QMutex mutex;
        RendererApp *app = nullptr; // cleared at shutdown: the reader thread posts no more lines
    };
    std::shared_ptr<LoginPipe> m_loginPipe;
    std::shared_ptr<native::AssetStore> m_store;
    std::unique_ptr<native::Interpreter> m_interpreter;
    std::shared_ptr<livein::LiveInputManager> m_liveIn;
    std::shared_ptr<livein::ClipPlayerManager> m_clips;
    std::shared_ptr<livein::ClipControl> m_clipControl;
    std::unique_ptr<program::ProgramChannel> m_channel;
    // MAIN*OBC_OUTPUTS ENCODERS (OO§5.6): the probe opens every encoder (seconds), so it runs
    // on its own thread and the command answers "detecting" until the text is there.
    struct EncoderProbe {
        QMutex mutex;
        QString text, format;
        bool running = false;
    };
    std::shared_ptr<EncoderProbe> m_encoderProbe = std::make_shared<EncoderProbe>();
    std::thread m_encoderProbeThread;
    std::unique_ptr<program::ProgramController> m_controller;
    std::unique_ptr<server::CommandServer> m_server;
    // O5: MUX / still-preview ports, shared-memory input, command feedback.
    std::vector<std::unique_ptr<server::CommandServer>> m_sessionServers;
    std::vector<std::unique_ptr<server::CommandExecutor>> m_gfxExecutors;
    std::vector<std::unique_ptr<server::CommandServer>> m_gfxServers; // GFX§8.3 (destroyed before their executors)
    std::shared_ptr<std::atomic<quint64>> m_clientIds = std::make_shared<std::atomic<quint64>>(1); // one id space for every command port
    std::unique_ptr<server::ShmServer> m_shm;
    std::unique_ptr<program::Feedback> m_feedback;
    std::unique_ptr<GuiController> m_gui;
    std::unique_ptr<server::CommandServer> m_guiServer;
    server::ServerConfig m_guiConfig; // the GUI ports' listen / allow rules (the TCP view port uses them, S6)
    std::unique_ptr<server::BinaryServer> m_binaryServer;
    std::unique_ptr<viewservice::ViewService> m_viewService;
    // The capture's frame listener → the view service, cut at shutdown.
    struct MonitorLink {
        QMutex mutex;
        viewservice::ViewService *service = nullptr;
    };
    std::shared_ptr<MonitorLink> m_monitorLink;
    std::unique_ptr<QOffscreenSurface> m_viewFallback; // main thread (OpenGL views only)
    std::unique_ptr<console::ConsoleWindow> m_console;
    std::unique_ptr<console::Commands> m_stdinCommands;
    QSocketNotifier *m_stdin = nullptr;
    std::atomic<bool> m_editMode{false};
    QList<std::shared_ptr<output::WindowOutput>> m_windows;
    QList<std::shared_ptr<output::StreamOutput>> m_streams; // O4: SRT / RTMP
    QList<std::shared_ptr<output::DisplayOutput>> m_displays; // OO§7: leased display connectors
    QThread *m_statsThread = nullptr;
    struct Stats {
        QMutex mutex;
        QString last;
    };
    std::shared_ptr<Stats> m_stats = std::make_shared<Stats>();
    std::shared_ptr<Stats> m_timings = std::make_shared<Stats>(); // SC§5.3 snapshot timings (cached)
    int m_exitCode = 0;
    bool m_down = false;
    std::atomic<bool> m_stopRequested{false};
};

} // namespace obc::renderer
