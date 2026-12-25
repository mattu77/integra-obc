#include "BackendSelection.h"
#include "EngineBackend.h"
#include "EngineController.h"
#include "EngineSelection.h"
#include "UpdateCheck.h"
#include "MainWindow.h"
#include "Theme.h"
#include "dialogs/AssetServerDialogs.h"
#include "help/HelpMenu.h"
#include "platform/XdgDirs.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFont>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSocketNotifier>

#if defined(Q_OS_UNIX)
#include <csignal>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {
#if defined(Q_OS_UNIX)
int g_signalFd[2] = {-1, -1};
void onSignal(int)
{
    const char c = 1;
    [[maybe_unused]] auto n = ::write(g_signalFd[0], &c, 1);
}
#endif
} // namespace

namespace {
// A "--name value" / "--name=value" option read before the QApplication exists.
QString earlyOption(int argc, char **argv, const char *name)
{
    const QString n = QString::fromLatin1(name);
    for (int i = 1; i < argc; ++i) {
        const QString a = QString::fromLocal8Bit(argv[i]);
        if (a == n && i + 1 < argc)
            return QString::fromLocal8Bit(argv[i + 1]);
        if (a.startsWith(n + u'='))
            return a.mid(n.size() + 1);
    }
    return {};
}
bool earlyFlag(int argc, char **argv, const char *name)
{
    for (int i = 1; i < argc; ++i)
        if (QString::fromLocal8Bit(argv[i]) == QLatin1String(name))
            return true;
    return false;
}
} // namespace

