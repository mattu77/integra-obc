#include "RendererApp.h"

#include "GuiController.h"
#include "console/Console.h"
#include "console/ConsoleCommands.h"
#include "console/ConsoleWindow.h"
#include "livein/ClipControl.h"
#include "livein/ClipPlayers.h"
#include "livein/LiveSources.h"
#include "native/LiveInputControl.h"
#include "render/LiveInputs.h"
#include "native/AssetStore.h"
#include "native/Interpreter.h"
#include "native/Memory.h"
#include "output/DisplayOutput.h"
#include "output/DrmLease.h"
#include "output/StreamOutput.h"
#include "output/WindowOutput.h"
#include "program/ProgramChannel.h"
#include "render/RtDevice.h"
#include "program/Feedback.h"
#include "program/ProgramController.h"
#include "program/Realtime.h"
#include "server/BinaryServer.h"
#include "server/CommandServer.h"
#include "program/GfxPorts.h"
#include "server/ShmServer.h"
#include "viewservice/ViewService.h"

#include "gh/AssetServerClient.h"
#include "gh/GhAsset.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QOffscreenSurface>
#include <QSurfaceFormat>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QSysInfo>
#include <QThread>
#include <QTimer>

#include <rhi/qrhi.h>

#include <optional>

#include <unistd.h>

#include <thread>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace obc::renderer {

Q_LOGGING_CATEGORY(lcApp, "obc.renderer")
Q_LOGGING_CATEGORY(lcStats, "obc.stats")

namespace con = obc::console;

namespace {

const char *const kLayerWords[] = {"BACK_LAYER", "MAIN_LAYER", "FRONT_LAYER"};
const char *const kSceneWords[] = {"BACK_SCENE", "MAIN_SCENE", "FRONT_SCENE"};

int layerIndex(const QString &word)
{
    const QString w = word.toLower();
    if (w == QLatin1String("back") || w == QLatin1String("0"))
        return 0;
    if (w == QLatin1String("main") || w == QLatin1String("1") || w == QLatin1String("middle"))
        return 1;
    if (w == QLatin1String("front") || w == QLatin1String("2"))
        return 2;
    return -1;
}

double processCpuSeconds()
{
#ifdef Q_OS_WIN
    FILETIME created, ended, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user))
        return 0;
    const auto secs = [](const FILETIME &t) { return double((quint64(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e7; };
    return secs(kernel) + secs(user);
#else
    QFile f(QStringLiteral("/proc/self/stat"));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const QByteArray s = f.readAll();
    const qsizetype close = s.lastIndexOf(')');
    const QList<QByteArray> fields = s.mid(close + 2).split(' ');
    // Fields after the command: state(0) … utime(11) stime(12).
    const double ticks = double(sysconf(_SC_CLK_TCK));
    return fields.size() > 12 ? (fields[11].toDouble() + fields[12].toDouble()) / ticks : 0;
#endif
}

QString run(const QString &program, const QStringList &args)
{
    QProcess p;
    p.start(program, args);
    if (!p.waitForFinished(3000))
        return {};
    return QString::fromLocal8Bit(p.readAllStandardOutput()).trimmed();
}

QString readText(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromLatin1(f.readAll()).trimmed() : QString();
}

// OO§5.1: an [output.<id>] section of type srt / rtmp; false with `error` on a value the
// key table cannot check (container and alpha are fixed per protocol).
bool streamConfig(const RendererConfig &c, const QString &id, output::StreamConfig *s, QString *error)
{
    auto v = [&](const char *k) { return c.outputValue(id, QLatin1String(k)).trimmed(); };
    const bool srt = v("type") == QLatin1String("srt");
    s->id = id;
    s->protocol = srt ? output::StreamConfig::Protocol::Srt : output::StreamConfig::Protocol::Rtmp;
    s->url = v("url");
    s->codec = v("codec").isEmpty() ? QStringLiteral("h264") : v("codec");
    s->encoder = v("encoder").isEmpty() ? QStringLiteral("auto") : v("encoder");
    if (!v("bitrate").isEmpty())
        output::StreamConfig::parseBitrate(v("bitrate"), &s->bitrate);
    output::StreamConfig::parseGop(v("gop").isEmpty() ? QStringLiteral("2s") : v("gop"), &s->gopSeconds, &s->gopFrames);
    s->bframes = v("bframes").toInt();
    s->preset = v("preset");
    s->audio = v("audio") == QLatin1String("silent") ? output::StreamConfig::Audio::Silent
             : v("audio") == QLatin1String("none")   ? output::StreamConfig::Audio::None
                                                     : output::StreamConfig::Audio::Default;
    s->signal = v("signal") == QLatin1String("key")      ? program::OutputRequest::Signal::Key
              : v("fill") == QLatin1String("unshaped") ? program::OutputRequest::Signal::FillUnshaped
                                                       : program::OutputRequest::Signal::Fill;
    s->interlaced = c.flag(QStringLiteral("output.%1.interlaced").arg(id));
    s->passphraseFile = v("passphraseFile");
    s->vaapiDevice = v("vaapiDevice");
    s->enabled = c.flag(QStringLiteral("output.%1.enabled").arg(id));
    const QString container = v("container");
    if (!container.isEmpty() && container != (srt ? QLatin1String("mpegts") : QLatin1String("flv"))) {
        *error = QStringLiteral("container is fixed: %1 for %2").arg(srt ? QStringLiteral("mpegts") : QStringLiteral("flv"), v("type"));
        return false;
    }
    if (c.flag(QStringLiteral("output.%1.alpha").arg(id))) {
        *error = QStringLiteral("alpha = true: streams carry no alpha (OO§5.1)");
        return false;
    }
    if (!srt && !s->passphraseFile.isEmpty()) {
        *error = QStringLiteral("passphraseFile is an SRT key");
        return false;
    }
    return true;
}

output::WindowConfig windowConfig(const RendererConfig &c, const QString &id)
{
    output::WindowConfig w;
    w.id = id;
    w.monitor = c.outputValue(id, QStringLiteral("monitor"));
    w.fullscreen = c.flag(QStringLiteral("output.%1.fullscreen").arg(id));
    const QStringList g = c.outputValue(id, QStringLiteral("geometry")).split(u',', Qt::SkipEmptyParts);
    if (g.size() == 4)
        w.geometry = QRect(g[0].toInt(), g[1].toInt(), g[2].toInt(), g[3].toInt());
    w.title = c.outputValue(id, QStringLiteral("title"));
    const QString scale = c.outputValue(id, QStringLiteral("scale"));
    w.scale = scale == QLatin1String("1:1") ? output::WindowConfig::Scale::OneToOne
            : scale == QLatin1String("stretch") ? output::WindowConfig::Scale::Stretch
                                                : output::WindowConfig::Scale::Fit;
    w.vsync = c.flag(QStringLiteral("output.%1.vsync").arg(id));
    const QString cm = c.outputValue(id, QStringLiteral("clockMaster"));
    w.clockMaster = cm == QLatin1String("yes") ? output::WindowConfig::ClockMaster::Yes
                  : cm == QLatin1String("no") ? output::WindowConfig::ClockMaster::No
                                              : output::WindowConfig::ClockMaster::Auto;
    w.keyPreview = c.flag(QStringLiteral("output.%1.keyPreview").arg(id));
    w.hideCursor = c.flag(QStringLiteral("output.%1.hideCursor").arg(id));
    w.enabled = c.flag(QStringLiteral("output.%1.enabled").arg(id));
    return w;
}

// The console's command hook for one server channel (SC§3): every ERROR reply
// as the two `error` lines, and — only when the console shows commands or the
// file wants them (one atomic load) — the request / reply lines and the trace.
server::CommandServer::TraceHook traceHook(con::Channel channel)
{
    return [channel](const server::CommandServer::CommandTrace &t) {
        if (con::commandsWanted()) {
            con::CommandEvent e;
            e.channel = channel;
            e.client = quint32(t.client);
            e.id = QString::fromUtf8(t.id);
            e.silent = t.silent;
            e.request = t.command;
            e.reply = t.payload;
            e.error = t.error;
            e.durationUs = t.durationNs / 1000;
            con::traceCommand(e);
        }
        if (t.error)
            con::commandFailed(channel, quint32(t.client), t.command, t.payload.section(QLatin1String(" > : "), 1));
    };
}

} // namespace

RendererApp::RendererApp(const RendererConfig &config, const LaunchOptions &options, QObject *parent)
    : QObject(parent), m_config(config), m_options(options)
{
    m_main = new QObject; // lives on the thread that made us (the main thread)
}

RendererApp::~RendererApp()
{
    if (m_encoderProbeThread.joinable())
        m_encoderProbeThread.join();
    shutdown();
    delete m_main;
}

// --- main-thread side ------------------------------------------------------------------------------

int RendererApp::callCore(std::function<int()> step)
{
    // Runs `step` on the interpreter thread while this (main) thread keeps
    // processing events, so the step may create windows here (runOnMain).
    // Waits for this step only: QCoreApplication::exit() (SIGTERM, MAIN EXIT)
    // ends every running event loop, which must not end the wait early, and a
    // late step's completion must not be taken for a later one's (each call has
    // its own state).
    struct State {
        std::atomic<bool> done{false};
        int result = 0;
    };
    auto st = std::make_shared<State>();
    QObject *main = m_main;
    QMetaObject::invokeMethod(this, [step, st, main] {
        st->result = step();
        st->done.store(true);
        QMetaObject::invokeMethod(main, [] {}, Qt::QueuedConnection); // wakes the main thread
    }, Qt::QueuedConnection);
    while (!st->done.load())
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    return st->result;
}

void RendererApp::runOnMain(std::function<void()> fn)
{
    if (QThread::currentThread() == m_main->thread()) {
        fn();
        return;
    }
    QMetaObject::invokeMethod(m_main, fn, Qt::BlockingQueuedConnection);
}

void RendererApp::requestExit()
{
    // Any thread: the application's loop ends on the main thread (OO§6.3).
    requestStop();
    QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(0); }, Qt::QueuedConnection);
}

int RendererApp::start()
{
    if (QScreen *s = QGuiApplication::primaryScreen())
        m_screenPixels = s->size() * s->devicePixelRatio();
    m_thread = new QThread;
    m_thread->setObjectName(QStringLiteral("obc-interpreter"));
    moveToThread(m_thread);
    m_thread->start();
    const int rc = callCore([this] { return startCore(); });
    m_exitCode = rc;
    if (rc != 0 || m_stopRequested)
        return rc;
    setupConsole();
    if (m_options.withEditor != QLatin1String("-"))
        startEditor();
    if (!m_options.docShots.isEmpty())
        QTimer::singleShot(1500, m_console.get(), [this] { saveDocShots(); });
    return 0;
}

void RendererApp::shutdown()
{
    if (m_down)
        return;
    m_down = true;
    if (m_stdin) {
        delete m_stdin;
        m_stdin = nullptr;
    }
    m_console.reset();
    if (m_thread && m_thread->isRunning()) {
        callCore([this] {
            shutdownCore();
            return 0;
        });
        m_thread->quit();
        m_thread->wait();
    }
    if (m_thread) {
        delete m_thread;
        m_thread = nullptr;
        moveToThread(QThread::currentThread()); // the interpreter thread is gone: we are plain again
    }
}

void RendererApp::reload()
{
    if (m_thread && m_thread->isRunning())
        callCore([this] {
            reloadCore();
            return 0;
        });
}

void RendererApp::setupConsole()
{
    // SC§2.1 / SC§7: the window when a display exists and it is wanted; the
    // input line on stdin in a terminal; always the hooks of the console commands.
    con::Hooks hooks;
    QPointer<GuiController> gui = m_gui.get();
    hooks.send = [gui](const QString &command, bool silent, std::function<void(const QString &, bool)> done) {
        if (!gui) {
            if (done)
                done(QStringLiteral("ERROR <%1 > : renderer is shutting down").arg(command), true);
            return;
        }
        QMetaObject::invokeMethod(gui.data(), [gui, command, silent, done] {
            if (gui)
                gui->runConsoleCommand(command, silent, done);
        }, Qt::QueuedConnection);
    };
    hooks.showCommands = [gui](bool on) {
        if (gui)
            QMetaObject::invokeMethod(gui.data(), [gui, on] {
                if (gui)
                    gui->runConsoleCommand(QStringLiteral("MAIN SHOW_COMMANDS %1").arg(on ? 1 : 0), true, {});
            }, Qt::QueuedConnection);
    };
    auto stats = m_stats;
    hooks.stats = [stats] {
        QMutexLocker lock(&stats->mutex);
        return stats->last.isEmpty() ? QStringLiteral("no statistics yet (log.stats)") : stats->last;
    };
    hooks.onAir = [this] { return !m_editMode.load(); };
    hooks.quit = [this] { requestExit(); };

    const bool display = !m_options.headless && QGuiApplication::platformName() != QLatin1String("offscreen")
                      && QGuiApplication::platformName() != QLatin1String("minimal");
    // --doc-shots: the window on the offscreen platform too (the manual's pictures).
    if ((m_options.console && m_config.flag(QStringLiteral("console.show")) && display) || !m_options.docShots.isEmpty()) {
        con::WindowSettings ws;
        ws.instance = m_options.instance;
        ws.title = m_config.value(QStringLiteral("console.title"));
        ws.theme = m_config.value(QStringLiteral("console.theme"));
        const QStringList tb = m_config.value(QStringLiteral("console.textBackground")).split(u',');
        if (tb.size() == 3)
            ws.textBackground = QColor(tb[0].trimmed().toInt(), tb[1].trimmed().toInt(), tb[2].trimmed().toInt());
        ws.font = m_config.value(QStringLiteral("console.font"));
        ws.onTop = m_config.flag(QStringLiteral("console.onTop"));
        ws.showOnError = m_config.flag(QStringLiteral("console.showOnError"));
        ws.historyFile = con::Log::defaultStateDir() + QStringLiteral("/console-history-%1").arg(m_options.instance);
        m_console = std::make_unique<con::ConsoleWindow>(ws, hooks);
        m_console->setMode(m_editMode ? QStringLiteral("EDIT") : QStringLiteral("ON AIR"));
        m_console->setShowInternal(m_config.flag(QStringLiteral("console.showInternal")));
        m_console->setShowBroadcasts(m_config.flag(QStringLiteral("console.showBroadcasts")));
        {
            // SC§9 console.level: the window's level threshold at start.
            const QString lv = m_config.value(QStringLiteral("console.level"));
            m_console->setLevelThreshold(lv == QLatin1String("trace") ? con::Level::Trace : lv == QLatin1String("debug") ? con::Level::Debug
                                         : lv == QLatin1String("warning") ? con::Level::Warning : lv == QLatin1String("error") ? con::Level::Error
                                                                                                                                : con::Level::Info);
        }
        if (m_config.flag(QStringLiteral("console.showCommands")))
            m_console->showCommands(true);
        else
            m_console->show();
        con::info(con::Kind::System, QStringLiteral("console window shown (theme %1, %2 x %3 cells)").arg(ws.theme.isEmpty() ? QStringLiteral("dark") : ws.theme)
                                         .arg(ws.columns).arg(ws.rows));
        // Test hook (SA19 checks under a private virtual compositor): a PNG of the
        // console window itself after 2 s; never a screen capture.
        if (const QString shot = qEnvironmentVariable("OBC_CONSOLE_SCREENSHOT"); !shot.isEmpty())
            QTimer::singleShot(2000, m_console.get(), [this, shot] {
                m_console->grab().save(shot);
                con::info(con::Kind::System, QStringLiteral("console window grabbed to %1").arg(shot));
            });
    }
#ifdef Q_OS_WIN
    // A socket notifier does not work on a console or a pipe, so a thread reads. This program
    // has no console of its own: `--console-stdin` attaches to the terminal it started from.
    // A pipe counts only with `--console-stdin`: the default is "when stdin is a terminal".
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    bool console = in && in != INVALID_HANDLE_VALUE && GetConsoleMode(in, &mode);
    if (!console && m_options.consoleStdinForced && GetFileType(in) != FILE_TYPE_PIPE && AttachConsole(ATTACH_PARENT_PROCESS)) {
        in = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        console = in != INVALID_HANDLE_VALUE;
    }
    const bool pipe = !console && m_options.consoleStdinForced && GetFileType(in) == FILE_TYPE_PIPE;
    if (m_options.consoleStdin && (console || pipe)) {
        m_stdinCommands = std::make_unique<con::Commands>(hooks);
        std::thread([this, in, console] {
            QByteArray pending;
            for (;;) {
                DWORD n = 0;
                if (console) {
                    wchar_t w[1024];
                    if (!ReadConsoleW(in, w, 1024, &n, nullptr) || n == 0)
                        return;
                    pending += QString::fromWCharArray(w, int(n)).toUtf8();
                } else {
                    char buf[4096];
                    if (!ReadFile(in, buf, sizeof buf, &n, nullptr) || n == 0)
                        return; // EOF: the terminal is gone
                    pending.append(buf, qsizetype(n));
                }
                for (qsizetype nl; (nl = pending.indexOf('\n')) >= 0; pending.remove(0, nl + 1)) {
                    const QString line = QString::fromUtf8(pending.left(nl)).trimmed();
                    if (!line.isEmpty())
                        QMetaObject::invokeMethod(qApp, [this, line] {
                            if (m_stdinCommands)
                                m_stdinCommands->execute(line);
                        }, Qt::QueuedConnection);
                }
            }
        }).detach(); // blocked in a read until the process ends
    }
#else
    if (m_options.consoleStdin && ::isatty(0)) {
        m_stdinCommands = std::make_unique<con::Commands>(hooks);
        m_stdin = new QSocketNotifier(0, QSocketNotifier::Read, m_main);
        connect(m_stdin, &QSocketNotifier::activated, m_main, [this] {
            char buf[4096];
            const ssize_t n = ::read(0, buf, sizeof buf - 1);
            if (n <= 0) {
                m_stdin->setEnabled(false); // EOF: the terminal is gone
                return;
            }
            for (const QByteArray &l : QByteArray(buf, int(n)).split('\n'))
                if (!l.trimmed().isEmpty())
                    m_stdinCommands->execute(QString::fromUtf8(l));
        });
    }
#endif
}

