// obc-control: OBC Control, the operator application that fires actions at
// renderers on their command port (specs/control/README.md).
#include "ControlHandoff.h"
#include "help/HelpMenu.h"
#include "ControlWindow.h"
#include "EngineSetup.h"
#include "Theme.h"
#include "UpdateCheck.h"
#include "platform/XdgDirs.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QEventLoop>
#include <QTimer>
#include <QFileInfo>
#include <QSettings>

int main(int argc, char **argv)
{
    Q_INIT_RESOURCE(control); // the icons, from the obccontrolui library
    QCoreApplication::setOrganizationName(QStringLiteral("Integra"));
    QCoreApplication::setApplicationName(QStringLiteral("OBC Control"));
    // A private settings folder where XDG_CONFIG_HOME says so (Windows, macOS too; CT§7).
    obc::platform::settingsFollowXdg();
    QApplication app(argc, argv);
    QApplication::setDesktopFileName(QStringLiteral("fun.integra.obc-control"));
    QApplication::setApplicationVersion(QStringLiteral(OBC_VERSION));
    obc::theme::apply(app);
    obc::help::installF1(QString::fromLatin1(obc::help::id::Control));
    QApplication::setWindowIcon(obc::theme::icon(QStringLiteral("obc-control")));

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("OBC Control — fires actions at OBC Renderers and Viz Engines on their command port"));
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addPositionalArgument(QStringLiteral("project"), QStringLiteral("An OBC Control project (.obcctl) to open"), QStringLiteral("[project]"));
    // Notes C5: how OBC Editor opens a project of the OBC Database here (no password:
    // the shared settings' remembered one, OBC_GH_PASSWORD, or the login dialog).
    const QCommandLineOption openDb(QStringLiteral("open-db"), QStringLiteral("Open the project at <path> in the OBC Database"), QStringLiteral("path"));
    const QCommandLineOption dbHost(QStringLiteral("db-host"), QStringLiteral("The database's naming service host (with --open-db)"), QStringLiteral("host"));
    const QCommandLineOption dbPort(QStringLiteral("db-port"), QStringLiteral("The database's naming service port (with --open-db)"), QStringLiteral("port"));
    const QCommandLineOption dbName(QStringLiteral("db-name"), QStringLiteral("The database's server name (with --open-db)"), QStringLiteral("name"));
    const QCommandLineOption dbUser(QStringLiteral("db-user"), QStringLiteral("The database user (with --open-db)"), QStringLiteral("user"));
    // The manual's pictures (tools/manual/shots.sh, offscreen, private settings folders).
    const QCommandLineOption docShots(QStringLiteral("doc-shots"), QStringLiteral("Save the manual's pictures of the window and dialogs into <dir>, then quit"),
                                      QStringLiteral("dir"));
    cli.addOptions({openDb, dbHost, dbPort, dbName, dbUser, docShots});
    cli.process(app);
    if (cli.isSet(docShots)) {
        obc::control::ControlWindow w;
        QTimer::singleShot(0, &w, [&w, dir = cli.value(docShots)] { w.runDocShots(dir); });
        return app.exec();
    }

    obc::controlhandoff::OpenRequest handed;
    if (cli.isSet(openDb)) {
        // Without the options: the database of the shared settings.
        const auto s = obc::control::openSettings();
        s->beginGroup(QStringLiteral("assetServer"));
        handed.server.namingHost = s->value(QStringLiteral("namingHost"), handed.server.namingHost).toString();
        handed.server.namingPort = quint16(s->value(QStringLiteral("namingPort"), handed.server.namingPort).toUInt());
        handed.server.serverName = s->value(QStringLiteral("serverName"), handed.server.serverName).toString();
        handed.user = s->value(QStringLiteral("user")).toString();
        s->endGroup();
        handed.path = cli.value(openDb);
        if (cli.isSet(dbHost))
            handed.server.namingHost = cli.value(dbHost);
        if (const int port = cli.value(dbPort).toInt(); port > 0 && port < 65536)
            handed.server.namingPort = quint16(port);
        if (cli.isSet(dbName))
            handed.server.serverName = cli.value(dbName);
        if (cli.isSet(dbUser))
            handed.user = cli.value(dbUser);
        // One OBC Control per user and settings: a running one takes the project.
        QEventLoop loop;
        bool taken = false, answered = false;
        obc::controlhandoff::send(obc::controlhandoff::encodeOpen(handed), &app, [&](bool ok, const QJsonObject &reply) {
            taken = ok && reply.value(QStringLiteral("ok")).toBool();
            answered = true;
            loop.quit();
        });
        if (!answered) // the answer may come at once (no server to connect to)
            loop.exec();
        if (taken)
            return 0;
    }

    obc::control::ControlWindow w;
    w.listenForEditor(); // a second instance simply does not listen
    QString project = cli.positionalArguments().value(0);
    if (cli.isSet(openDb)) {
        project.clear();
    } else if (project.isEmpty() && obc::control::ControlWindow::reopenLastProject()) {
        auto s = obc::control::openSettings();
        project = s->value(QStringLiteral("control/lastProject")).toString();
        if (!QFileInfo::exists(project))
            project.clear();
    }
    const bool lastFromDb = project.isEmpty() && !cli.isSet(openDb) && cli.positionalArguments().isEmpty()
        && obc::control::ControlWindow::reopenLastProject();
    if (!project.isEmpty())
        w.openProject(project);
    w.show();
    if (cli.isSet(openDb))
        QTimer::singleShot(0, &w, [&w, handed] { w.openHandedOver(handed.path, handed.server, handed.user); });
    else if (lastFromDb) // the last project was in the OBC Database
        QTimer::singleShot(0, &w, [&w] { w.openLastDatabaseProject(); });
    // Like OBC Editor: one silent check for a newer release (the same version for every
    // program of the package); not without a screen, and not with OBC_NO_UPDATE_CHECK set.
    if (QGuiApplication::platformName() != QLatin1String("offscreen") && !qEnvironmentVariableIsSet("OBC_NO_UPDATE_CHECK"))
        obc::UpdateCheck::runAtStartup(&w);
    return app.exec();
}
