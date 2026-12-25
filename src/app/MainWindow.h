#pragma once

#include "EngineController.h"
#include "gh/AssetServerClient.h"

#include <QVariantMap>
#include <QPointer>

class QProgressBar;

#include <QHash>
#include <QSet>
#include <QMainWindow>

#include <functional>
#include <memory>

class QLabel;
class QMenu;
class QTimer;

namespace ads {
class CDockManager;
class CDockWidget;
class CDockAreaWidget;
} // namespace ads

namespace obc {
struct DraggedAsset;
namespace controlhandoff {
class Opener;
}
namespace imageexport {
class Exporter;
}
namespace assetexport {
class Exporter;
}
namespace fileimport {
struct Job;
}

namespace stage {
class PlaybackBar;
class StageController;
class StageDock;
} // namespace stage

class AnimSelfTest;
class HistoryDock;
class M6SelfTest;
class SceneOverviewDock;
class FontManagementDock;
class ScriptEditorDock;
class SubscenePage;
class AssetViewDock;
class EngineHost;
class EngineIconCache;
class CameraPanel;
class ContainerPanel;
class LightPanel;
class PropSelfTest;
class TreeSelfTest;
class PluginsDock;
class ScenePanel;
class SceneEditorDock;
class SceneTreeDock;
class TopBar;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    EngineController *engine() { return &m_engine; }
    // Loads a scene by UUID as soon as the scene editor is up (CLI helper).
    void loadSceneWhenReady(const QString &uuid);
    gh::AssetServerClient *assetServer() { return &m_gh; }