void RendererApp::startEditor()
{
    // SL§3.4: `--with-editor` starts obc-editor once (never restarted, SD6) and
    // makes it the owner.
#ifdef Q_OS_WIN
    QString exe = QCoreApplication::applicationDirPath() + QStringLiteral("/obc-editor.exe");
#else
    QString exe = QCoreApplication::applicationDirPath() + QStringLiteral("/obc-editor");
#endif
    if (!QFileInfo(exe).isExecutable())
        exe = QStandardPaths::findExecutable(QStringLiteral("obc-editor"));
    if (exe.isEmpty()) {
        con::error(con::Kind::System, QStringLiteral("--with-editor: obc-editor not found next to obc-renderer or in PATH"));
        return;
    }
    QStringList args{QStringLiteral("--engine"), QStringLiteral("127.0.0.1:%1").arg(m_guiServer ? m_guiServer->port() : 6999),
                     QStringLiteral("--renderer-owned-by-me")};
    args << m_options.withEditor.split(u' ', Qt::SkipEmptyParts);
    qint64 pid = 0;
    if (!QProcess::startDetached(exe, args, QString(), &pid)) {
        con::error(con::Kind::System, QStringLiteral("--with-editor: cannot start %1").arg(exe));
        return;
    }
    con::info(con::Kind::System, QStringLiteral("started %1 (pid %2) as the owner of this renderer").arg(exe).arg(pid));
    QPointer<GuiController> gui = m_gui.get();
    QMetaObject::invokeMethod(gui.data(), [gui, pid] {
        if (gui)
            gui->setOwnerPid(pid);
    }, Qt::QueuedConnection);
}

// --- interpreter-thread side ------------------------------------------------------------------------

int RendererApp::connectAssets()
{
    gh::setSaveAsViz(m_config.flag(QStringLiteral("hub.saveAsViz"))); // V§5.6
    const QString dir = m_config.value(QStringLiteral("assets.dir"));
    if (!dir.isEmpty()) {
        // A local folder of .vdb / .via closures (tests, OO§6.1): folders as hub
        // folders; the store mirrors saves back into it (SM§4.1's shared store).
        auto mem = std::make_shared<native::MemoryAssetStore>();
        const QDir root(dir);
        if (!root.exists()) {
            qCCritical(lcApp).noquote() << "assets.dir" << dir << "does not exist";
            return 2;
        }
        mem->setMirrorDirectory(dir);
        con::info(con::Kind::Hub, QStringLiteral("assets from %1: %2 assets").arg(dir).arg(mem->ids().size()));
        m_store = mem;
        return 0;
    }
    if (m_config.flag(QStringLiteral("hub.offline"))) {
        con::info(con::Kind::Hub, QStringLiteral("offline: no asset server (hub.offline)"));
        return 0;
    }
    QString password = qEnvironmentVariable("OBC_GH_PASSWORD");
    if (m_options.hubPasswordFd >= 0) {
        // SL§8: the password from an inherited pipe (never on the command line or in a file).
        // One byte at a time: the same pipe may carry the editor's later LOGIN lines
        // (--hub-login-fd), which stay for the login reader.
        QByteArray bytes;
        char c = 0;
        while (bytes.size() < 4096 && ::read(m_options.hubPasswordFd, &c, 1) == 1 && c != '\n')
            bytes.append(c);
        if (m_options.hubPasswordFd != m_options.hubLoginFd)
            ::close(m_options.hubPasswordFd);
        password = QString::fromUtf8(bytes);
        con::info(con::Kind::Hub, QStringLiteral("hub password read from the inherited descriptor"));
    }
    if (const QString pf = m_config.value(QStringLiteral("hub.passwordFile")); password.isEmpty() && !pf.isEmpty()) {
        const QFileInfo fi(pf);
        if (fi.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther))
            con::warning(con::Kind::Hub, QStringLiteral("hub.passwordFile %1 is readable by others: refused").arg(pf));
        else
            password = readText(pf);
    }
    m_hub = std::make_unique<gh::AssetServerClient>();
    gh::GhServerConfig cfg;
    cfg.namingHost = m_config.value(QStringLiteral("hub.host"));
    cfg.namingPort = quint16(m_config.number(QStringLiteral("hub.port")));
    cfg.serverName = m_config.value(QStringLiteral("hub.server"));
    const QString user = m_config.value(QStringLiteral("hub.user"));
    // OO§6.2: one login at start-up, so that a scene of --load / the first commands
    // find the database when it is there. When it is not (a database service that
    // starts after us, a database on another machine that is down), the renderer
    // starts anyway, without the asset server, and keeps logging in in the background
    // (retryHubLogin); DATABASE STATUS answers DISCONNECTED until then.
    QEventLoop loop;
    bool ok = false;
    QString why;
    connect(m_hub.get(), &gh::AssetServerClient::loggedIn, &loop, [&] {
        ok = true;
        loop.quit();
    });
    connect(m_hub.get(), &gh::AssetServerClient::loginFailed, &loop, [&](const QString &e) {
        why = e;
        loop.quit();
    });
    connect(m_hub.get(), &gh::AssetServerClient::connectionFailed, &loop, [&](const QString &e) {
        why = e;
        loop.quit();
    });
    m_hub->connectToServer(cfg);
    m_hub->login(user, password);
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    // SIGTERM / SIGINT (requestStop, any thread) end a login that hangs too.
    QTimer stopPoll;
    connect(&stopPoll, &QTimer::timeout, &loop, [this, &loop] {
        if (m_stopRequested)
            loop.quit();
    });
    stopPoll.start(100);
    loop.exec();
    m_hub->disconnect(&loop);
    if (ok) {
        con::info(con::Kind::Hub, QStringLiteral("logged in to %1@%2 as %3 (hub version %4)").arg(cfg.serverName, cfg.namingHost, user, m_hub->serverVersion()));
        m_store = native::AssetStore::forHub(m_hub.get());
        return 0;
    }
    m_hub->disconnectFromServer();
    m_hub.reset();
    if (m_stopRequested) {
        con::info(con::Kind::System, QStringLiteral("stop requested during the hub login: exiting"));
        return 0; // start() reports "not running"; main() exits 0 without app.exec()
    }
    if (why.isEmpty())
        why = QStringLiteral("timeout");
    con::warning(con::Kind::Hub, QStringLiteral("cannot log in to the asset server %1@%2:%3 as %4: %5")
                                     .arg(cfg.serverName, cfg.namingHost)
                                     .arg(cfg.namingPort)
                                     .arg(user, why));
    con::warning(con::Kind::Hub, QStringLiteral("starting without the asset server; retrying every %1 s in the background (scenes cannot be loaded or saved until then)")
                                     .arg(kHubRetrySeconds));
    m_hubRetry.active = true;
    m_hubRetry.cfg = cfg;
    m_hubRetry.user = user;
    m_hubRetry.password = password;
    m_hubRetry.lastWhy = why;
    m_hubRetry.since.start();
    QTimer::singleShot(kHubRetrySeconds * 1000, this, &RendererApp::retryHubLogin);
    return 0;
}

void RendererApp::retryHubLogin()
{
    // Interpreter thread. A login from the editor or a stop ends the retries.
    if (!m_hubRetry.active || m_stopRequested || (m_hub && m_hub->isLoggedIn()))
        return;
    beginHubLogin(m_hubRetry.cfg, m_hubRetry.user, m_hubRetry.password, false);
}

void RendererApp::stopHubRetry()
{
    m_hubRetry.active = false;
    m_hubRetry.password.fill(u'\0');
    m_hubRetry.password.clear();
}

void RendererApp::startHubLoginPipe()
{
    // SL§8: an editor that spawned us without a login (it was not logged in yet) keeps the
    // write end of this pipe and sends `LOGIN\t<user>\t<host>\t<port>\t<server>\t<password>\n`
    // once its user logs in. A blocking reader thread; EOF (the editor ended or detached us)
    // ends it. The descriptor is never closed by us while the thread may read it.
    const int fd = m_options.hubLoginFd;
    if (fd < 0 || m_loginPipe)
        return;
    m_loginPipe = std::make_shared<LoginPipe>();
    m_loginPipe->app = this;
    std::thread([fd, pipe = m_loginPipe] {
        QByteArray buf;
        char chunk[512];
        for (;;) {
            const auto n = ::read(fd, chunk, sizeof chunk);
            if (n <= 0)
                break;
            buf.append(chunk, qsizetype(n));
            for (qsizetype nl = buf.indexOf('\n'); nl >= 0; nl = buf.indexOf('\n')) {
                QByteArray line = buf.left(nl);
                buf.remove(0, nl + 1);
                if (line.endsWith('\r'))
                    line.chop(1);
                QMutexLocker lock(&pipe->mutex);
                if (!pipe->app)
                    return;
                RendererApp *app = pipe->app;
                // Posted to the interpreter thread (where the hub client and the store live);
                // Qt drops the event if the app is gone before it runs.
                QMetaObject::invokeMethod(app, [app, line] { app->onHubLoginLine(line); }, Qt::QueuedConnection);
            }
            if (buf.size() > 8192)
                buf.clear(); // no line that long is ours
        }
        buf.fill('\0');
        ::close(fd);
    }).detach();
    con::info(con::Kind::Hub, QStringLiteral("waiting for the editor's asset-server login on the inherited descriptor"));
}

void RendererApp::onHubLoginLine(const QByteArray &line)
{
    // Interpreter thread.
    const QList<QByteArray> f = line.split('\t');
    if (f.size() != 6 || f[0] != "LOGIN") {
        con::warning(con::Kind::Hub, QStringLiteral("hub login pipe: a line that is not LOGIN was ignored"));
        return;
    }
    if (m_stopRequested)
        return;
    if (!m_config.value(QStringLiteral("assets.dir")).isEmpty()) {
        con::info(con::Kind::Hub, QStringLiteral("hub login from the editor ignored: assets come from assets.dir"));
        return;
    }
    gh::GhServerConfig cfg;
    cfg.namingHost = QString::fromUtf8(f[2]);
    if (const uint port = f[3].toUInt(); port > 0 && port < 65536)
        cfg.namingPort = quint16(port);
    cfg.serverName = QString::fromUtf8(f[4]);
    if (cfg.serverName.isEmpty())
        cfg.serverName = m_config.value(QStringLiteral("hub.server")); // the configured / default name
    const QString user = QString::fromUtf8(f[1]);
    const QString password = QString::fromUtf8(f[5]);
    if (user.isEmpty() || cfg.namingHost.isEmpty()) {
        con::warning(con::Kind::Hub, QStringLiteral("hub login pipe: LOGIN without a user or host ignored"));
        return;
    }
    stopHubRetry(); // the editor's login replaces the configured one
    con::info(con::Kind::Hub, QStringLiteral("logging in to %1@%2 as %3 (login from the editor)").arg(cfg.serverName, cfg.namingHost, user));
    beginHubLogin(cfg, user, password, true);
}

void RendererApp::beginHubLogin(const gh::GhServerConfig &cfg, const QString &user, const QString &password, bool fromEditor)
{
    // Interpreter thread. One asynchronous attempt; finishHubLogin installs the session.
    if (m_hubPending) {
        // A newer login replaces the one still in progress.
        m_hubPending->disconnect(this);
        m_hubPending->disconnectFromServer();
        m_hubPending.release()->deleteLater();
    }
    m_hubPending = std::make_unique<gh::AssetServerClient>();
    gh::AssetServerClient *client = m_hubPending.get();
    const quint64 seq = ++m_hubLoginSeq;
    connect(client, &gh::AssetServerClient::loggedIn, this, [this, seq, user, fromEditor] { finishHubLogin(seq, true, {}, user, fromEditor); });
    connect(client, &gh::AssetServerClient::loginFailed, this, [this, seq, user, fromEditor](const QString &e) { finishHubLogin(seq, false, e, user, fromEditor); });
    connect(client, &gh::AssetServerClient::connectionFailed, this, [this, seq, user, fromEditor](const QString &e) { finishHubLogin(seq, false, e, user, fromEditor); });
    QTimer::singleShot(15000, this, [this, seq, user, fromEditor] { finishHubLogin(seq, false, QStringLiteral("timeout"), user, fromEditor); });
    client->connectToServer(cfg);
    client->login(user, password);
}

