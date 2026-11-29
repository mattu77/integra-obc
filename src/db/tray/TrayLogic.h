// OBC Database tray (specs/db/tray.md T§1–§4): the parts without a GUI —
// the state machine that turns observations of the server (control socket /
// /health answers, process liveness, the systemd unit) into the icon state and
// the notifications, the choice between the systemd user service and the
// direct "child process" mode with the commands each action runs, and the XDG
// autostart entry. Qt Core only, so that tests drive it with fakes.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

namespace obc::db::tray {

// T§1 icon states. ReadOnly = the disk-space guard (ST§12) made the server
// read-only; Degraded = other `degraded` reasons (CORBA ports not bound, …).
enum class TrayState { Unknown, Stopped, Starting, Running, ReadOnly, Degraded, Stopping, Crashed, StartFailed };

QString stateName(TrayState s);  // "running", "readonly", … (log lines, tests, icon names)
QString stateLabel(TrayState s); // "Running", "Read-only (disk space)", … (menu title)
bool isUp(TrayState s);          // Running, ReadOnly, Degraded

// One answer of the server: control socket `status` (D§4.3) or GET /health (D§6).
struct ServerProbe {
    bool answered = false;
    QString status; // ok | degraded | starting | stopping
    bool readOnly = false;
    bool corbaOk = true;
    int sessions = 0;
    QString serverName;
    QString version;
    qint64 freeMb = -1;
    qint64 pid = 0;
    QString url;    // web interface base URL (control socket only)
    int namingPort = 0;
    QString dataDir;

    static ServerProbe fromJson(const QJsonObject &o); // either shape
};

// `systemctl --user show obc-db.service -p …` (KEY=value lines).
struct UnitStatus {
    bool known = false;  // the query ran and answered
    QString loadState;   // loaded | not-found | …
    QString activeState; // active | activating | deactivating | inactive | failed | reloading
    QString subState;    // running | auto-restart | dead | failed | …
    QString result;      // success | exit-code | signal | core-dump | …
    QString unitFileState; // enabled | disabled | static | …
    QString dataDir;     // OBC_DB_DATA of the unit's Environment= (empty = the server default)
    QString manager = QStringLiteral("systemd"); // "service": the Windows Service Control Manager
    bool installed() const;
    static UnitStatus parse(const QByteArray &showOutput);
    // The same picture of a Windows service (T§3 item 4). `state` as in
    // WinServiceInfo: stopped | start_pending | running | stop_pending | …
    static UnitStatus fromService(bool installed, const QString &state, quint32 exitCode, const QString &startType, const QString &dataDir);
};
QStringList systemctlShowArgs(); // the arguments of that query

// T§3: how the server is started and stopped.
enum class ServiceMode { Direct, SystemdUser, WindowsService };
QString modeName(ServiceMode m);
// The systemd user service is used when its unit is installed and serves the
// tray's data directory; otherwise the tray runs `obc-db serve` itself.
ServiceMode chooseMode(const UnitStatus &unit, const QString &dataDir, const QString &defaultDataDir);

enum class Action { None, Start, Stop, Restart };
QString actionName(Action a);

// What an action runs, before anything is executed.
struct CommandPlan {
    enum Kind { None, Systemctl, Spawn, Control, Scm } kind = None;
    QString program;    // Systemctl / Spawn
    QStringList args;
    QString controlCmd; // Control: the D§4.3 command ("stop", "restart"); Scm: start, stop, restart
};
CommandPlan planCommand(Action a, ServiceMode mode, const QString &obcDbExe, const QString &dataDir,
                        const QString &systemctl = QStringLiteral("systemctl"));

// Executes plans. The three ways out are injectable (tests use fakes).
class ServiceController
{
public:
    using Done = std::function<void(bool ok, const QString &error)>;
    // An asynchronous program run (systemctl).
    std::function<void(const QString &program, const QStringList &args, std::function<void(int exitCode, const QByteArray &out)>)> run;
    // Starts a detached process; stdout to /dev/null, stderr to `logFile`.
    std::function<bool(const QString &program, const QStringList &args, const QString &logFile, qint64 *pid, QString *error)> spawn;
    // One control socket request (D§4.3); `answer` empty when nothing answered.
    std::function<void(const QJsonObject &request, std::function<void(const QJsonObject &answer, const QString &error)>)> control;
    // Windows: an action through the Service Control Manager, and its state.
    std::function<void(Action, Done)> scm;
    std::function<UnitStatus()> queryService;

