#include "AboutDialog.h"
#include "help/HelpMenu.h"
#include "UpdateCheck.h"
#include "MainWindow.h"

#include "viewclient/SurfaceView.h"

#include <QPainter>

#include <optional>

#include "DragMime.h"
#include "AnimSelfTest.h"
#include "M6SelfTest.h"
#include "m6/HistoryDock.h"
#include "m6/M6Dialogs.h"
#include "m6/SceneOverviewDock.h"
#include "m6/FontManagementDock.h"
#include "m6/MediaAssetsPanel.h"
#include "m6/ScriptEditorDock.h"
#include "m6/SubscenePage.h"
#include "model/ScriptSession.h"
#include "PropSelfTest.h"
#include "SelfTest.h"
#include "Theme.h"
#include "TopBar.h"
#include "dialogs/AssetServerDialogs.h"
#include "ControlHandoff.h"
#include "dialogs/SnapshotDialog.h"
#include <QGuiApplication>
#include <QTemporaryDir>
#include "model/FileImport.h"
#include "model/AssetExport.h"
#include "model/ImageExport.h"
#include "model/SceneLifecycle.h"
#include "assets/AssetItemsModel.h"
#include "docks/AssetViewDock.h"
#include "props/PropWidgets.h"
#include "docks/PluginsDock.h"
#include "docks/PropertyPanels.h"
#include "docks/SceneEditorDock.h"
#include "docks/PluginOverlay.h"
#include "docks/PreviewDock.h"
#include "docks/RendererConsoleDock.h"
#include "docks/TransitionLogicDock.h"
#include "EngineBackend.h"
#include "OnAirPage.h"
#include "docks/SceneTreeDock.h"
#include "docks/TreeIcons.h"
#include "platform/EngineHost.h"
#include "props/KeyButton.h"
#include "stage/PlaybackBar.h"
#include "stage/StageController.h"
#include "stage/StageDock.h"

#include <DockAreaTitleBar.h>
#include <DockAreaWidget.h>
#include <DockManager.h>
#include <DockSplitter.h>
#include <DockWidget.h>

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QSpinBox>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QShortcut>
#include <QLoggingCategory>
#include <QMenu>
#include <QMessageBox>
#include <QRegularExpression>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace obc {

namespace {

constexpr int kStateVersion = 1;
const QString kTestSceneUuid = QStringLiteral("<302429AC-F7C9-D145-B1FE3218BECFA514>");

// Sets sizes on the splitter that is the `depth`-th splitter ancestor of w.
void setAncestorSplitterSizes(QWidget *w, int depth, const QList<int> &sizes)
{
    QWidget *cur = w;
    QSplitter *s = nullptr;
    while (cur && depth > 0) {
        cur = cur->parentWidget();
        if ((s = qobject_cast<QSplitter *>(cur)))
            --depth;
    }
    if (s && depth == 0 && s->count() == sizes.size())
        s->setSizes(sizes);
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("OBC Editor"));
    setWindowIcon(theme::icon(QStringLiteral("obc-editor"))); // the desktop entry's icon, the same file
    resize(1600, 900);

    // The engine's window is embedded only for a backend that hosts a foreign
    // window (Viz.exe); an OBC renderer's view is a surface (SV§2).
    if (m_engine.backend()->capabilities().hostsForeignWindow) {
        m_host = EngineHost::create(this);
        m_engine.setEngineHost(m_host.get());
    }

    m_topBar = new TopBar(this);
    setMenuWidget(m_topBar);
    help::setHelpId(this, help::id::Editor);
    help::setHelpId(m_topBar, help::id::EditorTopBar);

    // Status bar
    m_statusInfo = new QLabel(this);
    m_statusInfo->setObjectName(QStringLiteral("statusInfo"));
    m_statusInfo->hide();
    statusBar()->addWidget(m_statusInfo);
    m_statusConn = new QLabel(tr("Not connected"), this);
    m_statusHost = new QLabel(this);
    m_statusGh = new QLabel(tr("Asset server: offline"), this);
    statusBar()->addPermanentWidget(m_statusGh);
    statusBar()->addPermanentWidget(m_statusHost);
    statusBar()->addPermanentWidget(m_statusConn);
    statusBar()->setSizeGripEnabled(false);
    help::setHelpId(statusBar(), help::id::EditorStatusBar);
    // ui §2.8: scene load progress, left of the permanent indicators.
    m_loadStatus = new QWidget(this);
    auto *loadLayout = new QHBoxLayout(m_loadStatus);
    loadLayout->setContentsMargins(0, 0, 0, 0);
    m_loadText = new QLabel(m_loadStatus);
    m_loadBar = new QProgressBar(m_loadStatus);
    m_loadBar->setObjectName(QStringLiteral("loadProgress"));
    m_loadBar->setFixedWidth(160);
    m_loadBar->setTextVisible(false);
    loadLayout->addWidget(m_loadText);
    loadLayout->addWidget(m_loadBar);
    m_loadStatus->hide();
    statusBar()->insertPermanentWidget(0, m_loadStatus);
    m_infoClear = new QTimer(this);
    m_infoClear->setSingleShot(true);
    connect(m_infoClear, &QTimer::timeout, m_statusInfo, &QLabel::hide);

    // Docking
    ads::CDockManager::setConfigFlags(ads::CDockManager::DefaultOpaqueConfig);
    ads::CDockManager::setConfigFlag(ads::CDockManager::ActiveTabHasCloseButton, false);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaHasCloseButton, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaHasUndockButton, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaDynamicTabsMenuButtonVisibility, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::FloatingContainerHasWidgetTitle, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DisableStylesheet, true);
#if defined(Q_OS_LINUX)
    // Native title bars break re-docking on KWin.
    ads::CDockManager::setConfigFlag(ads::CDockManager::FloatingContainerForceQWidgetTitleBar, true);
#endif
    m_dm = new ads::CDockManager(this);
    m_dm->setStyleSheet(theme::dockManagerStyleSheet());

    buildDocks();
    buildDefaultLayout();
    buildWorkspaceMenu();
    wireEngine();

    m_statusHost->setText(m_engine.backend()->viewDescription());

    // Restore geometry/state after the first layout pass, then start.
    QTimer::singleShot(0, this, [this] {
        applyDefaultSizes();
        m_defaultState = m_dm->saveState(kStateVersion);
        QSettings s;
        m_dm->loadPerspectives(s);
        rebuildUserWorkspaces();
        const QByteArray saved = s.value(QStringLiteral("workspace/state")).toByteArray();
        if (!saved.isEmpty() && !qEnvironmentVariableIsSet("OBC_RESET_LAYOUT"))
            m_dm->restoreState(saved, kStateVersion);
        m_workspaceName = s.value(QStringLiteral("workspace/name"), QStringLiteral("Default")).toString();
        m_topBar->setWorkspaceName(m_workspaceName);
        m_startupState = m_dm->saveState(kStateVersion);

        m_engine.start();
        // The asset server address normally comes from the engine (DATABASE
        // STATUS); without an engine, fall back to the saved/default settings.
        QTimer::singleShot(5000, this, [this] { startAssetServer(nullptr); });
    });
}

MainWindow::~MainWindow() = default;

ads::CDockWidget *MainWindow::makeDock(const QString &id, const QString &title, QWidget *content)
{
    auto *d = new ads::CDockWidget(m_dm, title);
    d->setObjectName(id);
    d->setWidget(content, ads::CDockWidget::ForceNoScrollArea);
    d->setFeature(ads::CDockWidget::DockWidgetFocusable, false);
    help::setHelpId(d, help::editorDockAnchor(id)); // F1 opens the dock's section of the manual
    m_docks.insert(id, d);
    return d;
}

void MainWindow::buildDocks()
{
    m_treeIcons = new EngineIconCache(m_engine.icons(), this);
    EngineIconCache::setShared(m_treeIcons);
    m_sceneTree = new SceneTreeDock(m_engine.session(), m_engine.sceneTree(), m_treeIcons);
    makeDock(QStringLiteral("SceneTree"), tr("Scene Tree"), m_sceneTree);

    m_sceneEditor = new SceneEditorDock;
    m_sceneEditor->setView(m_engine.createView(m_sceneEditor).widget);
    makeDock(QStringLiteral("SceneEditor"), tr("Scene Editor"), m_sceneEditor);

    // M5: the stage, its playback and the editors' key buttons share one session.
    m_stageController = new stage::StageController(&m_engine, m_engine.stage(), m_engine.playback(), this);
    ui::KeyButton::setStage(m_engine.stage());
    ui::KeyButton::setVisibleByDefault(QSettings().value(QStringLiteral("stage/showKeyButtons"), true).toBool());
    ui::KeyButton::setSeekHandler([this](double t) { m_stageController->seekActive(t); });
    m_playbackBar = new stage::PlaybackBar(m_stageController);
    m_sceneEditor->setPlaybackBar(m_playbackBar);

    const ui::PanelContext ctx{&m_engine, m_treeIcons};
    // Image names for the property slots come from the asset server (the
    // engine answers a loaded image's NAME with its handle).
    props::PropertyModel::setAssetNameResolver(
        [this](const QString &uuid, QObject *context, std::function<void(const QString &)> done) {
            bool ok = false;
            const gh::GhUuid id = gh::GhUuid::parse(uuid, &ok);
            if (!ok || !m_gh.isLoggedIn()) {
                done(QString());
                return;
            }
            m_gh.objectInfo(id, context, [done](const gh::GhError &e, gh::GhObjectInfo info) {
                done(e ? QString() : info.name);
            });
        });
    ui::AssetSlot::setSceneTree(m_engine.sceneTree()); // container slots show the containers' names
    // A double-click on a filled container slot selects the container in the Scene Tree.
    ui::AssetSlot::setContainerHandler([this](int handle) {
        if (m_engine.session()->selectAndReveal(handle))
            showDockTab(QStringLiteral("SceneTree"));
        else
            statusBar()->showMessage(tr("The container is not in the Scene Tree"), 4000);
    });
    m_containerPanel = new ContainerPanel(ctx);
    makeDock(QStringLiteral("Container"), tr("Container"), m_containerPanel);
    m_cameraPanel = new CameraPanel(ctx);
    makeDock(QStringLiteral("Camera"), tr("Camera"), m_cameraPanel);
    m_lightPanel = new LightPanel(ctx);
    makeDock(QStringLiteral("Light"), tr("Light"), m_lightPanel);
    // The Media Asset manager and panel (live-inputs.md LI§5).
    m_media = new MediaAssetsPanel(m_engine.link(), m_engine.session(), m_engine.sceneTree());
    makeDock(QStringLiteral("Media"), tr("Media"), m_media);
    connect(m_media, &MediaAssetsPanel::statusMessage, this, [this](const QString &t) { statusBar()->showMessage(t, 5000); });
    m_scenePanel = new ScenePanel(ctx);
    makeDock(QStringLiteral("Scene"), tr("Scene"), m_scenePanel);

    m_plugins = new PluginsDock;
    m_plugins->setIconSource(m_engine.icons());
    connect(m_plugins, &PluginsDock::mediaAssetRequested, this, [this](const QString &id, bool hybrid) {
        m_media->addMediaAsset(id, hybrid);
        showDockTab(QStringLiteral("Media"));
    });
    connect(m_plugins, &PluginsDock::mediaAssetEditRequested, this, [this](int channel) {
        showDockTab(QStringLiteral("Media"));
        m_media->editChannel(channel);
    });
    connect(m_plugins, &PluginsDock::gfxSceneDropped, this, [this](int channel, const QString &uuid) {
        showDockTab(QStringLiteral("Media"));
        m_media->setGfxScene(channel, uuid);
    });
    makeDock(QStringLiteral("Plugins"), tr("Plugins"), m_plugins);

    m_assetView = new AssetViewDock(&m_gh);
    // Asset View items dropped on the Scene Tree trash: delete them (as the Delete key).
    connect(m_sceneTree, &SceneTreeDock::assetsTrashed, m_assetView,
            [this](const QByteArray &payload) { m_assetView->deleteAssets(decodeDraggedAssets(payload)); });
    // Material-definition tiles: the engine's thumbnails, fetched again on
    // a definition's ICON_CHANGED (SAVE_AS rewrites the asset's icons, PMT§3).
    AssetItemsModel *assetItems = m_assetView->itemsModel();
    EngineIconCache *icons = m_treeIcons;
    assetItems->setEngineThumbnails({[icons](const QString &key, int size) { return icons->get(key, size); },
                                     [icons](const QString &key) { icons->invalidate(key); }});
    connect(m_treeIcons, &EngineIconCache::updated, assetItems, &AssetItemsModel::engineIconsUpdated);
    connect(m_engine.session(), &SceneSession::iconChanged, m_assetView, [this](const QString &, const QString &location) {
        if (location.endsWith(QLatin1String("*MATERIAL_DEFINITION")))
            m_assetView->itemsModel()->refreshDefinitionIcons();
    });
    makeDock(QStringLiteral("AssetView"), tr("Asset View"), m_assetView);
    // A double-click on a filled property slot (font, image) locates the asset: by its uuid, or by
    // the path of a classic texture's image (`IMAGE*<folder>/<name>`).
    ui::AssetSlot::setRevealHandler([this](const QString &ref) {
        auto notFound = [this] { statusBar()->showMessage(tr("The asset is not on the asset server"), 4000); };
        auto reveal = [this, notFound](const gh::GhUuid &id) {
            m_assetView->revealAsset(id, [notFound](bool found) {
                if (!found)
                    notFound();
            });
        };
        bool ok = false;
        const gh::GhUuid id = gh::GhUuid::parse(ref, &ok);
        const QString path = ref.startsWith(QLatin1String("IMAGE*")) ? ref.mid(6) : QString();
        if ((!ok || id.isNull()) && path.isEmpty())
            return;
        showDockTab(QStringLiteral("AssetView"));
        if (ok && !id.isNull()) {
            reveal(id);
            return;
        }
        if (!m_gh.isLoggedIn()) {
            notFound();
            return;
        }
        const QString full = path.startsWith(u'/') ? path : u'/' + path;
        const QString folder = full.section(u'/', 0, -2), name = full.section(u'/', -1);
        m_gh.resolveFolderPath(folder.isEmpty() ? QStringLiteral("/") : folder, this, [this, name, reveal, notFound](const gh::GhError &e, gh::GhUuid dir) {
            if (e || dir.isNull()) {
                notFound();
                return;
            }
            m_gh.fileId(dir, name, gh::ObjectType::Image, this, [reveal, notFound](const gh::GhError &e2, gh::GhUuid file) {
                if (e2 || file.isNull())
                    notFound();
                else
                    reveal(file);
            });
        });
    });
    m_stageDock = new stage::StageDock(m_stageController, ctx);
    makeDock(QStringLiteral("Stage"), tr("Stage"), m_stageDock);
    ui::KeyButton::setShowInStageHandler([this](const anim::AnimField &f) {
        if (auto *d = m_docks.value(QStringLiteral("Stage")))
            d->setAsCurrentTab();
        anim::StageSession *st = m_engine.stage();
        QString ch = st->index()->channelIn(f, st->activeDirector());
        if (ch.isEmpty())
            ch = st->index()->channelsFor(f).value(0);
        if (!ch.isEmpty())
            m_stageDock->showChannel(ch);
    });
    // M6 docks (ui/editor-m6.md §1.2, §5.1, §6, §4.2).
    m_history = new HistoryDock(m_engine.session());
    makeDock(QStringLiteral("History"), tr("History"), m_history);
    m_scriptDock = new ScriptEditorDock(ctx);
    makeDock(QStringLiteral("ScriptEditor"), tr("Script Editor"), m_scriptDock);
    m_overview = new SceneOverviewDock(m_engine.link());
    makeDock(QStringLiteral("SceneOverview"), tr("Scene Overview"), m_overview);
    // Viz Engine fonts (AD§5.5): import font files, browse the font faces on the server.
    m_fonts = new FontManagementDock(m_engine.link());
    makeDock(QStringLiteral("FontManagement"), tr("Font Management"), m_fonts);
    connect(m_fonts, &FontManagementDock::fontsChanged, m_assetView, [this] { m_assetView->assetSaved(m_assetView->currentFolder()); });
    // The Subscene page is a Container panel page (ui/editor-m6.md §4.2); the
    // original has no Subscene dock.
    m_subscenePage = new SubscenePage(m_engine.link(), m_engine.session());
    m_containerPanel->setSubscenePage(m_subscenePage, [this](int h) {
        const SceneTreeRow *r = m_engine.sceneTree()->row(h);
        m_subscenePage->setHost(h, r ? r->name : QString());
    });
    // The original's Workspace, Control Channels and Control Objects docks are left out (OBC:
    // removed, user decision 2026-11-20; editor-m6.md §1.2).
    // NV§7 / SV§6.3: the OBC Renderer preview next to the original engine (an added
    // dock, hidden by default). Only when the engine is Viz.exe: the probe found an
    // engine without capabilities (SG§3.1, the empty set) — or OBC_PREVIEW_DOCK=1 (tests).
    const EngineSelection &sel = EngineBackend::selection();
    const bool nextToViz = (sel.mode == EngineSelection::Mode::Connect && sel.answered && sel.capabilities.isEmpty())
                        || qEnvironmentVariableIntValue("OBC_PREVIEW_DOCK") > 0;
    auto *viz = qobject_cast<EngineBackend *>(m_engine.backend());
    if (viz && nextToViz) {
        m_preview = new PreviewDock(&m_engine, viz);
        ads::CDockWidget *d = makeDock(QStringLiteral("Preview"), tr("OBC Renderer Preview"), m_preview);
        connect(d, &ads::CDockWidget::visibilityChanged, m_preview, &PreviewDock::setActive);
    }
    // TL§4: the Transition Logic dock, an added dock, hidden by default; reads only while shown.
    m_transitionLogic = new TransitionLogicDock(m_engine.link());
    {
        ads::CDockWidget *d = makeDock(QStringLiteral("TransitionLogic"), tr("Transition Logic"), m_transitionLogic);
        d->setIcon(theme::icon(QStringLiteral("transition-logic")));
        connect(d, &ads::CDockWidget::visibilityChanged, m_transitionLogic, &TransitionLogicDock::setActive);
        // The scenes of the background scene's folder, from the asset server.
        m_transitionLogic->session()->setSceneLister([this](const QString &folder, QObject *ctx, auto done) {
            if (!m_gh.isLoggedIn())
                return done({}, tr("not logged in to the asset server"));
            m_gh.resolveFolderPath(u'/' + folder, ctx, [this, ctx, done](const gh::GhError &e, gh::GhUuid id) {
                if (e || id.isNull())
                    return done({}, e ? e.message() : tr("no such folder"));
                m_gh.listFiles(id, ctx, [done](const gh::GhError &e2, QList<gh::FileRecord> files) {
                    QList<tl::Session::SceneRef> out;
                    for (const gh::FileRecord &f : files)
                        if (f.type == gh::ObjectType::Scene)
                            out << tl::Session::SceneRef{f.name, f.id.toEngineString(true)};
                    done(out, e2 ? e2.message() : QString());
                }, gh::ObjectType::Scene);
            });
        });
        connect(m_transitionLogic, &TransitionLogicDock::sceneEdited, this, [this] {
            m_engine.session()->refresh();
            m_engine.session()->refreshUndoStack();
            m_engine.stage()->scheduleRefresh();
        });
        connect(m_transitionLogic, &TransitionLogicDock::played, m_engine.stage(), &anim::StageSession::scheduleRefresh);
        // Edits on the Stage and in the scene tree (directors, stops, keys, containers; undo /
        // redo) change the layers and states; scrubbing or playing a layer director its state.
        m_transitionLogic->follow(m_engine.session(), m_engine.stage());
        // A save may give the background scene its folder: its scenes are listed again.
        connect(&m_engine, &EngineController::sceneSaved, m_transitionLogic, &TransitionLogicDock::refresh);
    }
    // SC§8 (S6): the Renderer Console mirror, an added dock, hidden by default; it
    // subscribes to the renderer's console only while shown.
    if (viz) {
        m_rendererConsole = new RendererConsoleDock(viz);
        ads::CDockWidget *d = makeDock(QStringLiteral("RendererConsole"), tr("Renderer Console"), m_rendererConsole);
        connect(d, &ads::CDockWidget::visibilityChanged, m_rendererConsole, &RendererConsoleDock::setActive);
    }
}

