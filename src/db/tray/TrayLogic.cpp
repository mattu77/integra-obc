#include "TrayLogic.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QSaveFile>
#include <QSettings>

namespace obc::db::tray {

QString stateName(TrayState s)
{
    switch (s) {
    case TrayState::Unknown: return QStringLiteral("unknown");
    case TrayState::Stopped: return QStringLiteral("stopped");
    case TrayState::Starting: return QStringLiteral("starting");
    case TrayState::Running: return QStringLiteral("running");
    case TrayState::ReadOnly: return QStringLiteral("readonly");
    case TrayState::Degraded: return QStringLiteral("degraded");
    case TrayState::Stopping: return QStringLiteral("stopping");
    case TrayState::Crashed: return QStringLiteral("crashed");
    case TrayState::StartFailed: return QStringLiteral("error");
    }
    return {};
}

QString stateLabel(TrayState s)
{
    switch (s) {
    case TrayState::Unknown: return QStringLiteral("Checking…");
    case TrayState::Stopped: return QStringLiteral("Stopped");
    case TrayState::Starting: return QStringLiteral("Starting…");
    case TrayState::Running: return QStringLiteral("Running");
    case TrayState::ReadOnly: return QStringLiteral("Read-only (low disk space)");
    case TrayState::Degraded: return QStringLiteral("Degraded");
    case TrayState::Stopping: return QStringLiteral("Stopping…");
    case TrayState::Crashed: return QStringLiteral("Crashed");
    case TrayState::StartFailed: return QStringLiteral("Start failed");
    }
    return {};
}

bool isUp(TrayState s)
{
    return s == TrayState::Running || s == TrayState::ReadOnly || s == TrayState::Degraded;
}

ServerProbe ServerProbe::fromJson(const QJsonObject &o)
{
    ServerProbe p;
    p.status = o.value(QStringLiteral("status")).toString();
    p.answered = !p.status.isEmpty();
    p.readOnly = o.value(QStringLiteral("read_only")).toBool();
    const QJsonObject corba = o.value(QStringLiteral("corba")).toObject();
    if (!corba.isEmpty())
        p.corbaOk = corba.value(QStringLiteral("naming")).toBool() && corba.value(QStringLiteral("server")).toBool();
    p.sessions = o.value(QStringLiteral("sessions")).toInt();
    p.serverName = o.value(QStringLiteral("server_name")).toString();
    p.version = o.value(QStringLiteral("version")).toString();
    const QJsonValue free = o.value(QStringLiteral("storage")).toObject().value(QStringLiteral("free_mb"));
    if (free.isDouble())
        p.freeMb = qint64(free.toDouble());
    p.pid = qint64(o.value(QStringLiteral("pid")).toDouble());
    p.url = o.value(QStringLiteral("url")).toString();
    p.namingPort = o.value(QStringLiteral("listeners")).toObject().value(QStringLiteral("naming")).toObject().value(QStringLiteral("port")).toInt();
    p.dataDir = o.value(QStringLiteral("data_dir")).toString();
    return p;
}

bool UnitStatus::installed() const
{
    return known && loadState == QLatin1String("loaded") && !unitFileState.isEmpty();
}

QStringList systemctlShowArgs()
{
    return {QStringLiteral("--user"), QStringLiteral("show"), QStringLiteral("obc-db.service"),
            QStringLiteral("--property=LoadState,ActiveState,SubState,Result,UnitFileState,Environment")};
}

UnitStatus UnitStatus::parse(const QByteArray &showOutput)
{
    UnitStatus u;
    for (const QByteArray &raw : showOutput.split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        const int eq = line.indexOf(u'=');
        if (eq <= 0)
            continue;
        const QString k = line.left(eq), v = line.mid(eq + 1);
        u.known = true;
        if (k == QLatin1String("LoadState"))
            u.loadState = v;
        else if (k == QLatin1String("ActiveState"))
            u.activeState = v;
        else if (k == QLatin1String("SubState"))
            u.subState = v;
        else if (k == QLatin1String("Result"))
            u.result = v;
        else if (k == QLatin1String("UnitFileState"))
            u.unitFileState = v;
        else if (k == QLatin1String("Environment")) {
            // space-separated assignments, a value may be double-quoted
            QStringList items;
            QString cur;
            bool quoted = false;
            for (const QChar c : v) {
                if (c == u'"') {
                    quoted = !quoted;
                    continue;
                }
                if (c == u' ' && !quoted) {
                    if (!cur.isEmpty())
                        items.append(cur);
                    cur.clear();
                    continue;
                }
                cur.append(c);
            }
            if (!cur.isEmpty())
                items.append(cur);
            for (const QString &it : std::as_const(items))
                if (it.startsWith(QLatin1String("OBC_DB_DATA=")))
                    u.dataDir = it.mid(12);
        }
    }
    return u;
}

UnitStatus UnitStatus::fromService(bool installed, const QString &state, quint32 exitCode, const QString &startType, const QString &dataDir)
{
    UnitStatus u;
    u.manager = QStringLiteral("service");
    u.known = true;
    u.loadState = installed ? QStringLiteral("loaded") : QStringLiteral("not-found");
    if (!installed)
        return u;
    u.unitFileState = startType.isEmpty() ? QStringLiteral("enabled") : startType;
    u.dataDir = dataDir;
    u.result = exitCode ? QStringLiteral("exit code %1").arg(exitCode) : QStringLiteral("success");
    if (state == QLatin1String("running")) {
        u.activeState = QStringLiteral("active");
        u.subState = QStringLiteral("running");
    } else if (state == QLatin1String("start_pending")) {
        u.activeState = QStringLiteral("activating");
        u.subState = QStringLiteral("start");
    } else if (state == QLatin1String("stop_pending")) {
        u.activeState = QStringLiteral("deactivating");
        u.subState = QStringLiteral("stop");
    } else {
        u.activeState = exitCode ? QStringLiteral("failed") : QStringLiteral("inactive");
        u.subState = QStringLiteral("dead");
    }
    return u;
}

QString modeName(ServiceMode m)
{
    return m == ServiceMode::SystemdUser      ? QStringLiteral("systemd")
           : m == ServiceMode::WindowsService ? QStringLiteral("service")
                                              : QStringLiteral("direct");
}

namespace {
QString normPath(const QString &p)
{
    if (p.isEmpty())
        return {};
    const QFileInfo fi(p);
    const QString c = fi.canonicalFilePath();
#ifdef Q_OS_WIN
    return QDir::cleanPath(c.isEmpty() ? fi.absoluteFilePath() : c).toLower();
#else
    return QDir::cleanPath(c.isEmpty() ? fi.absoluteFilePath() : c);
#endif
}
} // namespace

ServiceMode chooseMode(const UnitStatus &unit, const QString &dataDir, const QString &defaultDataDir)
{
    if (!unit.installed())
        return ServiceMode::Direct;
    const QString unitDir = unit.dataDir.isEmpty() ? defaultDataDir : unit.dataDir;
    if (normPath(unitDir) != normPath(dataDir))
        return ServiceMode::Direct;
    return unit.manager == QLatin1String("service") ? ServiceMode::WindowsService : ServiceMode::SystemdUser;
}

QString actionName(Action a)
{
    switch (a) {
    case Action::None: return QStringLiteral("none");
    case Action::Start: return QStringLiteral("start");
    case Action::Stop: return QStringLiteral("stop");
    case Action::Restart: return QStringLiteral("restart");
    }
    return {};
}

CommandPlan planCommand(Action a, ServiceMode mode, const QString &obcDbExe, const QString &dataDir, const QString &systemctl)
{
    CommandPlan p;
    if (a == Action::None)
        return p;
    if (mode == ServiceMode::SystemdUser) {
        // --no-block: Type=notify would make `start` wait for READY=1; the
        // tray follows the progress by polling instead.
        p.kind = CommandPlan::Systemctl;
        p.program = systemctl;
        p.args = {QStringLiteral("--user"), QStringLiteral("--no-block"), actionName(a), QStringLiteral("obc-db.service")};
        return p;
    }
    if (mode == ServiceMode::WindowsService) {
        p.kind = CommandPlan::Scm;
        p.controlCmd = actionName(a);
        return p;
    }
    if (a == Action::Start) {
        p.kind = CommandPlan::Spawn;
        p.program = obcDbExe;
        p.args = {QStringLiteral("serve"), QStringLiteral("--data-dir"), dataDir, QStringLiteral("--foreground")};
        return p;
    }
    // D§1 graceful stop / D§2 restart (re-exec, same pid) through the socket.
    p.kind = CommandPlan::Control;
    p.controlCmd = actionName(a);
    return p;
}

void ServiceController::perform(Action a, Done done, qint64 *spawnedPid)
{
    const CommandPlan p = planCommand(a, mode, obcDbExe, dataDir, systemctl);
    switch (p.kind) {
    case CommandPlan::None:
        done(false, QStringLiteral("nothing to do"));
        return;
    case CommandPlan::Systemctl:
        if (!run) {
            done(false, QStringLiteral("no command runner"));
            return;
        }
        run(p.program, p.args, [done, p](int code, const QByteArray &out) {
            if (code == 0)
                done(true, {});
            else
                done(false, QStringLiteral("%1 %2 failed (exit %3)%4")
                                .arg(p.program, p.args.join(u' '))
                                .arg(code)
                                .arg(out.trimmed().isEmpty() ? QString() : QStringLiteral(": ") + QString::fromUtf8(out.trimmed())));
        });
        return;
    case CommandPlan::Scm:
        if (!scm) {
            done(false, QStringLiteral("no service manager on this platform"));
            return;
        }
        scm(a, done);
        return;
    case CommandPlan::Spawn: {
        if (!spawn) {
            done(false, QStringLiteral("no process starter"));
            return;
        }
        QString err;
        qint64 pid = 0;
        if (!spawn(p.program, p.args, serveLog, &pid, &err)) {
            done(false, err.isEmpty() ? QStringLiteral("cannot start %1").arg(p.program) : err);
            return;
        }
        if (spawnedPid)
            *spawnedPid = pid;
        done(true, {});
        return;
    }
    case CommandPlan::Control:
        if (!control) {
            done(false, QStringLiteral("no control channel"));
            return;
        }
        control(QJsonObject{{QStringLiteral("cmd"), p.controlCmd}}, [done](const QJsonObject &answer, const QString &error) {
            if (answer.isEmpty())
                done(false, error.isEmpty() ? QStringLiteral("the server does not answer on its control socket") : error);
            else if (!answer.value(QStringLiteral("ok")).toBool())
                done(false, answer.value(QStringLiteral("error")).toString());
            else
                done(true, {});
        });
        return;
    }
}

void ServiceController::queryUnit(std::function<void(const UnitStatus &)> done)
{
    if (queryService) {
        done(queryService());
        return;
    }
    if (!run) {
        done({});
        return;
    }
    run(systemctl, systemctlShowArgs(), [done](int code, const QByteArray &out) {
        // `show` of an unknown unit still exits 0 with LoadState=not-found
        done(code == 0 ? UnitStatus::parse(out) : UnitStatus{});
    });
}

QString eventName(TrayEvent::Kind k)
{
    switch (k) {
    case TrayEvent::Started: return QStringLiteral("started");
    case TrayEvent::Stopped: return QStringLiteral("stopped");
    case TrayEvent::Crashed: return QStringLiteral("crashed");
    case TrayEvent::StartFailed: return QStringLiteral("start-failed");
    case TrayEvent::WentReadOnly: return QStringLiteral("read-only");
    case TrayEvent::Writable: return QStringLiteral("writable");
    case TrayEvent::Degraded: return QStringLiteral("degraded");
    }
    return {};
}

// --- state machine ---------------------------------------------------------------------------

void TrayStateMachine::beginAction(Action a, qint64 nowMs, qint64 spawnedPid)
{
    m_pending = a;
    m_pendingSince = nowMs;
    m_restartSawDown = false;
    m_spawned = spawnedPid > 0;
    if (spawnedPid > 0)
        m_pid = spawnedPid;
    m_stopRequested = a == Action::Stop || a == Action::Restart;
    if (a == Action::Start || a == Action::Restart)
        enter(TrayState::Starting, a == Action::Restart ? QStringLiteral("restarting") : QStringLiteral("starting"));
    else if (a == Action::Stop)
        enter(TrayState::Stopping, QStringLiteral("stopping"));
}

void TrayStateMachine::setSpawnedPid(qint64 pid)
{
    if (pid <= 0)
        return;
    m_pid = pid;
    m_spawned = true;
}

QList<TrayEvent> TrayStateMachine::actionFailed(Action a, const QString &why)
{
    m_pending = Action::None;
    if (a == Action::Start || a == Action::Restart)
        return enter(TrayState::StartFailed, why);
    // a failed stop: the next observation shows what is running
    TrayEvent e{TrayEvent::Degraded, QStringLiteral("OBC Database"), QStringLiteral("Stop failed: %1").arg(why), true};
    return {e};
}

bool TrayStateMachine::transitional() const
{
    return m_pending != Action::None || m_state == TrayState::Starting || m_state == TrayState::Stopping || m_state == TrayState::Unknown;
}

QList<TrayEvent> TrayStateMachine::enter(TrayState s, const QString &reason)
{
    const TrayState prev = m_state;
    m_state = s;
    m_reason = reason;
    QList<TrayEvent> ev;
    if (prev == s)
        return ev;
    const QString title = QStringLiteral("OBC Database");
    const bool requested = m_stopRequested;
    if (isUp(s) && !isUp(prev) && prev != TrayState::Unknown && s != TrayState::ReadOnly)
        ev.append({TrayEvent::Started, title,
                   QStringLiteral("The server is running%1.").arg(m_last.serverName.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(m_last.serverName)),
                   true});
    if (s == TrayState::ReadOnly)
        ev.append({TrayEvent::WentReadOnly, title,
                   QStringLiteral("Free disk space is below storage.min_free_mb: the server is read-only, saves are refused."), false});
    if (prev == TrayState::ReadOnly && s == TrayState::Running)
        ev.append({TrayEvent::Writable, title, QStringLiteral("Disk space recovered: the server accepts saves again."), false});
    if (s == TrayState::Degraded && prev != TrayState::Unknown)
        ev.append({TrayEvent::Degraded, title, QStringLiteral("The server is degraded: %1.").arg(reason), false});
    if (s == TrayState::Crashed)
        ev.append({TrayEvent::Crashed, title, QStringLiteral("The server stopped unexpectedly (%1).").arg(reason), false});
    if (s == TrayState::StartFailed)
        ev.append({TrayEvent::StartFailed, title, QStringLiteral("The server could not be started: %1").arg(reason), false});
    if (s == TrayState::Stopped && prev != TrayState::Unknown && prev != TrayState::Crashed && prev != TrayState::StartFailed)
        ev.append({TrayEvent::Stopped, title, requested ? QStringLiteral("The server was stopped.")
                                                        : QStringLiteral("The server was stopped (not from the tray)."),
                   requested});
    return ev;
}

QList<TrayEvent> TrayStateMachine::observe(const TrayObservation &o, qint64 nowMs)
{
    const ServerProbe &p = o.probe;
    // Timeouts of the tray's own actions.
    if ((m_pending == Action::Start || m_pending == Action::Restart) && nowMs - m_pendingSince > startTimeoutMs
        && !(p.answered && (p.status == QLatin1String("ok") || p.status == QLatin1String("degraded")))) {
        m_pending = Action::None;
        return enter(TrayState::StartFailed, QStringLiteral("the server did not become ready within %1 s").arg(startTimeoutMs / 1000));
    }
    if (m_pending == Action::Stop && nowMs - m_pendingSince > stopTimeoutMs)
        m_pending = Action::None;

    if (p.answered) {
        m_everAnswered = true;
        if (p.pid > 0) {
            if (m_pending == Action::Restart && m_pid > 0 && p.pid != m_pid)
                m_restartSawDown = true; // systemd restart: a new process
            m_pid = p.pid;
        }
        m_last = p;
        TrayState s;
        QString why;
        if (p.status == QLatin1String("starting")) {
            s = TrayState::Starting;
            why = QStringLiteral("starting");
        } else if (p.status == QLatin1String("stopping")) {
            s = TrayState::Stopping;
            why = QStringLiteral("stopping");
            if (m_pending == Action::Restart)
                m_restartSawDown = true;
        } else if (p.status == QLatin1String("ok")) {
            s = TrayState::Running;
        } else if (p.readOnly) {
            s = TrayState::ReadOnly;
            why = QStringLiteral("read-only: free disk space below storage.min_free_mb");
        } else {
            s = TrayState::Degraded;
            why = !p.corbaOk ? QStringLiteral("CORBA ports not bound")
                             : p.status == QLatin1String("degraded") ? QStringLiteral("degraded")
                                                                    : QStringLiteral("unknown status \"%1\"").arg(p.status);
        }
        if (isUp(s)) {
            if (m_pending == Action::Stop) {
                s = TrayState::Stopping; // the stop request is not processed yet
                why = QStringLiteral("stopping");
            } else if (m_pending == Action::Restart && !m_restartSawDown) {
                s = TrayState::Starting;
                why = QStringLiteral("restarting");
            } else if (m_pending == Action::Start || m_pending == Action::Restart) {
                m_pending = Action::None;
                m_stopRequested = false;
            } else {
                m_stopRequested = false;
            }
        }
        if (s == TrayState::Running)
            why = QStringLiteral("%1 session%2").arg(p.sessions).arg(p.sessions == 1 ? QString() : QStringLiteral("s"));
        return enter(s, why);
    }

    // No answer.
    if (m_pending == Action::Restart)
        m_restartSawDown = true;
    const TrayState prev = m_state;
    const bool wasUp = isUp(prev) || prev == TrayState::Starting || prev == TrayState::Stopping;
    if (o.unit.known) {
        const QString &a = o.unit.activeState;
        if (a == QLatin1String("failed")) {
            const QString why = QStringLiteral("%1: %2").arg(o.unit.manager, o.unit.result.isEmpty() ? QStringLiteral("failed") : o.unit.result);
            if (m_pending == Action::Start || m_pending == Action::Restart) {
                m_pending = Action::None;
                return enter(TrayState::StartFailed, why);
            }
            m_pending = Action::None;
            return enter(TrayState::Crashed, why);
        }
        if (a == QLatin1String("activating") && o.unit.subState == QLatin1String("auto-restart"))
            return enter(TrayState::Crashed, QStringLiteral("systemd restarts it (%1)").arg(o.unit.result));
        if (a == QLatin1String("activating") || a == QLatin1String("reloading") || a == QLatin1String("active")) {
            if (prev == TrayState::Crashed && a != QLatin1String("active"))
                return enter(TrayState::Crashed, m_reason);
            return enter(TrayState::Starting, a == QLatin1String("active") ? QStringLiteral("waiting for the control socket")
                                                                             : QStringLiteral("starting"));
        }
        if (a == QLatin1String("deactivating"))
            return enter(TrayState::Stopping, QStringLiteral("stopping"));
        // inactive
        if (m_pending == Action::Start || m_pending == Action::Restart)
            return enter(TrayState::Starting, QStringLiteral("starting")); // the job may still be queued
        if (m_pending == Action::Stop)
            m_pending = Action::None;
        if (wasUp && !m_stopRequested && !o.unit.result.isEmpty() && o.unit.result != QLatin1String("success"))
            return enter(TrayState::Crashed, QStringLiteral("%1: %2").arg(o.unit.manager, o.unit.result));
        if (prev == TrayState::Crashed || prev == TrayState::StartFailed)
            return enter(prev, m_reason);
        return enter(TrayState::Stopped, QStringLiteral("not running"));
    }

    // Direct mode (or no service manager information).
    if (o.pidAlive) {
        if (m_pending == Action::Start || m_pending == Action::Restart)
            return enter(TrayState::Starting, m_pending == Action::Restart ? QStringLiteral("restarting") : QStringLiteral("starting"));
        return enter(TrayState::Stopping, QStringLiteral("stopping"));
    }
    if (m_pending == Action::Start || m_pending == Action::Restart) {
        if (m_spawned) {
            m_pending = Action::None;
            m_spawned = false;
            return enter(TrayState::StartFailed, QStringLiteral("obc-db serve exited during start"));
        }
        return enter(TrayState::Starting, QStringLiteral("starting"));
    }
    if (m_pending == Action::Stop) {
        m_pending = Action::None;
        return enter(TrayState::Stopped, QStringLiteral("not running"));
    }
    // A graceful stop removes the control socket; a crash (kill -9, abort)
    // leaves it behind.
    if (wasUp && m_everAnswered && !m_stopRequested && o.socketPresent)
        return enter(TrayState::Crashed, QStringLiteral("the process ended without a shutdown"));
    if (prev == TrayState::Crashed || prev == TrayState::StartFailed)
        return enter(prev, m_reason);
    return enter(TrayState::Stopped, QStringLiteral("not running"));
}

QString TrayStateMachine::titleLine() const
{
    QString t = QStringLiteral("● ") + stateLabel(m_state);
    if (isUp(m_state) && !m_last.serverName.isEmpty())
        t += QStringLiteral(" — %1 (%2 session%3)").arg(m_last.serverName).arg(m_last.sessions).arg(m_last.sessions == 1 ? QString() : QStringLiteral("s"));
    else if ((m_state == TrayState::Crashed || m_state == TrayState::StartFailed) && !m_reason.isEmpty())
        t += QStringLiteral(" — ") + m_reason;
    return t;
}

QString TrayStateMachine::tooltip() const
{
    QStringList parts{stateLabel(m_state).toLower()};
    if (isUp(m_state)) {
        if (!m_last.serverName.isEmpty())
            parts << m_last.serverName;
        parts << QStringLiteral("%1 session%2").arg(m_last.sessions).arg(m_last.sessions == 1 ? QString() : QStringLiteral("s"));
        if (m_last.freeMb >= 0)
            parts << (m_last.freeMb >= 10240 ? QStringLiteral("%1 GB free").arg(m_last.freeMb / 1024)
                                             : QStringLiteral("%1 MB free").arg(m_last.freeMb));
        if (m_state != TrayState::Running && !m_reason.isEmpty())
            parts << m_reason;
    } else if (!m_reason.isEmpty() && m_state != TrayState::Stopped && m_state != TrayState::Starting && m_state != TrayState::Stopping) {
        parts << m_reason;
    }
    return QStringLiteral("OBC Database — ") + parts.join(QStringLiteral(" · "));
}

MenuEnables menuEnables(TrayState s, Action pending)
{
    MenuEnables m;
    const bool busy = pending != Action::None;
    m.start = !busy && (s == TrayState::Stopped || s == TrayState::Crashed || s == TrayState::StartFailed);
    m.stop = !busy && (isUp(s) || s == TrayState::Starting);
    m.restart = !busy && isUp(s);
    m.web = isUp(s);
    m.backup = !busy && isUp(s);
    return m;
}

// --- autostart (T§4) ---------------------------------------------------------------------------

QString autostartPath(const QString &configHome)
{
    return QDir(configHome).filePath(QStringLiteral("autostart/obc-db-tray.desktop"));
}

QString desktopExecQuote(const QString &arg)
{
    // Desktop Entry Specification, "The Exec key": reserved characters need
    // double quotes; inside them ", `, $ and \ are escaped; % is doubled.
    QString a = arg;
    a.replace(u'%', QStringLiteral("%%"));
    static const QString reserved = QStringLiteral(" \t\n\"'\\><~|&;$*?#()`");
    bool needQuote = a.isEmpty();
    for (const QChar c : a)
        needQuote |= reserved.contains(c);
    if (!needQuote)
        return a;
    QString q;
    for (const QChar c : a) {
        if (c == u'"' || c == u'`' || c == u'$' || c == u'\\')
            q.append(u'\\');
        q.append(c);
    }
    return u'"' + q + u'"';
}

QByteArray autostartDesktopText(const QString &exe, const QStringList &args)
{
    QStringList exec{desktopExecQuote(exe)};
    for (const QString &a : args)
        exec << desktopExecQuote(a);
    QByteArray t;
    t += "[Desktop Entry]\n";
    t += "Type=Application\n";
    t += "Name=OBC Database Tray\n";
    t += "Comment=Status and start/stop of the OBC Database server\n";
    t += "Exec=" + exec.join(u' ').toUtf8() + "\n";
    t += "Icon=fun.integra.obc-db-tray\n";
    t += "Terminal=false\n";
    t += "Categories=Utility;\n";
    t += "X-GNOME-Autostart-enabled=true\n";
    return t;
}

bool autostartEnabled(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray t = f.readAll();
    for (const QByteArray &raw : t.split('\n')) {
        const QByteArray l = raw.trimmed();
        if (l == "Hidden=true" || l == "X-GNOME-Autostart-enabled=false")
            return false;
    }
    return true;
}

bool setAutostart(bool on, const QString &path, const QByteArray &text, QString *error)
{
    if (!on) {
        if (QFile::exists(path) && !QFile::remove(path)) {
            if (error)
                *error = QStringLiteral("cannot remove %1").arg(path);
            return false;
        }
        return true;
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (error)
            *error = QStringLiteral("cannot create %1").arg(QFileInfo(path).absolutePath());
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) {
        if (error)
            *error = QStringLiteral("cannot write %1: %2").arg(path, f.errorString());
        return false;
    }
    return true;
}

// --- autostart on Windows (T§4) ----------------------------------------------------------------

namespace {
const QString kRunValue = QStringLiteral("OBC Database Tray");
}

QString runKeyPath()
{
    return QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
}

QString runKeyCommand(const QString &exe, const QStringList &args)
{
    // The usual CreateProcess quoting; no value here ends in a backslash once quoted.
    QStringList parts{u'"' + QDir::toNativeSeparators(exe) + u'"'};
    for (const QString &a : args)
        parts << (a.contains(u' ') ? u'"' + a + u'"' : a);
    return parts.join(u' ');
}

bool runKeyEnabled(const QString &key)
{
#ifdef Q_OS_WIN
    return QSettings(key, QSettings::NativeFormat).contains(kRunValue);
#else
    Q_UNUSED(key)
    return false;
#endif
}

bool setRunKey(bool on, const QString &key, const QString &command, QString *error)
{
#ifdef Q_OS_WIN
    QSettings s(key, QSettings::NativeFormat);
    if (on)
        s.setValue(kRunValue, command);
    else
        s.remove(kRunValue);
    s.sync();
    if (s.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("cannot write %1").arg(key);
        return false;
    }
    return true;
#else
    Q_UNUSED(on) Q_UNUSED(key) Q_UNUSED(command)
    if (error)
        *error = QStringLiteral("the Run key exists on Windows only");
    return false;
#endif
}

} // namespace obc::db::tray