int main(int argc, char **argv)
{
    // Set this early: the engine selection reads the settings before the QApplication exists.
    QCoreApplication::setOrganizationName(QStringLiteral("Integra"));
    QCoreApplication::setApplicationName(QStringLiteral("OBC Editor"));
    // QSettings() below, not (organization, application): that form ignores the default format.
    // A private settings folder, as XDG_CONFIG_HOME gives on Linux (Windows, macOS).
    obc::platform::settingsFollowXdg();

    // SL§3.2 step 1: before the QApplication, probe the engine with a plain
    // socket (MAIN VERSION, MAIN*OBC_CAPABILITIES GET). The result decides the
    // Qt platform on Linux: an engine without `view=surface` (the original under
    // Wine) draws into an X11 window we embed, so we must be an X11 client
    // (specs/arch/render-host.md); an OBC renderer, or nothing (we spawn one),
    // lets Qt pick its native platform. An explicit QT_QPA_PLATFORM always wins.
    {
        // SM§3: the old `backend/kind` setting moves into the engine/ group once.
        QSettings old;
        if (obc::backendsel::migrateSettings(old))
            qInfo("settings: backend/kind migrated to the engine/ group");
    }
    const QString backendWord = earlyOption(argc, argv, "--backend");
    const QString engineWord = earlyOption(argc, argv, "--engine");
    // SM§3: --backend / OBC_BACKEND (env > flag) — viz: only connect; native: a local obc-renderer.
    const std::optional<obc::backendsel::Choice> choice = obc::backendsel::choose(qEnvironmentVariable("OBC_BACKEND"), backendWord, {});
    obc::EngineSelection selection = obc::EngineSelection::load(engineWord, earlyOption(argc, argv, "--launch"));
    selection.ownedExternally = earlyFlag(argc, argv, "--renderer-owned-by-me");
    if (choice || selection.obcOnly || selection.ownedExternally)
        selection.askWhenFound = false; // --backend / OBC_BACKEND / engine/localRenderer chose already
    if (choice == obc::backendsel::Choice::ConnectOnly) {
        selection.obcOnly = false;
        if (engineWord.isEmpty())
            obc::backendsel::apply(*choice, selection); // SM§3: --backend viz = engine/launch never
    } else if (choice == obc::backendsel::Choice::LocalRenderer) {
        obc::backendsel::apply(*choice, selection);
    } else if (selection.obcOnly) {
        if (!engineWord.isEmpty() || !qEnvironmentVariable("OBC_ENGINE").isEmpty())
            selection.obcOnly = false; // an explicit engine wins over the setting
        else
            obc::backendsel::noteDeprecatedNative();
    }
    selection.probe(1000);
#if defined(Q_OS_LINUX)
    {
        const QString platform = selection.preferredPlatform();
        if (!platform.isEmpty() && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
            qputenv("QT_QPA_PLATFORM", platform.toLatin1());
    }
#endif
    QApplication app(argc, argv);
    QApplication::setDesktopFileName(QStringLiteral("fun.integra.obc-editor"));
    QApplication::setApplicationVersion(QStringLiteral(OBC_VERSION));
    // The manual's pictures (--doc-shots) are made with one font on every machine.
    if (!earlyOption(argc, argv, "--doc-shots").isEmpty())
        QApplication::setFont(QFont(QStringLiteral("DejaVu Sans")));
    obc::theme::apply(app);
    obc::help::installF1(QString::fromLatin1(obc::help::id::Editor));

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("OBC Editor — the scene editor of OBC Renderer (and of Viz Engine compatible renderers)"));
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption loadScene(QStringLiteral("load-scene"),
                                 QStringLiteral("Load this scene UUID (asset server) once the editor is ready"),
                                 QStringLiteral("uuid"));
    QCommandLineOption resetLayout(QStringLiteral("reset-layout"), QStringLiteral("Ignore the saved dock layout"));
    QCommandLineOption ghFolder(QStringLiteral("gh-folder"), QStringLiteral("Select this asset-server folder after login"),
                                QStringLiteral("path"));
    QCommandLineOption ghTypes(QStringLiteral("gh-types"), QStringLiteral("Asset View type tabs to enable, e.g. S,I"),
                               QStringLiteral("letters"));
    QCommandLineOption openScene(QStringLiteral("open-scene"),
                                 QStringLiteral("Load a scene by asset-server path (/folder/name) or UUID after login"),
                                 QStringLiteral("path-or-uuid"));
    QCommandLineOption saveAs(QStringLiteral("save-as"), QStringLiteral("Save the current scene to this asset-server path"),
                              QStringLiteral("path"));
    QCommandLineOption screenshot(QStringLiteral("screenshot"), QStringLiteral("Save a PNG of the main window after the steps"),
                                  QStringLiteral("file"));
    QCommandLineOption shotDelay(QStringLiteral("screenshot-delay"), QStringLiteral("Delay before the screenshot (ms)"),
                                 QStringLiteral("ms"), QStringLiteral("2500"));
    QCommandLineOption quitAfter(QStringLiteral("quit-after"), QStringLiteral("Quit this long after the steps (ms)"),
                                 QStringLiteral("ms"), QStringLiteral("0"));
    QCommandLineOption treeSelfTest(QStringLiteral("tree-selftest"),
                                    QStringLiteral("Run the scene tree self-test on the opened scene (use with --save-as: it edits the scene)"));
    QCommandLineOption selfTestImage(QStringLiteral("selftest-image"),
                                     QStringLiteral("Asset-server image used by the self-test drops (/folder/name)"),
                                     QStringLiteral("path"));
    QCommandLineOption selfTestHold(QStringLiteral("selftest-hold"),
                                    QStringLiteral("Pause before the self-test clean-up (ms)"),
                                    QStringLiteral("ms"), QStringLiteral("0"));
    QCommandLineOption floatTest(QStringLiteral("float-test"),
                                 QStringLiteral("Float and re-dock the Scene Editor and log the embedded view's map state"));
    QCommandLineOption propSelfTest(QStringLiteral("prop-selftest"),
                                    QStringLiteral("Run the property editor self-test on the opened scene (use with --save-as: it edits the scene)"));
    QCommandLineOption animSelfTest(QStringLiteral("anim-selftest"),
                                    QStringLiteral("Run the stage / animation self-test on the opened scene (use with --save-as: it edits the scene)"));
    QCommandLineOption m6SelfTest(QStringLiteral("m6-selftest"),
                                  QStringLiteral("Run the dialogs self-test on the opened scene (use with --save-as: it edits and saves the scene)"));
    QCommandLineOption onAirSelfTest(QStringLiteral("onair-selftest"),
                                     QStringLiteral("On Air self-test against an OBC renderer: cycle | keep | hold"), QStringLiteral("mode"));
    cli.addOptions({treeSelfTest, propSelfTest, animSelfTest, m6SelfTest, selfTestImage, selfTestHold, floatTest, onAirSelfTest});
    QCommandLineOption backend(QStringLiteral("backend"),
                               QStringLiteral("viz (alias engine): only connect to the renderer; native: a local obc-renderer (connect or spawn). "
                                              "Deprecated, see --engine / --launch; OBC_BACKEND overrides it"),
                               QStringLiteral("kind"));
    cli.addOption(backend);
    QCommandLineOption engine(QStringLiteral("engine"),
                              QStringLiteral("The renderer to use: <host>[:<port>] (default 127.0.0.1:6999, env OBC_ENGINE), or `spawn` for a "
                                             "obc-renderer of its own (standard ports when free)"),
                              QStringLiteral("target"));
    cli.addOption(engine);
    QCommandLineOption launch(QStringLiteral("launch"),
                              QStringLiteral("auto (spawn a local obc-renderer when nothing answers), never (only connect), always "
                                             "(a renderer of its own, standard ports when free); overrides the saved choice"),
                              QStringLiteral("policy"));
    cli.addOption(launch);
    QCommandLineOption ownedByMe(QStringLiteral("renderer-owned-by-me"),
                                 QStringLiteral("The renderer on --engine was started for this editor (obc-renderer --with-editor): quit ends it"));
    cli.addOption(ownedByMe);
    cli.addOption(loadScene);
    cli.addOption(resetLayout);
    QCommandLineOption openPost(QStringLiteral("open-post"), QStringLiteral("Open the Post page after the steps (before the screenshot)"));
    QCommandLineOption snapshotOpt(QStringLiteral("snapshot"),
                                   QStringLiteral("After the steps: 'dialog' opens the Snap dialog, 'name,w,h,RGB|RGBA' saves a snapshot"),
                                   QStringLiteral("spec"));
    QCommandLineOption docShots(QStringLiteral("doc-shots"),
                                QStringLiteral("After the steps: save the user manual's pictures (window, menus, docks) into this folder"),
                                QStringLiteral("dir"));
    cli.addOptions({ghFolder, ghTypes, openScene, saveAs, screenshot, shotDelay, quitAfter, openPost, snapshotOpt, docShots});
    cli.process(app);
    if (cli.isSet(resetLayout))
        qputenv("OBC_RESET_LAYOUT", "1");

    if (cli.isSet(backend) && !obc::backendsel::parseChoice(cli.value(backend))) {
        qCritical("--backend: expected viz, engine or native");
        return 2;
    }
    // SL§3: the engine selection (probed above) and the hub login for spawned
    // renderers (SL§8: the password only ever travels through a pipe).
    {
        obc::EngineBackend::HubLogin hub;
        const obc::AssetServerSettings hubSettings = obc::AssetServerSettings::load();
        const QString envPassword = qEnvironmentVariable("OBC_GH_PASSWORD");
        hub.password = !envPassword.isEmpty() ? envPassword : (hubSettings.remember ? hubSettings.password : QString());
        hub.user = hubSettings.user;
        hub.host = hubSettings.server.namingHost;
        hub.port = hubSettings.server.namingPort;
        hub.server = hubSettings.server.serverName;
        obc::EngineBackend::setHubLogin(hub);
    }
    // SL§3.2 step 2a: a renderer answered but nothing chose it: ask before using it.
    if (selection.askWhenFound && selection.mode == obc::EngineSelection::Mode::Connect) {
        QMessageBox box(QMessageBox::Question, QObject::tr("OBC Editor"),
                        QObject::tr("A renderer is already running on %1:%2:\n%3\n\nUse it, or start a new renderer for this editor?")
                            .arg(selection.host)
                            .arg(selection.port)
                            .arg(selection.describeFound()));
        QPushButton *use = box.addButton(QObject::tr("Use Running Renderer"), QMessageBox::AcceptRole);
        QPushButton *spawn = box.addButton(QObject::tr("Start New Renderer"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(use);
        box.exec();
        if (box.clickedButton() == spawn)
            selection.chooseSpawn();
        else if (box.clickedButton() != use)
            return 0;
    }
    obc::EngineBackend::setSelection(selection);
    qInfo().noquote() << "engine:" << selection.describeMode();
    obc::MainWindow w;
    if (cli.isSet(loadScene))
        w.loadSceneWhenReady(cli.value(loadScene));
    obc::MainWindow::Automation a;
    a.folder = cli.value(ghFolder);
    a.typeTabs = cli.value(ghTypes).split(u',', Qt::SkipEmptyParts);
    a.openScene = cli.value(openScene);
    a.saveAs = cli.value(saveAs);
    a.screenshot = cli.value(screenshot);
    a.screenshotDelayMs = cli.value(shotDelay).toInt();
    a.quitAfterMs = cli.value(quitAfter).toInt();
    a.treeSelfTest = cli.isSet(treeSelfTest);
    a.selfTestImage = cli.value(selfTestImage);
    a.selfTestHoldMs = cli.value(selfTestHold).toInt();
    a.floatTest = cli.isSet(floatTest);
    a.propSelfTest = cli.isSet(propSelfTest);
    a.animSelfTest = cli.isSet(animSelfTest);
    a.m6SelfTest = cli.isSet(m6SelfTest);
    a.openPost = cli.isSet(openPost);
    a.snapshot = cli.value(snapshotOpt);
    a.onAirSelfTest = cli.value(onAirSelfTest);
    a.docShots = cli.value(docShots);
    w.setAutomation(a);
    const QByteArray geom = QSettings().value(QStringLiteral("window/geometry")).toByteArray();
    if (!a.docShots.isEmpty()) {
        w.resize(1600, 900); // the manual's pictures: one size everywhere
        w.show();
    } else if (geom.isEmpty() || !w.restoreGeometry(geom)) {
        w.showMaximized();
    } else {
        w.show();
    }

    // The start-up look for a newer release: not in automated runs (self-tests, screenshots,
    // --quit-after), not without a screen, and not with OBC_NO_UPDATE_CHECK set.
    const bool automated = a.treeSelfTest || a.propSelfTest || a.animSelfTest || a.m6SelfTest || a.floatTest || a.quitAfterMs > 0
                        || !a.screenshot.isEmpty() || !a.snapshot.isEmpty() || !a.onAirSelfTest.isEmpty() || !a.saveAs.isEmpty()
                        || !a.docShots.isEmpty();
    if (!automated && QGuiApplication::platformName() != QLatin1String("offscreen") && !qEnvironmentVariableIsSet("OBC_NO_UPDATE_CHECK"))
        obc::UpdateCheck::runAtStartup(&w);

#if defined(Q_OS_UNIX)
    // Close cleanly on SIGINT/SIGTERM so engine-side editors get WINDOW_CLOSE.
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_signalFd) == 0) {
        auto *sn = new QSocketNotifier(g_signalFd[1], QSocketNotifier::Read, &app);
        QObject::connect(sn, &QSocketNotifier::activated, &w, [&w] {
            char c;
            [[maybe_unused]] auto n = ::read(g_signalFd[1], &c, 1);
            w.setQuitConfirmed();
            w.close();
            QApplication::quit();
        });
        std::signal(SIGINT, onSignal);
        std::signal(SIGTERM, onSignal);
    }
#endif
    return app.exec();
}