void MainWindow::buildDefaultLayout()
{
    using namespace ads;
    m_editorArea = m_dm->addDockWidget(CenterDockWidgetArea, m_docks[QStringLiteral("SceneEditor")]);

    m_bottomLeftArea = m_dm->addDockWidget(BottomDockWidgetArea, m_docks[QStringLiteral("Plugins")]);

    m_bottomMidArea = m_dm->addDockWidget(RightDockWidgetArea, m_docks[QStringLiteral("AssetView")], m_bottomLeftArea);
    m_dm->addDockWidgetTabToArea(m_docks[QStringLiteral("Stage")], m_bottomMidArea);

    m_treeArea = m_dm->addDockWidget(LeftDockWidgetArea, m_docks[QStringLiteral("SceneTree")], m_editorArea);

    m_propsArea = m_dm->addDockWidget(RightDockWidgetArea, m_docks[QStringLiteral("Container")]);
    for (const char *id : {"Camera", "Light", "Media", "Scene"})
        m_dm->addDockWidgetTabToArea(m_docks[QString::fromLatin1(id)], m_propsArea);

    // M6 docks: History with Plugins, Scene Overview with the Scene Tree, the
    // Script Editor with the Asset View; all
    // hidden in the Default workspace (ui §1.2, §5.1, §6).
    m_dm->addDockWidgetTabToArea(m_docks[QStringLiteral("History")], m_bottomLeftArea);
    m_dm->addDockWidgetTabToArea(m_docks[QStringLiteral("SceneOverview")], m_treeArea);
    m_dm->addDockWidgetTabToArea(m_docks[QStringLiteral("ScriptEditor")], m_bottomMidArea);
    m_dm->addDockWidgetTabToArea(m_docks[QStringLiteral("FontManagement")], m_bottomMidArea);
    m_dm->addDockWidgetTabToArea(m_docks[QStringLiteral("TransitionLogic")], m_bottomMidArea);
    for (const char *id : {"History", "SceneOverview", "ScriptEditor", "FontManagement", "TransitionLogic"})
        m_docks[QString::fromLatin1(id)]->toggleView(false);
    if (ads::CDockWidget *console = m_docks.value(QStringLiteral("RendererConsole"))) {
        m_dm->addDockWidgetTabToArea(console, m_bottomMidArea);
        // Hidden by default (SC§8); OBC_SHOW_RENDERER_CONSOLE=1 shows it (scripted checks).
        console->toggleView(qEnvironmentVariableIntValue("OBC_SHOW_RENDERER_CONSOLE") != 0);
    }
    if (ads::CDockWidget *preview = m_docks.value(QStringLiteral("Preview"))) {
        m_dm->addDockWidgetTabToArea(preview, m_propsArea);
        // Hidden by default (NV§7); OBC_SHOW_PREVIEW=1 shows it (scripted checks).
        preview->toggleView(qEnvironmentVariableIntValue("OBC_SHOW_PREVIEW") != 0);
    }
    m_treeArea->setCurrentDockWidget(m_docks[QStringLiteral("SceneTree")]);
    m_bottomLeftArea->setCurrentDockWidget(m_docks[QStringLiteral("Plugins")]);
    m_bottomMidArea->setCurrentDockWidget(m_docks[QStringLiteral("AssetView")]);
    m_propsArea->setCurrentDockWidget(m_docks[QStringLiteral("Container")]);
}

void MainWindow::applyDefaultSizes()
{
    // Proportions of the reference screenshot (2560 px wide).
    const int w = qMax(width(), 1200);
    const int h = qMax(centralWidget() ? centralWidget()->height() : height(), 600);
    const int props = w * 21 / 100;
    const int tree = w * 20 / 100;
    const int pluginsW = w * 25 / 100;
    const int bottom = h * 34 / 100;
    // root horizontal: [left/centre column | properties]
    setAncestorSplitterSizes(m_propsArea, 1, {w - props, props});
    // top row: [tree | editor]
    setAncestorSplitterSizes(m_treeArea, 1, {tree, w - props - tree});
    // bottom row: [plugins | asset view]
    setAncestorSplitterSizes(m_bottomLeftArea, 1, {pluginsW, w - props - pluginsW});
    // vertical: [top row | bottom row]
    setAncestorSplitterSizes(m_bottomLeftArea, 2, {h - bottom, bottom});
}

QString MainWindow::aboutText()
{
    return obc::aboutText(QStringLiteral("OBC Editor"));
}

void MainWindow::showAbout()
{
    showAboutDialog(this, QStringLiteral("OBC Editor"));
}

void MainWindow::buildWorkspaceMenu()
{
    m_workspaceMenu = new QMenu(this);
    // The application menu is under the cog; the workspace button only shows
    // the workspace and returns from On Air.
    m_topBar->settingsButton()->setMenu(m_workspaceMenu);
    QMenu *menu = m_workspaceMenu;
    buildFileMenu(menu->addMenu(tr("File")));
    buildEditMenu(menu->addMenu(tr("Edit")));
    menu->addSeparator();

    auto *def = menu->addAction(tr("Default"), this, [this] { switchWorkspace(QStringLiteral("Default")); });
    def->setShortcut(QKeySequence(Qt::ALT | Qt::Key_F7));
    def->setShortcutContext(Qt::ApplicationShortcut);
    addAction(def);
    // The original's Views, Stage and 3.x workspaces are left out (OBC: removed, user decision 2026-11-20).
    // Scripting (Alt+F10, ui §5.1): the Default layout with the Script Editor
    // and the History dock raised (simplified: no own dock arrangement).
    auto *scripting = menu->addAction(tr("Scripting"), this, [this] {
        switchWorkspace(QStringLiteral("Default"));
        showDockTab(QStringLiteral("ScriptEditor"));
        showDockTab(QStringLiteral("History"));
    });
    scripting->setShortcut(QKeySequence(Qt::ALT | Qt::Key_F10));
    scripting->setShortcutContext(Qt::ApplicationShortcut);
    addAction(scripting);
    menu->addSeparator();
    m_userWorkspacesMenu = menu->addMenu(tr("User Workspaces"));
    menu->addAction(tr("Restore Workspace"), this, [this] { m_dm->restoreState(m_startupState, kStateVersion); });
    menu->addAction(tr("Revert Workspace"), this, [this] {
        m_dm->restoreState(m_defaultState, kStateVersion);
        m_workspaceName = QStringLiteral("Default");
        m_topBar->setWorkspaceName(m_workspaceName);
        setOnAirLayout({});
        workspaceChangedOnAir();
    });
    menu->addAction(tr("Save Workspace As…"), this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Save Workspace"), tr("Workspace name:"),
                                                   QLineEdit::Normal, m_workspaceName, &ok)
                                 .trimmed();
        if (!ok || name.isEmpty())
            return;
        if (name == QLatin1String("Default")) {
            showError(tr("The Default workspace cannot be overwritten."));
            return;
        }
        m_dm->addPerspective(name);
        QSettings s;
        m_dm->savePerspectives(s);
        // The On Air page's layout goes with the workspace (OA§2.6).
        s.setValue(onAirLayoutKey(name), m_onAirPage ? m_onAirPage->layoutState() : OnAirPage::storedLayout());
        m_workspaceName = name;
        m_topBar->setWorkspaceName(name);
        rebuildUserWorkspaces();
    });
    menu->addAction(tr("Manage Workspaces…"), this, [this] {
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Manage Workspaces"));
        auto *l = new QVBoxLayout(&dlg);
        auto *list = new QListWidget(&dlg);
        list->addItems(m_dm->perspectiveNames());
        l->addWidget(list);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
        auto *del = box->addButton(tr("Delete"), QDialogButtonBox::ActionRole);
        connect(del, &QPushButton::clicked, &dlg, [&] {
            if (auto *it = list->currentItem()) {
                m_dm->removePerspective(it->text());
                delete it;
            }
        });
        connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        l->addWidget(box);
        dlg.resize(320, 280);
        dlg.exec();
        QSettings s;
        s.remove(QStringLiteral("Perspectives"));
        m_dm->savePerspectives(s);
        const QStringList left = m_dm->perspectiveNames();
        s.beginGroup(QStringLiteral("onAirLayouts"));
        for (const QString &k : s.childKeys())
            if (!left.contains(QString::fromUtf8(QByteArray::fromPercentEncoding(k.toLatin1()))))
                s.remove(k);
        s.endGroup();
        rebuildUserWorkspaces();
    });
    menu->addSeparator();
    QMenu *docks = menu->addMenu(tr("Docks"));
    for (const char *id : {"SceneTree", "SceneEditor", "Container", "Camera", "Light", "Media", "Scene", "Plugins",
                           "AssetView", "Stage", "History", "ScriptEditor",
                           "SceneOverview", "FontManagement", "TransitionLogic", "Preview", "RendererConsole"})
        if (ads::CDockWidget *d = m_docks.value(QString::fromLatin1(id)))
            docks->addAction(d->toggleViewAction());
    menu->addSeparator();
    menu->addAction(tr("Connect to Renderer…"), this, &MainWindow::promptConnectRenderer);
    auto *load = menu->addAction(tr("Load Scene by UUID…"), this, &MainWindow::promptLoadScene);
    // Ctrl+L is the Scene Tree's lock shortcut (ui §4.1).
    load->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_L));
    addAction(load);
    auto *log = menu->addAction(tr("Log Renderer Commands"));
    log->setCheckable(true);
    log->setChecked(m_engine.link()->loggingEnabled());
    connect(log, &QAction::toggled, this, [this](bool on) { m_engine.link()->setLoggingEnabled(on); });
    menu->addSeparator();
    // The user manual (docs/manual): F1 anywhere opens the page of the focused panel.
    help::addHelpActions(menu, help::id::Editor);
    menu->addAction(tr("About OBC Editor…"), this, &MainWindow::showAbout)->setObjectName(QStringLiteral("aboutAction"));
    auto *quit = menu->addAction(tr("Quit"), this, &QWidget::close);
    quit->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Q));
    addAction(quit);
}

void MainWindow::rebuildUserWorkspaces()
{
    m_userWorkspacesMenu->clear();
    const QStringList names = m_dm->perspectiveNames();
    for (const QString &n : names)
        m_userWorkspacesMenu->addAction(n, this, [this, n] { switchWorkspace(n); });
    m_userWorkspacesMenu->setEnabled(!names.isEmpty());
}

QString MainWindow::onAirLayoutKey(const QString &workspace)
{
    return QStringLiteral("onAirLayouts/") + QString::fromLatin1(workspace.toUtf8().toPercentEncoding());
}

void MainWindow::setOnAirLayout(const QVariantMap &state)
{
    OnAirPage::storeLayout(state);
    if (m_onAirPage)
        m_onAirPage->applyLayoutState(state);
}

void MainWindow::applyWorkspaceDocks(const QString &name)
{
    if (name == QLatin1String("Default"))
        m_dm->restoreState(m_defaultState, kStateVersion);
    else
        m_dm->openPerspective(name);
}

void MainWindow::switchWorkspace(const QString &name)
{
    applyWorkspaceDocks(name);
    m_workspaceName = name;
    m_topBar->setWorkspaceName(name);
    workspaceChangedOnAir();
    // The On Air page's layout of the workspace (OA§2.6): the default one with Default; a user
    // workspace saved before layouts were kept leaves the page as it is.
    if (name == QLatin1String("Default"))
        setOnAirLayout({});
    else if (const QVariant v = QSettings().value(onAirLayoutKey(name)); v.isValid())
        setOnAirLayout(v.toMap());
    applyEditorFlags();
    m_engine.backend()->ensureViewVisible();
}

void MainWindow::storeEditorFlag(const QString &property, bool on)
{
    QSettings s;
    s.setValue(QStringLiteral("editorFlags/%1/%2").arg(m_workspaceName, property), on);
}

void MainWindow::applyEditorFlags()
{
    if (!m_engine.hasEditor())
        return;
    // Post-processing defaults to on: V4 scenes that rely on post effects look
    // wrong without it (engine-command-link.md); the user's choice is kept per
    // workspace. So does the selection overlay, which the original's GUI turns on (NV§2). The
    // other toggles follow the engine unless the user set them.
    QSettings s;
    for (const QString &prop : m_sceneEditor->toggleProperties()) {
        const QString key = QStringLiteral("editorFlags/%1/%2").arg(m_workspaceName, prop);
        if (s.contains(key) || prop == QLatin1String("SHOW_POSTPROCESSING") || prop == QLatin1String("SHOW_BB")) {
            const bool on = s.value(key, true).toBool();
            m_engine.setEditorFlag(prop, on);
            m_sceneEditor->setToggleState(prop, on);
        } else {
            m_engine.queryEditorFlag(prop, m_sceneEditor, [this, prop](bool on) { m_sceneEditor->setToggleState(prop, on); });
        }
    }
}

void MainWindow::updateSelectionPanel()
{
    const QList<int> sel = m_engine.session()->selection();
    m_containerPanel->setSelectionCount(int(sel.size()));
    bool allActive = true, allLocked = true;
    for (int h : sel) {
        if (const SceneTreeRow *r = m_engine.sceneTree()->row(h)) {
            allActive = allActive && r->active;
            allLocked = allLocked && r->locked;
        }
    }
    m_containerPanel->setSelectionToggles(!sel.isEmpty(), allActive, allLocked);
}

