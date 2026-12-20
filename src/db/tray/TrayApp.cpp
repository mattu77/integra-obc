#include "TrayApp.h"
#include "help/HelpMenu.h"

#include "DbConfig.h"
#include "DbControl.h"
#include "DbPlatform.h"
#include "DbService.h"
#include "platform/XdgDirs.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHostInfo>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QLockFile>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QProcess>
#include <QSettings>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QSystemTrayIcon>
#include <QUrl>

#include <cstdio>

#ifdef Q_OS_WIN
#include <QThreadPool>

#include <windows.h>

#include <thread>
#else
#include <unistd.h>
#endif

namespace obc::db::tray {

namespace {

// QStandardPaths honours XDG_* on Linux only; the tests redirect them everywhere.
QString writableDir(const char *xdg, QStandardPaths::StandardLocation location)
{
    const QString env = obc::platform::xdgOverride(xdg);
    if (!env.isEmpty())
        return env;
    return QStandardPaths::writableLocation(location);
}

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

bool spawnDetached(const QString &program, const QStringList &args, const QString &logFile, qint64 *pid, QString *error)
{
    QProcess p;
    p.setProgram(program);
    p.setArguments(args);
    p.setWorkingDirectory(QDir::homePath());
    p.setStandardInputFile(QProcess::nullDevice());
    p.setStandardOutputFile(QProcess::nullDevice());
    // The server writes its own rotated log (D§5); its stderr copy would grow
    // without a bound in a file, so only a start-up capture is kept.
    p.setStandardErrorFile(logFile.isEmpty() ? QProcess::nullDevice() : logFile, QIODevice::Truncate);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("NOTIFY_SOCKET")); // the tray's own service manager is not the server's
    p.setProcessEnvironment(env);
#ifdef Q_OS_WIN
    // obc-db is a console program: no window for the tray's server.
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
#endif
    if (!p.startDetached(pid)) {
        *error = QStringLiteral("cannot start %1: %2").arg(program, p.errorString());
        return false;
    }
    return true;
}

} // namespace

std::unique_ptr<QMessageBox> newFirstRunQuestion(const QString &dataDir, QCheckBox **demo)
{
    auto ask = std::make_unique<QMessageBox>(QMessageBox::Question, QStringLiteral("OBC Database"),
                                             QStringLiteral("There is no database in %1 yet. Create it now?").arg(dataDir),
                                             QMessageBox::Yes | QMessageBox::No);
    auto *box = new QCheckBox(QStringLiteral("Add the demo content (a Demo folder with a sample scene)"), ask.get());
    box->setObjectName(QStringLiteral("addDemoContent"));
    box->setChecked(true);
    ask->setCheckBox(box);
    help::setHelpId(ask.get(), help::id::DatabaseInit);
    if (demo)
        *demo = box;
    return ask;
}

std::unique_ptr<QInputDialog> newPasswordDialog(const QString &label)
{
    auto d = std::make_unique<QInputDialog>();
    d->setWindowTitle(QStringLiteral("OBC Database"));
    d->setInputMode(QInputDialog::TextInput);
    d->setLabelText(label);
    d->setTextEchoMode(QLineEdit::Password);
    help::setHelpId(d.get(), help::id::DatabaseInit);
    return d;
}

std::unique_ptr<QMessageBox> newStopQuestion(int n)
{
    auto box = std::make_unique<QMessageBox>(QMessageBox::Question, QStringLiteral("Stop OBC Database"),
                                             QStringLiteral("%1 client%2 connected. Stop the server anyway?")
                                                 .arg(n)
                                                 .arg(n == 1 ? QStringLiteral(" is") : QStringLiteral("s are")),
                                             QMessageBox::Yes | QMessageBox::No);
    help::setHelpId(box.get(), help::id::DatabaseTray);
    return box;
}