void RendererApp::finishHubLogin(quint64 seq, bool ok, const QString &why, const QString &user, bool fromEditor)
{
    // Interpreter thread; called from a signal of m_hubPending (deleted later, never here).
    // `seq` names the attempt: a late timeout of an earlier one finds another attempt.
    if (!m_hubPending || seq != m_hubLoginSeq)
        return;
    std::unique_ptr<gh::AssetServerClient> client = std::move(m_hubPending);
    client->disconnect(this);
    if (!ok || m_stopRequested) {
        const QString reason = why.isEmpty() ? QStringLiteral("unknown error") : why;
        client->disconnectFromServer();
        client.release()->deleteLater();
        if (fromEditor) {
            con::warning(con::Kind::Hub, QStringLiteral("hub login from the editor failed: %1").arg(reason));
            return;
        }
        if (!m_hubRetry.active || m_stopRequested)
            return;
        // The same reason again is not logged again: the console stays readable.
        if (reason != m_hubRetry.lastWhy) {
            con::warning(con::Kind::Hub, QStringLiteral("asset server still unreachable: %1 - retrying").arg(reason));
            m_hubRetry.lastWhy = reason;
        }
        QTimer::singleShot(kHubRetrySeconds * 1000, this, &RendererApp::retryHubLogin);
        return;
    }
    if (!fromEditor) {
        if (!m_hubRetry.active)
            return; // the editor's login came first
        con::info(con::Kind::Hub, QStringLiteral("asset server reachable again after %1 s").arg(m_hubRetry.since.elapsed() / 1000));
    }
    stopHubRetry();
    const gh::GhServerConfig cfg = client->config();
    con::info(con::Kind::Hub, QStringLiteral("logged in to %1@%2 as %3 (hub version %4)").arg(cfg.serverName, cfg.namingHost, user, client->serverVersion()));
    // The new session replaces the old one: the store first (commands from now on use it),
    // then the old session logs off without blocking this thread.
    std::unique_ptr<gh::AssetServerClient> old = std::move(m_hub);
    m_hub = std::move(client);
    m_store = native::AssetStore::forHub(m_hub.get());
    if (m_interpreter)
        m_interpreter->setAssetStore(m_store);
    if (m_controller)
        m_controller->setHubInfo(cfg.serverName + u'@' + cfg.namingHost, m_hub->serverVersion());
    if (old) {
        gh::AssetServerClient *o = old.release();
        con::info(con::Kind::Hub, QStringLiteral("previous hub session of %1 logs off").arg(o->userName()));
        o->logoff([o](const gh::GhError &) {
            o->disconnectFromServer();
            o->deleteLater();
        });
        QTimer::singleShot(3000, o, [o] { o->deleteLater(); }); // a logoff that never answers
    }
    publishState();
}

int RendererApp::startCore()
{
    native::preferLocalMemory();
    const bool realtime = m_config.value(QStringLiteral("process.realtime")) != QLatin1String("off");
    if (realtime)
        con::info(con::Kind::System, QStringLiteral("interpreter thread: %1").arg(program::applyThreadRole(program::ThreadRole::Interpreter)));
    if (const int rc = connectAssets())
        return rc;
    if (m_stopRequested)
        return 0;

    m_interpreter = std::make_unique<native::Interpreter>();
    if (m_store)
        m_interpreter->setAssetStore(m_store);
    startLiveInputs();
    startClipPlayers();

    program::ProgramSettings ps;
    ps.format = *program::VideoFormat::fromId(m_config.value(QStringLiteral("program.format")),
                                              m_screenPixels.isValid() && !m_screenPixels.isEmpty() ? m_screenPixels : QSize(1920, 1080));
    if (const double aspect = m_config.real(QStringLiteral("program.aspect")); aspect > 0)
        ps.format.aspect = aspect; // output_aspect is applied after output_system (config-output-formats.md §1.3)
    const QString clock = m_config.value(QStringLiteral("program.clock"));
    ps.clock = clock == QLatin1String("internal") ? program::ProgramSettings::Clock::Internal
             : clock.startsWith(QLatin1String("window:")) || clock.startsWith(QLatin1String("display:")) ? program::ProgramSettings::Clock::Window
                                                          : program::ProgramSettings::Clock::Auto;
    // window:<id> — a window's swapchain; display:<id> — a display output's vertical blank (OO§7.5).
    ps.clockWindow = clock.startsWith(QLatin1String("window:")) ? clock.mid(7) : clock.startsWith(QLatin1String("display:")) ? clock.mid(8) : QString();
    ps.samples = m_config.number(QStringLiteral("program.msaa"));
    ps.readyTimeoutMs = m_config.number(QStringLiteral("program.readyTimeout"));
    ps.warmupBudget = m_config.number(QStringLiteral("program.uploadBudget"));
    ps.backend = m_config.value(QStringLiteral("render.backend"));
    if (!qEnvironmentVariableIsEmpty("OBC_RHI"))
        ps.backend = qEnvironmentVariable("OBC_RHI");
    ps.device = m_config.value(QStringLiteral("render.device"));
    // The engine of the V4 reflections (render/v4/rt-reflections.md RTR§1), before any QRhi is
    // made: the program channel, the view service and the offscreen renders create their Vulkan
    // device for it. OBC_REFLECTIONS overrides inside the render library.
    if (render::ReflectionsEngine engine; render::parseReflectionsEngine(m_config.value(QStringLiteral("render.reflections")), &engine))
        render::setRequestedReflections(engine);
    ps.realtime = realtime;
    m_channel = std::make_unique<program::ProgramChannel>(ps);
    QString e;
    // The Vulkan instance and the OpenGL fallback surface (a QOffscreenSurface) are
    // GUI objects: made on the main thread (SM§1.3); the render thread does the rest.
    bool started = false;
    runOnMain([&] { started = m_channel->start(&e); });
    if (!started) {
        con::error(con::Kind::System, e);
        return 4;
    }
    if (m_options.captureFrames > 0)
        m_channel->capture().setEnabled(true, m_options.captureFrames);

    m_editMode = m_config.value(QStringLiteral("process.mode")) == QLatin1String("edit");
    m_channel->setRenderOnDemand(m_editMode);
    program::ControllerSettings cs;
    cs.onAir = !m_editMode;
    cs.versionReply = m_config.value(QStringLiteral("communication.versionReply"));
    cs.allowExit = m_config.flag(QStringLiteral("communication.allowExit"));
    cs.readOnlyHub = m_config.flag(QStringLiteral("communication.readOnlyHub"));
    cs.snapshotDirectory = m_config.value(QStringLiteral("snapshot.directory"));
    cs.onAirFormat = m_config.value(QStringLiteral("program.onAirFormat"));
    if (m_hub && m_hub->isLoggedIn()) {
        cs.hubLabel = m_hub->config().serverName + u'@' + m_hub->config().namingHost;
        cs.hubVersion = m_hub->serverVersion();
    }
    QPointer<RendererApp> self = this;
    cs.exitRequested = [self] {
        if (self)
            self->requestExit();
    };
    cs.windowsVisible = [self] {
        if (!self)
            return false;
        for (const auto &w : self->m_windows)
            if (w->isVisible())
                return true;
        return false;
    };
    cs.setWindowsVisible = [self](bool on) {
        if (self)
            self->runOnMain([self, on] {
                for (const auto &w : self->m_windows)
                    w->setVisible(on);
            });
    };
    cs.setKeyPreview = [self](bool on) {
        if (self)
            for (const auto &w : self->m_windows)
                w->setKeyPreview(on);
    };

    server::ServerConfig sc = externalConfig();
    m_server = std::make_unique<server::CommandServer>();
    cs.port = sc.port;
    cs.previewCurrentAllLayers = m_config.flag(QStringLiteral("preview.currentAllLayers"));
    cs.previewCloneScenes = m_config.flag(QStringLiteral("preview.cloneScenes"));
    cs.previewNoActions = m_config.flag(QStringLiteral("preview.noActions"));
    cs.maxSessions = m_config.number(QStringLiteral("mux.maxSessions"));
    if (m_channel->isOpenGL())
        cs.previewGlSurface = [self](const QSurfaceFormat &f) -> QOffscreenSurface * {
            QOffscreenSurface *surface = nullptr;
            if (self)
                self->runOnMain([&] {
                    surface = new QOffscreenSurface;
                    surface->setFormat(f);
                    surface->create();
                });
            return surface; // kept for the process lifetime (one per preview renderer)
        };
    cs.communicationSet = [self](const QString &echo, const QString &key, const QString &value) {
        return self ? self->communicationCommand(echo, key, value) : server::Answer{server::errorPayload(echo, QStringLiteral("shutting down")), true};
    };
    m_controller = std::make_unique<program::ProgramController>(*m_interpreter, *m_channel, cs);
    if (!m_server->start(sc, m_controller.get(), &e)) {
        con::error(con::Kind::System, e);
        return 3;
    }
    m_controller->setPort(m_server->port()); // port 0 (tests): the one actually bound
    m_controller->setServer(m_server.get());
    startO5Ports(sc);
    std::fprintf(stdout, "obc-renderer: listening on port %u\n", unsigned(m_server->port()));
    std::fflush(stdout);

    if (const int rc = startGui())
        return rc;
    installConsoleHooks();
    if (m_editMode)
        con::info(con::Kind::OnAir, QStringLiteral("mode EDIT: outputs stay closed"));
    else {
        con::info(con::Kind::OnAir, QStringLiteral("mode ON AIR"));
        openOutputs(m_config.outputIds());
        if (m_viewService)
            m_viewService->setOnAir(true);
    }
    loadScenes();
    startStats();
    installTimings();
    logBanner();
    announceReady();
    publishState();
    startHubLoginPipe();
    if (m_options.bench)
        QTimer::singleShot(0, this, [this] { runBench(); });
    return 0;
}

int RendererApp::instancePort(const char *key, int def, int step) const
{
    // Instance n > 1: the command port moves by 10 (6110, 6120 …) and the 32 GFX ports by 32
    // (60032 … 60063 for instance 2), like the editor, MUX and preview ports; a port set to
    // another value in the file or on the command line is kept.
    int p = m_config.portOrNone(QLatin1String(key));
    if (p == def && m_options.instance > 1)
        p += step * (m_options.instance - 1);
    return p;
}

server::ServerConfig RendererApp::externalConfig() const
{
    server::ServerConfig sc;
    sc.listen = QHostAddress(m_config.value(QStringLiteral("communication.listen")));
    sc.port = quint16(std::max(0, instancePort("communication.port", 6100, 10)));
    sc.maxConnections = m_config.number(QStringLiteral("communication.maxConnections"));
    for (const QString &cidr : m_config.value(QStringLiteral("communication.allow")).split(u',', Qt::SkipEmptyParts))
        sc.allow << QHostAddress::parseSubnet(cidr.trimmed());
    // Command logging is the console's (SC§3); the server's own lines stay off.
    sc.log = server::ServerConfig::Log::Off;
    // O5§2: commands over UDP / multicast.
    const QString udp = m_config.value(QStringLiteral("communication.udp"));
    sc.udp = udp == QLatin1String("udp") ? server::ServerConfig::Udp::Unicast
           : udp == QLatin1String("multicast") ? server::ServerConfig::Udp::Multicast
           : udp == QLatin1String("both") ? server::ServerConfig::Udp::Both
                                           : server::ServerConfig::Udp::Off;
    sc.udpPort = quint16(std::max(0, m_config.portOrNone(QStringLiteral("communication.udpPort"))));
    sc.multicastGroup = QHostAddress(m_config.value(QStringLiteral("communication.multicastAddress")));
    sc.multicastInterface = m_config.value(QStringLiteral("communication.multicastInterface"));
    // One id space for 6100 and the MUX / preview ports (one executor, O5§5).
    sc.clientIds = m_clientIds;
    return sc;
}

void RendererApp::startO5Ports(const server::ServerConfig &external)
{
    // O5§7.1: a port that cannot be bound is logged and left closed (only 6100 is fatal).
    program::CommunicationSettings comm;
    const int shift = m_options.instance > 1 ? 10 * (m_options.instance - 1) : 0;
    auto portOf = [this, shift](const char *key, int def) {
        int p = m_config.portOrNone(QLatin1String(key));
        if (p == def && shift)
            p += shift; // instance n > 1: the defaults move by 10(n − 1) like the GUI ports
        return p;
    };
    // MUX (50007 / 50008 / 50009) and still preview (50010), §5, §6.
    struct Mux {
        const char *key;
        int def;
        const char *kind;
        int *slot;
    } muxes[] = {{"mux.isolatedPort", 50007, "Isolated", &comm.muxIsolated},
                 {"mux.sharedPort", 50008, "Shared", &comm.muxShared},
                 {"mux.fixedPort", 50009, "SharedFixed", &comm.muxFixed},
                 {"preview.port", 50010, "Preview", &comm.preview}};
    for (const Mux &m : muxes) {
        *m.slot = -1;
        const int port = portOf(m.key, m.def);
        if (port < 0)
            continue;
        server::ServerConfig mc = external;
        mc.port = quint16(port);
        mc.kind = QLatin1String(m.kind);
        mc.udp = server::ServerConfig::Udp::Off;
        mc.notifySilentErrors = m_config.flag(QStringLiteral("communication.notificationsOnMuxPorts"));
        auto srv = std::make_unique<server::CommandServer>();
        QString e;
        if (!srv->start(mc, m_controller.get(), &e)) {
            con::warning(con::Kind::System, QStringLiteral("%1 port %2 not opened: %3").arg(QLatin1String(m.kind)).arg(port).arg(e));
            continue;
        }
        *m.slot = srv->port();
        srv->setTraceHook(traceHook(con::Channel::External));
        m_controller->addSessionServer(srv.get());
        con::info(con::Kind::System, QStringLiteral("%1(%2) listening").arg(QLatin1String(m.kind)).arg(srv->port()));
        m_sessionServers.push_back(std::move(srv));
    }
    // Shared-memory input (§1).
    server::ShmConfig shm;
    shm.listen = external.listen;
    shm.allow = external.allow;
    shm.tcpPort = m_config.portOrNone(QStringLiteral("shm.tcpPort"));
    shm.udpPort = m_config.portOrNone(QStringLiteral("shm.udpPort"));
    shm.multicastPort = m_config.portOrNone(QStringLiteral("shm.multicastPort"));
    shm.multicastAddress = QHostAddress(m_config.value(QStringLiteral("shm.multicastAddress")));
    shm.multicastInterface = m_config.value(QStringLiteral("shm.multicastInterface"));
    shm.maxConnections = m_config.number(QStringLiteral("shm.maxConnections"));
    const QString shmLog = m_config.value(QStringLiteral("shm.log"));
    shm.log = shmLog == QLatin1String("verbose") ? server::ShmConfig::Log::Verbose
            : shmLog == QLatin1String("on")      ? server::ShmConfig::Log::On
                                                 : server::ShmConfig::Log::Off;
    comm.shmMulticastAddress = shm.multicastAddress.toString();
    comm.shmThreads = shm.maxConnections;
    comm.shmLogMode = int(shm.log);
    if (shm.tcpPort >= 0 || shm.udpPort >= 0 || shm.multicastPort >= 0) {
        m_shm = std::make_unique<server::ShmServer>();
        QStringList errors;
        m_shm->start(shm, &errors);
        for (const QString &e : std::as_const(errors))
            con::warning(con::Kind::System, e);
        using L = server::ShmServer::Listener;
        comm.shmTcp = m_shm->port(L::Tcp) ? m_shm->port(L::Tcp) : -1;
        comm.shmUdp = m_shm->port(L::Udp) ? m_shm->port(L::Udp) : -1;
        comm.shmMulticast = m_shm->port(L::Multicast) ? m_shm->port(L::Multicast) : -1;
        m_controller->setShmServer(m_shm.get());
        con::info(con::Kind::System, QStringLiteral("shared memory: tcp %1, udp %2, multicast %3")
                                         .arg(comm.shmTcp).arg(comm.shmUdp).arg(comm.shmMulticast));
    }
    // UDP / multicast commands (§2).
    comm.udpMode = int(external.udp);
    comm.multicastIp = external.multicastGroup.toString();
    comm.udpPort = m_server->udpPort() ? m_server->udpPort() : (external.udpPort ? external.udpPort : -1);
    // Command feedback (§3).
    m_feedback = std::make_unique<program::Feedback>();
    program::Feedback::Settings fs;
    fs.port = m_config.portOrNone(QStringLiteral("feedback.port"));
    fs.maxClients = m_config.number(QStringLiteral("feedback.maxClients"));
    fs.version = m_config.value(QStringLiteral("feedback.version"));
    comm.feedbackVersion = fs.version;
    QString fe;
    if (fs.port >= 0 && !m_feedback->start(fs, &fe))
        con::warning(con::Kind::System, QStringLiteral("command feedback port %1 not opened: %2 (CLIENT ADD answers UDP port not open)").arg(fs.port).arg(fe));
    m_controller->setFeedback(m_feedback.get());
    comm.gfxPort = startGfxPorts(external);
    m_controller->setCommunication(comm);
}