void MainWindow::wireEngine()
{
    EngineController *e = &m_engine;
    connect(e, &EngineController::statusMessage, this, [this](const QString &t, int ms) {
        statusBar()->showMessage(t, ms);
    });
    connect(e, &EngineController::errorMessage, this, &MainWindow::showError);
    connect(e->loadBusy(), &SceneLoadBusy::busyChanged, this, &MainWindow::setLoadBusy);
    connect(e->loadBusy(), &SceneLoadBusy::progressChanged, this, [this](int value, int maximum) {
        m_loadBar->setRange(0, maximum); // 0, 0 = indeterminate
        m_loadBar->setValue(value);
    });
    connect(e->loadBusy(), &SceneLoadBusy::failed, this, [this](const QString &error) {
        if (!error.isEmpty())
            showError(error);
    });
    connect(e, &EngineController::engineInformation, this, &MainWindow::showInfo);
    connect(e, &EngineController::engineInformationEnd, this, [this] { m_infoClear->start(4000); });
    connect(e, &EngineController::connectionChanged, this, [this](bool on, const QString &details) {
        m_statusConn->setText(details);
        m_topBar->setConnectionState(on, details);
        updateModeButtons();
        if (!on && m_onAirUi)
            exitOnAirUi(); // the renderer went away: the workspace with its "not connected" state
    });
    connect(e, &EngineController::editorReady, this, [this](const QString &) { checkAttachOnAir(); });
    connect(e, &EngineController::sceneChanged, this,
            [this](const QString &h, const QString &name, const QString &re) {
                m_scenePanel->setScene(h, name, re, m_engine.editorLocation());
                m_cameraPanel->setScene(h);
                m_lightPanel->setScene(h, re);
                m_plugins->setRenderEngine(re);
                m_playbackBar->setRenderEngine(re);
                updateIdlePolling();
                m_sceneTree->overlay()->setRenderEngine(re);
                setWindowTitle((name.isEmpty() ? QStringLiteral("OBC Editor")
                                               : QStringLiteral("%1 — OBC Editor").arg(name))
                               + (m_onAirUi ? QStringLiteral(" — ON AIR") : QString()));
            });
    // Render engine switch (ui/property-editors.md §10.1): the Scene tab or an
    // undo changed it; everything that filters or labels by it follows.
    connect(m_scenePanel, &ScenePanel::renderEngineChanged, e, &EngineController::setRenderEngine);
    connect(e, &EngineController::renderEngineChanged, this, [this](const QString &re) {
        m_scenePanel->setRenderEngine(re);
        m_lightPanel->setScene(m_engine.sceneHandle(), re);
        m_plugins->setRenderEngine(re);
        m_playbackBar->setRenderEngine(re);
        m_sceneTree->overlay()->setRenderEngine(re);
        updateIdlePolling();
    });
    connect(e, &EngineController::pluginsChanged, this, [this] {
        m_plugins->setCatalog(m_engine.plugins());
        m_sceneTree->overlay()->setCatalog(m_engine.plugins());
    });
    connect(e, &EngineController::editorReady, this, [this](const QString &) {
        m_sceneEditor->setBanner(QString());
        applyEditorFlags();
    });
    connect(m_sceneEditor, &SceneEditorDock::cameraPicked, m_cameraPanel, &CameraPanel::selectCamera);
    connect(m_sceneEditor, &SceneEditorDock::snapshotRequested, this, &MainWindow::takeSnapshot);
    connect(m_cameraPanel, &CameraPanel::currentCameraChanged, m_sceneEditor, &SceneEditorDock::setCurrentCamera);
    connect(m_sceneEditor, &SceneEditorDock::editorFlagToggled, this, [this](const QString &prop, bool on) {
        m_engine.setEditorFlag(prop, on);
        storeEditorFlag(prop, on);
    });
    connect(e, &EngineController::engineBlocked, this, [this](const QString &message) {
        m_sceneEditor->setBanner(message);
        showError(message.section(u'\n', 0, 0));
    });
    connect(e, &EngineController::treeColorsChanged, this, [this] { m_sceneTree->setTreeColors(m_engine.treeColors()); });
    // --- S2 lifecycle (SL§3.2 step 4, SL§5.4, SL§6.2–§6.3) ---
    connect(e, &EngineController::rendererStateChanged, this, [this](int state, const QString &text) {
        using S = EngineBackend::RendererState;
        const S st = S(state);
        m_statusConn->setText(text);
        if (st == S::Running) {
            if (!m_missingNotice) // the missing-plugins notice stays until dismissed
                m_sceneEditor->setNotice(QString());
            if (!text.isEmpty() && text != tr("Connected"))
                m_topBar->setConnectionState(true, text);
            return;
        }
        m_topBar->setConnectionState(false, text);
        m_missingNotice = false; // a connection notice replaces the missing-plugins one
        m_missingChecked.clear(); // a new renderer may have other plugins
        QList<SceneEditorDock::NoticeAction> actions;
        auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
        const bool owned = (eb && eb->ownsRenderer()) || EngineBackend::selection().mode != EngineSelection::Mode::Connect;
        auto showLog = [this](const QString &title) {
            QMessageBox *box = new QMessageBox(QMessageBox::Warning, title,
                                               m_engine.rendererDiagnostics().isEmpty() ? tr("No diagnostics available.") : m_engine.rendererDiagnostics(),
                                               QMessageBox::Ok, this);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->open(); // never a modal wait (SA10)
        };
        if (st == S::NoRenderer || st == S::StartFailed) {
            actions << SceneEditorDock::NoticeAction{tr("Retry"), [this] { m_engine.retryConnect(); }}
                    << SceneEditorDock::NoticeAction{tr("Start renderer"), [this] { m_engine.startRenderer(); }};
            if (st == S::StartFailed)
                actions << SceneEditorDock::NoticeAction{tr("Show log"), [showLog] { showLog(tr("Renderer log")); }};
            m_sceneEditor->setNotice(text.isEmpty() ? tr("No renderer.") : text, actions);
            if (st == S::StartFailed)
                showLog(text); // SL§3.2 step 3: the error with the renderer's last console lines
        } else if (st == S::PortInUse) {
            // SL§3.3: [Connect to it] [Start OBC Renderer on other ports] (a second spawn uses free ports).
            actions << SceneEditorDock::NoticeAction{tr("Connect to it"), [this] { m_engine.retryConnect(); }}
                    << SceneEditorDock::NoticeAction{tr("Start OBC Renderer on other ports"), [this] { m_engine.startRenderer(); }};
            m_sceneEditor->setNotice(text, actions);
        } else if (st == S::Stopped) {
            if (owned) {
                actions << SceneEditorDock::NoticeAction{tr("Restart renderer"), [this] { m_engine.startRenderer(); }}
                        << SceneEditorDock::NoticeAction{tr("Show crash log"), [this] {
                               QMessageBox *box = new QMessageBox(QMessageBox::Information, tr("Renderer crash log"),
                                                                  m_engine.rendererDiagnostics().isEmpty() ? tr("No diagnostics available.") : m_engine.rendererDiagnostics(),
                                                                  QMessageBox::Ok, this);
                               box->setAttribute(Qt::WA_DeleteOnClose);
                               box->open();
                           }};
            } else {
                actions << SceneEditorDock::NoticeAction{tr("Reconnect"), [this] { m_engine.retryConnect(); }};
            }
            m_sceneEditor->setNotice(tr("The renderer stopped. %1").arg(text), actions);
        } else {
            m_sceneEditor->setNotice(text); // Starting / Connecting / Reconnecting: progress text, no actions
        }
    });
    connect(e, &EngineController::recoverOffered, this, [this](const QList<RecoverableScene> &scenes) {
        // SL§5.4: Recover open scenes (default) / Discard; never a modal wait on the link.
        QStringList names;
        for (const RecoverableScene &r : scenes)
            names << (r.name.isEmpty() ? r.handle : r.name) + (r.dirty ? QStringLiteral(" *") : QString());
        auto *box = new QMessageBox(QMessageBox::Question, tr("Recover open scenes"),
                                    tr("The renderer still has %n scene(s) of a previous editor session in memory:\n%1\n\nRecover them (tree, properties and undo history as they were)?",
                                       nullptr, int(scenes.size())).arg(names.join(QStringLiteral(", "))),
                                    QMessageBox::NoButton, this);
        QPushButton *recover = box->addButton(tr("Recover open scenes"), QMessageBox::AcceptRole);
        QPushButton *discard = box->addButton(tr("Discard"), QMessageBox::DestructiveRole);
        box->setDefaultButton(recover);
        box->setAttribute(Qt::WA_DeleteOnClose);
        connect(box, &QMessageBox::finished, this, [this, box, discard, scenes](int) {
            if (box->clickedButton() == discard)
                m_engine.discardRecovered(scenes);
            else
                m_engine.recoverScenes(scenes);
        });
        box->open();
    });
    connect(e, &EngineController::reopenOffered, this, [this](const QStringList &uuids) {
        // SL§6.3: the saved versions; dirty edits after the last save are lost.
        auto *box = new QMessageBox(QMessageBox::Question, tr("Renderer restarted"),
                                    tr("Reopen the %n scene(s) that were open (saved versions)?\nEdits after the last save are lost.", nullptr, int(uuids.size())),
                                    QMessageBox::Yes | QMessageBox::No, this);
        box->setDefaultButton(QMessageBox::Yes);
        box->setAttribute(Qt::WA_DeleteOnClose);
        connect(box, &QMessageBox::finished, this, [this, uuids](int result) {
            if (result == QMessageBox::Yes)
                m_engine.reopenScenes(uuids);
        });
        box->open();
    });
    // SL§8: a renderer with its own hub login keeps it; warn once when its user
    // differs from the Asset View's (the engine indicator's tooltip names it).
    connect(m_engine.link(), &CommandBackend::handshakeFinished, this, [this](const EngineInfo &info) {
        if (m_warnedRendererUser || info.dbUser.isEmpty() || !m_gh.isLoggedIn() || m_gh.userName().isEmpty()
            || info.dbUser.compare(m_gh.userName(), Qt::CaseInsensitive) == 0)
            return;
        m_warnedRendererUser = true;
        statusBar()->showMessage(tr("Scenes are saved as %1 (the renderer's hub user; the Asset View is logged in as %2)").arg(info.dbUser, m_gh.userName()), 15000);
    });
    // SC§4: Show Commands (the top bar's console button, Alt+C) = `MAIN SHOW_COMMANDS 1|0`.
    auto *showCommands = new QAction(tr("Show Commands"), this);
    showCommands->setShortcut(QKeySequence(Qt::ALT | Qt::Key_C));
    showCommands->setShortcutContext(Qt::ApplicationShortcut);
    addAction(showCommands);
    auto toggleCommands = [this] {
        m_engine.toggleShowCommands();
        m_topBar->setShowCommandsOn(m_engine.showCommandsOn());
    };
    connect(showCommands, &QAction::triggered, this, toggleCommands);
    connect(m_topBar, &TopBar::showCommandsClicked, this, toggleCommands);
    connect(m_topBar, &TopBar::engineClicked, this, [this] {
        if (m_engine.link()->isConnected())
            return;
        QMenu menu(this);
        menu.addAction(tr("Retry"), this, [this] { m_engine.retryConnect(); });
        menu.addAction(tr("Start renderer"), this, [this] { m_engine.startRenderer(); });
        menu.addAction(tr("Connect to Renderer…"), this, &MainWindow::promptConnectRenderer);
        menu.exec(m_topBar->engineButton()->mapToGlobal(m_topBar->engineButton()->rect().bottomLeft()));
    });
    connect(m_sceneTree, &SceneTreeDock::saveRequested, this, &MainWindow::saveScene);
    connect(m_sceneTree, &SceneTreeDock::assetDropped, this, &MainWindow::handleTreeAssetDrop);
    connect(m_sceneTree->view(), &SceneTreeView::statusMessage, this, [this](const QString &t) { statusBar()->showMessage(t, 5000); });
    SceneSession *session = m_engine.session();
    connect(session, &SceneSession::selectionChanged, this, [this] { updateSelectionPanel(); });
    connect(session, &SceneSession::treeRefreshed, this, [this] { updateSelectionPanel(); });
    connect(m_containerPanel, &ContainerPanel::visibilityToggled, session,
            [session](bool on) { session->setActive(session->selection(), on); });
    connect(m_containerPanel, &ContainerPanel::lockToggled, session,
            [session](bool on) { session->setLocked(session->selection(), on); });
    // Property editors (M4): selection, tree changes, our own undo / redo.
    connect(session, &SceneSession::selectionChanged, m_containerPanel,
            [this, session] { m_containerPanel->setSelection(session->selection()); });
    connect(session, &SceneSession::treeRefreshed, m_containerPanel, [this] { m_containerPanel->treeRefreshed(); });
    connect(session, &SceneSession::undoRedoApplied, this, [this](const QString &payload) {
        m_containerPanel->notifyUndoRedo(payload);
        m_cameraPanel->notifyUndoRedo(payload);
        m_lightPanel->notifyUndoRedo(payload);
        m_scenePanel->notifyUndoRedo(payload);
    });
    connect(m_sceneTree, &SceneTreeDock::propertyClicked, this, [this](int handle, const TreeItem &item) {
        const SceneTreeRow *row = m_engine.sceneTree()->row(handle);
        if (item.kind == TreeItem::Kind::BuiltIn && item.name == QLatin1String("SCRIPT")) {
            // The script icon opens the source in the dock (ui §5.1) and the
            // name and parameters in the left column (§5.5).
            m_scriptDock->showContainerScript(handle, row ? row->name : QString());
            m_containerPanel->showProperty(handle, item);
            if (auto *d = m_docks.value(QStringLiteral("Container")))
                d->setAsCurrentTab();
            return;
        }
        if (item.kind == TreeItem::Kind::Animation) {
            // The Anim icon shows the container's actor rows in the Stage (stage-editor.md §9).
            if (auto *d = m_docks.value(QStringLiteral("Stage")))
                d->setAsCurrentTab();
            m_stageDock->showContainer(handle);
            return;
        }
        // A property icon in a tree row opens its editor in the Container tab (ui §1.1).
        m_containerPanel->showProperty(handle, item);
        if (auto *d = m_docks.value(QStringLiteral("Container")))
            d->setAsCurrentTab();
    });
    connect(m_containerPanel, &ContainerPanel::statusMessage, this, [this](const QString &t) { statusBar()->showMessage(t, 5000); });
    // M5: stage messages, the container selection drives the active director (stage §2.4),
    // time changes re-read the visible property editor at ≤ 10 Hz (P§12.2 item 6).
    connect(m_stageDock, &stage::StageDock::statusMessage, this, [this](const QString &t) { statusBar()->showMessage(t, 5000); });
    connect(m_stageController, &stage::StageController::message, this, [this](const QString &t) { statusBar()->showMessage(t, 6000); });
    connect(m_engine.stage(), &anim::StageSession::statusMessage, this, [this](const QString &t) { statusBar()->showMessage(t, 5000); });
    connect(session, &SceneSession::selectionChanged, m_stageController,
            [this, session] { m_stageController->containerSelectionChanged(session->selection()); });
    m_animEditorRefresh = new QTimer(this);
    m_animEditorRefresh->setSingleShot(true);
    m_animEditorRefresh->setInterval(100);
    connect(m_animEditorRefresh, &QTimer::timeout, this, [this] {
        if (ui::EditorPage *p = m_containerPanel->currentPage())
            p->refresh(true); // skipped while the user edits (poll semantics)
    });
    connect(m_stageController, &stage::StageController::timeMoved, this, [this] {
        if (!m_animEditorRefresh->isActive())
            m_animEditorRefresh->start();
    });
    // Undo / redo anywhere in the window (Ctrl+Shift+Z does nothing, ui §4.1).
    auto *undoSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Z), this);
    connect(undoSc, &QShortcut::activated, session, &SceneSession::undo);
    auto *redoSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Y), this);
    connect(redoSc, &QShortcut::activated, session, &SceneSession::redo);
    // Plug-in Overlay: catalogue, render pipeline filter and icons.
    PluginOverlay *overlay = m_sceneTree->overlay();
    overlay->setIconProvider([this](const PluginInfo &p) { return m_plugins->iconFor(p); });
    connect(m_plugins, &PluginsDock::iconsUpdated, overlay, &PluginOverlay::refreshIcons);
    connect(m_sceneTree, &SceneTreeDock::saveAsRequested, this, &MainWindow::saveSceneAs);
    connect(e, &EngineController::saveAsRequested, this, &MainWindow::saveSceneAs);
    auto *saveSc = new QShortcut(QKeySequence::Save, this);
    connect(saveSc, &QShortcut::activated, this, &MainWindow::saveScene);
    auto *saveAsSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), this);
    connect(saveAsSc, &QShortcut::activated, this, &MainWindow::saveSceneAs);
    connect(e->link(), &CommandBackend::handshakeFinished, this, [this](const EngineInfo &info) {
        startAssetServer(&info);
        m_treeIcons->retry();
        m_plugins->retryIcons();
        m_statusHost->setText(m_engine.backend()->viewDescription());
        m_topBar->setBackendName(m_engine.backend()->displayName());
        updateModeButtons();
    });
    // G7: idle playback polling only while the Stage or the playback bar is visible.
    for (const char *id : {"Stage", "SceneEditor"})
        connect(m_docks[QString::fromLatin1(id)], &ads::CDockWidget::visibilityChanged, this, [this](bool) { updateIdlePolling(); });

    // Asset server
    connect(&m_gh, &gh::AssetServerClient::stateChanged, this, &MainWindow::updateAssetServerStatus);
    connect(&m_gh, &gh::AssetServerClient::loggedIn, this, [this] {
        updateAssetServerStatus();
        shareHubLogin(); // auto-login and reconnects (the dialog's login: credentialsUsed)
        if (m_auto.active() && !m_autoStarted)
            runAutomation();
        // Test hook: close the window this long after the login, as the user
        // does (through "Save changes?" and the quit sequence).
        if (const int ms = qEnvironmentVariableIntValue("OBC_TEST_QUIT_AFTER_MS"); ms > 0 && !m_testQuitArmed) {
            m_testQuitArmed = true;
            qInfo().noquote() << "test hook: closing the main window in" << ms << "ms";
            QTimer::singleShot(ms, this, &QWidget::close);
        }
    });
    m_ghRetry = new QTimer(this);
    m_ghRetry->setSingleShot(true);
    m_ghRetry->setInterval(10000);
    connect(m_ghRetry, &QTimer::timeout, this, [this] {
        if (m_closing || m_gh.state() != gh::AssetServerClient::State::Disconnected || m_sessionPassword.isEmpty())
            return;
        statusBar()->showMessage(tr("Reconnecting to the asset server…"), 3000);
        m_gh.connectToServer(m_gh.config());
        m_gh.login(m_sessionUser, m_sessionPassword);
    });
    connect(&m_gh, &gh::AssetServerClient::connectionFailed, this, [this] {
        if (!m_sessionPassword.isEmpty())
            m_ghRetry->start(); // keep trying while the hub is away
    });
    connect(&m_gh, &gh::AssetServerClient::disconnected, this, [this](const QString &why) {
        showError(tr("Asset server: %1").arg(why));
        if (!m_closing && !m_sessionPassword.isEmpty())
            m_ghRetry->start();
    });
    connect(m_topBar, &TopBar::assetServerClicked, this, [this] {
        if (m_gh.isLoggedIn()) {
            QMenu menu;
            menu.addAction(tr("Logged in as %1 on %2 (server %3)")
                               .arg(m_gh.userName(), m_gh.config().serverName, m_gh.serverVersion()))
                ->setEnabled(false);
            menu.addAction(tr("Log Off"), this, [this] {
                m_sessionPassword.clear(); // no automatic reconnect after an explicit log-off
                m_gh.logoff([this](const gh::GhError &) { m_gh.disconnectFromServer(); });
            });
            menu.addAction(tr("Forget Saved Password"), this, [] { AssetServerSettings::forgetPassword(); });
            menu.exec(QCursor::pos());
        } else {
            showLoginDialog();
        }
    });
    // ui §2.8: the progress bar's total = the assets the scene uses (+ the scene).
    m_engine.setSceneDetailsLookup([this](const QString &uuid, QObject *ctx, std::function<void(const QString &, int)> done) {
        const gh::GhUuid id = gh::GhUuid::parse(uuid);
        if (!m_gh.isLoggedIn() || id.isNull())
            return done({}, -1);
        m_gh.objectInfo(id, ctx, [this, id, ctx, done](const gh::GhError &e, const gh::GhObjectInfo &info) {
            const QString name = e ? QString() : info.name;
            m_gh.fileLinks(id, ctx, [name, done](const gh::GhError &e2, const gh::GhFileLinks &l) {
                done(name, e2 ? -1 : int(l.references.size()));
            });
        });
    });
    connect(m_assetView, &AssetViewDock::loginRequested, this, [this] { showLoginDialog(); });
    connect(m_assetView, &AssetViewDock::openSceneRequested, this, [this](const QString &uuid, const QString &name) {
        statusBar()->showMessage(tr("Opening scene %1…").arg(name), 4000);
        requestOpenScene(uuid);
    });
    connect(m_assetView, &AssetViewDock::controlProjectOpenRequested, this, &MainWindow::openControlProject);
    // A double-clicked geometry, image or font: added as a drop on the Scene Tree's empty space.
    connect(m_assetView, &AssetViewDock::addToSceneRequested, this,
            [this](const DraggedAsset &asset) { handleTreeAssetDrop(0, encodeDraggedAssets({asset})); });
    connect(m_assetView, &AssetViewDock::createSceneRequested, this, &MainWindow::createSceneInFolder);
    connect(m_assetView, &AssetViewDock::materialSaveRequested, this,
            [this](const gh::GhUuid &folder, const QString &path, const QString &scene, int handle, bool definition) {
                saveMaterialToFolder(folder, path, scene, handle, definition);
            });
    connect(m_assetView, &AssetViewDock::exportImagesRequested, this, &MainWindow::exportImages);
    connect(m_assetView, &AssetViewDock::exportAssetsRequested, this, &MainWindow::exportAssets);
    m_assetView->setExportFilter([this](int type) {
        using assetexport::Kind;
        return assetexport::supported(m_engine.link(), type == int(gh::ObjectType::Scene) ? Kind::Scene : Kind::Geometry);
    });
    connect(m_assetView, &AssetViewDock::filesDropped, this, &MainWindow::importDroppedFiles);
    connect(m_assetView, &AssetViewDock::geometrySaveRequested, this,
            [this](const gh::GhUuid &folder, const QString &path, const QString &scene, int handle) {
                saveGeometryToFolder(folder, path, scene, handle);
            });
    connect(m_assetView, &AssetViewDock::addToArchiveRequested, this, [this](const QList<DraggedAsset> &items) {
        QList<QPair<int, QString>> list;
        for (const DraggedAsset &d : items)
            list.append({d.type, d.id.toEngineString()});
        showArchive(false, list);
    });
    connect(m_assetView, &AssetViewDock::statusMessage, this, [this](const QString &t, int ms) { statusBar()->showMessage(t, ms); });
    connect(m_assetView, &AssetViewDock::errorMessage, this, &MainWindow::showError);
    // Asset drops on the scene editor / scene tree.
    for (QWidget *w : {static_cast<QWidget *>(m_sceneTree), static_cast<QWidget *>(m_sceneEditor)}) {
        w->setAcceptDrops(true);
        w->installEventFilter(this);
    }
    // M6 top-bar pages (ui §7, §8, §10, §11) and their function keys (§12).
    auto post = [this] { postRequested(); };
    auto onAir = [this] { onAirRequested(); };
    auto config = [this] {
        auto *d = new ConfigDialog(m_engine.link(), m_gh.config(), this);
        d->setAttribute(Qt::WA_DeleteOnClose);
        connect(d, &ConfigDialog::databaseChanged, this, &MainWindow::reconnectAssetServer);
        connect(d, &ConfigDialog::outputFormatChanged, &m_engine, &EngineController::readOutputFormat);
        connect(d, &QDialog::finished, this, [this] {
            // OBC re-reads what it uses live: tree colours (E§9.4), with the handshake's handler (G3).
            m_engine.readTreeColors();
        });
        d->open();
    };
    connect(m_topBar, &TopBar::importClicked, this, &MainWindow::showImport);
    connect(m_topBar, &TopBar::archiveClicked, this, [this] { showArchive(false); });
    connect(m_topBar, &TopBar::postClicked, this, post);
    connect(m_topBar, &TopBar::configClicked, this, config);
    connect(m_topBar, &TopBar::onAirClicked, this, onAir);
    for (const auto &[key, fn] : std::initializer_list<std::pair<Qt::Key, std::function<void()>>>{
             {Qt::Key_F8, [this] { showImport(); }},
             {Qt::Key_F9, [this] { showArchive(false); }},
             {Qt::Key_F10, post},
             {Qt::Key_F11, onAir},
             {Qt::Key_F12, config}}) {
        auto *sc = new QShortcut(QKeySequence(key), this);
        sc->setContext(Qt::ApplicationShortcut);
        // OA§2.4: while on air the editing shortcuts are inactive (F11 stays: it does not toggle off).
        connect(sc, &QShortcut::activated, this, [this, fn, key] {
            if (!m_onAirUi || key == Qt::Key_F11)
                fn();
        });
    }

    // --- M6 scenes, history, scripts, subscenes, overview ---
    connect(e, &EngineController::openScenesChanged, this, &MainWindow::updateSceneTitles);
    connect(e, &EngineController::dirtyChanged, this, &MainWindow::updateSceneTitles);
    connect(e, &EngineController::sceneOpened, this, &MainWindow::addRecentScene);
    connect(e, &EngineController::saveFailed, this, [this](const QString &, const QString &err) {
        if (m_auto.active())
            return;
        if (QMessageBox::warning(this, tr("Save failed"), tr("The scene could not be saved:\n%1\n\nSave it under another name?").arg(err),
                                 QMessageBox::Yes | QMessageBox::No)
            == QMessageBox::Yes)
            saveSceneAs();
    });
    connect(e, &EngineController::sceneReverted, this, [this](const QString &h) {
        if (h == m_engine.sceneHandle()) {
            m_overview->refresh();
            m_subscenePage->setHost(0, QString());
        }
    });
    connect(e, &EngineController::sceneChanged, this, [this](const QString &h) {
        m_sceneEditor->setSnapshotEnabled(!h.isEmpty());
        checkMissingPlugins(h);
        m_scriptDock->setScene(h);
        if (!m_mainScene.isEmpty() && !m_engine.openScene(m_mainScene))
            m_mainScene.clear();
        m_overview->setScene(h, m_mainScene.isEmpty() ? h : m_mainScene);
        m_transitionLogic->setScene(h);
        m_media->setScene(h);
        if (m_subscenePage->subscene()->host() && !m_engine.sceneTree()->contains(m_subscenePage->subscene()->host()))
            m_subscenePage->setHost(0, QString());
        m_history->setSharedHistory(m_engine.foreignGuiPresent());
        updateSceneTitles();
    });
    connect(m_sceneTree, &SceneTreeDock::sceneChosen, this, [this](const QString &h) { m_engine.switchToScene(h); });
    connect(m_sceneTree, &SceneTreeDock::closeSceneRequested, this, &MainWindow::requestCloseScene);
    connect(m_sceneTree, &SceneTreeDock::closeOthersRequested, this, [this] {
        // Prompt for every dirty other scene first.
        QStringList others;
        for (const OpenScene &o : m_engine.openScenes())
            if (o.handle != m_engine.sceneHandle() && o.owned() && o.dirty)
                others << o.displayName();
        if (!others.isEmpty()
            && QMessageBox::question(this, tr("Close Other Scenes"),
                                     tr("These scenes have unsaved changes that will be lost:\n%1\nClose them anyway?").arg(others.join(u'\n')))
                   != QMessageBox::Yes)
            return;
        m_engine.closeOtherScenes();
    });
    connect(m_sceneTree, &SceneTreeDock::locateRequested, this, [this](const QString &h) {
        if (const OpenScene *o = m_engine.openScene(h); o && !o->path.isEmpty())
            m_assetView->selectFolderPath(o->path.section(u'/', 0, -2));
    });
    connect(m_sceneTree, &SceneTreeDock::compileAllRequested, this, [this] {
        if (!m_engine.sceneHandle().isEmpty())
            m_engine.link()->send(script::compileAll(m_engine.sceneHandle()), this, [this](const EngineReply &) { m_engine.session()->scheduleRefresh(); });
    });
    connect(m_sceneTree, &SceneTreeDock::stopAllRequested, this, [this] {
        if (!m_engine.sceneHandle().isEmpty())
            m_engine.link()->send(script::stopAll(m_engine.sceneHandle()), this, [this](const EngineReply &) { m_engine.session()->scheduleRefresh(); });
    });
    connect(m_sceneTree, &SceneTreeDock::addScriptRequested, this, [this](int h) {
        const SceneTreeRow *r = m_engine.sceneTree()->row(h);
        const QString name = r ? r->name : QString();
        m_engine.session()->containerEdit({h}, QStringLiteral("Add Script"), {script::addScriptMutation(h)}, true,
                                          [this, h, name] { m_scriptDock->showContainerScript(h, name); });
    });
    connect(m_sceneTree, &SceneTreeDock::addSubsceneRequested, this, [this](int h) {
        const SceneTreeRow *r = m_engine.sceneTree()->row(h);
        m_subscenePage->setHost(h, r ? r->name : QString());
        m_subscenePage->subscene()->addPlaceholder(h);
        showDockTab(QStringLiteral("Container"));
        m_containerPanel->openProperty(QStringLiteral("SUBSCENE"));
    });
    connect(m_history, &HistoryDock::clearHistoryRequested, m_engine.session(), &SceneSession::resetHistory);
    connect(m_scriptDock, &ScriptEditorDock::raiseRequested, this, [this] { showDockTab(QStringLiteral("ScriptEditor")); });
    // The parameters live on the left column's pages (ui §5.5): the Scene
    // panel's Script page and the Container panel's script tab.
    connect(m_scriptDock, &ScriptEditorDock::compiled, this, [this](const QString &owner) {
        for (ui::PluginPage *page : {m_scenePanel->scriptPage(), dynamic_cast<ui::PluginPage *>(m_containerPanel->currentPage())})
            if (page && page->scriptOwner() == owner)
                page->reloadDescriptors();
    });
    connect(m_scriptDock, &ScriptEditorDock::statusMessage, this, [this](const QString &t) { statusBar()->showMessage(t, 6000); });
    // VizScript Println pushed by an OBC renderer (SG§4; Viz.exe prints to its own console).
    if (auto *eb = qobject_cast<EngineBackend *>(m_engine.backend()))
        connect(eb, &EngineBackend::scriptOutput, this, [this](const QString &owner, const QString &text) {
            statusBar()->showMessage(QStringLiteral("Println %1: %2").arg(owner, text), 6000);
        });
    connect(m_subscenePage, &SubscenePage::statusMessage, this, [this](const QString &t) { statusBar()->showMessage(t, 6000); });
    connect(m_subscenePage->subscene(), &SubsceneSession::changed, m_overview, &SceneOverviewDock::refresh);
    connect(m_subscenePage, &SubscenePage::openSceneRequested, this, [this](const QString &uuid) {
        m_mainScene = m_engine.sceneHandle();
        requestOpenScene(uuid, true);
    });
    connect(m_subscenePage, &SubscenePage::showInAssetViewRequested, this, [this](const QString &uuid) {
        bool ok = false;
        const gh::GhUuid id = gh::GhUuid::parse(uuid, &ok);
        if (ok && m_gh.isLoggedIn())
            m_gh.objectInfo(id, this, [this](const gh::GhError &err, gh::GhObjectInfo info) {
                if (!err)
                    m_assetView->selectFolderPath(info.path.section(u'/', 0, -2));
            });
    });
    connect(m_subscenePage, &SubscenePage::savedToDatabase, this, [this](const QString &uuid) {
        // Another editing copy of the same scene is now outdated (E§4.4).
        m_engine.link()->send(QStringLiteral("SCENE INFO"), this, [this, uuid](const EngineReply &r) {
            for (const SceneInfoEntry &en : parseSceneInfoEntries(r.payload))
                if (en.uuid == uuid && en.session) {
                    showError(tr("Scene %1 is also open for editing (%2); that copy is now outdated and would overwrite the saved subscene.")
                                  .arg(uuid, en.handle));
                    break;
                }
        });
    });
    connect(m_overview, &SceneOverviewDock::openSceneRequested, this, [this](const QString &uuid, const QString &handle) {
        const QString main = m_engine.sceneHandle();
        if (m_engine.openScene(handle)) {
            m_mainScene = main;
            m_engine.switchToScene(handle);
        } else if (!uuid.isEmpty()) {
            m_mainScene = main;
            requestOpenScene(uuid, true);
        }
    });
    connect(m_overview, &SceneOverviewDock::goBackToMainRequested, this, [this] {
        if (!m_mainScene.isEmpty() && m_engine.openScene(m_mainScene)) {
            const QString main = m_mainScene;
            m_mainScene.clear();
            m_engine.switchToScene(main);
        }
    });
    connect(m_overview, &SceneOverviewDock::revealContainerRequested, this, [this](int h) {
        if (m_engine.sceneTree()->contains(h))
            m_engine.session()->select({h});
        showDockTab(QStringLiteral("SceneTree"));
    });
    connect(session, &SceneSession::undoStateChanged, this, [this](const UndoStackState &st) {
        if (m_undoAction) {
            m_undoAction->setText(st.canUndo() ? tr("Undo %1").arg(st.undoLabel()) : tr("Undo"));
            m_undoAction->setEnabled(st.canUndo());
            m_redoAction->setText(st.canRedo() ? tr("Redo %1").arg(st.redoLabel()) : tr("Redo"));
            m_redoAction->setEnabled(st.canRedo());
        }
    });

    if (m_host) {
        connect(m_host.get(), &EngineHost::failed, this, [this](const QString &m) {
            showError(tr("Render view: %1").arg(m));
            m_sceneEditor->setOverlayMessage(m);
        });
    }
    // The view's info line: "Approximate: …" (NV§6.3) or the placeholder of an
    // engine that has no view surface yet (SM§6 S1).
    if (auto *eb = qobject_cast<EngineBackend *>(m_engine.backend()))
        connect(eb, &EngineBackend::viewDescriptionChanged, this, [this] { m_statusHost->setText(m_engine.backend()->viewDescription()); });
    connect(m_engine.backend(), &CommandBackend::viewStatusChanged, this, [this](const QString &text) {
        m_sceneEditor->setOverlayMessage(text);
        m_statusHost->setText(m_engine.backend()->viewDescription());
    });
}