TrayApp::TrayApp(TrayOptions opt, QObject *parent)
    : QObject(parent)
    , m_opt(std::move(opt))
{
    const DbConfig cfg = DbConfig::load(m_opt.dataDir);
    m_socketPath = controlSocketPath(cfg);
    m_presencePath = controlPresencePath(cfg);
    m_healthUrl = QStringLiteral("http://127.0.0.1:%1").arg(cfg.httpPort);
    m_logFile = cfg.absoluteLogFile();
    {
        // the server's default data directory, as a unit without OBC_DB_DATA would see it
        const QByteArray saved = qgetenv("OBC_DB_DATA");
        qunsetenv("OBC_DB_DATA");
        m_defaultDataDir = DbConfig::defaultDataDir();
        if (!saved.isNull())
            qputenv("OBC_DB_DATA", saved);
    }
    m_ctl.obcDbExe = m_opt.obcDbExe;
    m_ctl.dataDir = m_opt.dataDir;
    m_ctl.systemctl = m_opt.systemctl;
    m_ctl.mode = m_opt.mode == QLatin1String("systemd")   ? ServiceMode::SystemdUser
                 : m_opt.mode == QLatin1String("service") ? ServiceMode::WindowsService
                                                          : ServiceMode::Direct;
#ifdef Q_OS_WIN
    m_ctl.queryService = [] {
        const WinServiceInfo i = winServiceQuery();
        return UnitStatus::fromService(i.installed, i.state, i.exitCode, i.startType, i.dataDir);
    };
    // The SCM calls can wait for the service: off the GUI thread.
    m_ctl.scm = [this](Action a, ServiceController::Done done) {
        QThreadPool::globalInstance()->start([this, a, done] {
            QString err;
            bool denied = false, ok = true;
            if (a == Action::Stop || a == Action::Restart)
                ok = winServiceStop(a == Action::Restart ? 60000 : 0, &err, &denied);
            if (ok && (a == Action::Start || a == Action::Restart))
                ok = winServiceStart(&err, &denied);
            if (!ok && denied) // T§3 item 4: UAC only when the user lacks the right
                ok = winServiceElevated(a != Action::Stop, &err);
            QMetaObject::invokeMethod(this, [done, ok, err] { done(ok, err); }, Qt::QueuedConnection);
        });
    };
#endif
    m_ctl.run = [this](const QString &program, const QStringList &args, std::function<void(int, const QByteArray &)> done) {
        auto *p = new QProcess(this);
        p->setProcessChannelMode(QProcess::MergedChannels);
        connect(p, &QProcess::finished, this, [p, done](int code, QProcess::ExitStatus st) {
            done(st == QProcess::NormalExit ? code : -1, p->readAll());
            p->deleteLater();
        });
        connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                done(-1, p->errorString().toUtf8());
                p->deleteLater();
            }
        });
        p->start(program, args);
    };
    m_ctl.spawn = spawnDetached;
    m_ctl.control = [this](const QJsonObject &req, std::function<void(const QJsonObject &, const QString &)> done) {
        controlAsync(req, std::move(done));
    };
    m_ctl.serveLog = writableDir("XDG_CACHE_HOME", QStandardPaths::GenericCacheLocation) + QStringLiteral("/obc-db-tray/serve-stderr.log");

    m_replyTimeout.setSingleShot(true);
    connect(&m_replyTimeout, &QTimer::timeout, this, [this] {
        m_conn->abort();
        m_probeInFlight = false;
        evaluate({});
    });
    connect(&m_poll, &QTimer::timeout, this, &TrayApp::tick);
    m_anim.setInterval(500);
    connect(&m_anim, &QTimer::timeout, this, [this] {
        m_frame ^= 1;
        if (m_icon)
            m_icon->setIcon(iconFor(m_sm.state(), m_frame));
    });
}

TrayApp::~TrayApp()
{
    if (m_icon)
        m_icon->hide();
}

QString TrayApp::configHome() const
{
    return writableDir("XDG_CONFIG_HOME", QStandardPaths::GenericConfigLocation);
}

