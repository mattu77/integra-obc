// obc-renderer: OBC's renderer process (specs/output/README.md O§0, outputs.md
// OO§6, specs/native/split/): the native interpreter, the program channel at a
// locked frame rate, the window output, the external command port 6100, the
// GUI channel 6999 / 6998 for OBC Editor and the renderer console (SC). Runs
// without the editor, without Wine and without a display (--headless).
#include "RendererApp.h"
#include "RendererConfig.h"

#include "console/Console.h"
#include "output/StreamOutput.h"
#include "output/WindowOutput.h"
#include "program/VideoFormat.h"

#include <QApplication>
#include <QIcon>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSocketNotifier>
#include <QThread>
#include <QTimer>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include <timeapi.h>
#endif

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#endif

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <thread>

#include <unistd.h>
#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#include <QWinEventNotifier>

#include <windows.h>
#else
#include <sys/socket.h>
#endif

using namespace obc::renderer;

namespace {

const char *kHelp = R"(Usage: obc-renderer [options]
OBC's renderer: the program channel (back, main, front layer) at the program
format's rate, sent to its outputs, controlled over TCP 6100 with the original
engine's external command language (specs/output/), and the GUI channel on
6999 / 6998 for OBC Editor (specs/native/split/).

Configuration (every option overrides the file):
  --config <file>            configuration file (default ~/.config/Integra/obc-renderer[-<n>].conf)
  --instance <n>             instance number (default 1): config file, log and NDI names
  --set <section.key>=<v>    any key (repeatable), e.g. --set program.format=1080P_6000_SMPTE424M
  --print-config             print the effective configuration and exit
  --help-config              list every key with its default
Program and port:
  --format <id>              video format (default 1080I_5000_SMPTE274); --list-formats
  --clock auto|internal|window:<id>
  --port <n>                 command port (default 6100; 0: any free port)
  --listen <addr>            listen address (default 0.0.0.0)
  --no-mux                   close the MUX ports 50007-50009, the still-preview port 50010
                             and the GFX ports (communication.gfxPort, 60000-60031)
  --feedback-port <n>        command feedback UDP port (default 7476; 0: any free port; none: off)
GUI channel and lifecycle (specs/native/split/):
  --mode edit|onair          start mode (default onair; the editor starts its renderer in edit)
  --gui-port <n>             GUI text channel (default 6999; 0: any free port)
  --gui-binary-port <n>      GUI binary channel (default 6998; 0: any free port)
  --gui-listen <addr>        GUI listen address (default 127.0.0.1)
  --ready-fd <fd>            write "READY gui=<port> binary=<port> view=<…> pid=<pid>" to this fd (else stdout)
  --owner-pid <pid>          the editor process that may claim ownership (MAIN*GUI*PID SET)
  --hub-password-fd <fd>     read the hub password (the first line) from this inherited descriptor
  --hub-login-fd <fd>        an inherited pipe kept open by the editor that spawned us: each line
                             "LOGIN<TAB>user<TAB>host<TAB>port<TAB>server<TAB>password" logs in to
                             that asset server (or replaces the session); with --offline too. It may
                             be the --hub-password-fd descriptor (its later lines). EOF: no more logins
  --console, --no-console, -C   show / do not show the console window (default: when a display exists)
  --console-stdin, --no-console-stdin   read console commands from stdin (default: when stdin is a terminal)
  --reload <pid>             Windows: the running renderer <pid> re-reads its configuration, as SIGHUP does
  --orphan-timeout <s>       an owned renderer off air exits this long after its editor left (default 60; 0 never)
  --with-editor[=<args>]     after READY, start obc-editor on this renderer as its owner (never restarted)
Outputs:
  --window[=<monitor>]       a window output (adds or edits output.window1)
  --fullscreen[=<monitor>]   the same in full screen
  --srt <url>                an SRT stream output (output.srt1; srt://host:port[?mode=caller|listener&latency=<us>])
  --rtmp <url>               an RTMP / RTMPS stream output (output.rtmp1; rtmp://host/app/key)
  --ndi[=<name>]             an NDI output (milestone O3)
  --no-outputs               no outputs from the file or the command line
  --list-monitors            the monitors (connector names, sizes, refresh rates)
  --list-encoders            probe NVENC / VAAPI / software encoders at the program format; what auto picks
  --check-ndi                (milestone O3)
Assets:
  --hub <user>@<host>[:<port>][/<server>]     asset server (password: OBC_GH_PASSWORD or hub.passwordFile)
  --offline                  no asset server
  --asset-dir <dir>          scenes from a folder of .vdb / .via closures
  --load <layer>:<scene>     put a scene on a layer at start (back|main|front or 0|1|2; repeatable)
  --start                    start the loaded scenes' directors
Process:
  --headless                 no display (QT_QPA_PLATFORM=offscreen; window outputs off)
  --log-level debug|info|warning|error, --log-file <file>, --stats <seconds>
  --version, --help
Benchmark (specs/output/testing.md OX§5.5):
  --bench --bench-scene <scene> [--bench-phase P1|P2] [--bench-seconds <n>] [--bench-warmup <s>] [--bench-out <dir>]
Exit codes: 0 clean shutdown, 2 configuration error, 3 port cannot be bound,
4 no usable GPU / renderer, 5 is no longer used (a failed hub login is retried in the background).
)";

#ifdef Q_OS_WIN
constexpr int kReloadSignal = -1; // no SIGHUP: a named event, set by `obc-renderer --reload <pid>`
std::function<void()> g_consoleStop;

std::wstring reloadEventName(qulonglong pid)
{
    return (QStringLiteral("Local\\obc-renderer-reload-") + QString::number(pid)).toStdWString();
}
#else
constexpr int kReloadSignal = SIGHUP;
int g_signalPipe[2] = {-1, -1};

void onSignal(int sig)
{
    const char c = char(sig);
    [[maybe_unused]] const ssize_t n = ::write(g_signalPipe[1], &c, 1);
}
#endif

struct Args {
    QStringList list;
    qsizetype i = 0;
    bool has() const { return i < list.size(); }
    // "--opt value" or "--opt=value".
    bool option(const QString &name, QString *value)
    {
        const QString &a = list[i];
        if (a == name) {
            if (i + 1 >= list.size())
                return false;
            *value = list[++i];
            return true;
        }
        if (a.startsWith(name + u'=')) {
            *value = a.mid(name.size() + 1);
            return true;
        }
        return false;
    }
};

int fail(const QString &message, int code)
{
    std::fprintf(stderr, "obc-renderer: %s\n", qPrintable(message));
    return code;
}

} // namespace

// --ready-fd / --hub-password-fd: a descriptor, or on Windows an inherited pipe
// handle, which has to become a descriptor first (the editor passes the value).
static int inheritedDescriptor(const QString &value, bool read)
{
#ifdef _WIN32
    return _open_osfhandle(value.toLongLong(), (read ? _O_RDONLY : _O_WRONLY) | _O_BINARY);
#else
    Q_UNUSED(read);
    return value.toInt();
#endif
}

#ifdef Q_OS_MACOS
// macOS naps a process with no visible window (App Nap): its timers and its GPU work are
// held back until a frame takes a second. The renderer draws for outputs and for an
// editor in another process, so it says so for as long as it runs. The system may still
// go to sleep when idle (NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical).
static void keepOutOfAppNap()
{
    using Send0 = id (*)(id, SEL);
    using SendActivity = id (*)(id, SEL, uint64_t, CFStringRef);
    const id info = reinterpret_cast<Send0>(objc_msgSend)(reinterpret_cast<id>(objc_getClass("NSProcessInfo")), sel_registerName("processInfo"));
    if (!info)
        return;
    const id activity = reinterpret_cast<SendActivity>(objc_msgSend)(info, sel_registerName("beginActivityWithOptions:reason:"),
                                                                     0x00EFFFFFull | 0xFF00000000ull, CFSTR("rendering the program"));
    if (activity)
        reinterpret_cast<Send0>(objc_msgSend)(activity, sel_registerName("retain")); // held until the process ends
}
#endif

int main(int argc, char **argv)
{
#ifdef Q_OS_MACOS
    keepOutOfAppNap();
#endif
    // Before anything writes: a vanished reader of stderr (an editor's pipe) or
    // a client socket must never end the renderer (SL§3.3, SP§1.4).
#ifndef Q_OS_WIN
    signal(SIGPIPE, SIG_IGN);
#endif
#ifdef Q_OS_WIN
    if (argc == 3 && QByteArrayView(argv[1]) == "--reload") {
        HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, reloadEventName(std::strtoull(argv[2], nullptr, 10)).c_str());
        if (!e) {
            std::fprintf(stderr, "obc-renderer: no renderer with pid %s\n", argv[2]);
            return 1;
        }
        SetEvent(e);
        CloseHandle(e);
        return 0;
    }
#endif
    // The command line is read before the QGuiApplication: --headless selects the platform.
    Args a;
    for (int i = 1; i < argc; ++i)
        a.list << QString::fromLocal8Bit(argv[i]);
    QString configPath;
    int instance = 1;
    bool listEncoders = false;
    bool headless = false, printConfig = false, listMonitors = false, noOutputs = false, hubGiven = false;
    QString hubPasswordArg, hubLoginArg;
    QList<QPair<QString, QString>> sets; // in order
    LaunchOptions launch;
    launch.withEditor = QStringLiteral("-");
    for (a.i = 0; a.has(); ++a.i) {
        const QString &arg = a.list[a.i];
        QString v;
        if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
            std::fputs(kHelp, stdout);
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            std::printf("obc-renderer %s (Integra OBC)\n", OBC_APP_VERSION);
            return 0;
        }
        if (arg == QLatin1String("--help-config")) {
            std::fputs(qPrintable(RendererConfig::describeKeys()), stdout);
            return 0;
        }
        if (arg == QLatin1String("--list-formats")) {
            std::fputs(qPrintable(obc::program::VideoFormat::knownIds().join(u'\n') + u'\n'), stdout);
            return 0;
        }
        if (arg == QLatin1String("--list-encoders")) {
            listEncoders = true;
            continue;
        }
        if (arg == QLatin1String("--check-ndi"))
            return fail(QStringLiteral("the NDI output (runtime search) comes with milestone O3"), 0);
        if (a.option(QStringLiteral("--config"), &v))
            configPath = v;
        else if (a.option(QStringLiteral("--instance"), &v))
            instance = v.toInt();
        else if (a.option(QStringLiteral("--mode"), &v))
            sets << qMakePair(QStringLiteral("process.mode"), v);
        else if (a.option(QStringLiteral("--gui-port"), &v))
            sets << qMakePair(QStringLiteral("gui.port"), v);
        else if (a.option(QStringLiteral("--gui-binary-port"), &v))
            sets << qMakePair(QStringLiteral("gui.binaryPort"), v);
        else if (a.option(QStringLiteral("--gui-listen"), &v))
            sets << qMakePair(QStringLiteral("gui.listen"), v);
        else if (a.option(QStringLiteral("--ready-fd"), &v))
            launch.readyFd = inheritedDescriptor(v, false);
        else if (a.option(QStringLiteral("--owner-pid"), &v))
            launch.ownerPid = v.toLongLong();
        else if (a.option(QStringLiteral("--hub-password-fd"), &v)) {
            hubPasswordArg = v;
            launch.hubPasswordFd = v == hubLoginArg && launch.hubLoginFd >= 0 ? launch.hubLoginFd : inheritedDescriptor(v, true);
        } else if (a.option(QStringLiteral("--hub-login-fd"), &v)) {
            // The same pipe as --hub-password-fd: one descriptor (on Windows one CRT
            // descriptor per handle, or closing one would close the other's handle).
            hubLoginArg = v;
            launch.hubLoginFd = v == hubPasswordArg && launch.hubPasswordFd >= 0 ? launch.hubPasswordFd : inheritedDescriptor(v, true);
        }
        else if (arg == QLatin1String("--console"))
            launch.console = true;
        else if (arg == QLatin1String("--no-console") || arg == QLatin1String("-C"))
            launch.console = false;
        else if (arg == QLatin1String("--console-stdin"))
        {
            launch.consoleStdin = true;
            launch.consoleStdinForced = true;
        }
        else if (arg == QLatin1String("--no-console-stdin"))
            launch.consoleStdin = false;
        else if (arg == QLatin1String("--with-editor"))
            launch.withEditor = QString();
        else if (arg.startsWith(QLatin1String("--with-editor=")))
            launch.withEditor = arg.section(u'=', 1);
        else if (a.option(QStringLiteral("--orphan-timeout"), &v))
            sets << qMakePair(QStringLiteral("process.orphanTimeout"), v);
        else if (a.option(QStringLiteral("--set"), &v))
            sets << qMakePair(v.section(u'=', 0, 0), v.section(u'=', 1));
        else if (a.option(QStringLiteral("--port"), &v))
            sets << qMakePair(QStringLiteral("communication.port"), v);
        else if (arg == QLatin1String("--no-mux")) {
            // O5§7.1: closes 50007–50010.
            for (const char *k : {"mux.isolatedPort", "mux.sharedPort", "mux.fixedPort", "preview.port", "communication.gfxPort"})
                sets << qMakePair(QLatin1String(k), QStringLiteral("none"));
        } else if (a.option(QStringLiteral("--feedback-port"), &v))
            sets << qMakePair(QStringLiteral("feedback.port"), v);
        else if (a.option(QStringLiteral("--listen"), &v))
            sets << qMakePair(QStringLiteral("communication.listen"), v);
        else if (a.option(QStringLiteral("--format"), &v))
            sets << qMakePair(QStringLiteral("program.format"), v);
        else if (a.option(QStringLiteral("--clock"), &v))
            sets << qMakePair(QStringLiteral("program.clock"), v);
        else if (arg == QLatin1String("--window") || arg.startsWith(QLatin1String("--window=")) || arg == QLatin1String("--fullscreen")
                 || arg.startsWith(QLatin1String("--fullscreen="))) {
            const bool full = arg.startsWith(QLatin1String("--fullscreen"));
            sets << qMakePair(QStringLiteral("output.window1.type"), QStringLiteral("window"));
            sets << qMakePair(QStringLiteral("output.window1.fullscreen"), full ? QStringLiteral("true") : QStringLiteral("false"));
            if (arg.contains(u'='))
                sets << qMakePair(QStringLiteral("output.window1.monitor"), arg.section(u'=', 1));
        } else if (arg == QLatin1String("--ndi") || arg.startsWith(QLatin1String("--ndi="))) {
            sets << qMakePair(QStringLiteral("output.ndi.type"), QStringLiteral("ndi"));
            if (arg.contains(u'='))
                sets << qMakePair(QStringLiteral("output.ndi.name"), arg.section(u'=', 1));
        } else if (a.option(QStringLiteral("--srt"), &v)) {
            sets << qMakePair(QStringLiteral("output.srt1.type"), QStringLiteral("srt")) << qMakePair(QStringLiteral("output.srt1.url"), v);
        } else if (a.option(QStringLiteral("--rtmp"), &v)) {
            sets << qMakePair(QStringLiteral("output.rtmp1.type"), QStringLiteral("rtmp")) << qMakePair(QStringLiteral("output.rtmp1.url"), v);
        } else if (arg == QLatin1String("--no-outputs"))
            noOutputs = true;
        else if (a.option(QStringLiteral("--hub"), &v)) {
            // <user>@<host>[:<port>][/<server>]
            hubGiven = true;
            const QString user = v.section(u'@', 0, 0);
            QString rest = v.section(u'@', 1);
            const QString server = rest.contains(u'/') ? rest.section(u'/', 1) : QString();
            rest = rest.section(u'/', 0, 0);
            sets << qMakePair(QStringLiteral("hub.user"), user) << qMakePair(QStringLiteral("hub.host"), rest.section(u':', 0, 0));
            if (rest.contains(u':'))
                sets << qMakePair(QStringLiteral("hub.port"), rest.section(u':', 1));
            if (!server.isEmpty())
                sets << qMakePair(QStringLiteral("hub.server"), server);
            sets << qMakePair(QStringLiteral("hub.offline"), QStringLiteral("false"));
        } else if (arg == QLatin1String("--offline"))
            sets << qMakePair(QStringLiteral("hub.offline"), QStringLiteral("true"));
        else if (a.option(QStringLiteral("--asset-dir"), &v))
            sets << qMakePair(QStringLiteral("assets.dir"), v);
        else if (a.option(QStringLiteral("--load"), &v))
            launch.loads << v;
        else if (arg == QLatin1String("--start"))
            launch.start = true;
        else if (arg == QLatin1String("--headless"))
            headless = true;
        else if (a.option(QStringLiteral("--log-level"), &v))
            sets << qMakePair(QStringLiteral("log.level"), v);
        else if (a.option(QStringLiteral("--log-file"), &v))
            sets << qMakePair(QStringLiteral("log.file"), v);
        else if (a.option(QStringLiteral("--stats"), &v))
            sets << qMakePair(QStringLiteral("log.stats"), v);
        else if (arg == QLatin1String("--print-config"))
            printConfig = true;
        else if (arg == QLatin1String("--list-monitors"))
            listMonitors = true;
        else if (arg == QLatin1String("--bench"))
            launch.bench = true;
        else if (a.option(QStringLiteral("--bench-scene"), &v))
            launch.benchScene = v;
        else if (a.option(QStringLiteral("--bench-phase"), &v))
            launch.benchPhase = v;
        else if (a.option(QStringLiteral("--bench-seconds"), &v))
            launch.benchSeconds = v.toInt();
        else if (a.option(QStringLiteral("--bench-warmup"), &v))
            launch.benchWarmup = v.toInt();
        else if (a.option(QStringLiteral("--bench-out"), &v))
            launch.benchOut = v;
        else if (a.option(QStringLiteral("--capture-frames"), &v))
            launch.captureFrames = v.toInt();
        else
            return fail(QStringLiteral("unknown option %1 (see --help)").arg(arg), 2);
    }

    // On Windows the offscreen platform has neither OpenGL nor Vulkan, and a session
    // always has a display: --headless = the normal platform, no outputs.