void MainWindow::updateIdlePolling()
{
    // Playback.h rule (G7): idle polls only while the Stage dock or the
    // playback bar (in the Scene Editor) is visible; a backend that pushes
    // its playback state needs none (NB§1.4).
    const auto visible = [this](const char *id) {
        const ads::CDockWidget *d = m_docks.value(QString::fromLatin1(id));
        return d && !d->isClosed() && d->isVisible();
    };
    const bool on = !m_engine.sceneHandle().isEmpty() && !m_engine.backend()->capabilities().pushesPlaybackState
                    && (visible("Stage") || visible("SceneEditor"));
    m_engine.playback()->setIdlePolling(on);
}

void MainWindow::loadSceneWhenReady(const QString &uuid)
{
    m_engine.loadSceneByUuid(uuid);
}

void MainWindow::showInfo(const QString &text)
{
    m_infoClear->stop();
    m_statusInfo->setText(text);
    m_statusInfo->show();
}

void MainWindow::showClosingState(const QString &text)
{
    if (text.isEmpty()) {
        if (m_closingLabel)
            m_closingLabel->hide();
        return;
    }
    statusBar()->showMessage(text);
    if (!m_closingLabel) {
        // A small top-level box: the embedded engine view would cover a child.
        m_closingLabel = new QLabel(this, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        m_closingLabel->setAttribute(Qt::WA_ShowWithoutActivating);
        m_closingLabel->setMargin(14);
        m_closingLabel->setFrameShape(QFrame::Box);
        m_closingLabel->setAutoFillBackground(true);
    }
    m_closingLabel->setText(text);
    m_closingLabel->adjustSize();
    const QRect g = geometry();
    m_closingLabel->move(g.center() - QPoint(m_closingLabel->width() / 2, m_closingLabel->height() / 2));
    m_closingLabel->show();
    m_closingLabel->raise();
    m_closingLabel->repaint();
    statusBar()->repaint();
}

void MainWindow::setLoadBusy(bool busy, const QString &name)
{
    const QString text = tr("Loading %1…").arg(name);
    m_loadText->setText(text);
    if (busy) {
        if (!m_loadCover) {
            // A top-level box: the embedded engine window would cover a child. A
            // tool-tip window (override-redirect on X11) is not placed by the window
            // manager, which offsets a Qt::Tool box under XWayland. No input while loading.
            m_loadCover = new QLabel(this, Qt::ToolTip | Qt::FramelessWindowHint);
            m_loadCover->setObjectName(QStringLiteral("loadCover"));
            m_loadCover->setAttribute(Qt::WA_ShowWithoutActivating);
            m_loadCover->setAlignment(Qt::AlignCenter);
            m_loadCover->setAutoFillBackground(true);
        }
        m_loadCover->setText(text);
        m_sceneEditor->setOverlayMessage(text);
        m_loadStatus->show();
    }
    if (busy == m_loadBusy) {
        if (busy)
            placeLoadCover();
        return;
    }
    m_loadBusy = busy;
    if (busy) {
        // Menus, the dock manager (all docks and the central view) and floating
        // docks; the status bar stays enabled. Previous states are restored.
        QList<QWidget *> widgets{m_topBar, m_dm};
        for (QWidget *f : m_dm->floatingWidgets())
            widgets << f;
        m_loadDisabled.clear();
        for (QWidget *w : std::as_const(widgets)) {
            m_loadDisabled.append({w, w->isEnabled()});
            w->setEnabled(false);
        }
        qApp->installEventFilter(this); // shortcuts are ignored (eventFilter)
        placeLoadCover();
    } else {
        qApp->removeEventFilter(this);
        for (const auto &[w, enabled] : std::as_const(m_loadDisabled))
            if (w)
                w->setEnabled(enabled);
        m_loadDisabled.clear();
        m_loadStatus->hide();
        if (m_loadCover)
            m_loadCover->hide();
        m_sceneEditor->setOverlayMessage({});
    }
}

void MainWindow::placeLoadCover()
{
    QWidget *view = m_sceneEditor->viewContainer();
    if (!m_loadCover || !view || !view->isVisible()) {
        if (m_loadCover)
            m_loadCover->hide();
        return;
    }
    if (m_loadCoverView != view) {
        if (m_loadCoverView)
            m_loadCoverView->removeEventFilter(this);
        m_loadCoverView = view;
        view->installEventFilter(this);
    }
    // One pixel of overlap on each side: fractional scaling rounds the global position.
    m_loadCover->setGeometry(QRect(view->mapToGlobal(QPoint(0, 0)), view->size()).adjusted(-1, -1, 1, 1));
    m_loadCover->show();
    m_loadCover->raise();
}

void MainWindow::exportImages(const QList<DraggedAsset> &items)
{
    using namespace imageexport;
    if (items.isEmpty())
        return;
    if (!m_engine.link()->isConnected()) {
        showError(tr("Images are exported by the Renderer, and no Renderer is connected."));
        return;
    }
    if (m_imageExporter && m_imageExporter->busy()) {
        showError(tr("An image export is still running."));
        return;
    }
    // The dialog picks the destination folder only; the files are named after the images (IE§7.3, §7.5).
    QSettings st;
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Select Export Directory"),
                                                             st.value(QStringLiteral("export/imageDir")).toString());
    if (folder.isEmpty())
        return;
    const QStringList tokens = formats();
    bool ok = false;
    const QString format = QInputDialog::getItem(this, tr("Export"), tr("Image format:"), tokens,
                                                 qMax(0, int(tokens.indexOf(st.value(QStringLiteral("export/imageFormat"), QStringLiteral("png")).toString()))),
                                                 false, &ok);
    if (!ok || !tokens.contains(format))
        return;
    st.setValue(QStringLiteral("export/imageDir"), folder);
    st.setValue(QStringLiteral("export/imageFormat"), format);

    QList<Job> jobs;
    QStringList existing;
    for (const DraggedAsset &d : items) {
        jobs.append({d.id.toEngineString(), d.name});
        const QString file = fileName(d.name, format);
        if (QFileInfo::exists(QDir(folder).filePath(file)))
            existing << file;
    }
    if (!existing.isEmpty()) {
        // The engine replaces an existing file without asking (IE§2.5, §5).
        QMessageBox box(QMessageBox::Question, tr("Export"),
                        existing.size() == 1 ? tr("%1 already exists in %2.").arg(existing.first(), folder)
                                             : tr("%n file(s) already exist in %1.", nullptr, int(existing.size())).arg(folder),
                        QMessageBox::NoButton, this);
        if (existing.size() > 1)
            box.setDetailedText(existing.join(u'\n'));
        QPushButton *replace = box.addButton(tr("Replace"), QMessageBox::AcceptRole);
        QPushButton *skip = jobs.size() > existing.size() ? box.addButton(tr("Skip Existing"), QMessageBox::ActionRole) : nullptr;
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (skip && box.clickedButton() == skip) {
            jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [&](const Job &j) { return existing.contains(fileName(j.name, format)); }),
                       jobs.end());
        } else if (box.clickedButton() != replace) {
            return;
        }
    }
    if (!m_imageExporter) {
        m_imageExporter = new Exporter(m_engine.link(), this);
        connect(m_imageExporter, &Exporter::progress, this, [this](int index, int count, const QString &name) {
            statusBar()->showMessage(tr("Exporting %1 (%2 of %3)…").arg(name).arg(index).arg(count));
        });
    }
    m_imageExporter->run(jobs, folder, format, [this, folder](const QList<Result> &results) {
        QStringList failed;
        int done = 0;
        for (const Result &r : results) {
            if (r.exported)
                ++done;
            else
                failed << QStringLiteral("%1: %2").arg(r.job.name, r.error);
        }
        statusBar()->showMessage(tr("%n image(s) exported to %1", nullptr, done).arg(folder), 8000);
        if (failed.isEmpty())
            return;
        qWarning().noquote() << "image export failed:" << failed.join(QStringLiteral("; "));
        QMessageBox box(QMessageBox::Warning, tr("Export"), tr("%n image(s) could not be exported.", nullptr, int(failed.size())),
                        QMessageBox::Ok, this);
        box.setInformativeText(failed.size() <= 8 ? failed.join(u'\n') : QStringList(failed.mid(0, 8)).join(u'\n') + QStringLiteral("\n…"));
        box.setDetailedText(failed.join(u'\n'));
        box.exec();
    });
}