bool TrayApp::start()
{
    // One tray per data directory (and user).
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const QByteArray h = QCryptographicHash::hash(QDir(m_opt.dataDir).absolutePath().toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
    m_lock = std::make_unique<QLockFile>((runtime.isEmpty() ? QDir::tempPath() : runtime) + QStringLiteral("/obc-db-tray-")
                                         + QString::fromLatin1(h) + QStringLiteral(".lock"));
    m_lock->setStaleLockTime(0);
    if (!m_lock->tryLock(0)) {
        fprintf(stderr, "obc-db-tray: another tray already shows %s\n", qPrintable(m_opt.dataDir));
        return false;
    }
    m_conn = new QLocalSocket(this);
    connect(m_conn, &QLocalSocket::connected, this, [this] {
        m_conn->write(QByteArrayLiteral("{\"cmd\":\"status\"}\n"));
        m_replyTimeout.start(4000);
    });
    connect(m_conn, &QLocalSocket::readyRead, this, [this] {
        while (m_conn->canReadLine()) {
            const QJsonObject o = QJsonDocument::fromJson(m_conn->readLine(4 * 1024 * 1024)).object();
            onProbeAnswer(o);
        }
    });
    connect(m_conn, &QLocalSocket::disconnected, this, &TrayApp::onProbeLost);
    connect(m_conn, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError e) {
        // No server (not found / refused) or the peer went away. Evaluate
        // once, after the socket settled (the error comes before the state change).
        if (e == QLocalSocket::PeerClosedError)
            return; // `disconnected` follows
        QTimer::singleShot(0, this, [this] {
            if (m_conn->state() != QLocalSocket::ConnectedState) {
                m_conn->abort();
                onProbeLost();
            }
        });
    });
    m_watcher = new QFileSystemWatcher(this);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        // the control socket appeared or went away: look now, not at the next tick
        if (!m_probeInFlight)
            QTimer::singleShot(150, this, &TrayApp::tick);
    });
    watchPaths();

    if (!m_opt.headless) {
        buildMenu();
        m_icon = new QSystemTrayIcon(this);
        m_icon->setContextMenu(m_menu.get());
        m_icon->setIcon(iconFor(TrayState::Unknown, 0));
        m_icon->setToolTip(QStringLiteral("OBC Database"));
        connect(m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
            if (r != QSystemTrayIcon::Trigger && r != QSystemTrayIcon::DoubleClick)
                return;
            if (isUp(m_sm.state()))
                openWeb();
            else
                notifyText(QStringLiteral("status"), m_sm.titleLine().mid(2));
        });
        m_icon->show();
    }
    if (m_opt.commandsFromStdin) {
#ifdef Q_OS_WIN
        // No notifier for console or pipe handles on Windows: a reader thread.
        // It sleeps in ReadFile until the process exits.
        std::thread([this] {
            char buf[4096];
            DWORD n = 0;
            while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), buf, sizeof buf, &n, nullptr) && n > 0) {
                const QByteArray data(buf, int(n));
                QMetaObject::invokeMethod(this, [this, data] { addStdinData(data); }, Qt::QueuedConnection);
            }
        }).detach();
#else
        m_stdin = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, this);
        connect(m_stdin, &QSocketNotifier::activated, this, &TrayApp::onStdin);
#endif
    }
    m_autoStartPending = QSettings(configHome() + QStringLiteral("/obc-db-tray.conf"), QSettings::IniFormat)
                             .value(QStringLiteral("server/start_with_tray"), false)
                             .toBool();
    out(QStringLiteral("tray data-dir %1 socket %2").arg(m_opt.dataDir, m_socketPath));
    if (m_opt.mode != QLatin1String("auto")) {
        m_detected = true;
        out(QStringLiteral("mode %1").arg(modeName(m_ctl.mode)));
    }
    m_poll.start(m_opt.fastIntervalMs);
    tick();
    return true;
}

void TrayApp::watchPaths()
{
    QStringList want;
    for (const QString &d : {QFileInfo(m_presencePath).absolutePath(), m_opt.dataDir})
        if (QFileInfo(d).isDir() && !m_watcher->directories().contains(d))
            want << d;
    if (!want.isEmpty())
        m_watcher->addPaths(want);
}

// --- polling ---------------------------------------------------------------------------------

void TrayApp::tick()
{
    watchPaths();
    const bool detect = m_opt.mode == QLatin1String("auto") && (!m_detected || m_sinceDetect.elapsed() > 30000);
    if ((detect || m_ctl.mode != ServiceMode::Direct) && !m_unitInFlight) {
        m_unitInFlight = true;
        if (detect)
            m_sinceDetect.start();
        m_ctl.queryUnit([this, detect](const UnitStatus &u) {
            m_unitInFlight = false;
            if (detect) {
                const ServiceMode m = chooseMode(u, m_opt.dataDir, m_defaultDataDir);
                if (!m_detected || m != m_ctl.mode)
                    out(QStringLiteral("mode %1").arg(modeName(m)));
                m_ctl.mode = m;
                m_detected = true;
                updateMenu();
            }
            m_unit = m_ctl.mode != ServiceMode::Direct ? u : UnitStatus{};
            if (detect)
                probeSocket();
        });
    }
    probeSocket();
}

void TrayApp::probeSocket()
{
    if (m_probeInFlight)
        return;
    m_probeInFlight = true;
    if (m_conn->state() == QLocalSocket::ConnectedState) {
        m_conn->write(QByteArrayLiteral("{\"cmd\":\"status\"}\n"));
        m_replyTimeout.start(4000);
    } else {
        if (m_conn->state() != QLocalSocket::UnconnectedState)
            m_conn->abort();
        m_conn->connectToServer(m_socketPath);
    }
}