int RendererApp::startGfxPorts(const server::ServerConfig &external)
{
    // GFX§8.3 (user decision 2026-11-20: on by default from 60000): 32 listeners P … P + 31, one
    // per GFX channel; a port that cannot be bound is logged and the others still open.
    m_gfxServers.clear(); // the servers before their executors
    m_gfxExecutors.clear();
    const int base = instancePort("communication.gfxPort", 60000, 32);
    if (base < 0)
        return -1;
    if (base < 1 || base > program::GfxPortMax) {
        con::warning(con::Kind::System, QStringLiteral("communication.gfxPort %1: outside 1 … %2, GFX ports not opened").arg(base).arg(program::GfxPortMax));
        return -1;
    }
    QList<server::CommandServer *> servers;
    QStringList failed;
    for (int n = 1; n <= 32; ++n) {
        server::ServerConfig gc = external;
        gc.port = quint16(base + n - 1);
        gc.kind = QStringLiteral("Gfx%1").arg(n);
        gc.udp = server::ServerConfig::Udp::Off;
        auto exec = std::make_unique<program::GfxPortExecutor>(m_controller.get(), n);
        auto srv = std::make_unique<server::CommandServer>();
        QString e;
        if (!srv->start(gc, exec.get(), &e)) {
            failed << QStringLiteral("%1 (%2)").arg(gc.port).arg(e);
            continue;
        }
        srv->setTraceHook(traceHook(con::Channel::External));
        servers << srv.get();
        m_gfxExecutors.push_back(std::move(exec));
        m_gfxServers.push_back(std::move(srv));
    }
    m_controller->setGfxServers(servers);
    if (!failed.isEmpty())
        con::warning(con::Kind::System, QStringLiteral("GFX ports not opened: %1").arg(failed.join(QStringLiteral(", "))));
    con::info(con::Kind::System, QStringLiteral("GFX ports %1 … %2 listening (%3 of 32)").arg(base).arg(base + 31).arg(servers.size()));
    return base;
}

void RendererApp::restartCommunication(bool external)
{
    // GFX§8.4: a changed Communication row applies at once (the listeners re-bound, their clients dropped).
    if (!m_controller)
        return;
    m_controller->setGfxServers({});
    m_gfxServers.clear();
    m_gfxExecutors.clear();
    m_sessionServers.clear();
    m_controller->setShmServer(nullptr);
    m_shm.reset();
    m_controller->setFeedback(nullptr);
    m_feedback.reset();
    const server::ServerConfig sc = externalConfig();
    if (external && m_server) {
        m_server->stop();
        auto srv = std::make_unique<server::CommandServer>();
        QString e;
        if (!srv->start(sc, m_controller.get(), &e))
            con::error(con::Kind::System, QStringLiteral("command port %1 not opened: %2").arg(sc.port).arg(e));
        else
            con::info(con::Kind::System, QStringLiteral("command port %1 listening").arg(srv->port()));
        m_controller->setServer(srv.get());
        m_controller->setPort(srv->port());
        srv->setTraceHook(traceHook(con::Channel::External));
        m_server = std::move(srv);
    }
    startO5Ports(sc);
}

server::Answer RendererApp::communicationCommand(const QString &echo, const QString &key, const QString &valueIn)
{
    // GFX§8.4: CONFIGURATION*COMMUNICATION*<KEY> SET for the rows of the Communication page.
    struct Row {
        const char *key, *config;
        enum Kind { Port, Address, Udp, Log } kind;
        bool external; // the 6100 server is re-bound
    };
    static const Row rows[] = {
        {"GFX_CHANNEL_TCP_PORT", "communication.gfxPort", Row::Port, false}, {"SERVICE", "communication.port", Row::Port, true},
        {"ENABLE_UDP_MULTICAST", "communication.udp", Row::Udp, true},       {"UDP_MULTICAST_PORT", "communication.udpPort", Row::Port, true},
        {"MULTICAST_IP", "communication.multicastAddress", Row::Address, true}, {"MUX_TCP_ISOLATED_PORT", "mux.isolatedPort", Row::Port, false},
        {"MUX_TCP_SHARED_PORT", "mux.sharedPort", Row::Port, false},         {"MUX_TCP_FIXED_PORT", "mux.fixedPort", Row::Port, false},
        {"PREVIEW_TCP_PORT", "preview.port", Row::Port, false},              {"SMM_MULTICAST_ADDRESS", "shm.multicastAddress", Row::Address, false},
        {"SMM_MULTICAST_SERVICE", "shm.multicastPort", Row::Port, false},    {"SMM_UDP_SERVICE", "shm.udpPort", Row::Port, false},
        {"SMM_TCP_SERVICE", "shm.tcpPort", Row::Port, false},                {"SMM_LOG_MODE", "shm.log", Row::Log, false},
    };
    const Row *row = nullptr;
    for (const Row &r : rows)
        if (key == QLatin1String(r.key))
            row = &r;
    if (!row)
        return {server::errorPayload(echo, QStringLiteral("not available in OBC")), true};
    QString value = valueIn.trimmed();
    if (value.size() >= 2 && value.startsWith(u'"') && value.endsWith(u'"'))
        value = value.mid(1, value.size() - 2);
    auto refuse = [&](const QString &why) { return server::Answer{server::errorPayload(echo, QStringLiteral("invalid port %1: %2").arg(valueIn.trimmed(), why)), true}; };
    QString stored;
    switch (row->kind) {
    case Row::Port: {
        if (value.isEmpty() || value.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) {
            if (row->external && QLatin1String(row->key) == QLatin1String("SERVICE"))
                return refuse(QStringLiteral("the command port cannot be off"));
            stored = QStringLiteral("none");
            break;
        }
        bool okn = false;
        const int p = value.toInt(&okn);
        const bool gfx = QLatin1String(row->key) == QLatin1String("GFX_CHANNEL_TCP_PORT");
        const int max = gfx ? program::GfxPortMax : 65535;
        if (!okn || p < 1 || p > max)
            return refuse(QStringLiteral("outside 1 … %1").arg(max));
        // No overlap with the other ports this renderer has configured (the GFX range is 32 wide).
        const int width = gfx ? 32 : 1;
        struct Other {
            QString name;
            int from, count;
        };
        QList<Other> others;
        auto add = [&](const QString &name, int port, int count = 1) {
            if (port > 0 && name != QLatin1String(row->config))
                others.append({name, port, count});
        };
        add(QStringLiteral("communication.port"), m_server ? m_server->port() : instancePort("communication.port", 6100, 10));
        add(QStringLiteral("gui.port"), m_guiServer ? m_guiServer->port() : -1);
        add(QStringLiteral("gui.binaryPort"), m_binaryServer ? m_binaryServer->port() : -1);
        for (const char *k : {"mux.isolatedPort", "mux.sharedPort", "mux.fixedPort", "preview.port", "shm.tcpPort", "shm.udpPort", "shm.multicastPort", "feedback.port"})
            add(QLatin1String(k), m_config.portOrNone(QLatin1String(k)));
        add(QStringLiteral("communication.gfxPort"), instancePort("communication.gfxPort", 60000, 32), 32);
        for (const Other &o : std::as_const(others))
            if (p < o.from + o.count && o.from < p + width)
                return refuse(QStringLiteral("overlaps %1 (%2)").arg(o.name).arg(o.count > 1 ? QStringLiteral("%1 … %2").arg(o.from).arg(o.from + o.count - 1) : QString::number(o.from)));
        stored = QString::number(p);
        break;
    }
    case Row::Address:
        if (QHostAddress(value).isNull() || QHostAddress(value).protocol() != QAbstractSocket::IPv4Protocol)
            return {server::errorPayload(echo, QStringLiteral("invalid address %1").arg(value)), true};
        stored = value;
        break;
    case Row::Udp: {
        // 0 off, 1 udp, 3 both; 2 multicast (kept as stored, O5§2.1).
        static const char *const names[] = {"off", "udp", "multicast", "both"};
        bool okn = false;
        const int m = value.toInt(&okn);
        if (!okn || m < 0 || m > 3)
            return {server::errorPayload(echo, QStringLiteral("invalid value %1 (0, 1, 2, 3)").arg(value)), true};
        stored = QLatin1String(names[m]);
        break;
    }
    case Row::Log: {
        static const char *const names[] = {"off", "on", "verbose"};
        bool okn = false;
        const int m = value.toInt(&okn);
        if (!okn || m < 0 || m > 2)
            return {server::errorPayload(echo, QStringLiteral("invalid value %1 (0, 1, 2)").arg(value)), true};
        stored = QLatin1String(names[m]);
        break;
    }
    }
    QString e;
    if (!m_config.set(QLatin1String(row->config), stored, &e))
        return {server::errorPayload(echo, e), true};
    const QString path = m_options.configPath.isEmpty() ? RendererConfig::defaultPath(m_options.instance) : m_options.configPath;
    if (!m_config.saveKeys(path, {QLatin1String(row->config)}, &e))
        con::warning(con::Kind::System, QStringLiteral("%1 not saved: %2").arg(QLatin1String(row->config), e));
    con::info(con::Kind::System, QStringLiteral("%1 = %2 (applied at once)").arg(QLatin1String(row->config), stored));
    // After the reply: the listener that carried this command may be the one replaced.
    const bool external = row->external;
    QPointer<RendererApp> self = this;
    QTimer::singleShot(0, this, [self, external] {
        if (self)
            self->restartCommunication(external);
    });
    // The GET right after answers the new value.
    program::CommunicationSettings comm = m_controller->settings().comm;
    if (QLatin1String(row->key) == QLatin1String("GFX_CHANNEL_TCP_PORT"))
        comm.gfxPort = stored == QLatin1String("none") ? -1 : stored.toInt();
    m_controller->setCommunication(comm);
    return {QString(), false};
}

int RendererApp::startGui()
{
    // SG§1: the GUI ports, loopback by default; instance n > 1 shifts the
    // defaults by 10(n − 1); port 0 picks a free port; a bind failure is fatal
    // in edit mode (exit 3), a warning on air.
    if (!m_config.flag(QStringLiteral("gui.enabled"))) {
        con::info(con::Kind::System, QStringLiteral("GUI ports off (gui.enabled = false)"));
        return 0;
    }
    auto portOf = [this](const char *key, int def) {
        const QString v = m_config.value(QLatin1String(key));
        int port = v.trimmed().isEmpty() ? def : v.toInt();
        if (port == def && m_options.instance > 1)
            port += 10 * (m_options.instance - 1);
        return quint16(port);
    };
    GuiSettings gs;
    gs.versionReply = m_config.value(QStringLiteral("communication.versionReply"));
    gs.allowExit = m_config.value(QStringLiteral("gui.allowExit"));
    gs.ownerPid = m_options.ownerPid;
    gs.hostName = QHostInfo::localHostName();
    // RTR§1: the device can trace reflections (the token rt-reflections), and the engine in use.
#if OBC_VULKAN
    gs.rtReflections = m_channel->backendName() == QLatin1String("Vulkan") && render::rtReflectionsSupported(m_channel->vulkanInstance());
#endif
    gs.reflections = render::reflectionsEngineName(m_channel->rayTracingAvailable() ? render::requestedReflections() : render::ReflectionsEngine::Ssr);
    gs.configPath = m_options.configPath.isEmpty() ? RendererConfig::defaultPath(m_options.instance) : m_options.configPath;
    gs.editMode = m_editMode;
    gs.orphanTimeoutS = m_config.number(QStringLiteral("process.orphanTimeout"));
    gs.recoveryDir = con::Log::defaultStateDir() + QStringLiteral("/recovery");
    // S6 (SP-Q8): uploads of remote editors; what a crashed run left is removed now.
    gs.stagingDir = con::Log::defaultStateDir() + QStringLiteral("/staging/renderer-%1").arg(m_options.instance);
    if (QFileInfo::exists(gs.stagingDir))
        QDir(gs.stagingDir).removeRecursively();
    QPointer<RendererApp> self = this;
    gs.exitRequested = [self] {
        if (self)
            self->requestExit();
    };
    gs.hubLogout = [self] {
        if (self && self->m_hub)
            self->m_hub->logoffAndWait(1500);
    };
    gs.showCommands = [self](bool on) {
        if (!self)
            return;
        // SC§4: the window shows and raises (or minimises) on the GUI thread; the log's filter follows.
        QMetaObject::invokeMethod(self->m_main, [self, on] {
            if (!self)
                return;
            if (self->m_console)
                self->m_console->showCommands(on);
            else
                con::Log::instance().setShowCommands(on);
        }, Qt::QueuedConnection);
    };
    gs.allowModeSwitch = m_config.value(QStringLiteral("gui.allowModeSwitch"));
    gs.setOnAir = [self](bool on) {
        if (self)
            self->setOnAirCore(on);
    };
    gs.outputs = [self](const QString &echo, const QStringList &steps, const QString &verb, const QStringList &args, bool owner) {
        return self ? self->outputsCommand(echo, steps, verb, args, owner) : server::Answer{server::errorPayload(echo, QStringLiteral("shutting down")), true};
    };
    gs.configSet = [self](const QString &echo, const QString &key, const QString &value) {
        return self ? self->formatCommand(echo, key, value) : server::Answer{server::errorPayload(echo, QStringLiteral("shutting down")), true};
    };
    gs.configGet = [self](const QString &key) {
        if (!self)
            return QString();
        if (key == QLatin1String("OBC_SAVE_AS_VIZ"))
            return self->m_config.flag(QStringLiteral("hub.saveAsViz")) ? QStringLiteral("1") : QStringLiteral("0");
        return self->m_config.value(QStringLiteral("render.reflections"));
    };
    gs.liveInputs = m_liveIn != nullptr; // live-sources.md LS§4: the OBC_LIVEIN keys
    gs.liveDevices = livein::devicesAvailable();
    gs.clipChannels = m_clips != nullptr; // clip-players.md CP§4: the OBC_CLIPIN keys
    m_gui = std::make_unique<GuiController>(*m_interpreter, *m_controller, gs);
    connect(m_gui.get(), &GuiController::stateChanged, this, [this] { publishState(); });

    server::ServerConfig sc;
    sc.listen = QHostAddress(m_config.value(QStringLiteral("gui.listen")));
    sc.port = portOf("gui.port", 6999);
    sc.maxConnections = m_config.number(QStringLiteral("gui.maxClients"));
    for (const QString &cidr : m_config.value(QStringLiteral("gui.allow")).split(u',', Qt::SkipEmptyParts))
        sc.allow << QHostAddress::parseSubnet(cidr.trimmed());
    sc.loopbackOnlyByDefault = true; // SG§1 / S6: loopback always, other peers only from gui.allow
    if (!sc.listen.isLoopback())
        con::info(con::Kind::System, QStringLiteral("GUI ports on the network (gui.listen = %1); remote peers allowed: %2")
                                         .arg(sc.listen.toString(), sc.allow.isEmpty() ? QStringLiteral("none (gui.allow is empty)")
                                                                                       : m_config.value(QStringLiteral("gui.allow"))));
    sc.kind = QStringLiteral("GUI");
    sc.broadcasts = true; // every GUI client gets the id-0 messages (SG§2.2 rule 5)
    sc.log = server::ServerConfig::Log::Off; // the console logs commands (SC§3)
    m_guiServer = std::make_unique<server::CommandServer>();
    QString e;
    if (!m_guiServer->start(sc, m_gui.get(), &e)) {
        const QString msg = QStringLiteral("port %1 is in use (another renderer is running?): %2").arg(sc.port).arg(e);
        if (m_editMode) {
            con::error(con::Kind::System, msg);
            return 3;
        }
        con::warning(con::Kind::System, msg + QStringLiteral(" - continuing without the GUI ports"));
        m_guiServer.reset();
        m_gui.reset();
        return 0;
    }
    m_gui->setServer(m_guiServer.get());
    // SC§3 `connection`: refused peers (gui.allow, gui.maxClients) on the console.
    m_guiServer->setRefusedHook([](const QHostAddress &peer, quint16 peerPort, quint16 serverPort, const QString &reason) {
        con::warning(con::Kind::Connection, QStringLiteral("Refused connection from %1:%2 to port %3 (%4)").arg(peer.toString()).arg(peerPort).arg(serverPort).arg(reason),
                     con::Channel::Gui);
    });
    m_guiConfig = sc;
    server::ServerConfig bc = sc;
    bc.port = portOf("gui.binaryPort", 6998);
    bc.maxConnections = 64;
    m_binaryServer = std::make_unique<server::BinaryServer>();
    if (!m_binaryServer->start(bc, m_gui->binaryExecutor(), &e)) {
        const QString msg = QStringLiteral("binary port %1 is in use (another renderer is running?): %2").arg(bc.port).arg(e);
        if (m_editMode) {
            con::error(con::Kind::System, msg);
            return 3;
        }
        con::warning(con::Kind::System, msg + QStringLiteral(" - continuing without the binary port"));
        m_binaryServer.reset();
    } else {
        m_gui->setBinaryServer(m_binaryServer.get());
        m_binaryServer->server().setRefusedHook([](const QHostAddress &peer, quint16 peerPort, quint16 serverPort, const QString &reason) {
            con::warning(con::Kind::Connection, QStringLiteral("Refused connection from %1:%2 to port %3 (%4)").arg(peer.toString()).arg(peerPort).arg(serverPort).arg(reason),
                         con::Channel::Binary);
        });
    }
    startViews();
    con::info(con::Kind::System, QStringLiteral("listening: gui %1:%2, binary %3, external %4")
                                     .arg(sc.listen.toString())
                                     .arg(m_guiServer->port())
                                     .arg(m_binaryServer ? QString::number(m_binaryServer->port()) : QStringLiteral("off"))
                                     .arg(m_server->port()));
    return 0;
}

