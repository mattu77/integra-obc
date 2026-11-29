// Service integration (specs/db/daemon.md D§7): systemd notifications
// without libsystemd, and the user / system unit files of
// `obc-db service install`.
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc::db {

// sd_notify(3) over $NOTIFY_SOCKET (path or "@abstract"); false when unset
// or the datagram could not be sent. Never blocks. On Windows the same
// messages drive the Service Control Manager status when running as a service
// (READY=1 = SERVICE_RUNNING, STOPPING=1 = SERVICE_STOP_PENDING).
bool sdNotify(const QByteArray &message);

struct ServiceOptions {
    bool user = true;      // --user (default) or --system
    QString exe;           // absolute path of obc-db
    QString dataDir;       // OBC_DB_DATA of the unit (empty = the D§7 default)
    QString unitDir;       // where the unit goes (empty = the systemd default)
    bool runSystemctl = true;
    bool start = false;    // enable --now
    bool linger = false;   // loginctl enable-linger (user units)
    bool dryRun = false;   // print what would be done
    bool firewall = true;  // Windows: the inbound rules of D§7.3
};

// D§7.1 user unit / D§7.2 system unit text.
QString userUnitText(const QString &exe, const QString &dataDir);
QString systemUnitText(const QString &exe);
QString defaultUnitDir(bool user);

// Writes the unit and runs systemctl (daemon-reload, enable [--now]); the
// commands and the linger hint are written to `log`. Returns an exit code.
int serviceInstall(const ServiceOptions &o, QStringList *log);
int serviceUninstall(const ServiceOptions &o, QStringList *log);

// --- Windows Service Control Manager (D§7.3, DbServiceWin.cpp) --------------------------------
#ifdef Q_OS_WIN
// What the SCM says about the "obc-db" service.
struct WinServiceInfo {
    bool installed = false;
    QString state;          // stopped | start_pending | running | stop_pending | paused | unknown
    qint64 pid = 0;
    quint32 exitCode = 0;   // 0 = clean; the Win32 code or the obc-db exit code of the last run
    QString startType;      // auto | auto (delayed) | demand | disabled
    QString account;
    QString imagePath;
    QString dataDir;        // --data-dir of imagePath
};
WinServiceInfo winServiceQuery();
// Text of `obc-db service status`; 0 running, 3 not running, 4 not installed (as systemctl).
int winServiceStatus(QStringList *log);
// Sends the start / stop through the SCM. `wait` blocks until the service
// reached the target state (at most the timeout). A user without the right
// gets `*denied` set instead of an error (T§3: the tray then elevates).
bool winServiceStart(QString *error, bool *denied = nullptr);
bool winServiceStop(int waitMs, QString *error, bool *denied = nullptr);
// The same through a UAC prompt (sc.exe, "runas").
bool winServiceElevated(bool start, QString *error);

// `obc-db serve --service`: connects to the SCM on a thread of its own (the
// main thread belongs to Qt). False when the process was not started by the
// SCM. The stop handler runs on an SCM thread and must only post; a stop
// requested before it is set is delivered when it is set.
bool winServiceConnect(QString *error);
void winServiceOnStop(std::function<void()> handler);
void winServiceFinished(int exitCode);
#endif

} // namespace obc::db
