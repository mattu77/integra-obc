#include "DbService.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

#ifdef Q_OS_UNIX
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cstring>
#endif

namespace obc::db {

#ifdef Q_OS_WIN
void winServiceNotify(const QByteArray &message); // DbServiceWin.cpp
int winServiceInstall(const ServiceOptions &o, QStringList *log);
int winServiceUninstall(const ServiceOptions &o, QStringList *log);
#endif

bool sdNotify(const QByteArray &message)
{
#ifdef Q_OS_LINUX
    const QByteArray path = qgetenv("NOTIFY_SOCKET");
    if (path.isEmpty() || (path[0] != '/' && path[0] != '@'))
        return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (size_t(path.size()) >= sizeof(addr.sun_path))
        return false;
    std::memcpy(addr.sun_path, path.constData(), size_t(path.size()));
    socklen_t len = socklen_t(offsetof(sockaddr_un, sun_path) + size_t(path.size()));
    if (path[0] == '@')
        addr.sun_path[0] = '\0'; // abstract namespace
    else
        ++len; // include the terminating NUL
    const int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    const ssize_t n = ::sendto(fd, message.constData(), size_t(message.size()), MSG_NOSIGNAL,
                               reinterpret_cast<const sockaddr *>(&addr), len);
    ::close(fd);
    return n == message.size();
#elif defined(Q_OS_WIN)
    winServiceNotify(message);
    return true;
#else
    Q_UNUSED(message);
    return false;
#endif
}

QString defaultUnitDir(bool user)
{
    if (!user)
        return QStringLiteral("/etc/systemd/system");
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/systemd/user");
}

QString userUnitText(const QString &exeIn, const QString &dataDir)
{
    // %h keeps the unit valid when the home directory moves (D§7.1).
    QString exe = exeIn;
    const QString home = QDir::homePath();
    if (exe.startsWith(home + u'/'))
        exe = QStringLiteral("%h") + exe.mid(home.size());
    QString data = dataDir.isEmpty() ? QStringLiteral("%h/.local/share/obc-db") : dataDir;
    if (data.startsWith(home + u'/'))
        data = QStringLiteral("%h") + data.mid(home.size());
    return QStringLiteral(
               "# OBC Database user service (Integra OBC), written by `obc-db service install --user`.\n"
               "# Runs while the user is logged in; `loginctl enable-linger <user>` runs it from boot.\n"
               "[Unit]\n"
               "Description=OBC Database (Graphic Hub compatible asset server)\n"
               "After=network-online.target\n"
               "StartLimitIntervalSec=60\n"
               "StartLimitBurst=5\n"
               "\n"
               "[Service]\n"
               "Type=notify\n"
               "NotifyAccess=main\n"
               "ExecStart=%1 serve --foreground\n"
               "Environment=OBC_DB_DATA=%2\n"
               "Restart=on-failure\n"
               "RestartSec=3\n"
               "TimeoutStopSec=30\n"
               "# hardening\n"
               "NoNewPrivileges=yes\n"
               "PrivateTmp=yes\n"
               "\n"
               "[Install]\n"
               "WantedBy=default.target\n")
        .arg(exe, data);
}

QString systemUnitText(const QString &exe)
{
    return QStringLiteral(
               "# OBC Database system service (Integra OBC), written by `obc-db service install --system`.\n"
               "[Unit]\n"
               "Description=OBC Database (Graphic Hub compatible asset server)\n"
               "After=network-online.target\n"
               "Wants=network-online.target\n"
               "StartLimitIntervalSec=60\n"
               "StartLimitBurst=5\n"
               "\n"
               "[Service]\n"
               "Type=notify\n"
               "NotifyAccess=main\n"
               "User=obc-db\n"
               "Group=obc-db\n"
               "ExecStart=%1 serve --foreground\n"
               "Environment=OBC_DB_DATA=/var/lib/obc-db\n"
               "StateDirectory=obc-db\n"
               "StateDirectoryMode=0750\n"
               "UMask=0007\n"
               "Restart=on-failure\n"
               "RestartSec=3\n"
               "TimeoutStopSec=30\n"
               "# hardening\n"
               "NoNewPrivileges=yes\n"
               "PrivateTmp=yes\n"
               "ProtectSystem=strict\n"
               "ProtectHome=yes\n"
               "ReadWritePaths=/var/lib/obc-db\n"
               "\n"
               "[Install]\n"
               "WantedBy=multi-user.target\n")
        .arg(exe);
}

namespace {

int run(const ServiceOptions &o, const QString &program, const QStringList &args, QStringList *log)
{
    log->append(QStringLiteral("$ %1 %2").arg(program, args.join(u' ')));
    if (o.dryRun || !o.runSystemctl)
        return 0;
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(program, args);
    if (!p.waitForFinished(30000)) {
        log->append(QStringLiteral("%1 did not finish").arg(program));
        return 1;
    }
    const QString out = QString::fromLocal8Bit(p.readAll()).trimmed();
    if (!out.isEmpty())
        log->append(out);
    return p.exitStatus() == QProcess::NormalExit ? p.exitCode() : 1;
}

QStringList ctl(const ServiceOptions &o, const QStringList &args)
{
    return o.user ? QStringList{QStringLiteral("--user")} + args : args;
}

} // namespace

int serviceInstall(const ServiceOptions &o, QStringList *log)
{
#ifdef Q_OS_WIN
    return winServiceInstall(o, log);
#endif
    const QString dir = o.unitDir.isEmpty() ? defaultUnitDir(o.user) : o.unitDir;
    const QString file = dir + QStringLiteral("/obc-db.service");
    const QString text = o.user ? userUnitText(o.exe, o.dataDir) : systemUnitText(o.exe);
    if (o.dryRun) {
        log->append(QStringLiteral("would write %1:").arg(file));
        log->append(text);
    } else {
        if (!QDir().mkpath(dir)) {
            log->append(QStringLiteral("cannot create %1").arg(dir));
            return 1;
        }
        QFile f(file);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(text.toUtf8()) < 0) {
            log->append(QStringLiteral("cannot write %1").arg(file));
            return 1;
        }
        log->append(QStringLiteral("wrote %1").arg(file));
    }
    if (!o.user) {
        log->append(QStringLiteral("system service: create the account first: useradd --system --home-dir /var/lib/obc-db "
                                   "--shell /usr/sbin/nologin obc-db; then initialise: sudo -u obc-db env OBC_DB_DATA=/var/lib/obc-db %1 init")
                        .arg(o.exe));
    }
    int rc = run(o, QStringLiteral("systemctl"), ctl(o, {QStringLiteral("daemon-reload")}), log);
    if (rc == 0)
        rc = run(o, QStringLiteral("systemctl"),
                 ctl(o, o.start ? QStringList{QStringLiteral("enable"), QStringLiteral("--now"), QStringLiteral("obc-db.service")}
                                : QStringList{QStringLiteral("enable"), QStringLiteral("obc-db.service")}),
                 log);
    if (o.user) {
        const QString user = qEnvironmentVariable("USER", QStringLiteral("$USER"));
        if (o.linger && rc == 0)
            rc = run(o, QStringLiteral("loginctl"), {QStringLiteral("enable-linger"), user}, log);
        else
            log->append(QStringLiteral("hint: `loginctl enable-linger %1` starts the service at boot without a login").arg(user));
        log->append(QStringLiteral("control: systemctl --user start|stop|restart|status obc-db; logs: journalctl --user -u obc-db"));
    }
    return rc;
}

int serviceUninstall(const ServiceOptions &o, QStringList *log)
{
#ifdef Q_OS_WIN
    return winServiceUninstall(o, log);
#endif
    const QString dir = o.unitDir.isEmpty() ? defaultUnitDir(o.user) : o.unitDir;
    const QString file = dir + QStringLiteral("/obc-db.service");
    int rc = run(o, QStringLiteral("systemctl"), ctl(o, {QStringLiteral("disable"), QStringLiteral("--now"), QStringLiteral("obc-db.service")}), log);
    if (o.dryRun) {
        log->append(QStringLiteral("would remove %1").arg(file));
    } else if (QFile::exists(file)) {
        if (!QFile::remove(file)) {
            log->append(QStringLiteral("cannot remove %1").arg(file));
            return 1;
        }
        log->append(QStringLiteral("removed %1").arg(file));
    }
    run(o, QStringLiteral("systemctl"), ctl(o, {QStringLiteral("daemon-reload")}), log);
    return rc;
}

} // namespace obc::db