void TrayApp::onProbeAnswer(const QJsonObject &o)
{
    m_replyTimeout.stop();
    m_probeInFlight = false;
    ServerProbe p = ServerProbe::fromJson(o);
    if (!o.value(QStringLiteral("ok")).toBool())
        p.answered = false;
    evaluate(p);
}

void TrayApp::onProbeLost()
{
    m_replyTimeout.stop();
    const bool wasInFlight = m_probeInFlight;
    m_probeInFlight = false;
    if (m_ctl.mode == ServiceMode::WindowsService && m_unit.activeState == QLatin1String("active")) {
        probeHttp(); // the pipe admits the installing user and administrators only
        return;
    }
    evaluate({});
    // after a disconnect the process is usually on its way out: look again soon
    if (!wasInFlight)
        QTimer::singleShot(300, this, &TrayApp::tick);
}

// T§3: the health endpoint for a server whose control channel is closed to
// this user (Windows service, another user installed it).
void TrayApp::probeHttp()
{
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(m_healthUrl + QStringLiteral("/health"))};
    req.setTransferTimeout(3000);
    QNetworkReply *r = m_nam->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
        ServerProbe p;
        if (!o.isEmpty()) {
            p = ServerProbe::fromJson(o);
            p.url = m_healthUrl;
        }
        evaluate(p);
    });
}

bool TrayApp::pidAlive(qint64 pid) const
{
    return platform::processAlive(pid);
}

void TrayApp::evaluate(const ServerProbe &probe)
{
    if (!m_detected)
        return; // the first state is shown once the service mode is known
    TrayObservation o;
    o.probe = probe;
    o.pidAlive = !probe.answered && pidAlive(m_sm.watchedPid());
    o.socketPresent = QFileInfo::exists(m_presencePath);
    o.unit = m_unit;
    const QList<TrayEvent> ev = m_sm.observe(o, nowMs());
    applyState();
    handleEvents(ev);
    if (m_firstObservation) {
        m_firstObservation = false;
        // "Start server with the tray" (T§2, child-process mode only)
        if (m_autoStartPending && m_ctl.mode == ServiceMode::Direct && m_sm.state() == TrayState::Stopped)
            startServer();
        m_autoStartPending = false;
    }
}

void TrayApp::handleEvents(const QList<TrayEvent> &ev)
{
    for (const TrayEvent &e : ev)
        notify(e);
}

void TrayApp::applyState()
{
    const TrayState s = m_sm.state();
    if (s != m_shownState) {
        out(QStringLiteral("state %1 %2").arg(stateName(s), m_sm.reason()));
        m_shownState = s;
        const bool busy = s == TrayState::Starting || s == TrayState::Stopping;
        if (busy && !m_anim.isActive())
            m_anim.start();
        else if (!busy)
            m_anim.stop();
        if (m_icon)
            m_icon->setIcon(iconFor(s, m_frame));
    }
    const QString tip = m_sm.tooltip();
    if (tip != m_shownTooltip) {
        m_shownTooltip = tip;
        if (m_icon)
            m_icon->setToolTip(tip);
    }
    updateMenu();
    reschedule();
}

void TrayApp::reschedule()
{
    const int want = m_sm.transitional() || m_menuOpen ? m_opt.fastIntervalMs : m_opt.idleIntervalMs;
    if (m_poll.interval() != want)
        m_poll.start(want);
}

// --- notifications -----------------------------------------------------------------------------

void TrayApp::notify(const TrayEvent &e)
{
    QString text = e.text;
    if (e.kind == TrayEvent::StartFailed) {
        const QString tail = serverLogTail();
        if (!tail.isEmpty())
            text += QStringLiteral("\n") + tail;
    }
    out(QStringLiteral("event %1 %2").arg(eventName(e.kind), text.simplified()));
    // A stop the user asked for needs no balloon; everything else does.
    if (e.kind == TrayEvent::Stopped && e.expected)
        return;
    const bool error = e.kind == TrayEvent::Crashed || e.kind == TrayEvent::StartFailed;
    notifyText(eventName(e.kind), text, error);
}