    // Scripted steps for automated tests (main.cpp options).
    struct Automation {
        QString folder;      // select this asset-server folder after login
        QStringList typeTabs; // e.g. {"S"}
        QString openScene;   // "/folder/name" or a UUID
        QString saveAs;      // "/folder/name"
        QString screenshot;  // PNG of our own window (QWidget::grab)
        int screenshotDelayMs = 2500;
        int quitAfterMs = 0; // quit this long after the last step (0 = stay)
        // Scene tree self-test on the opened (saved-as) scene: create, rename,
        // move, plugins, image drops, undo/redo, delete (see SelfTest.cpp).
        bool treeSelfTest = false;
        QString selfTestImage;  // "/folder/name" of an image on the asset server
        int selfTestHoldMs = 0; // pause before the clean-up so obcctl can inspect the scene
        bool floatTest = false; // float + re-dock the Scene Editor and check the view mapping
        // Property editor self-test (M4): edits each editor on the opened copy.
        bool propSelfTest = false;
        // Stage / animation self-test (M5), incl. the playback check of QUESTIONS.md M5-Q4.
        bool animSelfTest = false;
        // M6 self-test: history, scenes, cross-scene paste, revert, subscenes,
        // scripts, archive export/import of our own archive, file import.
        bool m6SelfTest = false;
        // Open the Post page (PR§6) before the screenshot.
        bool openPost = false;
        // The Snap button: `dialog`, or `name,w,h,RGB|RGBA` saved into the shown folder.
        QString snapshot;
        // S4 (SA21/SA22): `cycle` (on air, panel checks, back, workspace compared, on air again,
        // off, quit), `keep` (the same, then quit with "Quit and keep on air"), `hold` (on air
        // and stay: the test kills the editor).
        QString onAirSelfTest;
        // The pictures of the user manual (tools/manual/shots.sh): PNGs of the window, the
        // top bar, the menus and every dock into this folder (MainWindowDocShots.cpp).
        QString docShots;
        bool active() const
        {
            return !folder.isEmpty() || !openScene.isEmpty() || !saveAs.isEmpty() || !screenshot.isEmpty() || treeSelfTest
                   || propSelfTest || animSelfTest || m6SelfTest || !onAirSelfTest.isEmpty() || !docShots.isEmpty();
        }
    };
    void setAutomation(const Automation &a)
    {
        m_auto = a;
        // G2: no start-up scene when a scene is opened right away.
        m_engine.setStartupScenePending(!a.openScene.isEmpty());
    }
    // SIGINT / SIGTERM: quit without the "Save changes?" prompts.
    void setQuitConfirmed() { m_quitConfirmed = true; }

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    ads::CDockWidget *makeDock(const QString &id, const QString &title, QWidget *content);
    void buildDocks();
    void buildDefaultLayout();
    void buildWorkspaceMenu();
    static QString onAirLayoutKey(const QString &workspace);
    void setOnAirLayout(const QVariantMap &state);
    void workspaceChangedOnAir();
    void applyWorkspaceDocks(const QString &name);
    bool m_onAirWorkspaceChanged = false;
    void showAbout();
public:
    static QString aboutText();
private:
    void rebuildUserWorkspaces();
    void applyDefaultSizes();
    void wireEngine();
    void showInfo(const QString &text);
    void showError(const QString &text);
    void promptLoadScene();
    // S6: "Connect to Renderer…" (host:port of an OBC renderer on this or another machine).
    void promptConnectRenderer();
    void saveSettings();
    void switchWorkspace(const QString &name);
    void startAssetServer(const EngineInfo *info);
    void showLoginDialog(const QString &error = {});
    void reconnectAssetServer();
    // SL§8: the session's login (in memory) for spawned renderers; a running one that
    // lacks it gets it through its pipe at once.
    void shareHubLogin();
    void updateAssetServerStatus();
    void saveScene();
    void saveSceneAs();
    // The Scene Editor's Snap button (ui/scene-editor-snapshot.md).
    void takeSnapshot();
    // A scene that became current: asks the renderer which of its plugins it does not have
    // (`<scene>*MISSING_PLUGINS GET`, an OBC addition) and names them in a notice above the
    // Scene Editor, once per scene; other renderers answer with an error and nothing shows.
    void checkMissingPlugins(const QString &scene);
    QSet<QString> m_missingChecked; // scene handles already asked
    bool m_missingNotice = false;   // the Scene Editor's notice is the missing-plugins one
    void saveSnapshot(const QString &folder, const QString &name, QSize size, bool rgba, std::function<void(bool)> done = {});
    void saveEngineSnapshot(const QString &folder, const QString &name, QSize size, bool rgba, std::function<void(bool)> finish);
    void runSnapshotJob(const fileimport::Job &job, std::function<void(bool)> finish);
    void handleAssetDrop(const QByteArray &data);
    void handleTreeAssetDrop(int targetHandle, const QByteArray &data);
    // An OBC Control project (Asset View, drops): "Open … in OBC Control?" (ui/editor-m6.md §2.9).
    void openControlProject(const DraggedAsset &asset);
    // True when `data` holds an OBC Control project; it is then offered to OBC Control.
    bool handleControlProjectDrop(const QByteArray &data);
    void saveMaterialToFolder(const gh::GhUuid &folder, const QString &folderPath, const QString &scene, int handle,
                              bool definition, const QString &suggestion = {});
    // A geometry icon dropped on an Asset View folder (MS§11.5): name dialog, overwrite question, save.
    // Files dropped from the file manager onto the Asset View (ui/editor-m6.md §7.5).
    void importDroppedFiles(const gh::GhUuid &folder, const QString &folderPath, const QStringList &files);
    void saveGeometryToFolder(const gh::GhUuid &folder, const QString &folderPath, const QString &scene, int handle,
                              const QString &suggestion = {});
    bool handleEditorViewDrag(QEvent *e);
    void applyEditorFlags();
    void storeEditorFlag(const QString &property, bool on);
    void updateSelectionPanel();
    void updateIdlePolling();
    void runFloatTest(std::function<void()> done);
    // --- M6 (ui/editor-m6.md) ---
    void buildFileMenu(QMenu *menu);
    void buildEditMenu(QMenu *menu);
    // "Save changes?" for the current scene, then `go(keepCurrent)` (ui §2.3).
    void withSavePrompt(int reason, std::function<void(bool keepCurrent)> go);
    // Asks the hub for the locker / check-out user first (E§3.7, ui §2.5).
    void checkLockThen(const QString &uuid, std::function<void(bool readOnly, const QString &note)> go);
    void requestOpenScene(const QString &uuid, bool keepCurrent = false);
    void requestNewScene();
    void requestCloseScene(const QString &handle);
    void requestRevert();
    void requestOpenSceneDialog();
    void createSceneInFolder(const QString &folderPath);
    void confirmQuit(std::function<void()> proceed);
    void showClosingState(const QString &text); // empty = hide
    // ui §2.8: the load-busy state (progress in the status bar, the view
    // covered, the UI disabled and shortcuts ignored until the scene is shown).
    void setLoadBusy(bool busy, const QString &name);
    void placeLoadCover();
    void updateSceneTitles();
    void addRecentScene(const QString &uuid, const QString &path, const QString &name);
    void rebuildRecentMenu();
    void showImport();
    // Asset View Export… (specs/protocol/image-export.md §7): folder, format, then the engine writes.
    void exportImages(const QList<DraggedAsset> &items);
    void exportAssets(const QList<DraggedAsset> &items); // geometries → OBJ, scenes → FBX
    void showArchive(bool importMode, const QList<QPair<int, QString>> &items = {}, const QString &file = {});
    void showDockTab(const QString &id);
    bool eventFilter(QObject *o, QEvent *e) override;
    void runAutomation();
    void automationStep(int step);
    void finishAutomation(const QString &result);
    QPixmap grabWithSurfaces();
    // A grab of `w` with the renderer surfaces inside it drawn in.
    QPixmap grabWidgetWithSurfaces(QWidget *w);
    // --doc-shots: saves the manual's pictures into `dir`, then calls `done`.
    void saveDocShots(const QString &dir, std::function<void()> done);
    // --- S4: On Air over the wire (SL§7, OA§2) --- (MainWindowOnAir.cpp)
    void onAirRequested();             // the top-bar button, F11
    void goOnAir();
    void enterOnAirUi();
    void leaveOnAir(bool confirm);     // Esc / Ctrl+Q / the Workspace button
    void sendOffAir();
    void exitOnAirUi();
    void checkAttachOnAir();           // SL§7.5: a renderer already on air
    // --- Post (specs/output/post.md PR§6) --- (MainWindowOnAir.cpp)
    void postRequested();              // the top-bar button, F10
    void updateModeButtons();          // Post / On Air shown toward renderers that have them
    void enterPostUi();
    void exitPostUi();
    // SL§5.2: the quit dialog while on air; `proceed(keep)` continues the quit.
    void askQuitOnAir(std::function<void()> proceed);
    void runOnAirSelfTest(std::function<void()> done);