void RendererApp::startViews()
{
    // SV§3: the view channel next to the GUI ports; its render thread shares the
    // program channel's Vulkan instance. Without it the editors get no view (S1 behaviour).
    if (!m_config.flag(QStringLiteral("view.enabled")) || !m_gui)
        return;
    viewservice::ViewServiceSettings vs;
    vs.instance = m_options.instance;
    vs.socketPath = m_config.value(QStringLiteral("view.socket"));
    vs.transport = m_config.value(QStringLiteral("view.transport"));
    vs.stats = m_config.flag(QStringLiteral("view.stats"));
    vs.programMonitorFps = m_config.number(QStringLiteral("view.programMonitorFps"));
    vs.onAirMaxFps = m_config.number(QStringLiteral("view.onAirMaxFps"));
    // S6 (SG§1, SV§9): the view channel over TCP for remote editors. view.port empty = gui.port − 2
    // when gui.listen is not loopback (else off); "none" = off; a number (0: free) = on, also on loopback.
    {
        const QString vp = m_config.value(QStringLiteral("view.port")).trimmed();
        const QHostAddress listen(m_config.value(QStringLiteral("gui.listen")));
        int port = -1;
        if (vp.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0)
            port = -1;
        else if (!vp.isEmpty())
            port = vp.toInt();
        else if (!listen.isLoopback())
            port = m_guiServer && m_guiServer->config().port == 0 ? 0 : std::max(0, int(m_guiServer ? m_guiServer->port() : 6999) - 2);
        vs.tcpPort = port;
        vs.tcpListen = port >= 0 ? listen.toString() : QString();
        const server::ServerConfig gc = m_guiConfig;
        vs.allowPeer = [gc](const QString &peer) { return server::CommandServer::peerAllowed(gc, QHostAddress(peer)); };
        qint64 br = 20'000'000;
        if (!output::StreamConfig::parseBitrate(m_config.value(QStringLiteral("view.streamBitrate")), &br)) {
            con::warning(con::Kind::System, QStringLiteral("view.streamBitrate %1 is not a bitrate (100 kbit/s … 1 Gbit/s): 20 Mbit/s")
                                                .arg(m_config.value(QStringLiteral("view.streamBitrate"))));
            br = 20'000'000;
        }
        vs.streamBitrate = br;
        vs.stillDelayMs = m_config.number(QStringLiteral("view.stillDelayMs"));
        vs.streamEncoder = m_config.value(QStringLiteral("view.streamEncoder"));
    }
    vs.vulkan = m_channel ? m_channel->vulkanInstance() : nullptr;
    if (!vs.vulkan && m_channel && m_channel->isMetal()) {
        vs.rhi = QStringLiteral("metal");
    } else if (!vs.vulkan) {
        runOnMain([this] { m_viewFallback.reset(QRhiGles2InitParams::newFallbackSurface()); });
        vs.fallback = m_viewFallback.get();
        vs.rhi = QStringLiteral("gl");
    }
    auto service = std::make_unique<viewservice::ViewService>(vs);
    QString e;
    if (!service->start(&e)) {
        con::warning(con::Kind::System, QStringLiteral("view channel not available: %1 (editors get no view)").arg(e));
        return;
    }
    if (m_channel) {
        program::CaptureOutput *capture = &m_channel->capture();
        viewservice::ViewService *vsp = service.get();
        // The program's render thread calls this until the channel stops, which is after the
        // view service is gone (shutdown): the link is cut under its lock first.
        auto link = std::make_shared<MonitorLink>();
        link->service = vsp;
        m_monitorLink = link;
        capture->setFrameListener([link] {
            QMutexLocker lock(&link->mutex);
            if (link->service)
                link->service->programFrameArrived();
        });
        service->setProgramSource([capture](qint64 *frame) { return capture->latest(frame); },
                                  [capture](bool on) { capture->setMonitorWanted(on); });
    }
    if (m_controller) {
        program::ProgramController *pc = m_controller.get();
        service->setPublisher([pc] { pc->publish(); });
    }
    connect(service.get(), &viewservice::ViewService::connectionEvent, this,
            [](const QString &text) { con::info(con::Kind::Connection, text, con::Channel::Gui); });
    con::info(con::Kind::System, QStringLiteral("view channel: %1 on %2").arg(service->socketPath(), service->gpuDescription()));
    if (service->tcpPort())
        con::info(con::Kind::System, QStringLiteral("view channel for remote editors: TCP %1:%2 (encoded)").arg(vs.tcpListen).arg(service->tcpPort()));
    m_viewService = std::move(service);
    m_gui->setViewService(m_viewService.get());
}

void RendererApp::installConsoleHooks()
{
    // SC§3: command lines per channel, broadcasts once per message, 6100 connections.
    m_server->setTraceHook(traceHook(con::Channel::External));
    m_server->setConnectionHook([](const server::ClientInfo &i, bool connected) {
        if (connected) {
            con::info(con::Kind::Connection, QStringLiteral("Incoming connection from %1:%2 to localhost:%3").arg(i.peer.toString()).arg(i.peerPort).arg(i.serverPort),
                      con::Channel::External, quint32(i.id));
            con::info(con::Kind::Connection, QStringLiteral("Client #%1 (6100 external) connected from %2:%3").arg(i.id).arg(i.peer.toString()).arg(i.peerPort),
                      con::Channel::External, quint32(i.id));
        } else {
            con::info(con::Kind::Connection, QStringLiteral("Client #%1 (6100 external) closed its connection").arg(i.id), con::Channel::External, quint32(i.id));
        }
    });
    if (m_guiServer) {
        m_guiServer->setTraceHook(traceHook(con::Channel::Gui));
        m_guiServer->setBroadcastHook([](const QString &payload, int recipients) { con::traceBroadcast(con::Channel::Gui, payload, recipients); });
    }
    if (m_binaryServer)
        m_binaryServer->server().setTraceHook(traceHook(con::Channel::Binary));
}

void RendererApp::logBanner()
{
    // SC§3 `system`: the start-up banner (also the head of snapshots and crash logs).
    QStringList banner;
    banner << QStringLiteral("OBC Renderer %1 (instance %2), mode %3, GPU %4 (%5)")
                  .arg(QStringLiteral(OBC_APP_VERSION))
                  .arg(m_options.instance)
                  .arg(m_editMode ? QStringLiteral("EDIT") : QStringLiteral("ON AIR"), m_channel->deviceName(), m_channel->backendName());
    banner << QStringLiteral("Qt %1, %2, platform %3, pid %4").arg(QLatin1String(qVersion()), QSysInfo::prettyProductName(), QGuiApplication::platformName())
                  .arg(QCoreApplication::applicationPid());
    banner << QStringLiteral("configuration: %1").arg(m_options.configPath.isEmpty() ? QStringLiteral("(no file) ") + RendererConfig::defaultPath(m_options.instance) : m_options.configPath);
    banner << QStringLiteral("program format %1, clock %2").arg(m_channel->format().id, m_channel->clockSource());
    if (render::requestedReflections() == render::ReflectionsEngine::RayTraced) // render/v4/rt-reflections.md RTR§1
        banner << (m_channel->rayTracingAvailable() ? QStringLiteral("reflections: ray traced") : QStringLiteral("reflections: ray tracing is not available on this device, screen space"));
    banner << QStringLiteral("ports: gui %1, binary %2, external %3; view socket: %4")
                  .arg(m_guiServer ? QString::number(m_guiServer->port()) : QStringLiteral("off"))
                  .arg(m_binaryServer ? QString::number(m_binaryServer->port()) : QStringLiteral("off"))
                  .arg(m_server->port())
                  .arg(m_viewService ? m_viewService->socketPath() : QStringLiteral("off"));
    banner << QStringLiteral("hub: %1").arg(m_hub && m_hub->isLoggedIn() ? QStringLiteral("%1@%2 as %3").arg(m_hub->config().serverName, m_hub->config().namingHost, m_config.value(QStringLiteral("hub.user")))
                                             : !m_config.value(QStringLiteral("assets.dir")).isEmpty() ? QStringLiteral("local folder ") + m_config.value(QStringLiteral("assets.dir"))
                                                                                                        : QStringLiteral("offline"));
    banner << QStringLiteral("data: state %1, log file %2").arg(con::Log::defaultStateDir(), con::Log::instance().options().logFile.isEmpty() ? QStringLiteral("none") : con::Log::instance().options().logFile);
    for (const QString &l : banner)
        con::info(con::Kind::System, l);
    con::Log::instance().setBanner(banner);
}

void RendererApp::installTimings()
{
    // SC§5.3: the snapshot's frame timings — the program channel's statistics over its last
    // ~10 s (MAIN*ONAIR*STATISTICS) and the view service's counters, refreshed once a second
    // on the interpreter thread; a snapshot (any thread, the console's `clog` included) only
    // copies the cached lines, so it never waits for the interpreter.
    auto cache = m_timings;
    auto refresh = [this, cache] {
        if (!m_controller)
            return;
        QStringList out;
        const server::Answer a = m_controller->run(QStringLiteral("MAIN*ONAIR*STATISTICS GET"), 1000);
        for (const QString &l : a.payload.split(u'\n', Qt::SkipEmptyParts))
            out << QStringLiteral("program: ") + l;
        if (m_viewService)
            out << QStringLiteral("views: %1 surfaces, %2 editor-view frames rendered, %3")
                       .arg(m_viewService->surfaceCount())
                       .arg(m_viewService->viewFramesRendered())
                       .arg(m_viewService->onAir() ? QStringLiteral("throttled (on air)") : QStringLiteral("at display rate"));
        QMutexLocker lock(&cache->mutex);
        cache->last = out.join(u'\n');
    };
    refresh();
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, refresh);
    timer->start(1000);
    con::Log::instance().setTimingsProvider([cache] {
        QMutexLocker lock(&cache->mutex);
        return cache->last.split(u'\n', Qt::SkipEmptyParts);
    });
}

void RendererApp::publishState()
{
    if (m_gui)
        con::Log::instance().setStateHeader(m_gui->stateHeader());
}

void RendererApp::announceReady()
{
    // SG§1: `READY gui=<port> binary=<port> view=<path|port> pid=<pid>` on the
    // --ready-fd (then closed) or on stdout, once commands are accepted and
    // the program channel has drawn its first frame (IS_RENDERER_READY = 1;
    // after 5 s without one, READY goes out anyway and the reads say 0).
    static int waited = 0;
    if (m_channel && !m_channel->isRendererReady() && waited < 250 && !m_stopRequested) {
        ++waited;
        QTimer::singleShot(20, this, [this] { announceReady(); });
        return;
    }
    QString line = QStringLiteral("READY gui=%1 binary=%2 view=%3 pid=%4")
                       .arg(m_guiServer ? m_guiServer->port() : 0)
                       .arg(m_binaryServer ? m_binaryServer->port() : 0)
                       .arg(m_viewService ? m_viewService->socketPath() : QStringLiteral("none"))
                       .arg(QCoreApplication::applicationPid());
    if (m_viewService && m_viewService->tcpPort())
        line += QStringLiteral(" viewport=%1").arg(m_viewService->tcpPort()); // S6: the TCP view port
    line += u'\n';
    const QByteArray bytes = line.toUtf8();
    if (m_options.readyFd >= 0) {
        qsizetype off = 0;
        while (off < bytes.size()) {
            const ssize_t n = ::write(m_options.readyFd, bytes.constData() + off, size_t(bytes.size() - off));
            if (n <= 0)
                break;
            off += n;
        }
        ::close(m_options.readyFd);
    } else {
        std::fputs(bytes.constData(), stdout);
        std::fflush(stdout);
    }
    con::info(con::Kind::System, line.trimmed());
}

void RendererApp::openOutputs(const QStringList &ids)
{
    for (const QString &id : ids) {
        const QString type = m_config.outputValue(id, QStringLiteral("type"));
        if (type == QLatin1String("srt") || type == QLatin1String("rtmp")) {
            // O4 (OO§5): streams work headless too; open() starts their own threads and
            // never waits for the network (a dead receiver is retried by the output).
            output::StreamConfig sc;
            QString e;
            if (!streamConfig(m_config, id, &sc, &e)) {
                con::warning(con::Kind::OnAir, QStringLiteral("output.%1: %2").arg(id, e));
                continue;
            }
            auto s = std::make_shared<output::StreamOutput>(sc);
            if (!s->open(m_channel->format(), &e)) {
                con::warning(con::Kind::OnAir, QStringLiteral("output.%1: %2").arg(id, e));
                continue;
            }
            m_channel->addOutput(s);
            m_streams << s;
            con::info(con::Kind::OnAir, QStringLiteral("output %1 (%2 %3) opened").arg(id, type, sc.displayUrl()));
            continue;
        }
        if (type == QLatin1String("display")) {
            // OO§7: a leased display connector; works headless (the lease has its own
            // connection to the compositor). open() starts the output's thread, which retries.
            output::DisplayConfig dc;
            dc.id = id;
            dc.connector = m_config.outputValue(id, QStringLiteral("connector")).trimmed();
            dc.signal = m_config.outputValue(id, QStringLiteral("signal")) == QLatin1String("key")      ? program::OutputRequest::Signal::Key
                      : m_config.outputValue(id, QStringLiteral("fill")) == QLatin1String("unshaped") ? program::OutputRequest::Signal::FillUnshaped
                                                                                                      : program::OutputRequest::Signal::Fill;
            auto d = std::make_shared<output::DisplayOutput>(dc);
            QString e;
            if (!d->open(m_channel->format(), &e)) {
                con::warning(con::Kind::OnAir, QStringLiteral("output.%1: %2").arg(id, e));
                continue;
            }
            m_channel->addOutput(d);
            m_displays << d;
            con::info(con::Kind::OnAir, QStringLiteral("output %1 (display %2) opened").arg(id, dc.connector));
            continue;
        }
        if (type != QLatin1String("window")) {
            con::warning(con::Kind::OnAir, QStringLiteral("output.%1: type %2 is not available yet; not opened").arg(id, type));
            continue;
        }
        if (m_options.headless) {
            con::info(con::Kind::OnAir, QStringLiteral("output.%1: off (headless)").arg(id));
            continue;
        }
        // The window is a QWindow: created and opened on the main thread (SM§1.3).
        std::shared_ptr<output::WindowOutput> w;
        QString e;
        runOnMain([&] {
            w = std::make_shared<output::WindowOutput>(windowConfig(m_config, id), m_channel.get());
            if (!w->open(m_channel->format(), &e))
                w.reset();
        });
        if (!w) {
            con::warning(con::Kind::OnAir, QStringLiteral("output.%1: %2").arg(id, e));
            continue;
        }
        m_channel->addOutput(w);
        m_windows << w;
        con::info(con::Kind::OnAir, QStringLiteral("output %1 opened").arg(id));
    }
}