void MainWindow::exportAssets(const QList<DraggedAsset> &items)
{
    using namespace assetexport;
    if (items.isEmpty())
        return;
    const Kind kind = items.first().type == int(gh::ObjectType::Scene) ? Kind::Scene : Kind::Geometry;
    if (!m_engine.link()->isConnected() || !supported(m_engine.link(), kind)) {
        showError(tr("%1 files are written by an OBC renderer, and none is connected.").arg(extension(kind).toUpper()));
        return;
    }
    if (m_assetExporter && m_assetExporter->busy()) {
        showError(tr("An export is still running."));
        return;
    }
    QSettings st;
    const QString key = kind == Kind::Scene ? QStringLiteral("export/fbxDir") : QStringLiteral("export/objDir");
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Select Export Directory"), st.value(key).toString());
    if (folder.isEmpty())
        return;
    Options options;
    if (kind == Kind::Scene) {
        if (!askFbxExportOptions(this, int(items.size()), &options))
            return;
    } else {
        options.textures = true;
    }
    st.setValue(key, folder);

    QList<Job> jobs;
    QStringList existing;
    for (const DraggedAsset &d : items) {
        jobs.append({kind, d.id.toEngineString(), d.name});
        const QString file = fileName(d.name, kind);
        if (QFileInfo::exists(QDir(folder).filePath(file)))
            existing << file;
    }
    if (!existing.isEmpty()) {
        QMessageBox box(QMessageBox::Question, tr("Export"),
                        existing.size() == 1 ? tr("%1 already exists in %2.").arg(existing.first(), folder)
                                             : tr("%n file(s) already exist in %1.", nullptr, int(existing.size())).arg(folder),
                        QMessageBox::NoButton, this);
        if (existing.size() > 1)
            box.setDetailedText(existing.join(u'\n'));
        QPushButton *replace = box.addButton(tr("Replace"), QMessageBox::AcceptRole);
        QPushButton *skip = jobs.size() > existing.size() ? box.addButton(tr("Skip Existing"), QMessageBox::ActionRole) : nullptr;
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (skip && box.clickedButton() == skip) {
            jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [&](const Job &j) { return existing.contains(fileName(j.name, kind)); }),
                       jobs.end());
        } else if (box.clickedButton() != replace) {
            return;
        }
    }
    if (!m_assetExporter) {
        m_assetExporter = new Exporter(m_engine.link(), this);
        connect(m_assetExporter, &Exporter::progress, this, [this](int index, int count, const QString &name) {
            statusBar()->showMessage(tr("Exporting %1 (%2 of %3)…").arg(name).arg(index).arg(count));
        });
    }
    m_assetExporter->run(jobs, folder, options, [this, folder, kind](const QList<Result> &results) {
        QStringList failed;
        int done = 0;
        for (const Result &r : results) {
            if (r.exported)
                ++done;
            else
                failed << QStringLiteral("%1: %2").arg(r.job.name, r.error);
        }
        statusBar()->showMessage(kind == Kind::Scene ? tr("%n scene(s) exported to %1", nullptr, done).arg(folder)
                                                     : tr("%n geometry object(s) exported to %1", nullptr, done).arg(folder),
                                 8000);
        if (failed.isEmpty())
            return;
        qWarning().noquote() << "export failed:" << failed.join(QStringLiteral("; "));
        QMessageBox box(QMessageBox::Warning, tr("Export"), tr("%n item(s) could not be exported.", nullptr, int(failed.size())),
                        QMessageBox::Ok, this);
        box.setInformativeText(failed.size() <= 8 ? failed.join(u'\n') : QStringList(failed.mid(0, 8)).join(u'\n') + QStringLiteral("\n…"));
        box.setDetailedText(failed.join(u'\n'));
        box.exec();
    });
}

void MainWindow::showError(const QString &text)
{
    qWarning().noquote() << text;
    statusBar()->showMessage(text, 10000);
}

void MainWindow::promptConnectRenderer()
{
    // S6 (SL§3.1, SL§9): an OBC renderer by host and port — this machine or another one
    // (whose gui.listen / gui.allow admit this editor). The engine/ settings keep the choice
    // for the next start when asked to.
    auto *backend = qobject_cast<EngineBackend *>(m_engine.backend());
    if (!backend)
        return;
    QSettings settings;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Connect to Renderer"));
    help::setHelpId(&dlg, help::id::EditorConnectRenderer);
    auto *form = new QFormLayout(&dlg);
    auto *host = new QLineEdit(settings.value(QStringLiteral("engine/host"), EngineBackend::endpointHost()).toString(), &dlg);
    host->setPlaceholderText(QStringLiteral("127.0.0.1"));
    auto *port = new QSpinBox(&dlg);
    port->setRange(1, 65535);
    port->setValue(settings.value(QStringLiteral("engine/port"), EngineBackend::endpointPort()).toInt());
    auto *remember = new QCheckBox(tr("Use at the next start"), &dlg);
    remember->setChecked(true);
    auto *note = new QLabel(tr("A renderer on another machine must listen on the network (gui.listen) and allow this "
                               "machine (gui.allow). Its view arrives as an encoded stream; imports and archives are "
                               "copied through it."), &dlg);
    note->setWordWrap(true);
    form->addRow(tr("Host"), host);
    form->addRow(tr("Port"), port);
    form->addRow(QString(), remember);
    form->addRow(note);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    box->button(QDialogButtonBox::Ok)->setText(tr("Connect"));
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(box);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const QString h = host->text().trimmed().isEmpty() ? QStringLiteral("127.0.0.1") : host->text().trimmed();
    if (remember->isChecked()) {
        settings.setValue(QStringLiteral("engine/host"), h);
        settings.setValue(QStringLiteral("engine/port"), port->value());
    }
    statusBar()->showMessage(tr("Connecting to %1:%2…").arg(h).arg(port->value()), 5000);
    backend->connectTo(h, quint16(port->value()));
}

void MainWindow::promptLoadScene()
{
    QSettings s;
    const QString last = s.value(QStringLiteral("debug/lastSceneUuid"), kTestSceneUuid).toString();
    bool ok = false;
    const QString uuid = QInputDialog::getText(this, tr("Load Scene by UUID"),
                                               tr("Scene UUID on the asset server (8-4-4-16):"), QLineEdit::Normal, last, &ok);
    if (!ok || uuid.trimmed().isEmpty())
        return;
    s.setValue(QStringLiteral("debug/lastSceneUuid"), uuid.trimmed());
    m_engine.loadSceneByUuid(uuid);
}

void MainWindow::saveSettings()
{
    QSettings s;
    s.setValue(QStringLiteral("workspace/state"), m_dm->saveState(kStateVersion));
    s.setValue(QStringLiteral("workspace/name"), m_workspaceName);
    s.setValue(QStringLiteral("window/geometry"), saveGeometry());
    m_dm->savePerspectives(s);
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    // "Save changes?" for every dirty scene of ours first (ui §2.3); scripted
    // runs and signals quit without asking (the test copy is discarded).
    if (!m_closing && !m_onAirQuitDecided && m_onAirUi && m_engine.link()->isConnected()) {
        // SL§5.2: before the "Save changes?" prompts, keep on air / go off air / cancel.
        e->ignore();
        askQuitOnAir([this] {
            m_onAirQuitDecided = true;
            QTimer::singleShot(0, this, &QWidget::close);
        });
        return;
    }
    if (!m_closing && !m_quitConfirmed && !m_auto.active() && m_engine.link()->isConnected()) {
        e->ignore();
        if (!m_scriptDock->confirmLeave())
            return;
        confirmQuit([this] {
            m_quitConfirmed = true;
            // confirmQuit() ends inside a reply handler (SCENE IS_CHANGED, SCENE
            // SAVE): start the quit sequence from the event loop, not from there.
            QTimer::singleShot(0, this, &QWidget::close);
        });
        return;
    }
    if (m_shutdownRunning) {
        e->ignore(); // a second close while the engine closes our scenes
        return;
    }
    if (!m_closing) {
        m_closing = true;
        m_shutdownRunning = true;
        saveSettings();
        // "Closing…" while the engine closes our scenes (repainted from the
        // sequence's local loop; input is excluded there).
        connect(&m_engine, &EngineController::shutdownProgress, this, &MainWindow::showClosingState);
        if (m_onAirPage)
            m_onAirPage->deactivate(); // the program monitor surface before the view channel goes
        m_engine.shutdown(m_keepOpen); // the backend releases its view (keeps the engine's window if it did not answer)
        m_shutdownRunning = false;
        showClosingState(QString());
        m_gh.logoffAndWait(1500);
        m_dm->deleteLater();
    }
    e->accept();
}

// --- asset server -----------------------------------------------------------------------

void MainWindow::startAssetServer(const EngineInfo *info)
{
    if (m_ghStarted || m_closing)
        return;
    m_ghStarted = true;
    AssetServerSettings settings = AssetServerSettings::load();
    if (!settings.configured && info && !info->dbNamingHost.isEmpty()) {
        settings.server.namingHost = info->dbNamingHost;
        if (info->dbNamingPort > 0)
            settings.server.namingPort = quint16(info->dbNamingPort);
        if (!info->dbServer.isEmpty())
            settings.server.serverName = info->dbServer;
    }
    // For scripted runs the password may come from the environment (never stored).
    const QString envPassword = qEnvironmentVariable("OBC_GH_PASSWORD");
    const QString password = !envPassword.isEmpty() ? envPassword : settings.password;
    m_gh.connectToServer(settings.server);
    if (!password.isEmpty() && (settings.remember || !envPassword.isEmpty())) {
        // Auto-login with the remembered password; fall back to the dialog.
        auto conn = std::make_shared<QMetaObject::Connection>();
        *conn = connect(&m_gh, &gh::AssetServerClient::loginFailed, this, [this, conn](const QString &e) {
            disconnect(*conn);
            showLoginDialog(e);
        });
        auto ok = std::make_shared<QMetaObject::Connection>();
        *ok = connect(&m_gh, &gh::AssetServerClient::loggedIn, this, [conn, ok] {
            QObject::disconnect(*conn);
            QObject::disconnect(*ok);
        });
        m_sessionUser = settings.user;
        m_sessionPassword = password;
        m_gh.login(settings.user, password);
    } else {
        showLoginDialog();
        // A scripted run without a login (SM§4.2: the self-tests against a
        // spawned renderer, offline): the steps that need no asset server run.
        if (m_auto.active() && !m_autoStarted) {
            qInfo().noquote() << "automation: no asset-server login; running offline on a new scene";
            auto begin = [this] {
                if (m_autoStarted)
                    return;
                if (m_engine.sceneHandle().isEmpty())
                    m_engine.newScene();
                runAutomation();
            };
            if (m_engine.hasEditor())
                begin();
            else
                connect(&m_engine, &EngineController::editorReady, this, [begin](const QString &) { begin(); }, Qt::SingleShotConnection);
        }
    }
}

// The Database settings changed (Configuration): log on again with them; renderers
// started from now on get the new login (SL§3).
void MainWindow::reconnectAssetServer()
{
    if (m_closing)
        return;
    const AssetServerSettings s = AssetServerSettings::load();
    EngineBackend::HubLogin hub;
    const QString envPassword = qEnvironmentVariable("OBC_GH_PASSWORD");
    hub.password = !envPassword.isEmpty() ? envPassword : (s.remember ? s.password : QString());
    hub.user = s.user;
    hub.host = s.server.namingHost;
    hub.port = s.server.namingPort;
    hub.server = s.server.serverName;
    EngineBackend::setHubLogin(hub);
    m_gh.disconnectFromServer();
    m_ghStarted = false;
    startAssetServer(nullptr);
}

void MainWindow::shareHubLogin()
{
    if (m_closing || !m_gh.isLoggedIn() || m_sessionUser.isEmpty() || m_sessionPassword.isEmpty())
        return;
    EngineBackend::HubLogin hub;
    hub.user = m_sessionUser;
    hub.password = m_sessionPassword;
    hub.host = m_gh.config().namingHost;
    hub.port = m_gh.config().namingPort;
    hub.server = m_gh.config().serverName;
    // Memory only: the settings keep the password only with "Remember password" (as before).
    if (EngineBackend::setHubLogin(hub))
        m_engine.refreshAssetServerStatus(); // "asset server CONNECTED …" once the renderer has it
}