    QString obcDbExe;
    QString dataDir;
    QString systemctl = QStringLiteral("systemctl");
    QString serveLog; // stderr of a spawned server
    ServiceMode mode = ServiceMode::Direct;

    // Runs the plan of `a`; `spawnedPid` gets the pid of a direct start.
    void perform(Action a, Done done, qint64 *spawnedPid = nullptr);
    // systemctl show (mode detection and the unit state in systemd mode).
    void queryUnit(std::function<void(const UnitStatus &)> done);
};

// What one evaluation saw.
struct TrayObservation {
    ServerProbe probe;
    bool pidAlive = false;      // TrayStateMachine::watchedPid() still exists
    bool socketPresent = false; // the control socket file exists (a crash leaves it behind)
    UnitStatus unit;            // systemd mode only
};

struct TrayEvent {
    enum Kind { Started, Stopped, Crashed, StartFailed, WentReadOnly, Writable, Degraded } kind;
    QString title;
    QString text;
    bool expected = false; // the result of the tray's own action
};
QString eventName(TrayEvent::Kind k);

class TrayStateMachine
{
public:
    // An action of the tray is in progress until the server reaches its
    // target state or the timeout passes (then StartFailed for start/restart).
    void beginAction(Action a, qint64 nowMs, qint64 spawnedPid = 0);
    // A direct start spawned this process: its death before an answer = StartFailed.
    void setSpawnedPid(qint64 pid);
    // The action could not even be launched (spawn / systemctl / socket error).
    QList<TrayEvent> actionFailed(Action a, const QString &why);
    QList<TrayEvent> observe(const TrayObservation &o, qint64 nowMs);

    TrayState state() const { return m_state; }
    QString reason() const { return m_reason; }
    Action pending() const { return m_pending; }
    bool transitional() const;          // fast polling (T§1: 1 s)
    qint64 watchedPid() const { return m_pid; }
    const ServerProbe &lastAnswer() const { return m_last; }
    QString titleLine() const;          // T§2 first menu line
    QString tooltip() const;            // T§1 tooltip

    qint64 startTimeoutMs = 30000;
    qint64 stopTimeoutMs = 60000;

private:
    QList<TrayEvent> enter(TrayState s, const QString &reason);

    TrayState m_state = TrayState::Unknown;
    QString m_reason;
    Action m_pending = Action::None;
    qint64 m_pendingSince = 0;
    bool m_spawned = false;       // the pending start spawned m_pid
    bool m_restartSawDown = false;
    bool m_everAnswered = false;
    bool m_stopRequested = false; // the last stop came from the tray
    qint64 m_pid = 0;
    ServerProbe m_last;
};

// T§2 menu: which items are enabled.
struct MenuEnables {
    bool start = false, stop = false, restart = false, web = false, backup = false;
};
MenuEnables menuEnables(TrayState s, Action pending);

// T§4 XDG autostart (~/.config/autostart/obc-db-tray.desktop).
QString autostartPath(const QString &configHome);
QByteArray autostartDesktopText(const QString &exe, const QStringList &args);
bool autostartEnabled(const QString &path);
bool setAutostart(bool on, const QString &path, const QByteArray &text, QString *error);
QString desktopExecQuote(const QString &arg);

// T§4 Windows: the value "OBC Database Tray" of `key`
// (HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run).
QString runKeyPath();
QString runKeyCommand(const QString &exe, const QStringList &args);
bool runKeyEnabled(const QString &key);
bool setRunKey(bool on, const QString &key, const QString &command, QString *error);

} // namespace obc::db::tray