QStringList RendererApp::enabledOutputs() const
{
    QStringList ids;
    for (const QString &id : m_config.outputIds())
        if (m_config.flag(QStringLiteral("output.%1.enabled").arg(id)))
            ids << id;
    return ids;
}

void RendererApp::setOnAirCore(bool on)
{
    // SL§2.3 / §7.2 step 5, §7.4: on air the outputs of [output.*] open and the editor views
    // are throttled (SV§2.4); off air the outputs close (the program channel, its clock and
    // its layers keep running: SL§2.3 "edit: created, clock running, layers kept").
    if (on == !m_editMode.load())
        return;
    m_editMode = !on;
    m_controller->setOnAir(on);
    m_channel->setRenderOnDemand(!on);
    if (on) {
        openOutputs(enabledOutputs());
    } else {
        const QStringList open = [this] {
            QStringList ids;
            for (const auto &w : std::as_const(m_windows))
                ids << w->id();
            for (const auto &st : std::as_const(m_streams))
                ids << st->id();
            for (const auto &d : std::as_const(m_displays))
                ids << d->id();
            return ids;
        }();
        for (const QString &id : open)
            closeOutput(id);
    }
    if (m_viewService)
        m_viewService->setOnAir(on);
    QPointer<RendererApp> self = this;
    runOnMain([self, on] {
        if (self && self->m_console)
            self->m_console->setMode(on ? QStringLiteral("ON AIR") : QStringLiteral("EDIT"));
    });
    publishState();
}

QString RendererApp::outputState(const QString &id) const
{
    for (const auto &w : std::as_const(m_windows))
        if (w->id() == id)
            return program::OutputStatus::stateName(w->status().state);
    for (const auto &st : std::as_const(m_streams))
        if (st->id() == id)
            return program::OutputStatus::stateName(st->status().state);
    for (const auto &d : std::as_const(m_displays))
        if (d->id() == id)
            return program::OutputStatus::stateName(d->status().state);
    if (!m_config.flag(QStringLiteral("output.%1.enabled").arg(id)))
        return QStringLiteral("disabled");
    if (m_editMode)
        return QStringLiteral("closed");
    const QString type = m_config.outputValue(id, QStringLiteral("type"));
    if (type == QLatin1String("srt") || type == QLatin1String("rtmp"))
        return output::StreamOutput::available() ? QStringLiteral("failed") : QStringLiteral("unavailable");
    if (type == QLatin1String("display"))
        return output::displayLeaseAvailable() ? QStringLiteral("failed") : QStringLiteral("unavailable");
    if (type != QLatin1String("window"))
        return QStringLiteral("unavailable");
    return m_options.headless ? QStringLiteral("headless") : QStringLiteral("failed");
}

server::Answer RendererApp::outputsCommand(const QString &echo, const QStringList &steps, const QString &verb, const QStringList &args, bool owner)
{
    // SL§7.2 (OBC additions): LIST, ADD, REMOVE on MAIN*OBC_OUTPUTS; GET, SET on
    // MAIN*OBC_OUTPUTS*<id>. Changes are owner only and persist in the configuration file.
    auto ok = [](const QString &p = {}) { return server::Answer{p, false}; };
    auto fail = [&echo](const QString &why) { return server::Answer{server::errorPayload(echo, why), true}; };
    auto target = [this](const QString &id) {
        const QString type = m_config.outputValue(id, QStringLiteral("type"));
        if (type == QLatin1String("window"))
            return m_config.outputValue(id, QStringLiteral("monitor"));
        if (type == QLatin1String("display"))
            return m_config.outputValue(id, QStringLiteral("connector"));
        const QString name = m_config.outputValue(id, QStringLiteral("name"));
        return name.isEmpty() ? m_config.outputValue(id, QStringLiteral("url")) : name;
    };
    auto quote = [](QString t) {
        t.replace(u'"', QStringLiteral("\\\""));
        return u'"' + t + u'"';
    };
    const QString path = m_options.configPath.isEmpty() ? RendererConfig::defaultPath(m_options.instance) : m_options.configPath;
    auto persist = [this, &path] {
        QString e;
        if (!m_config.saveOutputs(path, &e))
            con::warning(con::Kind::OnAir, QStringLiteral("outputs: %1").arg(e));
    };
    auto isOpen = [this](const QString &id) {
        for (const auto &w : std::as_const(m_windows))
            if (w->id() == id)
                return w;
        return std::shared_ptr<output::WindowOutput>();
    };
    static const QRegularExpression idRe(QStringLiteral("^[A-Za-z0-9_-]{1,32}$"));
    if (steps.isEmpty()) {
        if (verb == QLatin1String("LIST")) {
            QStringList items;
            for (const QString &id : m_config.outputIds())
                items << QStringLiteral("{%1 %2 %3 %4 %5}").arg(id, m_config.outputValue(id, QStringLiteral("type")))
                             .arg(m_config.flag(QStringLiteral("output.%1.enabled").arg(id)) ? 1 : 0)
                             .arg(outputState(id), quote(target(id)));
            return ok(items.join(u' '));
        }
        if (verb == QLatin1String("ADD") || verb == QLatin1String("REMOVE")) {
            if (!owner)
                return fail(QStringLiteral("not the owner of this renderer"));
            const QString id = args.value(0);
            if (!idRe.match(id).hasMatch())
                return fail(QStringLiteral("invalid parameter "));
            if (verb == QLatin1String("ADD")) {
                if (m_config.outputIds().contains(id))
                    return fail(QStringLiteral("output %1 exists").arg(id));
                const QString type = args.value(1, QStringLiteral("window"));
                QString e;
                if (!m_config.set(QStringLiteral("output.%1.type").arg(id), type, &e))
                    return fail(e);
                persist();
                con::info(con::Kind::OnAir, QStringLiteral("output %1 (%2) added").arg(id, type));
                if (!m_editMode && m_config.flag(QStringLiteral("output.%1.enabled").arg(id)))
                    openOutputs({id});
                return ok();
            }
            if (!m_config.outputIds().contains(id))
                return fail(QStringLiteral("no output %1").arg(id));
            closeOutput(id);
            m_config.removeOutput(id);
            persist();
            con::info(con::Kind::OnAir, QStringLiteral("output %1 removed").arg(id));
            return ok();
        }
        if (verb == QLatin1String("DISPLAYS")) {
            // OO§7: the display connectors of this machine: leasable (offered by the compositor),
            // desktop (a monitor of the desktop) or disconnected.
            QString e;
            QStringList items;
            for (const output::DisplayConnector &c : output::displayConnectors(&e))
                items << QStringLiteral("{%1 %2 %3}").arg(c.name, c.state, quote(c.description));
            if (items.isEmpty() && !e.isEmpty())
                return fail(e);
            return ok(items.join(u' '));
        }
        if (verb == QLatin1String("ACQUIRE") || verb == QLatin1String("RELEASE")) {
            // OO§7.2: takes a monitor from the desktop (or gives it back) with the root helper;
            // the system asks for the administrator's consent (pkexec). Answers at once: the
            // result shows in DISPLAYS.
            if (!owner)
                return fail(QStringLiteral("not the owner of this renderer"));
            static const QRegularExpression nameRe(QStringLiteral("^[A-Za-z0-9-]{1,32}$"));
            const QString connector = args.value(0);
            if (!nameRe.match(connector).hasMatch())
                return fail(QStringLiteral("invalid parameter "));
#ifdef Q_OS_WIN
            // OO§7.8: Windows has no way for a program to do this; it is the user's switch.
            return fail(QStringLiteral("on Windows a display is taken from the desktop in Settings > System > Display > Advanced display: "
                                       "\"Remove display from desktop\" (Windows editions that have this switch)"));
#endif
            // The helper runs as root: the system's (root-owned) places first, then the renderer's own prefix.
            QString helper;
            const QString bin = QCoreApplication::applicationDirPath();
            for (const QString &candidate : {QStringLiteral("/usr/local/libexec/obc-display-helper"), QStringLiteral("/usr/libexec/obc-display-helper"),
                                             bin + QStringLiteral("/../libexec/obc-display-helper"), bin + QStringLiteral("/obc-display-helper")})
                if (helper.isEmpty() && QFileInfo(candidate).isExecutable())
                    helper = QFileInfo(candidate).canonicalFilePath();
            const QString pkexec = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
            if (helper.isEmpty())
                return fail(QStringLiteral("obc-display-helper is not installed (/usr/local/libexec, /usr/libexec or the renderer's libexec)"));
            if (pkexec.isEmpty())
                return fail(QStringLiteral("pkexec is not installed: run as root: %1 %2 %3").arg(helper, verb.toLower(), connector));
            if (verb == QLatin1String("RELEASE"))
                for (const QString &id : m_config.outputIds())
                    if (m_config.outputValue(id, QStringLiteral("type")) == QLatin1String("display")
                        && m_config.outputValue(id, QStringLiteral("connector")) == connector)
                        closeOutput(id); // black, then the lease ends before the display goes back
            if (!QProcess::startDetached(pkexec, {helper, verb.toLower(), connector}))
                return fail(QStringLiteral("pkexec cannot be started"));
            con::info(con::Kind::OnAir, QStringLiteral("display %1: %2 requested").arg(connector, verb.toLower()));
            return ok();
        }
        if (verb == QLatin1String("ENCODERS")) {
            // OO§5.6: the video encoders of this machine (NVENC, VAAPI, software per codec), each
            // opened at the program format, and what `auto` picks.
            if (!m_channel)
                return fail(QStringLiteral("no program channel"));
            const program::VideoFormat format = m_channel->format();
            const auto probe = m_encoderProbe;
            QMutexLocker lock(&probe->mutex);
            if (!probe->running && (probe->text.isEmpty() || probe->format != format.id || args.value(0) == QLatin1String("REFRESH"))) {
                if (m_encoderProbeThread.joinable())
                    m_encoderProbeThread.join();
                probe->running = true;
                probe->text.clear();
                probe->format = format.id;
                m_encoderProbeThread = std::thread([probe, format] {
                    const QString text = output::StreamOutput::probeEncoders(format);
                    QMutexLocker l(&probe->mutex);
                    probe->text = text;
                    probe->running = false;
                });
            }
            return ok(probe->running ? QStringLiteral("detecting") : probe->text);
        }
        return fail(QStringLiteral("invalid command ") + verb);
    }
    const QString id = steps.first();
    if (steps.size() != 1 || !m_config.outputIds().contains(id))
        return fail(QStringLiteral("no output %1").arg(id));
    if (verb == QLatin1String("GET")) {
        QStringList lines;
        const QString type = m_config.outputValue(id, QStringLiteral("type"));
        QStringList keys = type == QLatin1String("window")                                   ? RendererConfig::windowKeyNames()
                         : type == QLatin1String("srt") || type == QLatin1String("rtmp") ? RendererConfig::streamKeyNames()
                         : type == QLatin1String("display")                              ? RendererConfig::displayKeyNames()
                                                                                         : QStringList();
        for (const QString &k : m_config.outputKeys(id))
            if (!keys.contains(k))
                keys << k;
        for (const QString &k : std::as_const(keys))
            lines << QStringLiteral("%1=%2").arg(k, k == QLatin1String("url") && type == QLatin1String("rtmp") ? [&] {
                output::StreamConfig c; // the stream key is a credential
                c.protocol = output::StreamConfig::Protocol::Rtmp;
                c.url = m_config.outputValue(id, k);
                return c.displayUrl();
            }() : m_config.outputValue(id, k));
        lines << QStringLiteral("state=%1").arg(outputState(id));
        for (const auto &st : std::as_const(m_streams))
            if (st->id() == id) {
                const program::OutputStatus s = st->status();
                lines << QStringLiteral("reason=%1").arg(s.reason) << QStringLiteral("encoder=%1").arg(s.encoder)
                      << QStringLiteral("delivered=%1").arg(s.framesDelivered) << QStringLiteral("dropped=%1").arg(s.framesDropped)
                      << QStringLiteral("droppedInternal=%1").arg(s.framesDroppedInternal)
                      << QStringLiteral("bitrate=%1").arg(qint64(s.bitrate)) << QStringLiteral("connections=%1").arg(s.connections)
                      << QStringLiteral("latencyP50=%1").arg(s.latencyMsP50, 0, 'f', 2) << QStringLiteral("latencyP99=%1").arg(s.latencyMsP99, 0, 'f', 2);
            }
        for (const auto &d : std::as_const(m_displays))
            if (d->id() == id) {
                const program::OutputStatus s = d->status();
                lines << QStringLiteral("reason=%1").arg(s.reason) << QStringLiteral("mode=%1").arg(d->modeText())
                      << QStringLiteral("delivered=%1").arg(s.framesDelivered) << QStringLiteral("dropped=%1").arg(s.framesDropped)
                      << QStringLiteral("droppedInternal=%1").arg(s.framesDroppedInternal) << QStringLiteral("repeated=%1").arg(s.framesRepeated)
                      << QStringLiteral("margin=%1").arg(d->marginMs(), 0, 'f', 2) << QStringLiteral("skew=%1").arg(d->skewMs(), 0, 'f', 3)
                      << QStringLiteral("commit=%1").arg(d->commitText()) << QStringLiteral("path=%1").arg(d->pathText())
                      << QStringLiteral("latencyP50=%1").arg(s.latencyMsP50, 0, 'f', 2) << QStringLiteral("latencyP99=%1").arg(s.latencyMsP99, 0, 'f', 2);
            }
        if (const auto w = isOpen(id)) {
            const program::OutputStatus st = w->status();
            lines << QStringLiteral("visible=%1").arg(w->isVisible() ? 1 : 0) << QStringLiteral("delivered=%1").arg(st.framesDelivered)
                  << QStringLiteral("dropped=%1").arg(st.framesDropped);
        }
        return ok(lines.join(u'\n') + u'\n');
    }
    if (verb == QLatin1String("SET")) {
        if (!owner)
            return fail(QStringLiteral("not the owner of this renderer"));
        if (args.isEmpty())
            return fail(QStringLiteral("invalid parameter "));
        // Validate everything first: a bad pair changes nothing.
        RendererConfig trial = m_config;
        std::optional<bool> visible;
        bool reopen = false, fullscreenOnly = true;
        for (const QString &a : args) {
            const qsizetype eq = a.indexOf(u'=');
            if (eq <= 0)
                return fail(QStringLiteral("invalid parameter %1").arg(a));
            const QString k = a.left(eq), v = a.mid(eq + 1);
            if (k == QLatin1String("visible")) { // the Preview button (SL§7.3): runtime only
                visible = v != QLatin1String("0") && v.compare(QLatin1String("false"), Qt::CaseInsensitive) != 0;
                continue;
            }
            if (k == QLatin1String("type"))
                return fail(QStringLiteral("type cannot change (REMOVE and ADD)"));
            QString e;
            if (!trial.set(QStringLiteral("output.%1.%2").arg(id, k), v, &e))
                return fail(e);
            reopen = true;
            fullscreenOnly = fullscreenOnly && k == QLatin1String("fullscreen");
        }
        if (reopen) {
            m_config = trial;
            persist();
            const auto w = isOpen(id);
            if (w && fullscreenOnly) {
                const bool fs = m_config.flag(QStringLiteral("output.%1.fullscreen").arg(id));
                runOnMain([w, fs] { w->setFullScreen(fs); });
            } else if (w || (!m_editMode && m_config.flag(QStringLiteral("output.%1.enabled").arg(id)))) {
                closeOutput(id);
                if (!m_editMode && m_config.flag(QStringLiteral("output.%1.enabled").arg(id)))
                    openOutputs({id});
            }
            con::info(con::Kind::OnAir, QStringLiteral("output %1: %2").arg(id, args.join(u' ')));
        }
        if (visible)
            if (const auto w = isOpen(id)) {
                const bool on = *visible;
                runOnMain([w, on] { w->setVisible(on); });
            }
        return ok();
    }
    return fail(QStringLiteral("invalid command ") + verb);
}