void TrayApp::notifyText(const QString &kind, const QString &text, bool error)
{
    if (m_opt.headless || !m_icon) {
        out(QStringLiteral("notify %1 %2").arg(kind, text.simplified()));
        return;
    }
    m_icon->showMessage(QStringLiteral("OBC Database"), text,
                        error ? QSystemTrayIcon::Critical : QSystemTrayIcon::Information, error ? 15000 : 6000);
}

QString TrayApp::serverLogTail() const
{
    // the server's own log lines written since the spawn (D§5), errors first
    QFile f(m_logFile);
    if (m_logOffsetAtSpawn < 0 || !f.open(QIODevice::ReadOnly))
        return {};
    if (f.size() > m_logOffsetAtSpawn)
        f.seek(m_logOffsetAtSpawn);
    const QList<QByteArray> lines = f.read(256 * 1024).split('\n');
    QStringList errs;
    for (const QByteArray &l : lines)
        if (l.contains(" ERROR ") || l.contains(" WARN "))
            errs << QString::fromUtf8(l.mid(l.indexOf(' ') + 1)).trimmed();
    QFile se(m_ctl.serveLog);
    if (errs.isEmpty() && se.open(QIODevice::ReadOnly))
        for (const QByteArray &l : se.read(64 * 1024).split('\n'))
            if (!l.trimmed().isEmpty())
                errs << QString::fromUtf8(l).trimmed();
    return errs.mid(std::max<qsizetype>(0, errs.size() - 3)).join(u'\n');
}

// --- actions -------------------------------------------------------------------------------

void TrayApp::perform(Action a)
{
    if (a == Action::Start && m_ctl.mode == ServiceMode::Direct
        && !QFileInfo::exists(QDir(m_opt.dataDir).filePath(QStringLiteral("meta.sqlite")))) {
        const QList<TrayEvent> ev = m_sm.actionFailed(a, QStringLiteral("%1 is no OBC Database directory yet (run: obc-db init --data-dir %1)").arg(m_opt.dataDir));
        applyState();
        handleEvents(ev);
        return;
    }
    out(QStringLiteral("action %1 via %2").arg(actionName(a), modeName(m_ctl.mode)));
    m_logOffsetAtSpawn = QFileInfo(m_logFile).exists() ? QFileInfo(m_logFile).size() : 0;
    if (a == Action::Start && m_ctl.mode == ServiceMode::Direct)
        QDir().mkpath(QFileInfo(m_ctl.serveLog).absolutePath());
    m_sm.beginAction(a, nowMs());
    qint64 pid = 0;
    // Spawn and a failed launch answer synchronously; systemctl / the socket later.
    m_ctl.perform(a, [this, a](bool ok, const QString &error) {
        if (ok)
            return;
        out(QStringLiteral("action-failed %1 %2").arg(actionName(a), error));
        const QList<TrayEvent> ev = m_sm.actionFailed(a, error);
        applyState();
        handleEvents(ev);
    }, &pid);
    if (pid > 0)
        m_sm.setSpawnedPid(pid);
    applyState();
    QTimer::singleShot(200, this, &TrayApp::tick);
}

void TrayApp::startServer()
{
    perform(Action::Start);
}

void TrayApp::stopServer(bool confirm)
{
    const int n = m_sm.lastAnswer().sessions;
    if (confirm && !m_opt.headless && n > 0 && newStopQuestion(n)->exec() != QMessageBox::Yes)
        return;
    perform(Action::Stop);
}

void TrayApp::restartServer()
{
    perform(Action::Restart);
}