    EngineController m_engine;
    gh::AssetServerClient m_gh;
    bool m_ghStarted = false;
    bool m_loginDialogOpen = false;
    bool m_warnedRendererUser = false; // SL§8: "Scenes are saved as <renderer user>" once
    QString m_sessionPassword; // in memory only, for reconnects after a dropped connection
    QString m_sessionUser;
    QTimer *m_ghRetry = nullptr;
    Automation m_auto;
    QString m_savedUuid;
    bool m_autoStarted = false;
    std::unique_ptr<EngineHost> m_host;

    ads::CDockManager *m_dm = nullptr;
    QHash<QString, ads::CDockWidget *> m_docks;
    ads::CDockAreaWidget *m_editorArea = nullptr;
    ads::CDockAreaWidget *m_treeArea = nullptr;
    ads::CDockAreaWidget *m_bottomLeftArea = nullptr;
    ads::CDockAreaWidget *m_bottomMidArea = nullptr;
    ads::CDockAreaWidget *m_propsArea = nullptr;

    TopBar *m_topBar = nullptr;
    QMenu *m_workspaceMenu = nullptr;
    QMenu *m_userWorkspacesMenu = nullptr;
    SceneTreeDock *m_sceneTree = nullptr;
    SceneEditorDock *m_sceneEditor = nullptr;
    PluginsDock *m_plugins = nullptr;
    ContainerPanel *m_containerPanel = nullptr;
    CameraPanel *m_cameraPanel = nullptr;
    LightPanel *m_lightPanel = nullptr;
    PropSelfTest *m_propSelfTest = nullptr;
    AnimSelfTest *m_animSelfTest = nullptr;
    M6SelfTest *m_m6SelfTest = nullptr;
    HistoryDock *m_history = nullptr;
    ScriptEditorDock *m_scriptDock = nullptr;
    SceneOverviewDock *m_overview = nullptr;
    FontManagementDock *m_fonts = nullptr;
    class MediaAssetsPanel *m_media = nullptr; // live-inputs.md LI§5
    SubscenePage *m_subscenePage = nullptr;
    QMenu *m_recentMenu = nullptr;
    QAction *m_undoAction = nullptr;
    QAction *m_redoAction = nullptr;
    QAction *m_saveAction = nullptr;
    QAction *m_revertAction = nullptr;
    QString m_mainScene; // the scene a child scene was opened from (Scene Overview "Go back")
    bool m_quitConfirmed = false;
    stage::StageController *m_stageController = nullptr;
    stage::StageDock *m_stageDock = nullptr;
    stage::PlaybackBar *m_playbackBar = nullptr;
    QTimer *m_animEditorRefresh = nullptr;
    EngineIconCache *m_treeIcons = nullptr;
    TreeSelfTest *m_selfTest = nullptr;
    AssetViewDock *m_assetView = nullptr;
    controlhandoff::Opener *m_controlOpener = nullptr;
    imageexport::Exporter *m_imageExporter = nullptr;
    assetexport::Exporter *m_assetExporter = nullptr;
    QString m_lastSaveFolder;
    // V§5.6: the warning for overwriting the stored scene `uuid` (saved by Viz or a newer OBC),
    // read from the renderer (MAIN*OBC_SAVED_BY); empty when there is none or it cannot be read.
    void overwriteWarning(const QString &uuid, std::function<void(QString warning)> answer);
    // Save over the stored scene: asks first when overwriteWarning() has one (once per scene).
    void saveWithWriterCheck(std::function<void(bool ok)> done);
    QSet<QString> m_overwriteAccepted; // scenes whose warning was accepted in this session
    ScenePanel *m_scenePanel = nullptr;
    class PreviewDock *m_preview = nullptr;
    class RendererConsoleDock *m_rendererConsole = nullptr; // S6 (SC§8)
    class TransitionLogicDock *m_transitionLogic = nullptr; // TL§4

