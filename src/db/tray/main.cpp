// obc-db-tray — the OBC Database tray icon (specs/db/tray.md).
//   obc-db-tray [--data-dir D] [--obc-db PATH] [--mode auto|direct|systemd]
//               [--headless] [--commands-from-stdin]
#include "DbConfig.h"
#include "TrayApp.h"

#include <QCheckBox>
#include <QApplication>
#include <QCommandLineParser>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <cstdio>

using namespace obc::db;
using namespace obc::db::tray;

namespace {

// T§3.1: the menu entry on a tray that already runs: the browser, logged in.
void showRunningServer(const TrayOptions &o)
{
    QProcess p;
    p.start(o.obcDbExe, {QStringLiteral("web-link"), QStringLiteral("--data-dir"), o.dataDir});
    if (p.waitForFinished(10000) && p.exitCode() == 0) {
        const QString url = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
        if (url.startsWith(QStringLiteral("http")) && QDesktopServices::openUrl(QUrl(url, QUrl::StrictMode)))
            return;
    }
    fprintf(stderr, "obc-db-tray: the server does not answer; the tray that is already running can start it\n");
}

// T§3.1: the menu entry on a machine without a database. The password travels
// the way `obc-db init` takes it from an installer: in its environment only.
bool firstRunInit(const TrayOptions &o)
{
    const QString title = QStringLiteral("OBC Database");
    QMessageBox ask(QMessageBox::Question, title, QStringLiteral("There is no database in %1 yet. Create it now?").arg(o.dataDir),
                    QMessageBox::Yes | QMessageBox::No);
    auto *demo = new QCheckBox(QStringLiteral("Add the demo content (a Demo folder with a sample scene)"), &ask);
    demo->setObjectName(QStringLiteral("addDemoContent"));
    demo->setChecked(true);
    ask.setCheckBox(demo);
    if (ask.exec() != QMessageBox::Yes)
        return false;
    const bool withDemo = demo->isChecked();
    QString password;
    for (;;) {
        bool ok = false;
        password = QInputDialog::getText(nullptr, title, QStringLiteral("Password for the Admin user:"), QLineEdit::Password, {}, &ok);
        if (!ok)
            return false;
        const QString again = QInputDialog::getText(nullptr, title, QStringLiteral("The same password again:"), QLineEdit::Password, {}, &ok);
        if (!ok)
            return false;
        if (!password.isEmpty() && password == again)
            break;
        QMessageBox::warning(nullptr, title, QStringLiteral("The passwords are empty or differ."));
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("OBC_DB_ADMIN_PASSWORD"), password);
    password.clear();
    QProcess p;
    p.setProcessEnvironment(env);
    p.setProcessChannelMode(QProcess::MergedChannels);
    QStringList args{QStringLiteral("init"), QStringLiteral("--data-dir"), o.dataDir};
    if (withDemo)
        args << QStringLiteral("--demo");
    p.start(o.obcDbExe, args);
    if (p.waitForFinished(60000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0)
        return true;
    QMessageBox::critical(nullptr, title, QStringLiteral("Could not create the database:\n%1").arg(QString::fromUtf8(p.readAll()).trimmed()));
    return false;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("obc-db-tray"));
    QApplication::setApplicationDisplayName(QStringLiteral("OBC Database"));
    QApplication::setApplicationVersion(QStringLiteral(OBC_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("fun.integra.obc-db-tray"));
    QApplication::setQuitOnLastWindowClosed(false);

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral("OBC Database tray icon: server status, start/stop, web interface."));
    p.addHelpOption();
    p.addVersionOption();
    p.addOptions({
        {QStringLiteral("data-dir"), QStringLiteral("data directory of the server (default $OBC_DB_DATA or the platform default)"), QStringLiteral("dir")},
        {QStringLiteral("obc-db"), QStringLiteral("the obc-db executable (default: next to the tray, then $PATH)"), QStringLiteral("path")},
        {QStringLiteral("mode"), QStringLiteral("auto (default) | direct (spawn obc-db serve) | systemd (systemctl --user) | service (Windows)"), QStringLiteral("mode")},
        {QStringLiteral("systemctl"), QStringLiteral("systemctl executable"), QStringLiteral("path")},
        {QStringLiteral("headless"), QStringLiteral("no icon: states, notifications and URLs are printed (automation, tests)")},
        {QStringLiteral("commands-from-stdin"), QStringLiteral("read menu commands from stdin (start, stop, restart, open-web, autostart on|off, quit, …)")},
        {QStringLiteral("show"), QStringLiteral("started from the menu: open the web interface when a tray already runs, offer to create a missing database")},
        {QStringLiteral("idle-interval"), QStringLiteral("status poll interval in ms (default 5000)"), QStringLiteral("ms")},
    });
    p.process(app);

    TrayOptions o;
    o.dataDirGiven = p.isSet(QStringLiteral("data-dir"));
    o.dataDir = QDir(o.dataDirGiven ? p.value(QStringLiteral("data-dir")) : DbConfig::defaultDataDir()).absolutePath();
    o.obcDbExeGiven = p.isSet(QStringLiteral("obc-db"));
    if (o.obcDbExeGiven) {
        o.obcDbExe = QFileInfo(p.value(QStringLiteral("obc-db"))).absoluteFilePath();
    } else {
#ifdef Q_OS_WIN
        const QString sibling = QCoreApplication::applicationDirPath() + QStringLiteral("/obc-db.exe");
#else
        const QString sibling = QCoreApplication::applicationDirPath() + QStringLiteral("/obc-db");
#endif
        o.obcDbExe = QFileInfo(sibling).isExecutable() ? sibling : QStandardPaths::findExecutable(QStringLiteral("obc-db"));
        if (o.obcDbExe.isEmpty())
            o.obcDbExe = QDir::homePath() + QStringLiteral("/.local/bin/obc-db");
    }
    if (p.isSet(QStringLiteral("mode"))) {
        o.mode = p.value(QStringLiteral("mode"));
        if (o.mode != QLatin1String("auto") && o.mode != QLatin1String("direct") && o.mode != QLatin1String("systemd")
            && o.mode != QLatin1String("service")) {
            fprintf(stderr, "obc-db-tray: --mode must be auto, direct, systemd or service\n");
            return 1;
        }
    }
    if (p.isSet(QStringLiteral("systemctl")))
        o.systemctl = p.value(QStringLiteral("systemctl"));
    o.headless = p.isSet(QStringLiteral("headless"));
    o.commandsFromStdin = p.isSet(QStringLiteral("commands-from-stdin"));
    if (p.isSet(QStringLiteral("idle-interval")))
        o.idleIntervalMs = std::max(200, p.value(QStringLiteral("idle-interval")).toInt());

    // T§4: without a system tray the tray cannot do anything. At login the
    // panel may come up after the autostart entry, so wait for it a while.
    if (!o.headless) {
        for (int i = 0; i < 30 && !QSystemTrayIcon::isSystemTrayAvailable(); ++i)
            QThread::sleep(1);
        if (!QSystemTrayIcon::isSystemTrayAvailable()) {
            fprintf(stderr, "obc-db-tray: this desktop has no system tray; use `obc-db status` / the web interface "
                            "(`obc-db web-link`) to manage the server\n");
            return 1;
        }
    }

    const bool show = p.isSet(QStringLiteral("show")) && !o.headless;
    TrayApp tray(o);
    if (!tray.start()) { // another tray serves this data directory
        if (show)
            showRunningServer(o);
        return 0;
    }
    const QDir data(o.dataDir);
    const bool readable = !data.exists() || data.isReadable(); // a service's directory may be closed to this user
    if (show && readable && !data.exists(QStringLiteral("meta.sqlite")) && firstRunInit(o))
        QTimer::singleShot(0, &tray, &TrayApp::startServer);
    return app.exec();
}