#if defined(Q_OS_MACOS)
    // macOS has no DISPLAY: the window server is always there for a logged-in user.
    if (!listMonitors && headless) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
#elif !defined(Q_OS_WIN)
    // OO§6.3: headless with --headless or without a display.
    if (!listMonitors && (headless || (qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY")))) {
        headless = true;
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
#endif
    // NVIDIA's Wayland WSI uses explicit sync; Qt's own surface commits on the
    // GUI thread race with the render thread's presents and end the connection
    // ("explicit sync is used, but no acquire point is set", QUESTIONS O-I12).
    // Implicit sync is what the compositor used before; the driver's own switch.
    if (qEnvironmentVariableIsEmpty("__NV_DISABLE_EXPLICIT_SYNC"))
        qputenv("__NV_DISABLE_EXPLICIT_SYNC", "1");
    // Qt Widgets for the console window (SC§2); the offscreen platform serves headless runs.
#ifdef _WIN32
    // The event loops of the command, view and interpreter threads wait on the system
    // timer: at its default 15.6 ms a command's round trip takes tens of milliseconds.
    ::timeBeginPeriod(1);
#endif
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("obc-renderer"));
    QCoreApplication::setOrganizationName(QStringLiteral("Integra"));
    QCoreApplication::setApplicationVersion(QStringLiteral(OBC_APP_VERSION));
    // Every window (console, outputs) shows the desktop entry's icon, the same file.
    QApplication::setDesktopFileName(QStringLiteral("fun.integra.obc-renderer"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/obc-renderer.svg")));
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        headless = true;

    if (listMonitors) {
        std::fputs(qPrintable(obc::output::describeScreens()), stdout);
        return 0;
    }

    // Defaults < file < command line (OO§6.1, §6.2).
    RendererConfig config;
    const QString path = configPath.isEmpty() ? RendererConfig::defaultPath(instance) : configPath;
    QString e;
    if (!configPath.isEmpty() || QFileInfo::exists(path)) {
        if (!config.loadFile(path, &e))
            return fail(e, 2);
        launch.configPath = path;
    }
    if (noOutputs)
        for (const QString &id : config.outputIds())
            config.removeOutput(id);
    for (const auto &[k, v] : std::as_const(sets))
        if (!config.set(k, v, &e))
            return fail(e, 2);
    for (const QString &id : config.outputIds())
        if (config.outputValue(id, QStringLiteral("type")).isEmpty())
            return fail(QStringLiteral("output.%1.type is missing (window, ndi, srt or rtmp)").arg(id), 2);
    if (listEncoders) {
        // OO§6.2: what `auto` would pick at the configured program format.
        const auto fmt = obc::program::VideoFormat::fromId(config.value(QStringLiteral("program.format")));
        std::fputs(qPrintable(obc::output::StreamOutput::probeEncoders(*fmt)), stdout);
        return 0;
    }
    if (printConfig) {
        std::fputs(qPrintable(config.toIni()), stdout);
        return 0;
    }
    launch.headless = headless;
    launch.instance = instance;
    if (launch.hubPasswordFd >= 0 && !hubGiven)
        return fail(QStringLiteral("--hub-password-fd needs --hub"), 2);

    // The console core (SC§6, §7): rings, the console thread, stderr / journal,
    // the rotated log file (default $XDG_STATE_HOME/obc/logs/obc-renderer-<n>.log),
    // the Qt message handler, the crash handler (SL§6.1).
    {
        obc::console::Options co;
        const QString level = config.value(QStringLiteral("log.level"));
        co.streamLevel = co.fileLevel = level == QLatin1String("debug") ? obc::console::Level::Debug
                                      : level == QLatin1String("warning") ? obc::console::Level::Warning
                                      : level == QLatin1String("error") ? obc::console::Level::Error
                                                                          : obc::console::Level::Info;
        QString logFile = config.value(QStringLiteral("log.file"));
        if (logFile.isEmpty())
            logFile = obc::console::Log::defaultStateDir()
                    + (instance <= 1 ? QStringLiteral("/logs/obc-renderer.log") : QStringLiteral("/logs/obc-renderer-%1.log").arg(instance));
        else if (logFile == QLatin1String("off"))
            logFile.clear();
        co.logFile = logFile;
        co.fileCommands = config.value(QStringLiteral("communication.log")) == QLatin1String("all");
        co.scrollbackLines = config.number(QStringLiteral("console.scrollback"));
        co.maxLineBytes = config.number(QStringLiteral("console.maxLineBytes"));
        co.traceSize = config.number(QStringLiteral("console.traceSize"));
        co.showCommands = config.flag(QStringLiteral("console.showCommands"));
        co.showInternal = config.flag(QStringLiteral("console.showInternal"));
        co.showBroadcasts = config.flag(QStringLiteral("console.showBroadcasts"));
        co.originalCommandFormat = config.value(QStringLiteral("console.commandFormat")) != QLatin1String("extended");
        co.instanceName = QString::number(instance);
        co.stateDir = obc::console::Log::defaultStateDir();
        obc::console::Log::instance().start(co);
        obc::console::Log::instance().installCrashHandler();
    }
    for (const QString &w : config.warnings())
        obc::console::warning(obc::console::Kind::System, QStringLiteral("configuration: %1").arg(w));
    obc::console::info(obc::console::Kind::System, QStringLiteral("obc-renderer %1 %2 %3").arg(QStringLiteral(OBC_APP_VERSION),
                                                                                              launch.configPath.isEmpty() ? QStringLiteral("(no configuration file)") : launch.configPath,
                                                                                              headless ? QStringLiteral("headless") : QGuiApplication::platformName()));

    // SIGTERM / SIGINT stop cleanly within 5 s; SIGHUP re-reads the configuration (OO§6.3, §6.5).
#ifndef Q_OS_WIN
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_signalPipe) == 0) {
        struct sigaction sa {};
        sa.sa_handler = onSignal;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        sigaction(SIGTERM, &sa, nullptr);
        sigaction(SIGINT, &sa, nullptr);
        sigaction(SIGHUP, &sa, nullptr);
    }
    signal(SIGPIPE, SIG_IGN);
#endif

    int rc = 0;
    {
        RendererApp renderer(config, launch);
        auto onStopSignal = [&renderer](int c) {
            if (c == kReloadSignal) {
                renderer.reload();
                return;
            }
            obc::console::info(obc::console::Kind::System, QStringLiteral("signal %1: shutting down").arg(int(c)));
            // A hard exit if the clean shutdown does not finish in 5 s.
            std::thread([] {
                std::this_thread::sleep_for(std::chrono::seconds(5));
                std::fprintf(stderr, "obc-renderer: shutdown did not finish in 5 s, exiting\n");
                std::_Exit(1);
            }).detach();
            renderer.requestStop(); // also ends the start-up loops (hub login retries)
            QCoreApplication::exit(0);
        };
#ifdef Q_OS_WIN
        // Ctrl+C, the end of the console, and the WM_CLOSE thread message of
        // QProcess::terminate(). The reload of SIGHUP is a named event of this process.
        struct CloseMessageFilter : QAbstractNativeEventFilter {
            bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
            {
                const MSG *m = static_cast<const MSG *>(message);
                if (m->message != WM_CLOSE || m->hwnd)
                    return false;
                g_consoleStop();
                return true;
            }
        } closeFilter;
        app.installNativeEventFilter(&closeFilter);
        HANDLE reloadEvent = CreateEventW(nullptr, FALSE, FALSE, reloadEventName(GetCurrentProcessId()).c_str());
        QWinEventNotifier reloadNotifier(reloadEvent);
        QObject::connect(&reloadNotifier, &QWinEventNotifier::activated, &app, [onStopSignal] { onStopSignal(kReloadSignal); });
        g_consoleStop = [&app, onStopSignal] {
            QMetaObject::invokeMethod(&app, [onStopSignal] { onStopSignal(SIGTERM); }, Qt::QueuedConnection);
        };
        SetConsoleCtrlHandler([](DWORD) -> BOOL {
            if (g_consoleStop)
                g_consoleStop();
            return TRUE;
        }, TRUE);
#else
        auto *notifier = new QSocketNotifier(g_signalPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(notifier, &QSocketNotifier::activated, &app, [onStopSignal] {
            char c = 0;
            if (::read(g_signalPipe[0], &c, 1) == 1)
                onStopSignal(c);
        });
#endif
        rc = renderer.start();
        if (rc == 0 && !renderer.stopRequested())
            rc = app.exec();
        renderer.shutdown();
#ifdef Q_OS_WIN
        app.removeNativeEventFilter(&closeFilter);
        SetConsoleCtrlHandler(nullptr, FALSE);
        g_consoleStop = nullptr;
        reloadNotifier.setEnabled(false);
        CloseHandle(reloadEvent);
#endif
        if (rc == 0)
            rc = renderer.exitCode();
    }
    obc::console::info(obc::console::Kind::System, QStringLiteral("obc-renderer: exit %1").arg(rc));
    obc::console::Log::instance().stop();
    return rc;
}