void TrayApp::controlAsync(const QJsonObject &req, std::function<void(const QJsonObject &, const QString &)> done, int timeoutMs)
{
    auto *s = new QLocalSocket(this);
    auto *timer = new QTimer(s);
    timer->setSingleShot(true);
    auto finish = std::make_shared<bool>(false);
    auto end = [s, done, finish](const QJsonObject &o, const QString &err) {
        if (*finish)
            return;
        *finish = true;
        done(o, err);
        s->abort();
        s->deleteLater();
    };
    connect(s, &QLocalSocket::connected, s, [s, req] { s->write(QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n'); });
    connect(s, &QLocalSocket::readyRead, s, [s, end] {
        if (s->canReadLine())
            end(QJsonDocument::fromJson(s->readLine()).object(), {});
    });
    connect(s, &QLocalSocket::errorOccurred, s, [s, end](QLocalSocket::LocalSocketError) { end({}, s->errorString()); });
    connect(timer, &QTimer::timeout, s, [end] { end({}, QStringLiteral("no answer from the control socket")); });
    timer->start(timeoutMs);
    s->connectToServer(m_socketPath);
}

void TrayApp::openUrl(const QUrl &url)
{
    if (m_opt.headless) {
        out(QStringLiteral("open %1").arg(url.toString(QUrl::FullyEncoded)));
        return;
    }
    if (!QDesktopServices::openUrl(url))
        notifyText(QStringLiteral("error"), QStringLiteral("Cannot open %1").arg(url.toString()), true);
}

void TrayApp::openWeb(const QString &page)
{
    // T§3: a one-time login link (WEB§4.2) so the browser lands logged in.
    controlAsync(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("web.otp")}}, [this, page](const QJsonObject &r, const QString &err) {
        QString url = r.value(QStringLiteral("url")).toString();
        if (r.value(QStringLiteral("ok")).toBool() && !url.isEmpty()) {
            if (!page.isEmpty())
                url += QStringLiteral("&next=") + QString::fromLatin1(QUrl::toPercentEncoding(QStringLiteral("/#/") + page));
            openUrl(QUrl(url, QUrl::StrictMode));
            return;
        }
        const QString base = m_sm.lastAnswer().url;
        if (!base.isEmpty()) {
            openUrl(QUrl(base + (page.isEmpty() ? QStringLiteral("/") : QStringLiteral("/#/") + page)));
            return;
        }
        notifyText(QStringLiteral("error"), QStringLiteral("The web interface is not available: %1")
                                                .arg(r.isEmpty() ? err : r.value(QStringLiteral("error")).toString()),
                   true);
    });
}

void TrayApp::openDataFolder()
{
    openUrl(QUrl::fromLocalFile(m_opt.dataDir));
}

void TrayApp::showLog()
{
    if (isUp(m_sm.state())) {
        openWeb(QStringLiteral("log"));
        return;
    }
    const QString dir = QFileInfo(m_logFile).absolutePath();
    openUrl(QUrl::fromLocalFile(QFileInfo(dir).isDir() ? dir : m_opt.dataDir));
}

void TrayApp::backupNow()
{
    controlAsync(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("backup")}}, [this](const QJsonObject &r, const QString &err) {
        if (!r.value(QStringLiteral("ok")).toBool()) {
            notifyText(QStringLiteral("backup-failed"), QStringLiteral("Backup failed: %1").arg(r.isEmpty() ? err : r.value(QStringLiteral("error")).toString()), true);
            return;
        }
        const QString id = r.value(QStringLiteral("job")).toString();
        notifyText(QStringLiteral("backup-started"), QStringLiteral("Backup started."));
        pollJob(id);
    });
}

void TrayApp::pollJob(const QString &id)
{
    QTimer::singleShot(1000, this, [this, id] {
        controlAsync(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("job.get")}, {QStringLiteral("id"), id}},
                     [this, id](const QJsonObject &r, const QString &) {
                         const QJsonObject j = r.value(QStringLiteral("job")).toObject();
                         const QString st = j.value(QStringLiteral("state")).toString();
                         if (r.isEmpty())
                             return; // server gone: its state shows in the icon
                         if (st == QLatin1String("done"))
                             notifyText(QStringLiteral("backup-done"),
                                        QStringLiteral("Backup finished: restore point %1.").arg(j.value(QStringLiteral("result")).toObject().value(QStringLiteral("id")).toString()));
                         else if (st == QLatin1String("failed") || st == QLatin1String("cancelled"))
                             notifyText(QStringLiteral("backup-failed"), QStringLiteral("Backup failed: %1").arg(j.value(QStringLiteral("error")).toString(st)), true);
                         else
                             pollJob(id);
                     });
    });
}

void TrayApp::copyConnection()
{
    const ServerProbe &p = m_sm.lastAnswer();
    const QString text = QStringLiteral("%1@%2:%3")
                             .arg(p.serverName.isEmpty() ? QStringLiteral("VizDbServer") : p.serverName, QHostInfo::localHostName())
                             .arg(p.namingPort > 0 ? p.namingPort : 19396);
    if (m_opt.headless) {
        out(QStringLiteral("clipboard %1").arg(text));
        return;
    }
    QGuiApplication::clipboard()->setText(text);
}