void MainWindow::showLoginDialog(const QString &error)
{
    if (m_loginDialogOpen || m_closing)
        return;
    m_loginDialogOpen = true;
    AssetServerSettings settings = AssetServerSettings::load();
    if (!settings.configured && m_gh.config().namingHost != settings.server.namingHost)
        settings.server = m_gh.config();
    if (!settings.configured)
        settings.server = m_gh.config();
    auto *dlg = new LoginDialog(&m_gh, settings, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    if (!error.isEmpty())
        dlg->setError(error);
    connect(dlg, &QDialog::finished, this, [this] { m_loginDialogOpen = false; });
    connect(dlg, &LoginDialog::credentialsUsed, this, [this](const QString &user, const QString &pw) {
        m_sessionUser = user;
        m_sessionPassword = pw;
        shareHubLogin();
    });
    dlg->open();
}

void MainWindow::updateAssetServerStatus()
{
    using S = gh::AssetServerClient::State;
    QString text;
    switch (m_gh.state()) {
    case S::Disconnected:
        text = tr("offline");
        break;
    case S::Connecting:
        text = tr("connecting…");
        break;
    case S::Connected:
        text = tr("not logged in (%1)").arg(m_gh.config().serverName);
        break;
    case S::LoggingIn:
        text = tr("logging in…");
        break;
    case S::LoggedIn:
        text = tr("%1@%2").arg(m_gh.userName(), m_gh.config().serverName);
        break;
    }
    m_statusGh->setText(tr("Asset server: %1").arg(text));
    m_topBar->setAssetServerState(m_gh.isLoggedIn(), text);
}

void MainWindow::saveScene()
{
    if (m_engine.sceneHandle().isEmpty())
        return;
    saveWithWriterCheck({}); // asks for Save As when the scene was never saved
}

void MainWindow::overwriteWarning(const QString &uuid, std::function<void(QString)> answer)
{
    CommandBackend *link = m_engine.link();
    if (uuid.isEmpty() || !link || !link->capabilities().hasToken(QStringLiteral("saved-by")))
        return answer(QString());
    link->send(QStringLiteral("MAIN*OBC_SAVED_BY GET %1").arg(uuid), this, [answer](const EngineReply &r) {
        // `app=<name>;ver=<version>[;warning=<text>]`
        const QString text = r.ok() ? r.trimmed() : QString();
        const qsizetype i = text.indexOf(QLatin1String(";warning="));
        answer(i < 0 ? QString() : text.mid(i + 9));
    });
}

void MainWindow::saveWithWriterCheck(std::function<void(bool)> done)
{
    const QString uuid = m_engine.sceneUuid();
    if (uuid.isEmpty() || m_overwriteAccepted.contains(uuid))
        return m_engine.saveScene(done);
    const QString name = m_engine.sceneName();
    overwriteWarning(uuid, [this, uuid, name, done](const QString &warning) {
        if (uuid != m_engine.sceneUuid()) {
            if (done)
                done(false);
            return;
        }
        if (!warning.isEmpty()) {
            if (QMessageBox::warning(this, tr("Save Scene"), tr("Saving overwrites %1.\n\n%2\n\nSave anyway?").arg(name, warning),
                                     QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                != QMessageBox::Yes) {
                if (done)
                    done(false);
                return;
            }
            m_overwriteAccepted.insert(uuid);
        }
        m_engine.saveScene(done);
    });
}

void MainWindow::checkMissingPlugins(const QString &scene)
{
    auto hide = [this] {
        if (m_missingNotice) {
            m_missingNotice = false;
            m_sceneEditor->setNotice(QString());
        }
    };
    if (scene.isEmpty() || m_missingChecked.contains(scene)) {
        hide();
        return;
    }
    m_missingChecked.insert(scene);
    CommandBackend *link = m_engine.link();
    if (!link || !link->isConnected())
        return;
    link->send(scene + QStringLiteral("*MISSING_PLUGINS GET"), this, [this, scene, hide](const EngineReply &r) {
        if (scene != m_engine.sceneHandle())
            return;
        const QStringList items = r.ok() ? r.trimmed().split(u' ', Qt::SkipEmptyParts) : QStringList();
        if (items.isEmpty()) {
            hide(); // every plugin is there, or a renderer without the command
            return;
        }
        QStringList names;
        for (const QString &item : items) {
            const QString kind = item.section(u'*', 0, 0);
            const QString name = item.section(u'*', 1);
            names << (kind == QLatin1String("GEOM") ? tr("%1 (geometry)").arg(name)
                      : kind == QLatin1String("SHADER") ? tr("%1 (shader)").arg(name)
                                                       : name);
        }
        qInfo().noquote() << "scene" << scene << "uses plugins the renderer does not have:" << items.join(u' ');
        const QString text = (names.size() == 1 ? tr("This scene uses a plugin that the renderer does not have: %1. "
                                                     "It is kept in the scene but not drawn.")
                                                : tr("This scene uses plugins that the renderer does not have: %1. "
                                                     "They are kept in the scene but not drawn."))
                                 .arg(names.join(QStringLiteral(", ")));
        QList<SceneEditorDock::NoticeAction> actions;
        actions << SceneEditorDock::NoticeAction{tr("Help"), [] { help::open(QString::fromLatin1(help::id::TroubleshootingPlugins)); }}
                << SceneEditorDock::NoticeAction{tr("Dismiss"), [hide] { hide(); }};
        m_sceneEditor->setNotice(text, actions);
        m_missingNotice = true;
        statusBar()->showMessage(tr("Plugins missing: %1").arg(names.join(QStringLiteral(", "))), 8000);
    });
}

void MainWindow::takeSnapshot()
{
    if (m_engine.sceneHandle().isEmpty()) {
        showError(tr("No scene to take a snapshot of."));
        return;
    }
    if (!m_gh.isLoggedIn()) {
        showError(tr("Log in to the asset server to save snapshots."));
        showLoginDialog();
        return;
    }
    // SS§1: the Server panel comes up; the image goes into the folder shown last.
    showDockTab(QStringLiteral("AssetView"));
    const QString folder = m_assetView->currentFolderPath();
    if (folder.isEmpty()) {
        showError(tr("Select a folder in the Asset View first; the snapshot is saved there."));
        return;
    }
    QString name = m_engine.sceneName().section(u'/', -1);
    if (name.isEmpty() || name == QLatin1String("Untitled"))
        name = QStringLiteral("Snapshot");
    auto *dlg = new SnapshotDialog(m_engine.link()->engineInfo().outputSize, folder, name, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    connect(dlg, &QDialog::accepted, this, [this, dlg, folder] {
        saveSnapshot(folder, dlg->name(), dlg->imageSize(), dlg->rgba());
    });
    dlg->open();
}

void MainWindow::saveSnapshot(const QString &folder, const QString &name, QSize size, bool rgba,
                              std::function<void(bool)> done)
{
    auto finish = [done](bool ok) {
        if (done)
            done(ok);
    };
    CommandBackend *link = m_engine.link();
    if (link->capabilities().hostsForeignWindow)
        return saveEngineSnapshot(folder, name, size, rgba, finish);
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const QImage frame = link->snapshotFrame(size);
    QGuiApplication::restoreOverrideCursor();
    if (frame.isNull()) {
        showError(link->capabilities().hostsForeignWindow ? tr("Snapshots need the OBC Renderer; this Renderer's view cannot be captured.")
                                                           : tr("The renderer did not deliver the snapshot."));
        return finish(false);
    }
    const QImage stored = SnapshotDialog::toStored(frame, rgba);
    auto dir = std::make_shared<QTemporaryDir>();
    const QString file = dir->filePath(name + QStringLiteral(".png"));
    if (!dir->isValid() || !stored.save(file, "PNG")) {
        showError(tr("Could not write the snapshot image."));
        return finish(false);
    }
    fileimport::Job job;
    job.file = file;
    job.type = QStringLiteral("IMAGE");
    job.destFolder = folder;
    job.name = name;
    runSnapshotJob(job, [dir, finish](bool ok) { finish(ok); });
}

void MainWindow::saveEngineSnapshot(const QString &folder, const QString &name, QSize size, bool rgba,
                                    std::function<void(bool)> finish)
{
    // SSE§6 (scene-editor-snapshot-engine.md): Viz.exe draws its scene editor view and
    // stores the image itself (IMAGE SNAPSHOT). Only for V4 scenes (the drawing path is
    // a suspect of the 2026-10-19 crash on a V3 scene) and only while OBC's own engine
    // view is the engine's one scene editor, so the engine cannot draw another GUI's view.
    if (m_engine.renderEngine() != QLatin1String("V4")) {
        showError(tr("Snapshots of Legacy scenes are not supported with this renderer."));
        return finish(false);
    }
    const QString ours = m_engine.editorLocation();
    if (ours.isEmpty()) {
        showError(tr("The Renderer's scene editor view is not ready yet."));
        return finish(false);
    }
    m_engine.link()->send(QStringLiteral("EDITOR INFO"), this, [this, ours, folder, name, size, rgba, finish](const EngineReply &r) {
        QList<int> sceneEditors;
        for (const auto &[nr, type] : EngineBackend::parseEditorInfo(r.ok() ? r.payload : QString()))
            if (type == QLatin1String("SCENE_EDITOR"))
                sceneEditors.append(nr);
        if (sceneEditors.size() != 1 || ours != QStringLiteral("EDITOR*%1").arg(sceneEditors.first())) {
            showError(tr("Another scene editor is open in the Renderer (for example another editor); "
                         "the Renderer could draw that view, so no snapshot was taken."));
            return finish(false);
        }
        fileimport::Job job;
        job.type = QStringLiteral("IMAGE");
        job.destFolder = folder;
        job.name = name;
        job.snapshotSize = size;
        job.snapshotRgba = rgba;
        runSnapshotJob(job, finish);
    });
}

void MainWindow::runSnapshotJob(const fileimport::Job &job, std::function<void(bool)> finish)
{
    const QString folder = job.destFolder;
    auto *importer = new fileimport::Importer(m_engine.link(), this);
    importer->setResolver([this](const fileimport::Job &job, std::function<void(const fileimport::Resolution &)> reply) {
        reply(askImportConflict(this, job, false));
    });
    statusBar()->showMessage(tr("Saving snapshot %1/%2…").arg(folder, job.name));
    importer->run({job}, QString(), [this, importer, folder, finish](const QList<fileimport::Result> &results) {
        importer->deleteLater();
        const fileimport::Result r = results.value(0);
        if (!r.imported) {
            if (!r.error.isEmpty())
                showError(tr("Snapshot not saved: %1").arg(r.error));
            else
                statusBar()->showMessage(tr("Snapshot not saved."), 4000);
            return finish(false);
        }
        statusBar()->showMessage(tr("Snapshot saved as %1/%2").arg(folder, r.job.name), 6000);
        // Show it in the Server panel.
        const gh::GhUuid id = m_assetView->currentFolder();
        m_assetView->assetSaved(id);
        m_assetView->findFile(id, r.job.name, gh::ObjectType::Image, [this](const gh::GhUuid &found) {
            if (!found.isNull())
                m_assetView->revealAsset(found);
        });
        finish(true);
    });
}

void MainWindow::saveSceneAs()
{
    if (m_engine.sceneHandle().isEmpty()) {
        showError(tr("No scene to save."));
        return;
    }
    if (!m_gh.isLoggedIn()) {
        showError(tr("Log in to the asset server to save scenes."));
        showLoginDialog();
        return;
    }
    if (m_engine.sceneIsShared()
        && QMessageBox::question(this, tr("Save Scene As"),
                                 tr("This scene is also open in another client. Save a copy and continue editing the copy?"))
               != QMessageBox::Yes)
        return;
    QString folder = m_lastSaveFolder.isEmpty() ? m_assetView->currentFolderPath() : m_lastSaveFolder;
    QString name = m_engine.sceneName();
    if (name.isEmpty() || name == QLatin1String("Untitled"))
        name = QStringLiteral("NewScene");
    auto *dlg = new SaveSceneDialog(&m_gh, folder, name, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->overwriteWarning = [this](const gh::GhUuid &existing, std::function<void(QString)> answer) {
        overwriteWarning(existing.toEngineString(), std::move(answer));
    };
    connect(dlg, &QDialog::accepted, this, [this, dlg] {
        m_lastSaveFolder = dlg->folderPath();
        const QString path = dlg->fullPath();
        m_engine.saveSceneAs(path, [this, path](bool ok, const QString &r) {
            if (ok)
                statusBar()->showMessage(tr("Saved %1 (%2)").arg(path, r), 6000);
        });
    });
    dlg->open();
}

void MainWindow::openControlProject(const DraggedAsset &asset)
{
    if (!m_controlOpener) {
        m_controlOpener = new controlhandoff::Opener(&m_gh, this);
        connect(m_controlOpener, &controlhandoff::Opener::statusMessage, this,
                [this](const QString &text, int ms) { statusBar()->showMessage(text, ms); });
    }
    m_controlOpener->open(asset);
}

bool MainWindow::handleControlProjectDrop(const QByteArray &data)
{
    // An OBC Control project is never loaded as a scene; dropping one offers it to OBC Control.
    for (const DraggedAsset &d : decodeDraggedAssets(data)) {
        if (isControlProjectType(d.type)) {
            openControlProject(d);
            return true;
        }
    }
    return false;
}

void MainWindow::handleAssetDrop(const QByteArray &data)
{
    if (handleControlProjectDrop(data))
        return;
    // Dropped on the Scene Editor (or the Scene Tree outside its rows): what a drop on the
    // empty space of the tree does: a scene opens, geometries, images and fonts get new containers.
    handleTreeAssetDrop(0, data);
}

bool MainWindow::handleEditorViewDrag(QEvent *e)
{
    // Plugins dropped onto the engine view (scene-tree-commands.md §5.4):
    // hover DROPs, then DROP -1 -1 "", UNPROJECT and the §5.1 add.
    auto *view = m_sceneEditor->viewContainer();
    SceneSession *session = m_engine.session();
    const QString pluginMime = QString::fromLatin1(kPluginMime);
    auto toView = [this, view](const QPointF &p) {
        const QPoint local = view->mapFrom(m_sceneEditor, p.toPoint());
        const qreal dpr = view->devicePixelRatioF();
        return std::make_pair(view->rect().contains(local), QPoint(int(local.x() * dpr), int(local.y() * dpr)));
    };
    switch (e->type()) {
    case QEvent::DragEnter:
    case QEvent::DragMove: {
        auto *de = static_cast<QDragMoveEvent *>(e);
        if (!de->mimeData()->hasFormat(pluginMime))
            return false;
        const auto [inside, px] = toView(de->position());
        const DraggedPlugin p = decodePlugin(de->mimeData()->data(pluginMime));
        if (!inside || !PropertySource::fromId(p.id).valid() || !m_engine.hasEditor()) {
            de->ignore();
            return true;
        }
        session->viewDropHover(px.x(), px.y(), p.id);
        de->setDropAction(Qt::CopyAction);
        de->accept();
        return true;
    }
    case QEvent::DragLeave:
        session->viewDropCancel();
        return false;
    case QEvent::Drop: {
        auto *de = static_cast<QDropEvent *>(e);
        if (!de->mimeData()->hasFormat(pluginMime))
            return false;
        const auto [inside, px] = toView(de->position());
        const DraggedPlugin p = decodePlugin(de->mimeData()->data(pluginMime));
        if (inside)
            session->viewDrop(px.x(), px.y(), PropertySource::fromId(p.id, p.name));
        else
            session->viewDropCancel();
        de->setDropAction(Qt::CopyAction);
        de->accept();
        return true;
    }
    default:
        return false;
    }
}

void MainWindow::handleTreeAssetDrop(int targetHandle, const QByteArray &data)
{
    if (handleControlProjectDrop(data))
        return;
    const QList<DraggedAsset> items = decodeDraggedAssets(data);
    for (const DraggedAsset &d : items) {
        if (d.type == gh::ObjectType::Scene) {
            // The original opens the dropped scene (ui §3.5).
            requestOpenScene(d.id.toEngineString());
            return;
        }
    }
    bool handled = false;
    for (const DraggedAsset &d : items) {
        if (d.type == gh::ObjectType::Geometry) {
            // Onto a row: that container's geometry; onto empty space: a new container each (R2i).
            if (!m_engine.session()->dropGeometry(targetHandle, d.id.toEngineString(), d.name))
                return;
            handled = true;
            if (targetHandle)
                break; // one geometry per container
            continue;
        }
        // Materials and fonts go onto an existing container only (guide: "Materials …
        // can only be applied to existing containers"); the first one wins.
        std::optional<SceneSession::AssetDrop> kind;
        if (d.type == gh::ObjectType::Material)
            kind = SceneSession::AssetDrop::Material;
        else if (hubTypeName(d.type) == QLatin1String("MATERIAL_DEFINITION"))
            kind = SceneSession::AssetDrop::MaterialDefinition;
        else if (d.type == gh::ObjectType::Font || d.type == gh::ObjectType::BaseFont)
            kind = SceneSession::AssetDrop::Font;
        else if (d.type == gh::ObjectType::FontFace)
            kind = SceneSession::AssetDrop::FontFace;
        if (kind) {
            handled = true;
            if (!targetHandle) {
                if (*kind == SceneSession::AssetDrop::Font || *kind == SceneSession::AssetDrop::FontFace) {
                    m_engine.session()->dropFontAsNewContainer(*kind, d.id.toEngineString(), d.name);
                    return;
                }
                statusBar()->showMessage(tr("Drop %1 onto a container.").arg(d.name), 5000);
                return;
            }
            m_engine.session()->dropAsset(targetHandle, *kind, d.id.toEngineString());
            return;
        }
        if (d.type == gh::ObjectType::FontFile) {
            statusBar()->showMessage(tr("A font file cannot be assigned; drop one of its font faces."), 5000);
            return;
        }
        if (d.type == gh::ObjectType::Image) {
            // Onto a row: image-Phong on it; onto empty space: a new container each (§5.2).
            if (!m_engine.session()->dropImage(targetHandle, d.id.toEngineString(), d.name))
                return;
            handled = true;
            if (targetHandle)
                break; // one material slot per container
        }
    }
    if (!handled && !items.isEmpty())
        statusBar()->showMessage(tr("%1 items cannot be added to the scene.").arg(gh::objectTypeName(items.first().type)), 5000);
}

// A material / material definition icon dragged from the Scene Tree onto an
// Asset View folder (guide "To Save the Container Material"): the name dialog
// ("Enter a name for the material."), then `#c*MATERIAL[_DEFINITION] SAVE_AS`.
// An existing name of that type asks before overwriting [I].
void MainWindow::saveMaterialToFolder(const gh::GhUuid &folder, const QString &folderPath, const QString &scene, int handle,
                                      bool definition, const QString &suggestion)
{
    SceneSession *s = m_engine.session();
    if (!s || scene != s->scene() || handle <= 0) {
        statusBar()->showMessage(tr("Drag the material from the scene that is open in the editor."), 5000);
        return;
    }
    const int type = definition ? hubTypeId(QStringLiteral("MATERIAL_DEFINITION")) : gh::ObjectType::Material;
    if (type <= 0) {
        statusBar()->showMessage(tr("The asset server has no material definition type."), 5000);
        return;
    }
    QString def = suggestion;
    if (def.isEmpty())
        if (const SceneTreeRow *row = s->model()->row(handle))
            def = row->name;
    bool accepted = false;
    QString name = QInputDialog::getText(this, definition ? tr("Save Material Definition") : tr("Save Material"),
                                         tr("Enter a name for the material."), QLineEdit::Normal, def, &accepted)
                       .trimmed();
    if (!accepted || name.isEmpty())
        return;
    // Names may not contain $ / \ @ * ? % " { } (scene-tree commands §8); a space is stored as '_'.
    static const QRegularExpression bad(QStringLiteral("[$/\\\\@*?%\"{}]"));
    if (name.contains(bad)) {
        QMessageBox::warning(this, tr("Save Material"), tr("A name may not contain $ / \\ @ * ? % \" { }."));
        return saveMaterialToFolder(folder, folderPath, scene, handle, definition, name);
    }
    name.replace(u' ', u'_');
    const QString target = (folderPath == QLatin1String("/") || folderPath.isEmpty() ? QString() : folderPath) + u'/' + name;
    auto save = [this, folder, target, name, handle, definition] {
        SceneSession *ss = m_engine.session();
        if (!ss)
            return;
        ss->saveMaterialAsset(handle, definition, target, [this, folder, name](const QString &, const QString &error) {
            if (!error.isEmpty()) {
                QMessageBox::warning(this, tr("Save Material"), tr("Could not save %1: %2").arg(name, error));
                return;
            }
            statusBar()->showMessage(tr("Saved material %1").arg(name), 3000);
            m_assetView->assetSaved(folder);
        });
    };
    m_assetView->findFile(folder, name, type, [this, folder, folderPath, scene, handle, definition, name, save](const gh::GhUuid &existing) {
        if (!existing.isNull()) {
            const auto answer = QMessageBox::question(this, tr("Save Material"),
                                                      tr("%1 already exists in %2. Overwrite it?").arg(name, folderPath),
                                                      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes)
                return saveMaterialToFolder(folder, folderPath, scene, handle, definition, name);
        }
        save();
    });
}

void MainWindow::saveGeometryToFolder(const gh::GhUuid &folder, const QString &folderPath, const QString &scene, int handle,
                                      const QString &suggestion)
{
    SceneSession *s = m_engine.session();
    if (!s || scene != s->scene() || handle <= 0) {
        statusBar()->showMessage(tr("Drag the geometry from the scene that is open in the editor."), 5000);
        return;
    }
    QString def = suggestion;
    if (def.isEmpty())
        if (const SceneTreeRow *row = s->model()->row(handle))
            def = row->name;
    bool accepted = false;
    QString name = QInputDialog::getText(this, tr("Save Geometry"), tr("Enter a name for the geometry."), QLineEdit::Normal, def, &accepted).trimmed();
    if (!accepted || name.isEmpty())
        return;
    // Names may not contain $ / \ @ * ? % " { } (scene-tree commands §8); a space is stored as '_' (MS§7.1).
    static const QRegularExpression bad(QStringLiteral("[$/\\\\@*?%\"{}]"));
    if (name.contains(bad)) {
        QMessageBox::warning(this, tr("Save Geometry"), tr("A name may not contain $ / \\ @ * ? % \" { }."));
        return saveGeometryToFolder(folder, folderPath, scene, handle, name);
    }
    name.replace(u' ', u'_');
    const QString target = (folderPath == QLatin1String("/") || folderPath.isEmpty() ? QString() : folderPath) + u'/' + name;
    auto save = [this, folder, target, name, handle] {
        SceneSession *ss = m_engine.session();
        if (!ss)
            return;
        ss->saveGeometryAsset(handle, target, [this, folder, name](const QString &, const QString &error) {
            if (!error.isEmpty()) {
                QMessageBox::warning(this, tr("Save Geometry"), tr("Could not save %1: %2").arg(name, error));
                return;
            }
            statusBar()->showMessage(tr("Saved geometry %1").arg(name), 3000);
            m_assetView->assetSaved(folder);
        });
    };
    // The engine overwrites an existing asset of that name silently (MS§7.1).
    m_assetView->findFile(folder, name, gh::ObjectType::Geometry, [this, folder, folderPath, scene, handle, name, save](const gh::GhUuid &existing) {
        if (!existing.isNull()) {
            const auto answer = QMessageBox::question(this, tr("Save Geometry"), tr("%1 already exists in %2. Overwrite it?").arg(name, folderPath),
                                                      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes)
                return saveGeometryToFolder(folder, folderPath, scene, handle, name);
        }
        save();
    });
}

bool MainWindow::eventFilter(QObject *o, QEvent *e)
{
    // ui §2.8: no keyboard shortcuts while a scene loads.
    if (m_loadBusy && (e->type() == QEvent::Shortcut || e->type() == QEvent::ShortcutOverride))
        return true;
    if (m_loadBusy && o && (o == this || o == m_loadCoverView) && (e->type() == QEvent::Move || e->type() == QEvent::Resize))
        placeLoadCover();
    if (o == m_sceneEditor && handleEditorViewDrag(e))
        return true;
    if (o == m_sceneTree || o == m_sceneEditor) {
        const QString mime = QString::fromLatin1(kAssetMimeType);
        if (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove) {
            auto *de = static_cast<QDragMoveEvent *>(e);
            if (de->mimeData()->hasFormat(mime)) {
                de->setDropAction(Qt::CopyAction);
                de->accept();
                return true;
            }
        } else if (e->type() == QEvent::Drop) {
            auto *de = static_cast<QDropEvent *>(e);
            if (de->mimeData()->hasFormat(mime)) {
                handleAssetDrop(de->mimeData()->data(mime));
                de->setDropAction(Qt::CopyAction);
                de->accept();
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(o, e);
}

// --- automation (scripted test runs) ------------------------------------------------------

void MainWindow::runAutomation()
{
    m_autoStarted = true;
    qInfo().noquote() << "automation: start";
    automationStep(0);
}

QPixmap MainWindow::grabWithSurfaces()
{
    return grabWidgetWithSurfaces(this);
}

QPixmap MainWindow::grabWidgetWithSurfaces(QWidget *w)
{
    QPixmap pm = w->grab();
    QPainter p(&pm);
    for (viewclient::SurfaceView *v : w->findChildren<viewclient::SurfaceView *>()) {
        if (!v->isVisible())
            continue;
        const QImage img = v->grabFrame(true, 3000);
        if (!img.isNull())
            p.drawImage(QRect(v->mapTo(w, QPoint(0, 0)), v->size()), img);
    }
    return pm;
}

void MainWindow::finishAutomation(const QString &result)
{
    qInfo().noquote() << "automation:" << result;
    auto shoot = [this] {
        if (!m_auto.screenshot.isEmpty()) {
            // Renderer surfaces are separate windows: their frames are composed into the grab.
            const bool ok = grabWithSurfaces().save(m_auto.screenshot);
            qInfo().noquote() << "automation: screenshot" << m_auto.screenshot << (ok ? "saved" : "FAILED");
        }
        if (m_auto.quitAfterMs > 0)
            QTimer::singleShot(m_auto.quitAfterMs, this, &QWidget::close);
    };
    if (!m_auto.docShots.isEmpty()) {
        QTimer::singleShot(m_auto.screenshotDelayMs, this, [this, shoot] { saveDocShots(m_auto.docShots, shoot); });
        return;
    }
    QTimer::singleShot(m_auto.screenshotDelayMs, this, shoot);
}

void MainWindow::automationStep(int step)
{
    switch (step) {
    case 0: // folder
        if (m_auto.folder.isEmpty())
            return automationStep(1);
        m_assetView->selectFolderPath(m_auto.folder, [this](bool ok) {
            qInfo().noquote() << "automation: folder" << m_auto.folder << (ok ? "selected" : "NOT FOUND");
            if (!m_auto.typeTabs.isEmpty())
                m_assetView->setTypeTabs(m_auto.typeTabs);
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = connect(m_assetView, &AssetViewDock::folderShown, this, [this, conn](const gh::GhUuid &, const QString &path, int n) {
                disconnect(*conn);
                qInfo().noquote() << "automation: folder" << path << "shows" << n << "files," << m_assetView->visibleCount() << "visible";
                automationStep(1);
            });
            if (!ok) {
                disconnect(*conn);
                automationStep(1);
            }
        });
        return;
    case 1: { // open scene
        if (m_auto.openScene.isEmpty())
            return automationStep(2);
        auto open = [this](const QString &uuid) {
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = connect(&m_engine, &EngineController::sceneChanged, this,
                            [this, conn, uuid](const QString &h, const QString &name, const QString &) {
                                if (h.isEmpty() || m_engine.sceneUuid() != EngineController::normalizeUuid(uuid))
                                    return;
                                disconnect(*conn);
                                QTimer::singleShot(1500, this, [this, h, name] {
                                    qInfo().noquote() << "automation: scene" << name << "loaded as" << h << "- scene tree rows:"
                                                      << m_engine.sceneTree()->rowCount()
                                                      << (m_engine.sceneIsShared() ? "(shared, not locked)" : "(ours, locked)");
                                    automationStep(2);
                                });
                            });
            m_engine.loadSceneByUuid(uuid);
        };
        if (!EngineController::normalizeUuid(m_auto.openScene).isEmpty()) {
            open(m_auto.openScene);
            return;
        }
        const QString folder = m_auto.openScene.section(u'/', 0, -2);
        const QString name = m_auto.openScene.section(u'/', -1);
        m_gh.resolveFolderPath(folder, this, [this, name, open](const gh::GhError &e, gh::GhUuid f) {
            if (e)
                return finishAutomation(QStringLiteral("open: folder not found"));
            m_gh.fileId(f, name, gh::ObjectType::Scene, this, [this, open](const gh::GhError &e2, gh::GhUuid id) {
                if (e2)
                    return finishAutomation(QStringLiteral("open: scene not found"));
                open(id.toEngineString());
            });
        });
        return;
    }
    case 2: // save as
        if (m_auto.saveAs.isEmpty())
            return automationStep(3);
        if (m_engine.sceneHandle().isEmpty()) {
            QTimer::singleShot(500, this, [this] { automationStep(2); });
            return;
        }
        m_engine.saveSceneAs(m_auto.saveAs, [this](bool ok, const QString &r) {
            qInfo().noquote() << "automation: save as" << m_auto.saveAs << (ok ? "OK" : "FAILED") << r;
            if (!ok)
                return finishAutomation(QStringLiteral("save failed"));
            m_savedUuid = r;
            // Wait until the Asset View shows the new item (callback refresh). The
            // hub's UpdateInFolder can arrive before the engine's SAVE_AS reply,
            // so look at the current content first.
            const QString name = m_auto.saveAs.section(u'/', -1);
            auto conn = std::make_shared<QMetaObject::Connection>();
            auto found = std::make_shared<bool>(false);
            auto check = [this, conn, found, name](const char *how) {
                if (*found)
                    return;
                for (int i = 0; i < m_assetView->itemsModel()->rowCount(); ++i)
                    if (m_assetView->itemsModel()->itemAt(i)->rec.name == name) {
                        disconnect(*conn);
                        *found = true;
                        qInfo().noquote() << "automation: new item" << name << "is in the Asset View (" << how << ")";
                        automationStep(3);
                        return;
                    }
            };
            *conn = connect(m_assetView, &AssetViewDock::folderShown, this,
                            [check](const gh::GhUuid &, const QString &, int) { check("callback refresh"); });
            check("already refreshed by the callback before the SAVE_AS reply");
            QTimer::singleShot(15000, this, [this, conn, found] {
                if (!*found) {
                    disconnect(*conn);
                    // The Asset View may show another folder; the save itself succeeded.
                    qInfo().noquote() << "automation: new item did NOT appear in the shown folder within 15 s";
                    automationStep(3);
                }
            });
        });
        return;
    case 3: { // scene tree / property / animation / M6 self-tests (on our own copy only)
        if (m_auto.openPost && !m_postUi) {
            postRequested();
            QTimer::singleShot(1500, this, [this] { automationStep(3); });
            return;
        }
        if (!m_auto.snapshot.isEmpty()) {
            // `dialog` opens the Snap dialog; `name,w,h,RGB|RGBA` saves at once.
            if (m_engine.sceneHandle().isEmpty()) {
                QTimer::singleShot(300, this, [this] { automationStep(3); });
                return;
            }
            const QString spec = std::exchange(m_auto.snapshot, QString());
            if (spec == QLatin1String("dialog")) {
                takeSnapshot();
                // The dialog is its own window: a grab of it next to --screenshot.
                if (!m_auto.screenshot.isEmpty())
                    QTimer::singleShot(800, this, [this] {
                        if (auto *d = findChild<SnapshotDialog *>()) {
                            const QString f = m_auto.screenshot.section(u'.', 0, -2) + QStringLiteral("-snapshot-dialog.png");
                            qInfo().noquote() << "automation: snapshot dialog" << f << (d->grab().save(f) ? "saved" : "FAILED");
                        }
                    });
                return automationStep(3);
            }
            const QStringList f = spec.split(u',');
            showDockTab(QStringLiteral("AssetView"));
            saveSnapshot(m_assetView->currentFolderPath(), f.value(0), QSize(f.value(1).toInt(), f.value(2).toInt()),
                         f.value(3) == QLatin1String("RGBA"), [this](bool ok) {
                             qInfo().noquote() << "automation: snapshot" << (ok ? "saved" : "FAILED");
                             QTimer::singleShot(1500, this, [this] { automationStep(3); });
                         });
            return;
        }
        if (!m_auto.treeSelfTest && !m_auto.propSelfTest && !m_auto.animSelfTest && !m_auto.m6SelfTest) {
            if (!m_auto.onAirSelfTest.isEmpty() && m_engine.sceneHandle().isEmpty()) {
                QTimer::singleShot(300, this, [this] { automationStep(3); }); // the on-air test wants a scene shown
                return;
            }
            return automationStep(7);
        }
        // Wait until the editor shows the saved copy (SAVE_AS reloads it).
        const bool ready = !m_engine.sceneHandle().isEmpty() && !m_engine.sceneIsShared()
                           && (m_savedUuid.isEmpty() || m_engine.sceneUuid() == m_savedUuid)
                           && !m_engine.renderEngine().isEmpty();
        if (!ready) {
            QTimer::singleShot(300, this, [this] { automationStep(3); });
            return;
        }
        if (m_auto.saveAs.isEmpty() && m_engine.sceneIsShared()) {
            finishAutomation(QStringLiteral("self-test refused: the scene is shared"));
            return;
        }
        if (!m_auto.treeSelfTest)
            return automationStep(4);
        // The embedded view's map state is checked only for an engine that draws into our window.
        EngineHost *treeHost = m_engine.backend()->capabilities().hostsForeignWindow ? m_host.get() : nullptr;
        m_selfTest = new TreeSelfTest(&m_engine, &m_gh, treeHost, this);
        m_selfTest->setViewPixels([this] {
            QWidget *v = m_sceneEditor->viewContainer();
            return v ? v->size() * v->devicePixelRatioF() : QSize();
        });
        QTimer::singleShot(1500, this, [this] {
            // With both self-tests, the hold belongs to the property test.
            const int hold = (m_auto.propSelfTest || m_auto.animSelfTest || m_auto.m6SelfTest) ? 0 : m_auto.selfTestHoldMs;
            m_selfTest->run(m_auto.selfTestImage, hold, [this](bool ok, const QString &summary) {
                qInfo().noquote() << "automation: tree self-test" << (ok ? "PASSED" : "FAILED") << summary;
                automationStep(4);
            });
        });
        return;
    }
    case 4: { // property editor self-test
        if (!m_auto.propSelfTest)
            return automationStep(5);
        PropSelfTest::Panels panels;
        panels.container = m_containerPanel;
        panels.camera = m_cameraPanel;
        panels.light = m_lightPanel;
        panels.scene = m_scenePanel;
        panels.showDock = [this](const QString &id) {
            if (auto *d = m_docks.value(id))
                d->setAsCurrentTab();
        };
        panels.openAssetFolder = [this](const QString &path) { m_assetView->selectFolderPath(path, {}); };
        panels.selectedAsset = [this] {
            const QList<DraggedAsset> sel = m_assetView->selectedAssets();
            return sel.size() == 1 ? sel.first().id.toEngineString() : QString();
        };
        panels.grab = [this](const QString &name) {
            // A PNG of the property dock area next to --screenshot (our own window only).
            if (m_auto.screenshot.isEmpty())
                return;
            QString path = m_auto.screenshot;
            if (path.endsWith(QLatin1String(".png"), Qt::CaseInsensitive))
                path.chop(4);
            path += u'-' + name + QStringLiteral(".png");
            QTimer::singleShot(250, this, [this, path] {
                // The dock area of the property tabs at this moment (a restored
                // workspace replaces the areas built in buildDefaultLayout()).
                ads::CDockWidget *dock = m_docks.value(QStringLiteral("Container"));
                QWidget *area = dock ? static_cast<QWidget *>(dock->dockAreaWidget()) : nullptr;
                if (!area)
                    area = dock;
                const bool ok = area && area->grab().save(path);
                qInfo().noquote() << "automation: property dock screenshot" << path << (ok ? "saved" : "FAILED");
            });
        };
        m_propSelfTest = new PropSelfTest(&m_engine, &m_gh, panels, this);
        QTimer::singleShot(1000, this, [this] {
            const int hold = (m_auto.animSelfTest || m_auto.m6SelfTest) ? 0 : m_auto.selfTestHoldMs;
            m_propSelfTest->run(m_auto.selfTestImage, hold, [this](bool ok, const QString &summary) {
                qInfo().noquote() << "automation: property self-test" << (ok ? "PASSED" : "FAILED") << summary;
                automationStep(5);
            });
        });
        return;
    }
    case 5: { // stage / animation self-test (M5)
        if (!m_auto.animSelfTest)
            return automationStep(6);
        const int animHold = m_auto.m6SelfTest ? 0 : m_auto.selfTestHoldMs;
        AnimSelfTest::Panels panels;
        panels.container = m_containerPanel;
        panels.stage = m_stageDock;
        panels.controller = m_stageController;
        panels.showDock = [this](const QString &id) {
            if (auto *d = m_docks.value(id))
                d->setAsCurrentTab();
        };
        QString base = m_auto.screenshot;
        if (base.endsWith(QLatin1String(".png"), Qt::CaseInsensitive))
            base.chop(4);
        panels.shotBase = base;
        panels.grab = [this, base](const QString &name) {
            if (base.isEmpty())
                return;
            const QString path = base + u'-' + name + QStringLiteral(".png");
            QTimer::singleShot(250, this, [this, path] {
                ads::CDockWidget *dock = m_docks.value(QStringLiteral("Stage"));
                QWidget *area = dock ? static_cast<QWidget *>(dock->dockAreaWidget()) : nullptr;
                const bool ok = area && area->grab().save(path);
                qInfo().noquote() << "automation: stage dock screenshot" << path << (ok ? "saved" : "FAILED");
            });
        };
        panels.viewXid = [this]() -> quint64 { return m_host ? quint64(m_host->viewNativeId()) : 0; };
        m_animSelfTest = new AnimSelfTest(&m_engine, panels, this);
        QTimer::singleShot(1000, this, [this, animHold] {
            m_animSelfTest->run(animHold, [this](bool ok, const QString &summary) {
                qInfo().noquote() << "automation: animation self-test" << (ok ? "PASSED" : "FAILED") << summary;
                automationStep(6);
            });
        });
        return;
    }
    case 6: { // M6 self-test (ui/editor-m6.md §0 flows)
        if (!m_auto.m6SelfTest)
            return automationStep(7);
        if (m_auto.saveAs.isEmpty()) {
            finishAutomation(QStringLiteral("m6 self-test refused: it needs --save-as (it edits and saves the scene)"));
            return;
        }
        M6SelfTest::Panels panels;
        panels.history = m_history;
        panels.script = m_scriptDock;
        panels.subscene = m_subscenePage;
        panels.overview = m_overview;
        panels.media = m_media;
        panels.scene = m_scenePanel;
        panels.openScriptTab = [this] { m_containerPanel->openProperty(QStringLiteral("SCRIPT")); };
        panels.scriptTabParams = [this](bool *found) {
            QStringList names;
            auto *page = dynamic_cast<ui::PluginPage *>(m_containerPanel->currentPage());
            *found = page && !page->scriptOwner().isEmpty();
            if (*found)
                for (const plugin::ParamDescriptor &d : page->pluginModel()->params())
                    names << d.name;
            return names;
        };
        panels.showDock = [this](const QString &id) { showDockTab(id); };
        QString base = m_auto.screenshot;
        if (base.endsWith(QLatin1String(".png"), Qt::CaseInsensitive))
            base.chop(4);
        panels.grab = [this, base](const QString &id, const QString &name) {
            if (base.isEmpty())
                return;
            const QString path = base + u'-' + name + QStringLiteral(".png");
            QTimer::singleShot(250, this, [this, id, path] {
                ads::CDockWidget *dock = m_docks.value(id == QLatin1String("Subscene") ? QStringLiteral("Container") : id);
                QWidget *area = dock ? static_cast<QWidget *>(dock->dockAreaWidget()) : nullptr;
                const bool ok = area && area->grab().save(path);
                qInfo().noquote() << "automation: dock screenshot" << path << (ok ? "saved" : "FAILED");
            });
        };
        // Scratch files next to --screenshot (or OBC_M6_SCRATCH); assets only in
        // the --save-as copy's top folder.
        panels.scratchDir = qEnvironmentVariable("OBC_M6_SCRATCH",
                                                 m_auto.screenshot.isEmpty() ? QDir::tempPath() : QFileInfo(m_auto.screenshot).absolutePath());
        panels.restrictRoot = m_auto.saveAs.section(u'/', 0, 1);
        m_m6SelfTest = new M6SelfTest(&m_engine, &m_gh, panels, this);
        QTimer::singleShot(1000, this, [this] {
            m_m6SelfTest->run(m_auto.selfTestHoldMs, [this](bool ok, const QString &summary) {
                qInfo().noquote() << "automation: m6 self-test" << (ok ? "PASSED" : "FAILED") << summary;
                automationStep(7);
            });
        });
        return;
    }
    case 7: // float / re-dock the Scene Editor, check the embedded view stays mapped
        if (!m_auto.onAirSelfTest.isEmpty() && !m_onAirSelfTestRan) {
            m_onAirSelfTestRan = true;
            runOnAirSelfTest([this] { automationStep(7); });
            return;
        }
        if (!m_auto.floatTest)
            return finishAutomation(QStringLiteral("done"));
        runFloatTest([this] { finishAutomation(QStringLiteral("done")); });
        return;
    }
}

void MainWindow::runFloatTest(std::function<void()> done)
{
    ads::CDockWidget *dock = m_docks.value(QStringLiteral("SceneEditor"));
    if (!dock || !m_host) {
        done();
        return;
    }
    const QByteArray before = m_dm->saveState(kStateVersion);
    auto report = [this](const char *when) {
        qInfo().noquote() << "automation: float test" << when << "- view map state" << m_host->viewMapState()
                          << "remaps" << m_host->remapCount() << "x11" << Qt::hex << m_host->viewNativeId();
    };
    report("before");
    dock->setFloating();
    QTimer::singleShot(2500, this, [this, before, report, done] {
        report("floating");
        m_dm->restoreState(before, kStateVersion);
        m_host->ensureViewMapped();
        QTimer::singleShot(2500, this, [report, done] {
            report("re-docked");
            done();
        });
    });
}

// --- M6: scene lifecycle, menus, pages (ui/editor-m6.md) ---------------------------------

void MainWindow::showDockTab(const QString &idIn)
{
    // The Subscene page is in the Container tab now.
    const QString id = idIn == QLatin1String("Subscene") ? QStringLiteral("Container") : idIn;
    if (ads::CDockWidget *d = m_docks.value(id)) {
        if (d->isClosed())
            d->toggleView(true);
        d->setAsCurrentTab();
        d->raise();
    }
}

void MainWindow::buildFileMenu(QMenu *menu)
{
    auto add = [this, menu](const QString &text, const QKeySequence &key, auto fn) {
        QAction *a = menu->addAction(text, this, fn);
        if (!key.isEmpty()) {
            a->setShortcut(key);
            a->setShortcutContext(Qt::ApplicationShortcut);
            addAction(a);
        }
        return a;
    };
    add(tr("New Scene"), QKeySequence(Qt::CTRL | Qt::Key_N), [this] { requestNewScene(); });
    add(tr("Open Scene…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O), [this] { requestOpenSceneDialog(); });
    m_recentMenu = menu->addMenu(tr("Recent Scenes"));
    connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildRecentMenu);
    menu->addSeparator();
    m_saveAction = menu->addAction(tr("Save"), this, &MainWindow::saveScene);
    menu->addAction(tr("Save As…"), this, &MainWindow::saveSceneAs);
    m_revertAction = menu->addAction(tr("Revert to Saved…"), this, &MainWindow::requestRevert);
    add(tr("Close Scene"), QKeySequence(Qt::CTRL | Qt::Key_W), [this] { requestCloseScene(m_engine.sceneHandle()); });
    menu->addSeparator();
    menu->addAction(tr("Import… (F8)"), this, &MainWindow::showImport);
    menu->addAction(tr("Archive… (F9)"), this, [this] { showArchive(false); });
    menu->addAction(tr("Import Archive…"), this, [this] { showArchive(true); });
    connect(menu, &QMenu::aboutToShow, this, [this] {
        const OpenScene *o = m_engine.currentScene();
        m_saveAction->setEnabled(o && !o->readOnly);
        m_revertAction->setEnabled(o && o->saved() && !o->shared);
    });
}

void MainWindow::buildEditMenu(QMenu *menu)
{
    SceneSession *s = m_engine.session();
    m_undoAction = menu->addAction(tr("Undo"), s, &SceneSession::undo);
    m_redoAction = menu->addAction(tr("Redo"), s, &SceneSession::redo);
    m_undoAction->setEnabled(false);
    m_redoAction->setEnabled(false);
    menu->addSeparator();
    // Act on the Scene Tree (its own shortcuts work while it has focus).
    menu->addAction(tr("Cut"), this, [s] { s->cutToClipboard(s->selection()); });
    menu->addAction(tr("Copy"), this, [s] { s->copyToClipboard(s->selection()); });
    QAction *paste = menu->addAction(tr("Paste"), s, &SceneSession::paste);
    menu->addAction(tr("Duplicate (Ctrl+D)"), this, [s] { s->duplicate(s->selection()); });
    connect(menu, &QMenu::aboutToShow, paste, [paste, s] { paste->setEnabled(s->hasClipboard()); });
}

void MainWindow::withSavePrompt(int reasonIn, std::function<void(bool)> go)
{
    const auto reason = SavePrompt::Reason(reasonIn);
    const OpenScene *cur = m_engine.currentScene();
    if (!cur || !cur->owned() || m_auto.active()) {
        go(false);
        return;
    }
    const QString h = cur->handle;
    const QString name = cur->displayName();
    const bool saved = cur->saved();
    // The original asks IS_CHANGED right before replacing a scene (E§3.3 [R]).
    m_engine.queryDirty(h, [this, h, name, saved, reason, go](bool dirty) {
        if (!dirty || h != m_engine.sceneHandle()) {
            go(false);
            return;
        }
        switch (askSaveChanges(this, name, SavePrompt::offersIgnore(reason))) {
        case SaveAnswer::Save:
            if (!saved) {
                saveSceneAs(); // a never-saved scene: Save As first, then repeat the action
                return;
            }
            saveWithWriterCheck([go](bool ok) {
                if (ok)
                    go(false);
            });
            return;
        case SaveAnswer::Ignore:
            go(true); // stays in memory, listed in Open Scenes
            return;
        case SaveAnswer::Discard:
        case SaveAnswer::DiscardAll:
            go(false);
            return;
        case SaveAnswer::SaveAll:
        case SaveAnswer::Cancel:
            return;
        }
    });
}

void MainWindow::checkLockThen(const QString &uuid, std::function<void(bool, const QString &)> go)
{
    bool ok = false;
    const gh::GhUuid id = gh::GhUuid::parse(uuid, &ok);
    if (!ok || !m_gh.isLoggedIn() || m_auto.active()) {
        go(false, QString());
        return;
    }
    m_gh.lockState(id, this, [this, id, go](const gh::GhError &e, QPair<int, int> st) {
        if (e) {
            go(false, QString());
            return;
        }
        // The engine's asset-server user (DATABASE STATUS) is the one that locks.
        int me = m_gh.userId();
        const QString engineUser = m_engine.link()->engineInfo().dbUser;
        for (const gh::GhUser &u : m_gh.users())
            if (!engineUser.isEmpty() && u.nickName.compare(engineUser, Qt::CaseInsensitive) == 0)
                me = u.id;
        const LockDecision d = LockDecision::decide(st.first, st.second, me);
        const QString nick = m_gh.userNick(d.byUser);
        switch (d.kind) {
        case LockDecision::Kind::Free:
            go(false, QString());
            return;
        case LockDecision::Kind::OwnUser:
            statusBar()->showMessage(tr("The scene is also locked by another session of %1").arg(nick), 8000);
            go(false, QString());
            return;
        case LockDecision::Kind::OtherUser: {
            const QString how = d.checkedOut ? tr("checked out by %1").arg(nick) : tr("locked by %1").arg(nick);
            QMessageBox box(QMessageBox::Information, tr("Scene is locked"),
                            tr("The scene is %1. You can open it read-only. Changes cannot be saved under this name.").arg(how),
                            QMessageBox::NoButton, this);
            auto *ro = box.addButton(tr("Open Read-Only"), QMessageBox::AcceptRole);
            box.addButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() == ro)
                go(true, how);
            return;
        }
        }
        Q_UNUSED(id);
    });
}

void MainWindow::requestOpenScene(const QString &uuidIn, bool keepCurrent)
{
    const QString uuid = EngineController::normalizeUuid(uuidIn);
    if (uuid.isEmpty())
        return;
    // Already open: just switch (ui §2.7).
    for (const OpenScene &o : m_engine.openScenes())
        if (o.uuid == uuid) {
            m_engine.switchToScene(o.handle);
            return;
        }
    if (!m_scriptDock->confirmLeave())
        return;
    checkLockThen(uuid, [this, uuid, keepCurrent](bool readOnly, const QString &note) {
        if (keepCurrent) {
            m_engine.loadSceneByUuid(uuid, true, readOnly, note);
            return;
        }
        withSavePrompt(int(SavePrompt::Reason::Replace), [this, uuid, readOnly, note](bool keep) {
            m_engine.loadSceneByUuid(uuid, keep, readOnly, note);
        });
    });
}

void MainWindow::requestNewScene()
{
    if (!m_scriptDock->confirmLeave())
        return;
    withSavePrompt(int(SavePrompt::Reason::New), [this](bool keep) { m_engine.newScene(keep); });
}

void MainWindow::requestCloseScene(const QString &handle)
{
    const OpenScene *o = m_engine.openScene(handle);
    if (!o)
        return;
    if (handle == m_engine.sceneHandle() && !m_scriptDock->confirmLeave())
        return;
    const QString name = o->displayName();
    const bool saved = o->saved();
    if (!o->owned() || m_auto.active()) {
        m_engine.closeScene(handle);
        return;
    }
    m_engine.queryDirty(handle, [this, handle, name, saved](bool dirty) {
        if (!dirty) {
            m_engine.closeScene(handle);
            return;
        }
        switch (askSaveChanges(this, name, false)) {
        case SaveAnswer::Save:
            if (!saved) {
                showError(tr("Save %1 with Save As first.").arg(name));
                return;
            }
            m_engine.lifecycle()->save(handle, this, [this, handle](bool ok, const QString &err) {
                if (ok)
                    m_engine.closeScene(handle);
                else
                    showError(tr("Save failed: %1").arg(err));
            });
            return;
        case SaveAnswer::Discard:
        case SaveAnswer::DiscardAll:
            m_engine.closeScene(handle);
            return;
        default:
            return;
        }
    });
}

void MainWindow::requestRevert()
{
    const OpenScene *o = m_engine.currentScene();
    if (!o || !o->saved() || o->shared)
        return;
    if (QMessageBox::question(this, tr("Revert to Saved"), tr("Revert discards all changes to %1. Continue?").arg(o->displayName()),
                              QMessageBox::Yes | QMessageBox::Cancel)
        != QMessageBox::Yes)
        return;
    m_engine.revertScene([this](bool ok, const QString &err) {
        statusBar()->showMessage(ok ? tr("Reverted to the saved scene") : tr("Revert failed: %1").arg(err), 6000);
    });
}

void MainWindow::requestOpenSceneDialog()
{
    if (!m_gh.isLoggedIn()) {
        showLoginDialog();
        return;
    }
    auto *dlg = new OpenSceneDialog(&m_gh, m_assetView->currentFolderPath(), this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    connect(dlg, &QDialog::accepted, this, [this, dlg] { requestOpenScene(dlg->uuid()); });
    dlg->open();
}

void MainWindow::createSceneInFolder(const QString &folderPath)
{
    // "Create New Scene…" (ui §2.4): name, existence check, NEW + SAVE_AS + open.
    if (!m_gh.isLoggedIn() || folderPath.isEmpty() || folderPath == QLatin1String("/"))
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Create New Scene"), tr("Name:"), QLineEdit::Normal,
                                               QStringLiteral("NewScene"), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    QString why;
    if (!gh::AssetServerClient::isValidName(name, &why)) {
        showError(why);
        return;
    }
    m_gh.resolveFolderPath(folderPath, this, [this, folderPath, name](const gh::GhError &e, gh::GhUuid folder) {
        if (e) {
            showError(e.message());
            return;
        }
        m_gh.fileId(folder, name, gh::ObjectType::Scene, this, [this, folderPath, name](const gh::GhError &e2, gh::GhUuid) {
            if (!e2 || !e2.is("CantGetID")) {
                showError(e2 ? e2.message() : tr("%1/%2 already exists.").arg(folderPath, name));
                return;
            }
            const QString path = folderPath + u'/' + name;
            m_engine.lifecycle()->createSceneAsset(path, this, [this, path](const QString &uuid, const QString &err) {
                if (uuid.isEmpty()) {
                    showError(tr("Create New Scene %1 failed: %2").arg(path, err));
                    return;
                }
                requestOpenScene(uuid);
            });
        });
    });
}

void MainWindow::confirmQuit(std::function<void()> proceed)
{
    QStringList owned;
    for (const OpenScene &o : m_engine.openScenes())
        if (o.owned())
            owned << o.handle;
    if (owned.isEmpty()) {
        proceed();
        return;
    }
    auto remaining = std::make_shared<int>(int(owned.size()));
    auto ask = [this, owned, proceed] {
        QList<OpenScene> dirty;
        for (const QString &h : owned)
            if (const OpenScene *o = m_engine.openScene(h); o && o->dirty)
                dirty << *o;
        // One dialog per dirty scene; Save All / Discard All with several (ui §2.3).
        auto step = std::make_shared<std::function<void(int, bool)>>();
        *step = [this, dirty, proceed, step](int i, bool saveAll) {
            if (i >= dirty.size()) {
                proceed();
                return;
            }
            const OpenScene &o = dirty[i];
            SaveAnswer a = saveAll ? SaveAnswer::Save : askSaveChanges(this, o.displayName(), false, dirty.size() > 1);
            if (a == SaveAnswer::SaveAll) {
                saveAll = true;
                a = SaveAnswer::Save;
            }
            switch (a) {
            case SaveAnswer::Save:
                if (!o.saved()) {
                    showError(tr("%1 was never saved: use Save As before quitting.").arg(o.displayName()));
                    return;
                }
                // V§5.6: a scene saved by Viz or a newer OBC is overwritten only after a question.
                overwriteWarning(m_overwriteAccepted.contains(o.uuid) ? QString() : o.uuid,
                                 [this, i, saveAll, step, o](const QString &warning) {
                    if (!warning.isEmpty()) {
                        if (QMessageBox::warning(this, tr("Save Scene"),
                                                 tr("Saving overwrites %1.\n\n%2\n\nSave anyway?").arg(o.displayName(), warning),
                                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                            != QMessageBox::Yes)
                            return; // stay
                        m_overwriteAccepted.insert(o.uuid);
                    }
                    m_engine.lifecycle()->save(o.handle, this, [this, i, saveAll, step](bool ok, const QString &err) {
                        if (!ok) {
                            showError(tr("Save failed: %1").arg(err));
                            return;
                        }
                        (*step)(i + 1, saveAll);
                    });
                });
                return;
            case SaveAnswer::Discard:
                (*step)(i + 1, false);
                return;
            case SaveAnswer::DiscardAll:
                proceed();
                return;
            default:
                return; // Cancel: stay
            }
        };
        (*step)(0, false);
    };
    for (const QString &h : owned)
        m_engine.queryDirty(h, [remaining, ask](bool) {
            if (--*remaining == 0)
                ask();
        });
}

void MainWindow::updateSceneTitles()
{
    const OpenScene *cur = m_engine.currentScene();
    QList<QPair<QString, QString>> list;
    int many = 0;
    for (const OpenScene &o : m_engine.openScenes()) {
        QString label = o.displayName() + (o.dirty ? QStringLiteral(" *") : QString());
        if (o.shared)
            label += tr(" (shared)");
        else if (o.readOnly)
            label += tr(" (read-only)");
        list.append({o.handle, label});
        ++many;
    }
    m_sceneTree->setOpenScenes(list, m_engine.sceneHandle(), cur && cur->dirty, cur && cur->readOnly);
    if (many > 8)
        statusBar()->showMessage(tr("Many scenes in memory (%1)").arg(many), 5000);
    QString title = cur ? cur->displayName() : QString();
    if (cur) {
        if (cur->dirty)
            title += QStringLiteral(" *");
        if (cur->readOnly)
            title += tr(" (read-only)");
        else if (cur->shared)
            title += tr(" (shared)");
    }
    setWindowTitle(title.isEmpty() ? QStringLiteral("OBC Editor") : QStringLiteral("%1 — OBC Editor").arg(title));
    if (ads::CDockWidget *d = m_docks.value(QStringLiteral("SceneEditor"))) {
        d->setWindowTitle(title.isEmpty() ? tr("Scene Editor") : tr("Scene Editor — %1").arg(title));
        d->setToolTip(cur ? cur->path : QString());
    }
    if (m_saveAction)
        m_saveAction->setEnabled(cur && !cur->readOnly);
}

void MainWindow::addRecentScene(const QString &uuid, const QString &path, const QString &name)
{
    QSettings st;
    QList<RecentScene> list;
    for (const QVariant &v : st.value(QStringLiteral("recentScenes")).toList()) {
        const QVariantMap m = v.toMap();
        list.append({m.value(QStringLiteral("uuid")).toString(), m.value(QStringLiteral("path")).toString(),
                     m.value(QStringLiteral("name")).toString()});
    }
    list = obc::addRecent(list, {uuid, path, name.isEmpty() ? path.section(u'/', -1) : name});
    QVariantList out;
    for (const RecentScene &r : list)
        out << QVariantMap{{QStringLiteral("uuid"), r.uuid}, {QStringLiteral("path"), r.path}, {QStringLiteral("name"), r.name}};
    st.setValue(QStringLiteral("recentScenes"), out);
}

void MainWindow::rebuildRecentMenu()
{
    m_recentMenu->clear();
    const QVariantList list = QSettings().value(QStringLiteral("recentScenes")).toList();
    for (const QVariant &v : list) {
        const QVariantMap m = v.toMap();
        const QString uuid = m.value(QStringLiteral("uuid")).toString();
        const QString path = m.value(QStringLiteral("path")).toString();
        QAction *a = m_recentMenu->addAction(QStringLiteral("%1 — %2").arg(m.value(QStringLiteral("name")).toString(), path.section(u'/', 0, -2)),
                                             this, [this, uuid] { requestOpenScene(uuid); });
        // Background check: missing assets are shown disabled (ui §2.6).
        bool ok = false;
        const gh::GhUuid id = gh::GhUuid::parse(uuid, &ok);
        if (ok && m_gh.isLoggedIn()) {
            QPointer<QAction> pa = a;
            m_gh.objectInfo(id, a, [pa](const gh::GhError &e, gh::GhObjectInfo) {
                if (pa && e) {
                    pa->setEnabled(false);
                    pa->setText(pa->text() + tr(" (missing)"));
                }
            });
        }
    }
    if (!list.isEmpty())
        m_recentMenu->addSeparator();
    m_recentMenu->addAction(tr("Clear List"), this, [] { QSettings().remove(QStringLiteral("recentScenes")); })->setEnabled(!list.isEmpty());
}

void MainWindow::importDroppedFiles(const gh::GhUuid &folder, const QString &folderPath, const QStringList &files)
{
    CommandBackend *link = m_engine.link();
    if (!link || files.isEmpty())
        return;
    if (folderPath.size() < 2) {
        statusBar()->showMessage(tr("Drop the files on a folder."), 5000);
        return;
    }
    // A .via opens the archive import (§8.4).
    for (const QString &f : files)
        if (f.endsWith(QLatin1String(".via"), Qt::CaseInsensitive)) {
            showArchive(true, {}, f);
            return;
        }

    struct State {
        QStringList files;
        QList<fileimport::Job> jobs;
        QStringList refused;
        int index = 0;
    };
    auto st = std::make_shared<State>();
    st->files = files;
    auto start = [this, st, folder] {
        if (!st->refused.isEmpty() && st->jobs.isEmpty()) {
            QMessageBox::warning(this, tr("Import"), tr("These files cannot be imported:\n%1").arg(st->refused.join(u'\n')));
            return;
        }
        // One options dialog per image file extension (§7.2).
        QHash<QString, QString> compression;
        for (fileimport::Job &j : st->jobs) {
            if (j.type != QLatin1String("IMAGE"))
                continue;
            const QString ext = QFileInfo(j.file).suffix().toLower();
            if (!compression.contains(ext)) {
                QStringList labels{tr("Select Automatically"), tr("None"), QStringLiteral("DXT1"), QStringLiteral("DXT5")};
                const QStringList values = fileimport::compressions();
                const QString last = QSettings().value(QStringLiteral("import/imageCompression"), QStringLiteral("DXTSMART")).toString();
                bool ok = false;
                const QString pick = QInputDialog::getItem(this, tr("Import %1").arg(QFileInfo(j.file).fileName()),
                                                           tr("Compression for .%1 files").arg(ext), labels,
                                                           qMax(0, int(values.indexOf(last))), false, &ok);
                if (!ok)
                    return;
                const QString value = values.value(labels.indexOf(pick), QStringLiteral("DXTSMART"));
                QSettings().setValue(QStringLiteral("import/imageCompression"), value);
                compression.insert(ext, value);
            }
            j.compression = compression.value(ext);
        }
        // OBC extension: an OBJ takes the textures of its MTL file (the Import window's setting).
        if (hasObjTextures(m_engine.link()) && QSettings().value(QStringLiteral("import/objTextures"), true).toBool())
            for (fileimport::Job &j : st->jobs)
                if (j.type == QLatin1String("GEOM") && j.file.endsWith(QLatin1String(".obj"), Qt::CaseInsensitive)) {
                    j.extensions = true;
                    j.mtlTextures = true;
                }
        // One options dialog for the FBX scenes (FX§1.4).
        fileimport::Job fbx;
        bool fbxAsked = false;
        for (fileimport::Job &j : st->jobs) {
            if (j.type != QLatin1String("SCENE"))
                continue;
            if (!fbxAsked && !askFbxOptions(this, QFileInfo(j.file).fileName(), &fbx, hasFbxExtensions(m_engine.link())))
                return;
            fbxAsked = true;
            j.renderEngine = fbx.renderEngine;
            j.importTextures = fbx.importTextures;
            j.vertexSkinning = fbx.vertexSkinning;
        j.extensions = fbx.extensions;
        j.convertAxes = fbx.convertAxes;
        j.convertUnits = fbx.convertUnits;
        j.vertexColors = fbx.vertexColors;
        j.visibility = fbx.visibility;
        j.allTakes = fbx.allTakes;
        }
        auto *importer = new fileimport::Importer(m_engine.link(), this);
        const bool several = st->jobs.size() > 1;
        importer->setResolver([this, several](const fileimport::Job &job, std::function<void(const fileimport::Resolution &)> reply) {
            reply(askImportConflict(this, job, several));
        });
        connect(importer, &fileimport::Importer::progress, this, [this](int i, int n, const QString &f) {
            statusBar()->showMessage(tr("Importing %1 of %2: %3").arg(i).arg(n).arg(QFileInfo(f).fileName()));
        });
        importer->run(st->jobs, QString(), [this, importer, st, folder](const QList<fileimport::Result> &results) {
            importer->deleteLater();
            int ok = 0;
            QStringList lines = st->refused;
            for (const fileimport::Result &r : results) {
                if (r.imported)
                    ++ok;
                else if (!r.skipped)
                    lines << QStringLiteral("%1: %2").arg(QFileInfo(r.job.file).fileName(), r.error);
            }
            statusBar()->showMessage(tr("%1 of %2 imported.").arg(ok).arg(results.size()), 6000);
            if (ok)
                m_assetView->assetSaved(folder);
            if (!lines.isEmpty())
                QMessageBox::warning(this, tr("Import"), tr("Not imported:\n%1").arg(lines.join(u'\n')));
        });
    };
    auto add = [st, folderPath](const QString &file, const QString &type, const QString &name) {
        if (!fileimport::supportedFile(type, file)) {
            st->refused << QFileInfo(file).fileName();
            return;
        }
        fileimport::Job j;
        j.file = file;
        j.type = type;
        j.destFolder = folderPath;
        j.name = fileimport::sanitizeName(name);
        st->jobs << j;
    };
    if (link->fileTransfer()) {
        // A remote renderer cannot read this machine's files: classified here (S6).
        for (const QString &f : files) {
            const QFileInfo fi(f);
            QString type;
            for (const fileimport::ImportableFile &i : fileimport::localImportable(fi.absolutePath(), QStringLiteral("ALL")))
                if (i.fileName == fi.fileName())
                    type = i.type;
            add(f, type, fi.completeBaseName());
        }
        start();
        return;
    }
    // The engine says what each file is (E§6.1).
    auto step = std::make_shared<std::function<void()>>();
    *step = [this, st, add, start, step] {
        CommandBackend *l = m_engine.link();
        if (!l)
            return;
        if (st->index >= st->files.size()) {
            start();
            *step = {};
            return;
        }
        const QString file = st->files[st->index++];
        l->send(fileimport::importableCmd(file, l->paths()), this, [st, add, step, file](const EngineReply &r) {
            QString type, name;
            if (r.ok() && fileimport::parseIsImportable(r.payload, &type, &name))
                add(file, type, name);
            else
                st->refused << QFileInfo(file).fileName();
            if (*step)
                (*step)();
        });
    };
    (*step)();
}

void MainWindow::showImport()
{
    auto *d = new ImportDialog(m_engine.link(), m_assetView->currentFolderPath(), this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    // A .via goes to the Archive window; the window-modal Import dialog closes
    // first, else it keeps blocking the (modeless) Archive window.
    connect(d, &ImportDialog::openArchiveRequested, this, [this, d](const QString &f) {
        d->close();
        showArchive(true, {}, f);
    });
    connect(d, &ImportDialog::imported, m_assetView, [this] { m_assetView->assetSaved(m_assetView->currentFolder()); });
    d->open();
}

void MainWindow::showArchive(bool importMode, const QList<QPair<int, QString>> &items, const QString &file)
{
    auto *d = new ArchiveDialog(m_engine.link(), &m_gh, importMode ? ArchiveDialog::Mode::Import : ArchiveDialog::Mode::Export, this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    if (!items.isEmpty())
        d->addAssets(items);
    if (!file.isEmpty())
        d->openArchive(file);
    // Modeless: assets are dragged into it from the Server panel while it is open.
    d->setModal(false);
    d->show();
    d->raise();
    d->activateWindow();
}

} // namespace obc