server::Answer RendererApp::formatCommand(const QString &echo, const QString &key, const QString &valueIn)
{
    // config-output-formats.md §1, §3: the Output Formats section from a GUI. The value
    // is applied at once (outputs.md §2.2: the program channel takes the new format,
    // the open outputs are reopened) and saved in the renderer's configuration file.
    auto ok = [] { return server::Answer{QString(), false}; };
    auto fail = [&echo](const QString &why) { return server::Answer{server::errorPayload(echo, why), true}; };
    QString value = valueIn.trimmed();
    if (value.size() >= 2 && value.startsWith(u'"') && value.endsWith(u'"'))
        value = value.mid(1, value.size() - 2).trimmed();
    const QString path = m_options.configPath.isEmpty() ? RendererConfig::defaultPath(m_options.instance) : m_options.configPath;
    auto save = [this, &path](const QStringList &keys) {
        QString e;
        if (!m_config.saveKeys(path, keys, &e))
            con::warning(con::Kind::System, QStringLiteral("output format: %1").arg(e));
    };
    QString e;
    if (key == QLatin1String("OBC_REFLECTIONS")) {
        // rt-reflections.md: saved in the configuration file; the device is created for
        // one engine, so the choice takes effect when the renderer is started again.
        if (!m_config.set(QStringLiteral("render.reflections"), value.toLower(), &e))
            return fail(e);
        if (!m_config.saveKeys(path, {QStringLiteral("render.reflections")}, &e))
            return fail(e);
        return ok();
    }
    if (key == QLatin1String("OBC_SAVE_AS_VIZ")) {
        // vdb-container.md V§5.6: files saved from now on name Viz as their writer; saved in the file.
        const QString v = value.toLower();
        const bool on = v == QLatin1String("1") || v == QLatin1String("true") || v == QLatin1String("on");
        if (!on && v != QLatin1String("0") && v != QLatin1String("false") && v != QLatin1String("off"))
            return fail(QStringLiteral("0 or 1 expected"));
        if (!m_config.set(QStringLiteral("hub.saveAsViz"), on ? QStringLiteral("true") : QStringLiteral("false"), &e))
            return fail(e);
        gh::setSaveAsViz(on);
        if (!m_config.saveKeys(path, {QStringLiteral("hub.saveAsViz")}, &e))
            return fail(e);
        return ok();
    }
    if (key == QLatin1String("FORMAT*ONAIR")) {
        if (!m_config.set(QStringLiteral("program.onAirFormat"), value, &e))
            return fail(e);
        m_controller->setOnAirFormat(value);
        save({QStringLiteral("program.onAirFormat")});
        return ok();
    }
    program::VideoFormat f = m_channel->format();
    if (key == QLatin1String("VIDEO*OUTPUT")) {
        const auto parsed = program::VideoFormat::fromId(value, m_screenPixels.isValid() && !m_screenPixels.isEmpty() ? m_screenPixels : QSize(1920, 1080));
        if (!parsed)
            return fail(QStringLiteral("invalid output format %1").arg(value));
        f = *parsed; // a new format resets the aspect to its own (§1.2)
        if (!applyProgramFormat(f, &e))
            return fail(e);
        m_config.set(QStringLiteral("program.format"), f.id, nullptr);
        m_config.set(QStringLiteral("program.aspect"), QStringLiteral("0"), nullptr);
        save({QStringLiteral("program.format"), QStringLiteral("program.aspect")});
        return ok();
    }
    // VIDEO*ASPECT
    bool isNumber = false;
    const double aspect = value.toDouble(&isNumber);
    if (!isNumber || aspect <= 0 || aspect > 10)
        return fail(QStringLiteral("invalid aspect %1").arg(value));
    f.aspect = aspect;
    if (!applyProgramFormat(f, &e))
        return fail(e);
    m_config.set(QStringLiteral("program.aspect"), QString::number(aspect, 'f', 6), nullptr);
    save({QStringLiteral("program.aspect")});
    return ok();
}

bool RendererApp::applyProgramFormat(const program::VideoFormat &f, QString *error)
{
    const program::VideoFormat now = m_channel->format();
    if (now.id == f.id && now.aspect == f.aspect && now.size == f.size)
        return true;
    QStringList reopen;
    for (const auto &w : std::as_const(m_windows))
        reopen << w->id();
    for (const auto &s : std::as_const(m_streams))
        reopen << s->id();
    for (const auto &d : std::as_const(m_displays))
        reopen << d->id();
    for (const QString &id : std::as_const(reopen))
        closeOutput(id);
    const bool ok = m_channel->setFormat(f, error);
    m_controller->applyFormat();
    openOutputs(reopen);
    if (ok)
        con::info(con::Kind::System, QStringLiteral("output format %1, %2 x %3, %4 Hz, aspect %5")
                                         .arg(f.keyword())
                                         .arg(f.size.width())
                                         .arg(f.size.height())
                                         .arg(f.clockRate.toDouble(), 0, 'f', 2)
                                         .arg(f.aspect, 0, 'f', 4));
    publishState();
    return ok;
}

void RendererApp::closeOutput(const QString &id)
{
    for (qsizetype i = 0; i < m_streams.size(); ++i)
        if (m_streams[i]->id() == id) {
            m_channel->removeOutput(id);
            m_streams.takeAt(i)->close(); // the trailer is written (≤ 2 s)
            con::info(con::Kind::OnAir, QStringLiteral("output %1 closed").arg(id));
            return;
        }
    for (qsizetype i = 0; i < m_displays.size(); ++i)
        if (m_displays[i]->id() == id) {
            m_channel->removeOutput(id);
            m_displays.takeAt(i)->close(); // the display goes black and back to the compositor
            con::info(con::Kind::OnAir, QStringLiteral("output %1 closed").arg(id));
            return;
        }
    for (qsizetype i = 0; i < m_windows.size(); ++i)
        if (m_windows[i]->id() == id) {
            m_channel->removeOutput(id);
            std::shared_ptr<output::WindowOutput> w = m_windows.takeAt(i);
            runOnMain([&] { w->close(); });
            con::info(con::Kind::OnAir, QStringLiteral("output %1 closed").arg(id));
            return;
        }
}

void RendererApp::loadScenes()
{
    QStringList loads;
    for (int i = 0; i < 3; ++i) {
        static const char *keys[] = {"program.load.back", "program.load.main", "program.load.front"};
        const QString v = m_config.value(QLatin1String(keys[i]));
        if (!v.isEmpty())
            loads << QStringLiteral("%1:%2").arg(i).arg(v);
    }
    loads += m_options.loads;
    QList<int> loaded;
    for (const QString &l : std::as_const(loads)) {
        const int layer = layerIndex(l.section(u':', 0, 0));
        const QString scene = l.section(u':', 1);
        if (layer < 0 || scene.isEmpty()) {
            con::warning(con::Kind::Scene, QStringLiteral("--load %1: expected <back|main|front|0|1|2>:<scene>").arg(l));
            continue;
        }
        const server::Answer a = m_controller->run(QStringLiteral("RENDERER*%1 SET_OBJECT %2").arg(QLatin1String(kLayerWords[layer]), scene));
        if (a.error)
            con::warning(con::Kind::Scene, QStringLiteral("load %1: %2").arg(l, a.payload));
        else {
            con::info(con::Kind::OnAir, QStringLiteral("RENDERER*%1 ← %2 %3").arg(QLatin1String(kLayerWords[layer]), scene, a.payload));
            loaded << layer;
        }
    }
    if (m_options.start || m_config.flag(QStringLiteral("program.start")))
        for (int layer : std::as_const(loaded))
            m_controller->run(QStringLiteral("%1*STAGE START").arg(QLatin1String(kSceneWords[layer])));
}

void RendererApp::startStats()
{
    const int seconds = m_config.number(QStringLiteral("log.stats"));
    if (seconds <= 0)
        return;
    m_statsThread = new QThread;
    m_statsThread->setObjectName(QStringLiteral("obc-stats"));
    auto *timer = new QTimer;
    timer->setInterval(seconds * 1000);
    timer->moveToThread(m_statsThread);
    program::ProgramChannel *ch = m_channel.get();
    server::CommandServer *srv = m_server.get();
    auto cursor = std::make_shared<quint64>(ch->stats().written());
    auto lastCommands = std::make_shared<quint64>(0);
    auto stats = m_stats;
    connect(timer, &QTimer::timeout, timer, [ch, srv, cursor, lastCommands, seconds, stats] {
        const QList<program::TickRecord> recs = ch->stats().readSince(cursor.get());
        const program::RunMetrics m = program::RunMetrics::of(recs, ch->format().periodNs() / 1e6);
        QStringList outs;
        for (const auto &o : ch->outputs()) {
            const program::OutputStatus s = o->status();
            if (o->kind() == QLatin1String("capture") && s.state == program::OutputStatus::State::Off)
                continue;
            outs << QStringLiteral("%1 %2 %3/%4").arg(o->id(), program::OutputStatus::stateName(s.state)).arg(s.framesDelivered).arg(s.framesDropped);
        }
        const quint64 commands = srv->counters().commands;
        const double cps = double(commands - *lastCommands) / seconds;
        *lastCommands = commands;
        const QString line = QStringLiteral("fps %1 | interval p50 %2 p99 %3 max %4 ms | late %5 | dropped %6 (total %7) | "
                                            "logic late %8 | render cpu p99 %9 ms | gpu p99 %10 ms | clock %11 | outputs %12 | "
                                            "clients %13 | commands/s %14")
                                 .arg(m.fps, 0, 'f', 2)
                                 .arg(m.interval.p50, 0, 'f', 2)
                                 .arg(m.interval.p99, 0, 'f', 2)
                                 .arg(m.interval.max, 0, 'f', 2)
                                 .arg(m.late)
                                 .arg(m.dropped)
                                 .arg(ch->droppedFrames())
                                 .arg(m.logicLate)
                                 .arg(m.cpu.p99, 0, 'f', 2)
                                 .arg(m.gpu.p99, 0, 'f', 2)
                                 .arg(ch->clockSource(), outs.join(QStringLiteral(", ")))
                                 .arg(srv->connectedCount())
                                 .arg(cps, 0, 'f', 0);
        {
            QMutexLocker lock(&stats->mutex);
            stats->last = line;
        }
        con::info(con::Kind::Stats, line); // file only (SC§3)
    });
    connect(m_statsThread, &QThread::started, timer, [timer] {
        program::applyThreadRole(program::ThreadRole::Background);
        timer->start();
    });
    connect(m_statsThread, &QThread::finished, timer, &QObject::deleteLater);
    m_statsThread->start();
}

void RendererApp::runBench()
{
    // OX§5.5: one phase on MAIN_LAYER for N seconds; the OT§8.2 metrics as JSON.
    if (!m_options.benchScene.isEmpty()) {
        const server::Answer a = m_controller->run(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT %1").arg(m_options.benchScene));
        if (a.error) {
            qCCritical(lcApp).noquote() << "bench scene:" << a.payload;
            m_exitCode = 2;
            QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(2); }, Qt::QueuedConnection);
            return;
        }
    }
    const bool playing = m_options.benchPhase != QLatin1String("P1");
    auto *loop = new QTimer(this);
    if (playing) {
        m_controller->run(QStringLiteral("MAIN_SCENE*STAGE START"));
        // Playback: every top-level director from 0, re-based every second (as NF§5.2's loop).
        loop->setInterval(1000);
        connect(loop, &QTimer::timeout, this, [this] { m_controller->run(QStringLiteral("MAIN_SCENE*STAGE START")); });
        loop->start();
    }
    auto gpuSamples = std::make_shared<QList<double>>();
    auto *gpuTimer = new QTimer(this);
    gpuTimer->setInterval(1000);
    connect(gpuTimer, &QTimer::timeout, this, [gpuSamples] {
        auto *p = new QProcess;
        QObject::connect(p, &QProcess::finished, p, [p, gpuSamples] {
            bool ok = false;
            const double v = QString::fromLatin1(p->readAllStandardOutput()).trimmed().section(u'\n', 0, 0).toDouble(&ok);
            if (ok)
                gpuSamples->append(v);
            p->deleteLater();
        });
        p->start(QStringLiteral("nvidia-smi"), {QStringLiteral("--query-gpu=utilization.gpu"), QStringLiteral("--format=csv,noheader,nounits")});
    });
    QTimer::singleShot(m_options.benchWarmup * 1000, this, [this, loop, gpuTimer, gpuSamples] {
        auto cursor = std::make_shared<quint64>(m_channel->stats().written());
        const double cpu0 = processCpuSeconds();
        QElapsedTimer *wall = new QElapsedTimer;
        wall->start();
        gpuTimer->start();
        QTimer::singleShot(m_options.benchSeconds * 1000, this, [this, cursor, cpu0, wall, loop, gpuTimer, gpuSamples] {
            const QList<program::TickRecord> recs = m_channel->stats().readSince(cursor.get());
            const double cpu = (processCpuSeconds() - cpu0) / (wall->elapsed() / 1000.0);
            delete wall;
            loop->stop();
            gpuTimer->stop();
            const program::VideoFormat &f = m_channel->format();
            const double periodMs = f.periodNs() / 1e6;
            const program::RunMetrics m = program::RunMetrics::of(recs, periodMs);
            // A7 / A8 numbers (OX§5.4): p99 ≤ 16.9 ms and max ≤ 33.4 ms at 60 Hz; 20.2 / 40.4 at 50 Hz.
            const double rate = f.clockRate.toDouble();
            const double p99Gate = rate > 55 ? 16.9 : 20.2 * 50.0 / rate;
            const double maxGate = rate > 55 ? 33.4 : 40.4 * 50.0 / rate;
            QJsonObject gate{{QStringLiteral("intervalP99"), m.interval.p99 <= p99Gate},
                             {QStringLiteral("intervalMax"), m.interval.max <= maxGate},
                             {QStringLiteral("dropped"), m.dropped == 0},
                             {QStringLiteral("late"), m.late == 0},
                             {QStringLiteral("logicLate"), m.logicLate == 0},
                             {QStringLiteral("renderCpuP99"), m.cpu.p99 <= 8.0}};
            bool pass = true;
            for (auto it = gate.begin(); it != gate.end(); ++it)
                pass = pass && it.value().toBool();
            double gpuMean = 0;
            for (double g : *gpuSamples)
                gpuMean += g / std::max<qsizetype>(1, gpuSamples->size());
            QJsonObject env{
                {QStringLiteral("host"), QSysInfo::machineHostName()},
                {QStringLiteral("backend"), m_channel->backendName()},
                {QStringLiteral("device"), m_channel->deviceName()},
                {QStringLiteral("driver"), run(QStringLiteral("nvidia-smi"), {QStringLiteral("--query-gpu=driver_version"), QStringLiteral("--format=csv,noheader")})},
                {QStringLiteral("gpuProcesses"), run(QStringLiteral("nvidia-smi"), {QStringLiteral("--query-compute-apps=pid,process_name"), QStringLiteral("--format=csv,noheader")})},
                {QStringLiteral("cpuGovernor"), readText(QStringLiteral("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"))},
                {QStringLiteral("clockSource"), m_channel->clockSource()},
                {QStringLiteral("platform"), QGuiApplication::platformName()},
                {QStringLiteral("waylandDisplay"), qEnvironmentVariable("WAYLAND_DISPLAY")},
            };
            QJsonArray outs;
            for (const auto &o : m_channel->outputs()) {
                const program::OutputStatus s = o->status();
                outs.append(QJsonObject{{QStringLiteral("id"), o->id()},
                                        {QStringLiteral("state"), program::OutputStatus::stateName(s.state)},
                                        {QStringLiteral("delivered"), qint64(s.framesDelivered)},
                                        {QStringLiteral("dropped"), qint64(s.framesDropped)}});
            }
            QJsonObject out{{QStringLiteral("format"), f.id},
                            {QStringLiteral("scene"), m_options.benchScene},
                            {QStringLiteral("phase"), m_options.benchPhase},
                            {QStringLiteral("metrics"), m.toJson()},
                            {QStringLiteral("processCpuCores"), cpu},
                            {QStringLiteral("gpuUtilisationMean"), gpuMean},
                            {QStringLiteral("gate"), gate},
                            {QStringLiteral("pass"), pass},
                            {QStringLiteral("outputs"), outs},
                            {QStringLiteral("environment"), env}};
            const QString line = QStringLiteral("bench %1 %2 %3 s: %4, process cpu %5 cores, gpu %6 %% -> %7")
                                     .arg(m_options.benchScene, m_options.benchPhase)
                                     .arg(m_options.benchSeconds)
                                     .arg(m.summary())
                                     .arg(cpu, 0, 'f', 2)
                                     .arg(gpuMean, 0, 'f', 0)
                                     .arg(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"));
            std::fprintf(stdout, "%s\n", qPrintable(line));
            std::fflush(stdout);
            if (!m_options.benchOut.isEmpty()) {
                QDir().mkpath(m_options.benchOut);
                const QString name = QStringLiteral("%1/bench-%2-%3-%4.json")
                                         .arg(m_options.benchOut, QFileInfo(m_options.benchScene).completeBaseName().replace(u'*', u'_').replace(u'/', u'_'),
                                              m_options.benchPhase, f.id);
                QFile file(name);
                if (file.open(QIODevice::WriteOnly))
                    file.write(QJsonDocument(out).toJson());
            }
            QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(0); }, Qt::QueuedConnection);
        });
    });
}