void TrayApp::setAutostartFromUser(bool on)
{
    // T§4: writes or removes exactly this one entry, and only on request.
    QStringList args;
    if (m_opt.dataDirGiven)
        args << QStringLiteral("--data-dir") << QDir(m_opt.dataDir).absolutePath();
    if (m_opt.obcDbExeGiven)
        args << QStringLiteral("--obc-db") << m_opt.obcDbExe;
    QString err;
#ifdef Q_OS_WIN
    const QString path = runKeyPath();
    const bool ok = setRunKey(on, path, runKeyCommand(QCoreApplication::applicationFilePath(), args), &err);
#else
    const QString path = autostartPath(configHome());
    const bool ok = setAutostart(on, path, autostartDesktopText(QCoreApplication::applicationFilePath(), args), &err);
#endif
    if (!ok) {
        notifyText(QStringLiteral("error"), err, true);
    }
    out(QStringLiteral("autostart %1 %2").arg(autostartOn() ? QStringLiteral("on") : QStringLiteral("off"), path));
    updateMenu();
}

bool TrayApp::autostartOn() const
{
#ifdef Q_OS_WIN
    return runKeyEnabled(runKeyPath());
#else
    return autostartEnabled(autostartPath(configHome()));
#endif
}

void TrayApp::setStartServerWithTray(bool on)
{
    QSettings s(configHome() + QStringLiteral("/obc-db-tray.conf"), QSettings::IniFormat);
    s.setValue(QStringLiteral("server/start_with_tray"), on);
    s.sync();
    out(QStringLiteral("start-with-tray %1").arg(on ? QStringLiteral("on") : QStringLiteral("off")));
    updateMenu();
}

// --- menu (T§2) ------------------------------------------------------------------------------

void TrayApp::buildMenu()
{
    m_menu = std::make_unique<QMenu>();
    m_title = m_menu->addAction(QString());
    m_title->setEnabled(false);
    m_web = m_menu->addAction(QStringLiteral("Open web interface"), this, [this] { openWeb(); });
    m_menu->setDefaultAction(m_web);
    m_menu->addSeparator();
    m_start = m_menu->addAction(QStringLiteral("Start server"), this, &TrayApp::startServer);
    m_stop = m_menu->addAction(QStringLiteral("Stop server"), this, [this] { stopServer(true); });
    m_restart = m_menu->addAction(QStringLiteral("Restart server"), this, &TrayApp::restartServer);
    m_backup = m_menu->addAction(QStringLiteral("Back up now"), this, &TrayApp::backupNow);
    m_sessions = m_menu->addAction(QStringLiteral("Sessions…"), this, [this] { openWeb(QStringLiteral("sessions")); });
    m_copy = m_menu->addAction(QStringLiteral("Copy connection settings"), this, &TrayApp::copyConnection);
    m_menu->addSeparator();
    m_autostart = m_menu->addAction(QStringLiteral("Start at login"));
    m_autostart->setCheckable(true);
    // `triggered` fires only for a user's click (setChecked below does not).
    connect(m_autostart, &QAction::triggered, this, &TrayApp::setAutostartFromUser);
#ifdef Q_OS_MACOS
    m_autostart->setVisible(false); // no login entry of this kind on macOS (Login Items are set in System Settings)
#endif
    m_withTray = m_menu->addAction(QStringLiteral("Start server with the tray"));
    m_withTray->setCheckable(true);
    connect(m_withTray, &QAction::triggered, this, &TrayApp::setStartServerWithTray);
    m_settings = m_menu->addAction(QStringLiteral("Settings…"), this, [this] { openWeb(QStringLiteral("settings")); });
    m_log = m_menu->addAction(QStringLiteral("Show log…"), this, &TrayApp::showLog);
    m_data = m_menu->addAction(QStringLiteral("Open data folder"), this, &TrayApp::openDataFolder);
    // The user manual (docs/manual), when it is installed.
    help::addHelpActions(m_menu.get(), help::id::DatabaseTray);
    m_menu->addAction(QStringLiteral("About"), this, [] {
        QMessageBox::about(nullptr, QStringLiteral("OBC Database Tray"),
                           QStringLiteral("<b>OBC Database Tray</b> %1<br>Integra OBC — status and control of the OBC Database server "
                                          "(Graphic Hub compatible asset server).")
                               .arg(QStringLiteral(OBC_VERSION)));
    });
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("Quit tray"), qApp, &QCoreApplication::quit);
    connect(m_menu.get(), &QMenu::aboutToShow, this, [this] {
        m_menuOpen = true;
        updateMenu();
        reschedule();
        tick();
    });
    connect(m_menu.get(), &QMenu::aboutToHide, this, [this] {
        m_menuOpen = false;
        reschedule();
    });
    updateMenu();
}

