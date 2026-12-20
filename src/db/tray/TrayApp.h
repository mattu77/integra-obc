// OBC Database tray application (specs/db/tray.md): QSystemTrayIcon (on KDE
// Plasma a StatusNotifierItem through Qt's D-Bus tray), status polling over the
// control socket (D§4.3), start/stop through `systemctl --user` or a directly
// spawned `obc-db serve`, the one-time web login link, autostart.
#pragma once

#include "TrayLogic.h"

#include <QElapsedTimer>
#include <QIcon>
#include <QLocalSocket>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <memory>

class QAction;
class QCheckBox;
class QFileSystemWatcher;
class QInputDialog;
class QLockFile;
class QMenu;
class QMessageBox;
class QNetworkAccessManager;
class QSocketNotifier;
class QSystemTrayIcon;

namespace obc::db::tray {

struct TrayOptions {
    QString dataDir;
    bool dataDirGiven = false;
    QString obcDbExe;
    bool obcDbExeGiven = false;
    QString mode = QStringLiteral("auto"); // auto | direct | systemd | service (Windows)
    QString systemctl = QStringLiteral("systemctl");
    // No icon, no desktop notification, nothing opened: everything that
    // would reach the desktop is printed to stdout instead (tests, automation).
    bool headless = false;
    bool commandsFromStdin = false; // start | stop | restart | open-web | autostart on|off | quit | …
    int idleIntervalMs = 5000;      // T§1
    int fastIntervalMs = 1000;
};

// The tray's dialogs, made in one place for the program and for the manual's pictures
// (--doc-shots). `dataDir` as the user should read it.
std::unique_ptr<QMessageBox> newFirstRunQuestion(const QString &dataDir, QCheckBox **demo);
std::unique_ptr<QInputDialog> newPasswordDialog(const QString &label);
std::unique_ptr<QMessageBox> newStopQuestion(int sessions);

class TrayApp : public QObject
{
    Q_OBJECT
public:
    explicit TrayApp(TrayOptions opt, QObject *parent = nullptr);
    ~TrayApp() override;
    // false (with a message on stderr) when another tray serves this data directory.
    bool start();

    void startServer();
    void stopServer(bool confirm);
    void restartServer();
    void openWeb(const QString &page = {}); // page: "sessions", "settings", "log" (the SPA route)
    void openDataFolder();
    void showLog();
    void backupNow();
    void copyConnection();
    void setAutostartFromUser(bool on);
    void setStartServerWithTray(bool on);
    // The pictures of the user manual (docs/manual/images/database-tray-*.png): the menu
    // of a running server, the icon states and the dialogs, grabbed by Qt into `dir`
    // (never a screen capture). No icon, no server, nothing started. TrayDocShots.cpp.
    bool saveDocShots(const QString &dir);

private:
    void tick();
    void probeSocket();
    void onProbeAnswer(const QJsonObject &o);
    void onProbeLost();
    void evaluate(const ServerProbe &probe);
    void applyState();
    void handleEvents(const QList<TrayEvent> &ev);
    void notify(const TrayEvent &e);
    void notifyText(const QString &kind, const QString &text, bool error = false);
    void perform(Action a);
    void reschedule();
    void watchPaths();
    void updateMenu();
    void buildMenu();
    void controlAsync(const QJsonObject &req, std::function<void(const QJsonObject &, const QString &)> done, int timeoutMs = 5000);
    void openUrl(const QUrl &url);
    void out(const QString &line);
    void onStdin();
    void addStdinData(const QByteArray &data);
    void probeHttp();
    bool autostartOn() const;
    void runCommand(const QString &line);
    void pollJob(const QString &id);
    QIcon iconFor(TrayState s, int frame);
    QString configHome() const;
    QString serverLogTail() const;
    bool pidAlive(qint64 pid) const;

    TrayOptions m_opt;
    QString m_socketPath;
    QString m_presencePath;
    QString m_healthUrl;
    QString m_logFile;
    QString m_defaultDataDir;
    ServiceController m_ctl;
    TrayStateMachine m_sm;
    UnitStatus m_unit;
    bool m_unitInFlight = false;
    QElapsedTimer m_sinceDetect;
    bool m_detected = false;
    bool m_firstObservation = true;
    bool m_autoStartPending = false;
    qint64 m_logOffsetAtSpawn = -1;

    QLocalSocket *m_conn = nullptr;
    bool m_probeInFlight = false;
    QTimer m_replyTimeout;
    QTimer m_poll;
    QTimer m_anim;
    int m_frame = 0;
    bool m_menuOpen = false;
    QFileSystemWatcher *m_watcher = nullptr;
    QNetworkAccessManager *m_nam = nullptr;
    std::unique_ptr<QLockFile> m_lock;
    QSocketNotifier *m_stdin = nullptr;
    QByteArray m_stdinBuf;
    TrayState m_shownState = TrayState::Unknown;
    QString m_shownTooltip;

    QSystemTrayIcon *m_icon = nullptr;
    std::unique_ptr<QMenu> m_menu;
    QAction *m_title = nullptr, *m_web = nullptr, *m_start = nullptr, *m_stop = nullptr, *m_restart = nullptr,
            *m_backup = nullptr, *m_sessions = nullptr, *m_copy = nullptr, *m_autostart = nullptr, *m_withTray = nullptr,
            *m_settings = nullptr, *m_log = nullptr, *m_data = nullptr;
};

} // namespace obc::db::tray