void RendererApp::reloadCore()
{
    // OO§6.5: re-read the file; outputs are applied, the rest needs a restart. Without a file
    // at start, the default one the GUI keys may have written since (live-sources.md LS§2).
    QString path = m_options.configPath;
    if (path.isEmpty() && QFileInfo::exists(RendererConfig::defaultPath(m_options.instance)))
        path = RendererConfig::defaultPath(m_options.instance);
    if (path.isEmpty()) {
        con::info(con::Kind::System, QStringLiteral("SIGHUP: no configuration file to re-read"));
        return;
    }
    RendererConfig fresh;
    QString e;
    if (!fresh.loadFile(path, &e)) {
        con::warning(con::Kind::System, QStringLiteral("SIGHUP: configuration not applied: %1").arg(e));
        return;
    }
    for (const QString &k : {QStringLiteral("program.format"), QStringLiteral("render.backend"), QStringLiteral("render.device"),
                             QStringLiteral("render.reflections"), QStringLiteral("communication.port")})
        if (fresh.value(k) != m_config.value(k))
            con::warning(con::Kind::System, QStringLiteral("SIGHUP: %1 changed: needs a restart (not applied)").arg(k));
    const QStringList before = m_config.outputIds(), after = fresh.outputIds();
    QStringList reopen;
    for (const QString &id : before) {
        bool same = after.contains(id);
        if (same)
            for (const char *k : {"type", "monitor", "fullscreen", "geometry", "scale", "vsync", "clockMaster", "enabled", "title"})
                same = same && fresh.outputValue(id, QLatin1String(k)) == m_config.outputValue(id, QLatin1String(k));
        if (same)
            for (const QString &k : RendererConfig::streamKeyNames())
                same = same && fresh.outputValue(id, k) == m_config.outputValue(id, k);
        if (!same) {
            closeOutput(id);
            if (after.contains(id))
                reopen << id;
        }
    }
    for (const QString &id : after)
        if (!before.contains(id))
            reopen << id;
    for (const QString &id : before)
        m_config.removeOutput(id);
    for (const QString &id : after)
        for (const char *k : {"type", "monitor", "fullscreen", "geometry", "title", "scale", "vsync", "clockMaster", "keyPreview", "hideCursor", "enabled"}) {
            const QString key = QStringLiteral("output.%1.%2").arg(id, QLatin1String(k));
            if (fresh.has(key))
                m_config.set(key, fresh.value(key), nullptr);
        }
    for (const QString &id : after)
        for (const QString &k : RendererConfig::streamKeyNames()) {
            const QString key = QStringLiteral("output.%1.%2").arg(id, k);
            if (fresh.has(key))
                m_config.set(key, fresh.value(key), nullptr);
        }
    if (!m_editMode)
        openOutputs(reopen);
    con::info(con::Kind::System, QStringLiteral("SIGHUP: outputs reopened: %1").arg(reopen.isEmpty() ? QStringLiteral("none") : reopen.join(QStringLiteral(", "))));
    // Live channel sources (LS§2): every [livein.<n>] section again; a changed channel restarts.
    m_config.clearLiveIn();
    for (const int n : fresh.liveInChannels())
        for (const QString &k : fresh.liveInKeys(n))
            m_config.set(QStringLiteral("livein.%1.%2").arg(n).arg(k), fresh.liveInValue(n, k), nullptr);
    m_config.set(QStringLiteral("livein.inactiveMode"), fresh.value(QStringLiteral("livein.inactiveMode")), nullptr);
    applyLiveInputs(m_config);
    // The Clip channel players (CP§4).
    for (const char *k : {"clipin.root", "clipin.aliases", "clipin.channels", "clipin.buffer", "clipin.loadOnSceneLoad"})
        m_config.set(QLatin1String(k), fresh.value(QLatin1String(k)), nullptr);
    applyClipPlayers(m_config);
}

// The GUI channel's OBC_LIVEIN keys (live-sources.md LS§4) on the interpreter thread:
// applied to the sources at once and saved in the renderer's configuration file.
class RendererLiveControl : public native::LiveInputControl
{
public:
    explicit RendererLiveControl(RendererApp *app) : m_app(app) {}
    std::optional<QString> get(const QString &key) override
    {
        return m_app->m_liveIn ? livein::keyGet(*m_app->m_liveIn, key) : std::nullopt;
    }
    QString set(const QString &key, const QString &value) override
    {
        if (!m_app->m_liveIn)
            return QStringLiteral("not available");
        int channel = 0;
        const QString e = livein::keySet(*m_app->m_liveIn, key, value, &channel);
        if (!e.isEmpty())
            return e;
        RendererConfig &cfg = m_app->m_config;
        const QString path = m_app->m_options.configPath.isEmpty() ? RendererConfig::defaultPath(m_app->m_options.instance) : m_app->m_options.configPath;
        QString w;
        if (channel > 0) {
            const QString fk = livein::fileKeyOf(key.section(u'*', 2));
            cfg.set(QStringLiteral("livein.%1.%2").arg(channel).arg(fk), livein::configValue(m_app->m_liveIn->config(channel), fk), nullptr);
            if (!cfg.saveLiveIn(path, channel, &w))
                con::warning(con::Kind::System, QStringLiteral("live input %1: %2").arg(channel).arg(w));
            con::info(con::Kind::System, QStringLiteral("live input %1: %2 = %3").arg(channel).arg(fk, fk == QLatin1String("source") ? livein::redactedSource(value) : value));
        } else {
            const auto mode = render::live::inactiveMode();
            cfg.set(QStringLiteral("livein.inactiveMode"),
                    mode == render::live::InactiveMode::Transparent ? QStringLiteral("transparent")
                    : mode == render::live::InactiveMode::Black     ? QStringLiteral("black")
                                                                    : QStringLiteral("testcard"),
                    nullptr);
            if (!cfg.saveKeys(path, {QStringLiteral("livein.inactiveMode")}, &w))
                con::warning(con::Kind::System, QStringLiteral("live inputs: %1").arg(w));
        }
        return {};
    }

private:
    RendererApp *m_app;
};

void RendererApp::startLiveInputs()
{
    m_liveIn = std::make_shared<livein::LiveInputManager>();
    // Rate-limited by the sources (LS§4): one line per state change, a repeated error every 30 s.
    m_liveIn->setLogger([](int channel, const QString &message, bool error) {
        if (error)
            con::warning(con::Kind::System, QStringLiteral("live input %1: %2").arg(channel).arg(message));
        else
            con::info(con::Kind::System, QStringLiteral("live input %1: %2").arg(channel).arg(message));
    });
    if (!livein::decodingAvailable())
        con::warning(con::Kind::System, QStringLiteral("live inputs: built without FFmpeg, sources disabled"));
    else if (!livein::devicesAvailable())
        con::warning(con::Kind::System, QStringLiteral("live inputs: built without libavdevice, capture device sources disabled"));
    applyLiveInputs(m_config);
    m_interpreter->setLiveInputControl(std::make_shared<RendererLiveControl>(this));
}

void RendererApp::applyLiveInputs(const RendererConfig &config)
{
    if (!m_liveIn)
        return;
    const QString inactive = config.value(QStringLiteral("livein.inactiveMode"));
    render::live::setInactiveMode(inactive == QLatin1String("transparent") ? render::live::InactiveMode::Transparent
                                  : inactive == QLatin1String("black")     ? render::live::InactiveMode::Black
                                                                           : render::live::InactiveMode::TestCard);
    for (int n = 1; n <= livein::Channels; ++n) {
        livein::SourceConfig c;
        for (const QString &k : RendererConfig::liveInKeyNames())
            livein::setConfigValue(c, k, config.liveInValue(n, k), nullptr);
        m_liveIn->configure(n, c); // only a changed channel restarts
    }
}

void RendererApp::startClipPlayers()
{
    // CP§4: the players of Clip 1 … 32, global to the process; the program clock steps them
    // (render::live::programTick), the stage clip keys drive them (render::live::stageClip).
    m_clips = std::make_shared<livein::ClipPlayerManager>();
    if (!livein::clipDecodingAvailable())
        con::warning(con::Kind::System, QStringLiteral("clip channels: built without FFmpeg, files cannot be played"));
    QPointer<RendererApp> self(this);
    m_clipControl = std::make_shared<livein::ClipControl>(m_clips, [self](const QString &fileKey, const QString &value) {
        // A key changed through CONFIGURATION*OBC_CLIPIN (interpreter thread): kept in the configuration file.
        QMetaObject::invokeMethod(
            self.data(), [self, fileKey, value] {
                if (!self)
                    return;
                RendererConfig &cfg = self->m_config;
                cfg.set(fileKey, value, nullptr);
                const QString path = self->m_options.configPath.isEmpty() ? RendererConfig::defaultPath(self->m_options.instance) : self->m_options.configPath;
                QString w;
                if (!cfg.saveKeys(path, {fileKey}, &w))
                    con::warning(con::Kind::System, QStringLiteral("clip channels: %1").arg(w));
                con::info(con::Kind::System, QStringLiteral("clip channels: %1 = %2").arg(fileKey, value));
            },
            Qt::QueuedConnection);
    });
    applyClipPlayers(m_config);
    m_interpreter->setClipPlayerControl(m_clipControl);
    con::info(con::Kind::System, QStringLiteral("clip channels: %1 players, clip root %2").arg(m_clips->channels()).arg(livein::clipRootsText(m_clips->paths())));
}

void RendererApp::applyClipPlayers(const RendererConfig &config)
{
    if (!m_clips)
        return;
    m_clips->setPaths(livein::parseClipPaths(config.value(QStringLiteral("clipin.root")), config.value(QStringLiteral("clipin.aliases"))));
    m_clips->setChannels(config.value(QStringLiteral("clipin.channels")).toInt());
    m_clips->setBufferFrames(config.value(QStringLiteral("clipin.buffer")).toInt());
    if (m_clipControl)
        m_clipControl->setLoadOnSceneLoad(config.value(QStringLiteral("clipin.loadOnSceneLoad")) == QLatin1String("true"));
    if (const auto f = program::VideoFormat::fromId(config.value(QStringLiteral("program.format"))))
        m_clips->setOutputRate(f->clockRate.toDouble(), f->frameRate.toDouble());
}

void RendererApp::shutdownCore()
{
    con::info(con::Kind::System, QStringLiteral("shutdown: stop accepting"));
    if (m_loginPipe) {
        // The reader thread stays blocked in read() until the editor closes the pipe
        // (or this process ends); it posts no more lines.
        QMutexLocker lock(&m_loginPipe->mutex);
        m_loginPipe->app = nullptr;
    }
    if (m_hubPending) {
        m_hubPending->disconnect(this);
        m_hubPending->disconnectFromServer();
        m_hubPending.reset();
    }
    if (m_statsThread) {
        m_statsThread->quit();
        m_statsThread->wait();
        delete m_statsThread;
        m_statsThread = nullptr;
    }
    if (m_guiServer)
        m_guiServer->stop(); // stop accepting; the GUI clients go (their editors with them)
    if (m_binaryServer)
        m_binaryServer->stop();
    if (m_server)
        m_server->stop(); // stop accepting; the clients go
    for (const auto &srv : m_sessionServers)
        srv->stop();
    for (const auto &srv : m_gfxServers)
        srv->stop();
    if (m_shm)
        m_shm->stop();
    if (m_feedback)
        m_feedback->stop();
    for (const auto &d : std::as_const(m_displays)) {
        if (m_channel)
            m_channel->removeOutput(d->id());
        d->close();
    }
    m_displays.clear();
    if (!m_streams.isEmpty()) {
        // Streams write their trailer (OO§6.3); each close() returns within 2 s.
        for (const auto &st : std::as_const(m_streams)) {
            if (m_channel)
                m_channel->removeOutput(st->id());
            st->close();
        }
        m_streams.clear();
        con::info(con::Kind::System, QStringLiteral("shutdown: streams closed"));
    }
    if (!m_windows.isEmpty()) {
        for (const auto &w : std::as_const(m_windows))
            if (m_channel)
                m_channel->removeOutput(w->id());
        runOnMain([this] {
            for (const auto &w : std::as_const(m_windows))
                w->close();
        });
        m_windows.clear();
        con::info(con::Kind::System, QStringLiteral("shutdown: outputs closed"));
    }
    m_gui.reset();
    if (m_monitorLink) {
        QMutexLocker lock(&m_monitorLink->mutex);
        m_monitorLink->service = nullptr; // no programFrameArrived() into the destroyed service
    }
    m_viewService.reset(); // its render thread before the program channel's Vulkan instance
    if (m_viewFallback)
        runOnMain([this] { m_viewFallback.reset(); });
    m_guiServer.reset();
    m_binaryServer.reset();
    m_controller.reset();
    m_sessionServers.clear();
    m_shm.reset();
    m_feedback.reset();
    if (m_channel) {
        m_channel->stop(); // finishes the current frame
        // The Vulkan instance / fallback surface were made on the main thread: released there.
        runOnMain([this] { m_channel.reset(); });
    }
    if (m_liveIn) {
        m_liveIn->stopAll(); // the decoder threads (live-sources.md LS§3.5)
        m_liveIn.reset();
    }
    m_interpreter.reset(); // scenes closed without saving
    con::info(con::Kind::System, QStringLiteral("shutdown: scenes closed without saving"));
    m_server.reset();
    stopHubRetry();
    if (m_hub) {
        m_hub->logoffAndWait(1500);
        m_hub.reset();
        con::info(con::Kind::Hub, QStringLiteral("logged out"));
    }
}

} // namespace obc::renderer