void TrayApp::updateMenu()
{
    if (!m_menu)
        return;
    const MenuEnables e = menuEnables(m_sm.state(), m_sm.pending());
    m_title->setText(m_sm.titleLine());
    m_web->setEnabled(e.web);
    m_start->setEnabled(e.start);
    m_stop->setEnabled(e.stop);
    m_restart->setEnabled(e.restart);
    m_backup->setEnabled(e.backup);
    m_sessions->setEnabled(e.web);
    m_copy->setEnabled(e.web);
    m_settings->setEnabled(e.web);
    m_autostart->setChecked(autostartOn());
    m_withTray->setVisible(m_ctl.mode == ServiceMode::Direct);
    m_withTray->setChecked(QSettings(configHome() + QStringLiteral("/obc-db-tray.conf"), QSettings::IniFormat)
                               .value(QStringLiteral("server/start_with_tray"), false)
                               .toBool());
}

// --- icons (T§1, T§6: monochrome glyph in the panel's text colour + a state badge) -----------

QIcon TrayApp::iconFor(TrayState s, int frame)
{
    QString name;
    switch (s) {
    case TrayState::Running: name = QStringLiteral("running"); break;
    case TrayState::ReadOnly: name = QStringLiteral("readonly"); break;
    case TrayState::Degraded: name = QStringLiteral("degraded"); break;
    case TrayState::Starting:
    case TrayState::Stopping: name = frame ? QStringLiteral("busy-1") : QStringLiteral("busy-0"); break;
    case TrayState::Crashed:
    case TrayState::StartFailed: name = QStringLiteral("error"); break;
    case TrayState::Unknown:
    case TrayState::Stopped: name = QStringLiteral("stopped"); break;
    }
    QFile f(QStringLiteral(":/obcdbtray/icons/%1.svg").arg(name));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QByteArray svg = f.readAll();
    const QColor glyph = QApplication::palette().color(QPalette::WindowText);
    svg.replace("#010203", glyph.name().toLatin1());
    QSvgRenderer r(svg);
    QIcon icon;
    for (const int px : {16, 22, 24, 32, 48, 64}) {
        QPixmap pm(px, px);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        r.render(&p);
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

// --- automation: commands on stdin (tests, scripts) -----------------------------------------------

void TrayApp::out(const QString &line)
{
    fprintf(stdout, "%s\n", qPrintable(line));
    fflush(stdout);
}

void TrayApp::onStdin()
{
#ifndef Q_OS_WIN
    char buf[4096];
    const ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
    if (n <= 0) {
        m_stdin->setEnabled(false); // EOF: keep running
        return;
    }
    addStdinData(QByteArray(buf, int(n)));
#endif
}

void TrayApp::addStdinData(const QByteArray &data)
{
    m_stdinBuf.append(data);
    int nl;
    while ((nl = int(m_stdinBuf.indexOf('\n'))) >= 0) {
        const QString line = QString::fromUtf8(m_stdinBuf.left(nl)).trimmed();
        m_stdinBuf.remove(0, nl + 1);
        if (!line.isEmpty())
            runCommand(line);
    }
}

void TrayApp::runCommand(const QString &line)
{
    const QStringList w = line.split(u' ', Qt::SkipEmptyParts);
    const QString c = w.value(0);
    if (c == QLatin1String("start"))
        startServer();
    else if (c == QLatin1String("stop"))
        stopServer(false);
    else if (c == QLatin1String("restart"))
        restartServer();
    else if (c == QLatin1String("open-web"))
        openWeb(w.value(1));
    else if (c == QLatin1String("open-data"))
        openDataFolder();
    else if (c == QLatin1String("show-log"))
        showLog();
    else if (c == QLatin1String("backup"))
        backupNow();
    else if (c == QLatin1String("copy"))
        copyConnection();
    else if (c == QLatin1String("autostart"))
        setAutostartFromUser(w.value(1) == QLatin1String("on"));
    else if (c == QLatin1String("start-with-tray"))
        setStartServerWithTray(w.value(1) == QLatin1String("on"));
    else if (c == QLatin1String("status"))
        out(QStringLiteral("status %1 | %2 | %3").arg(stateName(m_sm.state()), m_sm.titleLine(), m_sm.tooltip()));
    else if (c == QLatin1String("quit"))
        QCoreApplication::quit();
    else
        out(QStringLiteral("unknown-command %1").arg(c));
}

} // namespace obc::db::tray