    class OnAirPage *m_onAirPage = nullptr;
    class PostPage *m_postPage = nullptr;
    bool m_postUi = false;             // the Post page replaces the workspace
    QByteArray m_prePostState;
    QMetaObject::Connection m_postWorkspaceClick;
    QMetaObject::Connection m_onAirWorkspaceClick;
    bool m_onAirUi = false;            // the On Air page replaces the workspace
    bool m_onAirSwitching = false;
    QByteArray m_preOnAirState;        // OA§2.2 step 6: the workspace, restored exactly
    QString m_preOnAirTitle;
    QSize m_preOnAirSize;
    QStringList m_keepOpen;            // SL§5.2: scenes left open (on a program layer)
    bool m_onAirQuitDecided = false;
    bool m_onAirSelfTestRan = false;
    QLabel *m_statusInfo = nullptr;
    QLabel *m_statusConn = nullptr;
    QLabel *m_statusHost = nullptr;
    QLabel *m_statusGh = nullptr;
    QTimer *m_infoClear = nullptr;

    QByteArray m_defaultState;
    QByteArray m_startupState;
    QString m_workspaceName = QStringLiteral("Default");
    bool m_closing = false;
    bool m_shutdownRunning = false;
    bool m_testQuitArmed = false; // OBC_TEST_QUIT_AFTER_MS
    QLabel *m_closingLabel = nullptr; // "Closing…" while the quit sequence runs
    QWidget *m_loadStatus = nullptr;  // ui §2.8: "Loading <name>…" + progress bar
    QLabel *m_loadText = nullptr;
    QProgressBar *m_loadBar = nullptr;
    QLabel *m_loadCover = nullptr;    // over the Scene Editor view (also a foreign window)
    QPointer<QWidget> m_loadCoverView; // the view the cover follows
    QList<QPair<QPointer<QWidget>, bool>> m_loadDisabled; // widgets disabled while loading, previous state
    bool m_loadBusy = false;
};

} // namespace obc
