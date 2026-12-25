#include "ControlWindow.h"
#include "help/HelpMenu.h"

#include "ActionCanvas.h"
#include "ActionCommands.h"
#include "ActionForm.h"
#include "AssetPickerDialog.h"
#include "ControlLayout.h"
#include "DragValue.h"
#include "ControlHandoff.h"
#include "DatabaseSession.h"
#include "EnginesDialog.h"
#include "LivePreview.h"
#include "Playlist.h"
#include "PlaylistView.h"
#include "RestDialog.h"
#include "TileFields.h"
#include "AboutDialog.h"
#include "Theme.h"
#include "dialogs/AssetServerDialogs.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QEventLoop>
#include <QTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QRadioButton>
#include <QSpinBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace obc::control {

namespace {
constexpr int kMaxLogRows = 5000;
const char *const kFileFilter = "OBC Control projects (*.obcctl);;All files (*)";
const QList<ActionType> kNewTypes = actionTypes();
} // namespace

ControlWindow::ControlWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setObjectName(QStringLiteral("ControlWindow"));
    help::setHelpId(this, help::id::Control);
    setWindowIcon(theme::icon(QStringLiteral("obc-control")));
    m_pool = new EnginePool(this);
    m_exec = new ControlExecutor(m_pool, this);
    m_live = new LivePreview(m_pool, this);
    m_runner = new PlaylistRunner(m_exec, m_pool, [this] { return &m_project; }, this);
    // The database login uses the editor's settings (server, user, remembered password).
    AssetServerSettings::setSettingsOpener([] { return openSettings(); });
    m_db = new DatabaseSession(this);
    m_dbProjects = new DatabaseProjects(m_db->client(), this);
    {
        auto s = openSettings();
        m_pool->apply(EngineSetup::load(*s));
    }
    m_project = Project::createDefault();
    buildUi();
    buildShortcuts();
    rebuildTabs();
    updateStatus();
    connect(m_pool, &EnginePool::engineStateChanged, this, &ControlWindow::updateStatus);
    connect(m_pool, &EnginePool::setupChanged, this, [this] {
        updateStatus();
        m_form->setChannels(channelNames());
        m_playlists->setChannels(channelNames());
        m_playlists->reload();
        const ChannelDef *p = m_pool->setup().preview();
        for (ActionCanvas *c : std::as_const(m_canvases))
            c->setPreviewChannel(p ? p->name : QString());
        updateVerbActions();
    });
    connect(m_exec, &ControlExecutor::logged, this, &ControlWindow::appendLog);
    connect(m_live, &LivePreview::logged, this, &ControlWindow::appendLog);
    connect(m_live, &LivePreview::status, m_form, &ActionForm::setLiveStatus);
    connect(m_live, &LivePreview::defaultsRead, this, [this](const QString &id, const QJsonObject &defaults) {
        Action *a = m_project.find(id);
        if (!a || defaults.value(QStringLiteral("target")).toString() != liveTarget(*a))
            return; // the action points elsewhere by now
        a->data.insert(QStringLiteral("sceneDefaults"), defaults);
        setDirty();
        syncLinks({id});
        m_form->updateSceneDefaults(id, defaults);
        if (const int t = tabOf(id); t >= 0) {
            QSignalBlocker block(m_canvases[t]);
            m_canvases[t]->setActions(m_project.tabs[t].actions);
        }
    });
    // CT§8: the REST API (off unless enabled in Settings → REST API…).
    m_rest = new RestServer(this, m_exec, m_pool, this);
    connect(m_rest, &RestServer::logged, this, &ControlWindow::appendLog);
    connect(m_rest, &RestServer::runningChanged, this, &ControlWindow::updateRestStatus);
    {
        auto rs = openSettings();
        m_rest->apply(RestSettings::load(*rs));
    }
    updateRestStatus();
    connect(m_db, &DatabaseSession::stateChanged, this, &ControlWindow::updateDatabaseStatus);
    connect(m_db->client(), &gh::AssetServerClient::loginFailed, this, [this](const QString &e) {
        statusBar()->showMessage(QStringLiteral("Database login failed: %1").arg(e), 8000);
    });
    connect(m_exec, &ControlExecutor::finished, this, [this](const QString &id, Verb v, bool ok, const QString &error) {
        if (ok)
            return;
        const Action *a = m_project.find(id);
        statusBar()->showMessage(QStringLiteral("%1 %2 failed: %3").arg(a ? a->name : id, verbName(v), error), 8000);
    });
    auto s = openSettings();
    s->beginGroup(QLatin1String(kSettingsGroup));
    restoreGeometry(s->value(QStringLiteral("window/geometry")).toByteArray());
    restoreState(s->value(QStringLiteral("window/state")).toByteArray());
    const bool onAir = s->value(QStringLiteral("onAir"), false).toBool();
    const bool live = s->value(QStringLiteral("liveEdits"), true).toBool();
    s->endGroup();
    setLiveEdits(live);
    setOnAir(onAir);
    updateTitle();
    updateDatabaseStatus();
    m_db->autoLogin();
}

ControlWindow::~ControlWindow()
{
    // The server stops before the window goes: its runningChanged() and the panel's
    // calls into the host (this window) must not reach a half-destroyed window.
    if (m_rest) {
        disconnect(m_rest, nullptr, this, nullptr);
        delete m_rest;
        m_rest = nullptr;
    }
}

QStringList ControlWindow::channelNames() const
{
    QStringList names;
    for (const ChannelDef &c : m_pool->setup().channels)
        names << c.name;
    return names;
}

void ControlWindow::buildUi()
{
    resize(1200, 760);
    // Menus.
    QMenu *file = menuBar()->addMenu(QStringLiteral("&File"));
    QAction *newAct = file->addAction(theme::icon(QStringLiteral("plus")), QStringLiteral("&New project"), QKeySequence::New, this, [this] {
        if (maybeSave())
            newProject();
    });
    QAction *openAct = file->addAction(theme::icon(QStringLiteral("folder")), QStringLiteral("&Open…"), QKeySequence::Open, this, &ControlWindow::open);
    // Files and database projects, the latest first.
    m_recentMenu = file->addMenu(QStringLiteral("Open &Recent"));
    m_recentMenu->setObjectName(QStringLiteral("recentMenu"));
    QAction *saveAct = file->addAction(theme::icon(QStringLiteral("save")), QStringLiteral("&Save"), QKeySequence::Save, this, &ControlWindow::save);
    file->addAction(theme::icon(QStringLiteral("save-as")), QStringLiteral("Save &As…"), QKeySequence::SaveAs, this, &ControlWindow::saveAs);
    file->addSeparator();
    // Notes C3c: projects in the OBC Database (the editor's login).
    file->addAction(theme::icon(QStringLiteral("database")), QStringLiteral("Open from &Database…"), this, &ControlWindow::openFromDatabaseDialog)
        ->setObjectName(QStringLiteral("openFromDatabase"));
    file->addAction(theme::icon(QStringLiteral("database")), QStringLiteral("Save to Data&base…"), this, &ControlWindow::saveToDatabaseDialog)
        ->setObjectName(QStringLiteral("saveToDatabase"));
    file->addSeparator();
    file->addAction(QStringLiteral("&Quit"), QKeySequence::Quit, this, &QWidget::close);
    rebuildRecentMenu();

    QMenu *actions = menuBar()->addMenu(QStringLiteral("&Actions"));
    m_addMenu = actions->addMenu(theme::icon(QStringLiteral("plus")), QStringLiteral("&New action"));
    for (ActionType t : kNewTypes)
        m_addMenu->addAction(theme::icon(actionIconName(t)), typeTitle(t), this, [this, t] { addAction(t); });
    QAction *dup = actions->addAction(QStringLiteral("D&uplicate"), QKeySequence(Qt::CTRL | Qt::Key_D), this, &ControlWindow::duplicateSelected);
    QAction *dupLinked = actions->addAction(theme::icon(QStringLiteral("chain")), QStringLiteral("Duplicate as &Linked"), this,
                                            [this] { duplicateLinked(selectedId()); });
    dupLinked->setObjectName(QStringLiteral("duplicateLinked"));
    QAction *del = actions->addAction(theme::icon(QStringLiteral("trash")), QStringLiteral("&Delete"), this, &ControlWindow::deleteSelected);
    m_builderOnly << newAct << m_addMenu->menuAction() << dup << dupLinked << del;
    actions->addSeparator();
    // Notes C2.1: Continue and Out have no key and are not on tiles or in the block menu;
    // they stay here, for the selected action.
    for (auto [verb, label, key] : {std::tuple{Verb::Execute, "E&xecute", "Return"}, std::tuple{Verb::Continue, "&Continue", ""},
                                    std::tuple{Verb::Update, "&Update", "Ctrl+U"}, std::tuple{Verb::Out, "&Out", ""},
                                    std::tuple{Verb::Preview, "&Preview", "F9"}}) {
        QString text = QString::fromLatin1(label);
        if (*key)
            text += u'\t' + QString::fromLatin1(key);
        QAction *a = actions->addAction(text);
        a->setObjectName(QStringLiteral("verb:") + verbName(verb));
        const Verb v = verb;
        connect(a, &QAction::triggered, this, [this, v] { trigger(selectedId(), v); });
        m_verbActions.append({v, a});
    }
    connect(actions, &QMenu::aboutToShow, this, &ControlWindow::updateVerbActions);
    actions->addSeparator();
    actions->addAction(theme::icon(QStringLiteral("cleanup")), QStringLiteral("Clean Up All Channels…"), this, &ControlWindow::cleanUpAllChannels)
        ->setObjectName(QStringLiteral("cleanUpAllChannels"));

    QMenu *tabs = menuBar()->addMenu(QStringLiteral("&Tabs"));
    QAction *newTab = tabs->addAction(QStringLiteral("&New tab"), this, &ControlWindow::addTab);
    QAction *renTab = tabs->addAction(QStringLiteral("&Rename tab…"), this, [this] { renameTab(m_tabs->currentIndex()); });
    QAction *delTab = tabs->addAction(QStringLiteral("&Delete tab"), this, [this] { deleteTab(m_tabs->currentIndex()); });
    tabs->addSeparator();
    QAction *sortName = tabs->addAction(QStringLiteral("Sort by &name"), this, [this] { sortTab(m_tabs->currentIndex(), false); });
    QAction *sortType = tabs->addAction(QStringLiteral("Sort by &type"), this, [this] { sortTab(m_tabs->currentIndex(), true); });
    m_builderOnly << newTab << renTab << delTab << sortName << sortType;
    connect(tabs, &QMenu::aboutToShow, this, [this, delTab] { delTab->setEnabled(!m_onAir && m_project.tabs.size() > 1); });

    QMenu *settings = menuBar()->addMenu(QStringLiteral("&Settings"));
    QAction *engines = settings->addAction(theme::icon(QStringLiteral("server")), QStringLiteral("&Renderers && Channels…"), this, &ControlWindow::editEngines);
    // CT§8 and notes C4: the REST API and the web panel share one dialog and one server.
    settings->addAction(QStringLiteral("Remote &Access (REST API, Web Panel)…"), this, &ControlWindow::editRest)
        ->setObjectName(QStringLiteral("restApiAction"));
    m_openWebAction = settings->addAction(QStringLiteral("Open &Web Panel in Browser"), this, [this] {
        const QUrl url(m_rest->webUrl());
        if (urlOpener)
            urlOpener(url);
        else
            QDesktopServices::openUrl(url);
    });
    m_openWebAction->setObjectName(QStringLiteral("openWebPanel"));
    m_openWebAction->setEnabled(false);
    settings->addSeparator();
    // CT§13.2: the keys of the playlist operations.
    settings->addAction(theme::icon(QStringLiteral("playlist")), QStringLiteral("&Playlist Keys…"), this, &ControlWindow::editPlaylistKeys)
        ->setObjectName(QStringLiteral("playlistKeysAction"));
    settings->addSeparator();
    // Whether the next start opens the last project (a file or a database project).
    QAction *reopen = settings->addAction(QStringLiteral("Reopen Last Project at Start"));
    reopen->setObjectName(QStringLiteral("reopenLastAction"));
    reopen->setCheckable(true);
    reopen->setChecked(reopenLastProject());
    connect(reopen, &QAction::toggled, this, [](bool on) { openSettings()->setValue(QStringLiteral("control/reopenLast"), on); });

    // Toolbar.
    QToolBar *tb = addToolBar(QStringLiteral("Main"));
    tb->setObjectName(QStringLiteral("mainToolbar"));
    tb->setMovable(false);
    tb->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tb->addAction(newAct);
    tb->addAction(openAct);
    tb->addAction(saveAct);
    tb->addSeparator();
    tb->addAction(engines);
    tb->addSeparator();
    auto *addButton = new QToolButton;
    addButton->setIcon(theme::icon(QStringLiteral("plus")));
    addButton->setText(QStringLiteral("New action"));
    addButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    addButton->setMenu(m_addMenu);
    addButton->setPopupMode(QToolButton::InstantPopup);
    m_addButton = tb->addWidget(addButton);
    auto *spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);
    m_filter = new QLineEdit;
    m_filter->setPlaceholderText(QStringLiteral("Filter by name"));
    m_filter->setClearButtonEnabled(true);
    m_filter->setMaximumWidth(220);
    tb->addWidget(m_filter);
    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &t) {
        for (ActionCanvas *c : std::as_const(m_canvases))
            c->setFilter(t);
    });
    tb->addSeparator();
    m_onAirAction = tb->addAction(theme::icon(QStringLiteral("onair")), QStringLiteral("On Air"));
    m_onAirAction->setCheckable(true);
    m_onAirAction->setToolTip(QStringLiteral("On Air mode: actions run, the action list cannot be changed (off: Builder mode)"));
    connect(m_onAirAction, &QAction::toggled, this, &ControlWindow::setOnAir);
    // Red while on air, the look of OBC Editor's On Air button (notes C1.4).
    m_onAirButton = qobject_cast<QToolButton *>(tb->widgetForAction(m_onAirAction));
    if (m_onAirButton)
        m_onAirButton->setObjectName(QStringLiteral("onAirButton"));

    // Tabs.
    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(true);
    m_tabs->setMovable(false);
    m_tabs->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tabs->tabBar(), &QTabBar::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int index = m_tabs->tabBar()->tabAt(pos);
        QMenu menu;
        menu.addAction(QStringLiteral("New tab"), this, &ControlWindow::addTab)->setEnabled(!m_onAir);
        if (index >= 0) {
            menu.addAction(QStringLiteral("Rename…"), this, [this, index] { renameTab(index); })->setEnabled(!m_onAir);
            menu.addAction(QStringLiteral("Delete"), this, [this, index] { deleteTab(index); })->setEnabled(!m_onAir && m_project.tabs.size() > 1);
            menu.addSeparator();
            menu.addAction(QStringLiteral("Sort by name"), this, [this, index] { sortTab(index, false); })->setEnabled(!m_onAir);
            menu.addAction(QStringLiteral("Sort by type"), this, [this, index] { sortTab(index, true); })->setEnabled(!m_onAir);
        }
        menu.exec(m_tabs->tabBar()->mapToGlobal(pos));
    });
    connect(m_tabs, &QTabWidget::currentChanged, this, &ControlWindow::onSelectionChanged);
    connect(m_tabs->tabBar(), &QTabBar::tabBarDoubleClicked, this, [this](int i) {
        if (!m_onAir && i >= 0)
            renameTab(i);
    });
    // CT§13: Actions and Playlists, side by side.
    m_main = new QTabWidget;
    m_main->setObjectName(QStringLiteral("mainTabs"));
    m_main->setDocumentMode(true);
    m_main->addTab(m_tabs, theme::icon(QStringLiteral("actions")), QStringLiteral("Actions"));
    m_playlists = new PlaylistView(m_exec, m_pool, m_runner, [this] { return &m_project; });
    m_playlists->setContext(m_db);
    m_playlists->setChannels(channelNames());
    m_main->addTab(m_playlists, theme::icon(QStringLiteral("playlist")), QStringLiteral("Playlists"));
    connect(m_playlists, &PlaylistView::edited, this, [this] { setDirty(); });
    connect(m_playlists, &PlaylistView::statusMessage, this, [this](const QString &t) { statusBar()->showMessage(t, 8000); });
    setCentralWidget(m_main);

    // Action editor.
    m_form = new ActionForm(false);
    m_form->setChannels(channelNames());
    m_form->setContext(m_db, m_pool);
    m_form->setPickExisting([this](const QString &topLevelId) { return pickExisting(topLevelId); });
    m_form->linkCounter = [this](const QString &id) { return links::otherCount(m_project, id); };
    connect(m_form, &ActionForm::unlinkRequested, this, &ControlWindow::unlinkAction);
    connect(m_form, &ActionForm::edited, this, &ControlWindow::onFormEdited);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(m_form);
    m_formDock = new QDockWidget(QStringLiteral("Action editor"));
    m_formDock->setObjectName(QStringLiteral("actionEditorDock"));
    help::setHelpId(m_formDock, help::id::ControlActionEditor);
    m_formDock->setWidget(scroll);
    m_formDock->setMinimumWidth(380);
    addDockWidget(Qt::RightDockWidgetArea, m_formDock);
    // The Playlists tab has its own page editor: the Action editor steps aside meanwhile.
    connect(m_main, &QTabWidget::currentChanged, this, [this] {
        const bool pl = playlistsShown();
        if (pl) {
            if (!m_onAir)
                m_dockBeforePlaylists = !m_formDock->isHidden();
            m_formDock->hide();
        } else if (!m_onAir && m_dockBeforePlaylists) {
            m_formDock->show();
        }
        m_formDock->toggleViewAction()->setEnabled(!m_onAir && !pl);
    });

    // Log.
    m_log = new QTreeWidget;
    m_log->setColumnCount(5);
    m_log->setHeaderLabels({QStringLiteral("Time"), QStringLiteral("Action"), QStringLiteral("Renderer"), QStringLiteral("Command"), QStringLiteral("Reply")});
    m_log->setRootIsDecorated(false);
    m_log->setUniformRowHeights(true);
    m_log->header()->setStretchLastSection(true);
    m_log->setColumnWidth(0, 90);
    m_log->setColumnWidth(1, 160);
    m_log->setColumnWidth(2, 110);
    m_log->setColumnWidth(3, 380);
    m_log->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_log, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu;
        menu.addAction(QStringLiteral("Clear the log"), m_log, &QTreeWidget::clear);
        menu.exec(m_log->viewport()->mapToGlobal(pos));
    });
    m_logDock = new QDockWidget(QStringLiteral("Log"));
    m_logDock->setObjectName(QStringLiteral("logDock"));
    m_logDock->setWidget(m_log);
    help::setHelpId(m_logDock, help::id::ControlLog);
    addDockWidget(Qt::BottomDockWidgetArea, m_logDock);

    QMenu *view = menuBar()->addMenu(QStringLiteral("&View"));
    view->addAction(m_formDock->toggleViewAction());
    view->addAction(m_logDock->toggleViewAction());
    view->addSeparator();
    m_liveAction = view->addAction(QStringLiteral("Show Edits on the Renderer"));
    m_liveAction->setObjectName(QStringLiteral("liveEditsAction"));
    m_liveAction->setCheckable(true);
    m_liveAction->setToolTip(QStringLiteral("Changes in the Action editor are sent at once to the Preview renderer (Program without a Preview channel)"));
    connect(m_liveAction, &QAction::toggled, this, &ControlWindow::setLiveEdits);
    connect(m_form, &ActionForm::liveToggled, this, &ControlWindow::setLiveEdits);

    QMenu *helpMenu = menuBar()->addMenu(QStringLiteral("&Help"));
    help::addHelpActions(helpMenu, help::id::Control);
    helpMenu->addAction(QStringLiteral("&About OBC Control…"), this, [this] { showAboutDialog(this, QStringLiteral("OBC Control")); })
        ->setObjectName(QStringLiteral("aboutAction"));

    // Status bar: one indicator per engine.
    m_engineBar = new QWidget;
    auto *h = new QHBoxLayout(m_engineBar);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(2);
    // The database connection (CT§6): state; the menu logs in or off.
    m_dbButton = new QToolButton;
    m_dbButton->setObjectName(QStringLiteral("databaseIndicator"));
    m_dbButton->setAutoRaise(true);
    m_dbButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_dbButton->setPopupMode(QToolButton::InstantPopup);
    auto *dbMenu = new QMenu(m_dbButton);
    connect(dbMenu, &QMenu::aboutToShow, this, [this, dbMenu] {
        dbMenu->clear();
        if (m_db->isLoggedIn())
            dbMenu->addAction(QStringLiteral("Log Off"), m_db, &DatabaseSession::logOff);
        else
            dbMenu->addAction(QStringLiteral("Log In…"), this, [this] { m_db->showLoginDialog(this); });
        if (AssetServerSettings::load().remember)
            dbMenu->addAction(QStringLiteral("Forget Saved Password"), this, [] { AssetServerSettings::forgetPassword(); });
    });
    m_dbButton->setMenu(dbMenu);
    // The REST API (CT§8): shown only while enabled.
    m_restLabel = new QLabel;
    m_restLabel->setObjectName(QStringLiteral("restIndicator"));
    m_restLabel->setTextFormat(Qt::RichText);
    m_restLabel->hide();
    statusBar()->addPermanentWidget(m_restLabel);
    // Notes C4: the web panel's address while it runs.
    m_webLabel = new QLabel;
    m_webLabel->setObjectName(QStringLiteral("webIndicator"));
    m_webLabel->setTextFormat(Qt::RichText);
    m_webLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_webLabel->hide();
    statusBar()->addPermanentWidget(m_webLabel);
    statusBar()->addPermanentWidget(m_dbButton);
    statusBar()->addPermanentWidget(m_engineBar);
}

void ControlWindow::editRest()
{
    QString state;
    if (m_rest->isRunning())
        state = QStringLiteral("Running on port %1.").arg(m_rest->port());
    else if (!m_rest->error().isEmpty())
        state = QStringLiteral("Not running: %1").arg(m_rest->error());
    else
        state = QStringLiteral("Not running.");
    RestDialog d(m_rest->settings(), state, this);
    if (d.exec() == QDialog::Accepted)
        applyRestSettings(d.settings());
}

void ControlWindow::applyRestSettings(const RestSettings &rs)
{
    {
        auto s = openSettings();
        rs.save(*s);
    }
    if (!m_rest->apply(rs))
        statusBar()->showMessage(QStringLiteral("REST API: %1").arg(m_rest->error()), 8000);
    updateRestStatus();
}

void ControlWindow::updateRestStatus()
{
    if (!m_restLabel)
        return;
    const RestSettings &rs = m_rest->settings();
    const QString where = rs.allInterfaces ? QStringLiteral("all interfaces") : QStringLiteral("127.0.0.1");
    if (!rs.enabled) {
        m_restLabel->hide();
    } else if (m_rest->isRunning()) {
        m_restLabel->setText(QStringLiteral("<span style=\"color:#4cb86a\">●</span> REST :%1").arg(m_rest->port()));
        m_restLabel->setToolTip(QStringLiteral("REST API on %1, port %2%3").arg(where).arg(m_rest->port())
                                    .arg(rs.token.isEmpty() ? QStringLiteral(", no token") : QStringLiteral(", bearer token required")));
        m_restLabel->show();
    } else {
        m_restLabel->setText(QStringLiteral("<span style=\"color:#e0574c\">●</span> REST :%1 failed").arg(rs.port));
        m_restLabel->setToolTip(QStringLiteral("REST API not running: %1").arg(m_rest->error()));
        m_restLabel->show();
    }
    // Notes C4: the web panel's address (selectable, for typing it on a tablet).
    if (!rs.webEnabled) {
        m_webLabel->hide();
    } else if (m_rest->isRunning()) {
        const QString url = m_rest->webUrl();
        m_webLabel->setText(QStringLiteral("<span style=\"color:#4cb86a\">●</span> Web panel %1").arg(url.toHtmlEscaped()));
        m_webLabel->setToolTip(QStringLiteral("Web panel on %1, port %2%3").arg(where).arg(m_rest->port())
                                   .arg(rs.webPasswordProtected ? QStringLiteral(", password protected") : QStringLiteral(", no password")));
        m_webLabel->show();
    } else {
        m_webLabel->setText(QStringLiteral("<span style=\"color:#e0574c\">●</span> Web panel :%1 failed").arg(rs.port));
        m_webLabel->setToolTip(QStringLiteral("Web panel not running: %1").arg(m_rest->error()));
        m_webLabel->show();
    }
    m_openWebAction->setEnabled(m_rest->webRunning());
}

QString ControlWindow::restProjectTitle() const
{
    if (m_dbRef.isValid())
        return m_dbRef.name();
    return m_path.isEmpty() ? QString() : QFileInfo(m_path).completeBaseName();
}

bool ControlWindow::restSetFields(const QString &actionId, const QHash<QString, QString> &values, QString *error)
{
    // Notes C3a: stored like a tile edit (On Air too); nothing is sent here.
    return setFieldsFromRemote(actionId, values, error, false);
}

bool ControlWindow::panelSetFields(const QString &actionId, const QHash<QString, QString> &values, QString *error)
{
    // Notes C4: the web panel's tiles behave like the window's, shown on the renderer.
    return setFieldsFromRemote(actionId, values, error, true);
}

bool ControlWindow::setFieldsFromRemote(const QString &actionId, const QHash<QString, QString> &values, QString *error, bool live)
{
    Action *a = m_project.find(actionId);
    if (!a) {
        if (error)
            *error = QStringLiteral("no such action");
        return false;
    }
    const Action before = *a;
    for (auto it = values.begin(); it != values.end(); ++it)
        setFieldValue(*a, it.key(), it.value());
    if (live)
        m_live->edited(before, *a);
    setDirty();
    syncLinks({actionId});
    if (const int t = tabOf(actionId); t >= 0) {
        QSignalBlocker block(m_canvases[t]);
        m_canvases[t]->setActions(m_project.tabs[t].actions);
    }
    if (m_form->hasAction() && (m_form->action().id == actionId || layout::contains(m_form->action(), actionId)))
        if (const Action *shown = m_project.find(m_form->action().id))
            m_form->setAction(*shown);
    return true;
}

void ControlWindow::buildShortcuts()
{
    // CT§3: with one action selected (the canvas has the focus).
    const auto add = [this](const QKeySequence &seq, std::function<void()> fn) {
        auto *s = new QShortcut(seq, m_tabs);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, fn);
    };
    add(QKeySequence(Qt::Key_Return), [this] { trigger(selectedId(), Verb::Execute); });
    add(QKeySequence(Qt::Key_Enter), [this] { trigger(selectedId(), Verb::Execute); });
    add(QKeySequence(Qt::CTRL | Qt::Key_U), [this] { trigger(selectedId(), Verb::Update); });
    add(QKeySequence(Qt::Key_F9), [this] { trigger(selectedId(), Verb::Preview); });
    add(QKeySequence(QKeySequence::Delete), [this] {
        if (!m_onAir)
            deleteSelected();
    });
}

void ControlWindow::rebuildActionShortcuts()
{
    qDeleteAll(m_actionShortcuts);
    m_actionShortcuts.clear();
    // CT§3: an action's own shortcut = Execute, application-wide while the window has the focus.
    for (const Action *a : m_project.allActions()) {
        if (a->shortcut.isEmpty())
            continue;
        const QKeySequence seq = QKeySequence::fromString(a->shortcut, QKeySequence::PortableText);
        if (seq.isEmpty())
            continue;
        auto *s = new QShortcut(seq, this);
        s->setContext(Qt::WindowShortcut);
        const QString id = a->id;
        connect(s, &QShortcut::activated, this, [this, id] { trigger(id, Verb::Execute); });
        m_actionShortcuts << s;
    }
}

void ControlWindow::showPlaylists(bool on)
{
    m_main->setCurrentWidget(on ? static_cast<QWidget *>(m_playlists) : static_cast<QWidget *>(m_tabs));
}

void ControlWindow::editPlaylistKeys()
{
    PlaylistKeysDialog d(this);
    if (d.exec() == QDialog::Accepted)
        m_playlists->applyKeys();
}

bool ControlWindow::restSetPageFields(const QString &pageId, const QHash<QString, QString> &values, QString *error)
{
    // Stored like a field edit in the page editor (On Air too); nothing is sent here.
    Page *p = m_project.findPage(pageId);
    if (!p) {
        if (error)
            *error = QStringLiteral("no such page");
        return false;
    }
    Action a = p->action();
    for (auto it = values.begin(); it != values.end(); ++it)
        setFieldValue(a, it.key(), it.value());
    p->data = a.data;
    setDirty();
    m_playlists->reload();
    return true;
}

void ControlWindow::restCursorSet(const QString &playlistId, const QString &pageId)
{
    if (Playlist *pl = m_project.playlist(playlistId); pl && pl->page(pageId)) {
        pl->cursor = pageId;
        m_playlists->showCursor(playlistId);
    }
}

void ControlWindow::rebuildTabs()
{
    const int current = m_tabs->currentIndex();
    m_tabs->blockSignals(true);
    while (m_tabs->count() > 0) {
        QWidget *w = m_tabs->widget(0);
        m_tabs->removeTab(0);
        w->deleteLater();
    }
    m_canvases.clear();
    const ChannelDef *pvw = m_pool->setup().preview();
    for (int i = 0; i < m_project.tabs.size(); ++i) {
        auto *canvas = new ActionCanvas(m_exec);
        help::setHelpId(canvas, help::id::ControlCanvas);
        canvas->setPreviewChannel(pvw ? pvw->name : QString());
        canvas->setEditable(!m_onAir);
        canvas->setContextMenuPolicy(Qt::DefaultContextMenu);
        connect(canvas, &ActionCanvas::verbRequested, this, &ControlWindow::trigger);
        connect(canvas, &ActionCanvas::editRequested, this, [this](const QString &id) {
            if (m_onAir)
                return; // On Air: execution only, the editor is hidden
            selectAction(id);
            m_formDock->show();
            m_formDock->raise();
        });
        connect(canvas, &ActionCanvas::menuRequested, this, &ControlWindow::showActionMenu);
        connect(canvas, &ActionCanvas::moveRequested, this, [this](const QString &id, const QString &parent, const QPoint &cell) {
            if (!moveAction(id, parent, cell))
                statusBar()->showMessage(QStringLiteral("No room there: the block would cover another one"), 5000);
        });
        connect(canvas, &ActionCanvas::resizeRequested, this, [this](const QString &id, const QSize &cells) {
            if (!resizeAction(id, cells))
                statusBar()->showMessage(QStringLiteral("No room for that size: the block would cover another one"), 5000);
        });
        connect(canvas, &ActionCanvas::selectionChanged, this, &ControlWindow::onSelectionChanged);
        connect(canvas, &ActionCanvas::fieldEdited, this, &ControlWindow::onTileFieldEdited);
        connect(canvas, &ActionCanvas::fieldCommitted, this, &ControlWindow::onTileFieldCommitted);
        canvas->setDatabase(m_db);
        m_canvases << canvas;
        m_tabs->addTab(canvas, m_project.tabs[i].name);
        canvas->setActions(m_project.tabs[i].actions);
        canvas->setFilter(m_filter->text());
    }
    m_tabs->setCurrentIndex(qBound(0, current, int(m_canvases.size()) - 1));
    m_tabs->blockSignals(false);
    rebuildActionShortcuts();
    updateProjectScenes();
    onSelectionChanged();
    if (m_rest)
        m_rest->projectChanged(); // a new or reloaded project
}

void ControlWindow::refreshCanvas(int tab)
{
    if (tab >= 0 && tab < m_canvases.size())
        m_canvases[tab]->setActions(m_project.tabs[tab].actions);
    rebuildActionShortcuts();
    updateProjectScenes();
}

ActionCanvas *ControlWindow::currentCanvas() const
{
    const int i = m_tabs->currentIndex();
    return i >= 0 && i < m_canvases.size() ? m_canvases[i] : nullptr;
}


QString ControlWindow::selectedId() const
{
    const ActionCanvas *c = currentCanvas();
    return c ? c->selectedId() : QString();
}

void ControlWindow::selectAction(const QString &id)
{
    const int t = tabOf(id);
    if (t < 0 || t >= m_canvases.size())
        return;
    m_tabs->setCurrentIndex(t);
    m_canvases[t]->selectId(id);
    m_canvases[t]->setFocus();
}

int ControlWindow::tabOf(const QString &id) const
{
    for (int t = 0; t < m_project.tabs.size(); ++t)
        if (layout::find(m_project.tabs[t].actions, id))
            return t;
    return -1;
}

int ControlWindow::tabColumns(int tab) const
{
    return tab >= 0 && tab < m_project.tabs.size() ? qMax(layout::kDefaultColumns, layout::columnsUsed(m_project.tabs[tab].actions))
                                                   : layout::kDefaultColumns;
}

void ControlWindow::trigger(const QString &id, Verb v)
{
    if (id.isEmpty())
        return;
    const Action *a = m_project.find(id);
    if (!a)
        return;
    // On Air (notes C1.4): a group member (any depth) runs its whole top-level group.
    if (m_onAir)
        if (const Action *top = m_project.topLevelOf(id))
            a = top;
    if (!supports(*a, v)) {
        if (v != Verb::Update)
            statusBar()->showMessage(QStringLiteral("%1: no %2").arg(a->name, verbName(v)), 4000);
        return;
    }
    if (v == Verb::Preview && !m_pool->setup().preview()) {
        statusBar()->showMessage(QStringLiteral("No Preview channel: set one in Renderers & Channels"), 5000);
        return;
    }
    m_exec->trigger(*a, v);
}

void ControlWindow::updateVerbActions()
{
    const QString id = selectedId();
    const Action *a = id.isEmpty() ? nullptr : m_project.find(id);
    // On Air a group member runs its whole top-level group (trigger()).
    if (a && m_onAir)
        if (const Action *top = m_project.topLevelOf(id))
            a = top;
    for (const auto &[verb, act] : std::as_const(m_verbActions))
        act->setEnabled(a && supports(*a, verb) && (verb != Verb::Preview || m_pool->setup().preview()));
}

void ControlWindow::onSelectionChanged()
{
    updateVerbActions();
    const QString id = selectedId();
    const Action *a = id.isEmpty() ? nullptr : m_project.find(id);
    if (!a) {
        m_form->clear();
        return;
    }
    if (m_form->hasAction() && m_form->action().id == id)
        return; // the same action: keep the form (and the cursor) as it is
    // A group child (selected on its group's block) has no key of its own.
    QString parent;
    const int t = tabOf(id);
    if (t >= 0)
        layout::parentOf(m_project.tabs[t].actions, id, &parent);
    QString top = id;
    if (t >= 0)
        for (const Action &x : m_project.tabs[t].actions)
            if (layout::contains(x, id))
                top = x.id;
    m_form->setChildMode(!parent.isEmpty());
    m_form->setTopLevelId(top == id ? QString() : top);
    m_form->setAction(*a);
}

void ControlWindow::onFormEdited()
{
    const Action edited = m_form->action();
    Action *a = m_project.find(edited.id);
    if (!a)
        return;
    if (m_onAir) {
        m_form->setAction(*a); // On Air: nothing in the project changes
        return;
    }
    const Action before = *a;
    const bool shortcutChanged = a->shortcut != edited.shortcut;
    const int t = tabOf(edited.id);
    // The size fields: refused where the block would cover another one.
    if (t >= 0 && (edited.layout.cols != a->layout.cols || edited.layout.rows != a->layout.rows)) {
        const QSize cells(edited.layout.cols, edited.layout.rows);
        if (!layout::resize(m_project.tabs[t].actions, edited.id, cells)) {
            statusBar()->showMessage(QStringLiteral("No room for that size: the block would cover another one"), 5000);
            m_form->setAction(*m_project.find(edited.id));
            return;
        }
        a = m_project.find(edited.id);
        Action e = edited;
        e.layout = a->layout;
        e.children = a->children;
        *a = e;
    } else {
        *a = edited;
    }
    setDirty();
    if (t >= 0) {
        // New group children get their cells; a group grows for them.
        layout::tidy(m_project.tabs[t].actions, tabColumns(t));
        layout::sortReading(m_project.tabs[t].actions);
        m_canvases[t]->setActions(m_project.tabs[t].actions);
        const Action *now = m_project.find(edited.id);
        if (now && now->toJson() != m_form->action().toJson())
            m_form->setAction(*now); // the form shows the cells tidy() gave
    }
    if (shortcutChanged)
        rebuildActionShortcuts();
    // Notes C3b: linked copies follow (a block turned into a group leaves its link).
    if (Action *now = m_project.find(edited.id); now && !now->link.isEmpty() && !links::canLink(*now)) {
        links::unlink(m_project, edited.id);
        m_form->setAction(*now);
    }
    if (const Action *now = m_project.find(edited.id)) {
        syncLinks(links::changedShared(before, *now));
        if (links::normalise(m_project) && t >= 0) { // a removed group child left a copy alone
            m_canvases[t]->setActions(m_project.tabs[t].actions);
            if (const Action *again = m_project.find(edited.id))
                m_form->setAction(*again);
        }
    }
    updateProjectScenes();
    updateVerbActions(); // a type or an operation decides which verbs the action has
    // Notes C2.1: the change is shown on the renderer (debounced).
    if (const Action *now = m_project.find(edited.id))
        m_live->edited(before, *now);
}

void ControlWindow::onTileFieldEdited(const QString &id, const QString &fieldId, const QString &value)
{
    // Notes C2.1: a field value on a tile may change On Air too (the one exception to
    // "execution only"); it is stored like the editor's and used by the next Execute / Update.
    Action *a = m_project.find(id);
    if (!a)
        return;
    const Action before = *a;
    setFieldValue(*a, fieldId, value);
    const Action after = *a;
    setDirty();
    syncLinks({id}); // notes C3b: the linked copies' tiles follow
    // Shown on the renderer like an edit in the Action editor (notes C2.1, debounced).
    m_live->edited(before, after);
    if (m_form->hasAction() && (m_form->action().id == id || layout::contains(m_form->action(), id))) {
        if (const Action *shown = m_project.find(m_form->action().id))
            m_form->setAction(*shown);
    }
}

void ControlWindow::onTileFieldCommitted(const QString &id)
{
    // Enter in a tile's field: a template that is on air gets the values at once (Update).
    if (m_exec->templateOnAir(m_project, id))
        m_exec->trigger(*m_project.find(id), Verb::Update);
}

void ControlWindow::setLiveEdits(bool on)
{
    m_live->setEnabled(on);
    if (m_liveAction->isChecked() != on) {
        QSignalBlocker b(m_liveAction);
        m_liveAction->setChecked(on);
    }
    m_form->setLiveEnabled(on);
    auto s = openSettings();
    s->setValue(QStringLiteral("control/liveEdits"), on);
}

void ControlWindow::cleanUpAllChannels()
{
    const EngineSetup &setup = m_pool->setup();
    if (setup.channels.isEmpty())
        return;
    QStringList names;
    for (const ChannelDef &c : setup.channels)
        names << c.name;
    const bool yes = confirmCleanup ? confirmCleanup()
                                    : QMessageBox::warning(this, QStringLiteral("Clean up all channels"),
                                                           QStringLiteral("Empty every layer of every renderer of %1 and remove the unused scenes, "
                                                                          "images and other data from their memory?\n\nEvery change made to "
                                                                          "the scenes is lost; what is on air goes off air now.")
                                                               .arg(names.join(QStringLiteral(", "))),
                                                           QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
                                          == QMessageBox::Yes;
    if (!yes)
        return;
    m_exec->cleanUpAllChannels();
}


void ControlWindow::showActionMenu(const QString &id, const QPoint &globalPos)
{
    if (m_onAir)
        return; // notes C2.1: no menu On Air
    QMenu menu;
    const Action *a = id.isEmpty() ? nullptr : m_project.find(id);
    if (a) {
        // Notes C2.1: Continue and Out only in the Actions menu.
        for (Verb v : {Verb::Execute, Verb::Update, Verb::Preview}) {
            if (!supports(*a, v))
                continue;
            QAction *act = menu.addAction(verbName(v), this, [this, id, v] { trigger(id, v); });
            act->setEnabled(v != Verb::Preview || m_pool->setup().preview());
        }
        if (!m_onAir) {
            menu.addSeparator();
            menu.addAction(QStringLiteral("Edit"), this, [this, id] {
                selectAction(id);
                m_formDock->show();
                m_formDock->raise();
            });
            menu.addAction(QStringLiteral("Size…"), this, [this, id] { editSize(id); });
            menu.addAction(QStringLiteral("Duplicate"), this, &ControlWindow::duplicateSelected);
            if (links::canLink(*a))
                menu.addAction(theme::icon(QStringLiteral("chain")), QStringLiteral("Duplicate as linked"), this, [this, id] { duplicateLinked(id); })
                    ->setObjectName(QStringLiteral("menuDuplicateLinked"));
            if (!a->link.isEmpty())
                menu.addAction(QStringLiteral("Unlink"), this, [this, id] { unlinkAction(id); })->setObjectName(QStringLiteral("menuUnlink"));
            menu.addAction(theme::icon(QStringLiteral("trash")), QStringLiteral("Delete"), this, &ControlWindow::deleteSelected);
            QString parent;
            if (const int t = tabOf(id); t >= 0)
                layout::parentOf(m_project.tabs[t].actions, id, &parent);
            if (!parent.isEmpty())
                menu.addAction(QStringLiteral("Move out of group"), this, [this, id] { moveOutOfGroup(id); });
            // Every group of the project (any depth) but its own one and those inside the action.
            QList<const Action *> groups;
            std::function<void(const Action &)> walk = [&](const Action &g) {
                if (g.kind() == ActionType::Group && g.id != parent && !layout::contains(*a, g.id))
                    groups << &g;
                for (const Action &c : g.children)
                    walk(c);
            };
            for (const Tab &t : std::as_const(m_project.tabs))
                for (const Action &x : t.actions)
                    walk(x);
            if (!groups.isEmpty()) {
                QMenu *into = menu.addMenu(theme::icon(QStringLiteral("group")), QStringLiteral("Move into group"));
                for (const Action *g : std::as_const(groups)) {
                    const QString gid = g->id;
                    into->addAction(g->name, this, [this, id, gid] { moveIntoGroup(id, gid); });
                }
            }
        }
    }
    if (!m_onAir) {
        if (a)
            menu.addSeparator();
        QMenu *add = menu.addMenu(theme::icon(QStringLiteral("plus")), QStringLiteral("New action"));
        for (ActionType t : kNewTypes)
            add->addAction(theme::icon(actionIconName(t)), typeTitle(t), this, [this, t] { addAction(t); });
    }
    if (!menu.isEmpty())
        menu.exec(globalPos);
}

void ControlWindow::addAction(ActionType t)
{
    if (m_onAir)
        return;
    int tab = m_tabs->currentIndex();
    if (tab < 0) {
        m_project.tabs.append(Tab{QStringLiteral("Actions"), {}, {}});
        rebuildTabs();
        tab = 0;
    }
    Action a = Action::create(t);
    layout::appendTopLevel(m_project.tabs[tab].actions, a, tabColumns(tab));
    setDirty();
    refreshCanvas(tab);
    selectAction(a.id);
    m_formDock->show();
}

void ControlWindow::deleteSelected()
{
    if (m_onAir)
        return;
    const QString id = selectedId();
    const int tab = tabOf(id);
    if (tab < 0 || id.isEmpty())
        return;
    layout::take(m_project.tabs[tab].actions, id); // a group child too
    setDirty();
    m_form->clear();
    layoutChanged();
}

void ControlWindow::duplicateSelected()
{
    if (m_onAir)
        return;
    const QString id = selectedId();
    const int tab = tabOf(id);
    if (tab < 0 || id.isEmpty())
        return;
    QString parent;
    layout::parentOf(m_project.tabs[tab].actions, id, &parent);
    QList<Action> &list = parent.isEmpty() ? m_project.tabs[tab].actions : layout::find(m_project.tabs[tab].actions, parent)->children;
    const int columns = parent.isEmpty() ? tabColumns(tab) : layout::size(*layout::find(m_project.tabs[tab].actions, parent)).width();
    for (int i = 0; i < list.size(); ++i)
        if (list[i].id == id) {
            Action copy = list[i].duplicate();
            copy.name += QStringLiteral(" copy");
            copy.shortcut.clear(); // one key, one action
            // The first free cell after the original (reading order); in a group: next in its order.
            const QPoint at = layout::firstFree(list, layout::size(copy), columns, QPoint(list[i].layout.col, list[i].layout.row));
            copy.layout.col = at.x();
            copy.layout.row = at.y();
            copy.placed = true;
            list.insert(i + 1, copy);
            layout::tidy(m_project.tabs[tab].actions, tabColumns(tab));
            layout::sortReading(m_project.tabs[tab].actions);
            setDirty();
            layoutChanged();
            selectAction(copy.id);
            return;
        }
}

QString ControlWindow::duplicateLinked(const QString &id)
{
    if (m_onAir || id.isEmpty())
        return {};
    const int tab = tabOf(id);
    if (tab < 0)
        return {};
    QString parent;
    layout::parentOf(m_project.tabs[tab].actions, id, &parent);
    QList<Action> &list = parent.isEmpty() ? m_project.tabs[tab].actions : layout::find(m_project.tabs[tab].actions, parent)->children;
    const int columns = parent.isEmpty() ? tabColumns(tab) : layout::size(*layout::find(m_project.tabs[tab].actions, parent)).width();
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].id != id)
            continue;
        if (!links::canLink(list[i])) {
            statusBar()->showMessage(QStringLiteral("A group cannot be linked; duplicate it, or link its actions"), 5000);
            return {};
        }
        Action copy = links::makeLinkedCopy(list[i]);
        const QPoint at = layout::firstFree(list, layout::size(copy), columns, QPoint(list[i].layout.col, list[i].layout.row));
        copy.layout.col = at.x();
        copy.layout.row = at.y();
        copy.placed = true;
        list.insert(i + 1, copy);
        layout::tidy(m_project.tabs[tab].actions, tabColumns(tab));
        layout::sortReading(m_project.tabs[tab].actions);
        setDirty();
        layoutChanged();
        selectAction(copy.id);
        return copy.id;
    }
    return {};
}

void ControlWindow::unlinkAction(const QString &id)
{
    if (m_onAir)
        return;
    const Action *a = m_project.find(id);
    if (!a || a->link.isEmpty())
        return;
    links::unlink(m_project, id);
    setDirty();
    layoutChanged();
}

void ControlWindow::syncLinks(const QStringList &ids)
{
    QStringList changed;
    for (const QString &id : ids)
        changed << links::propagate(m_project, id);
    if (changed.isEmpty())
        return;
    for (int t = 0; t < m_canvases.size() && t < m_project.tabs.size(); ++t) {
        bool holds = false;
        for (const QString &c : std::as_const(changed))
            holds |= layout::find(m_project.tabs[t].actions, c) != nullptr;
        if (holds) {
            QSignalBlocker block(m_canvases[t]);
            m_canvases[t]->setActions(m_project.tabs[t].actions);
        }
    }
    updateProjectScenes();
    // The editor follows when it shows a copy that changed (not the one being edited).
    if (m_form->hasAction()) {
        const Action &shown = m_form->action();
        bool reload = changed.contains(shown.id);
        if (!reload)
            for (const QString &c : std::as_const(changed))
                reload |= layout::contains(shown, c);
        for (const QString &src : ids)
            reload &= !(shown.id != src && layout::contains(shown, src)); // a group form whose child is being edited
        if (reload)
            if (const Action *now = m_project.find(shown.id))
                m_form->setAction(*now);
    }
}

namespace {
// The name of a new or renamed tab (F1: the tabs' section of the manual).
QString askTabName(QWidget *parent, const QString &title, const QString &name, bool *ok)
{
    QInputDialog d(parent);
    d.setObjectName(QStringLiteral("tabNameDialog"));
    d.setWindowTitle(title);
    d.setLabelText(QStringLiteral("Name"));
    d.setTextValue(name);
    help::setHelpId(&d, help::id::ControlTabs);
    *ok = d.exec() == QDialog::Accepted;
    return d.textValue();
}
} // namespace

void ControlWindow::addTab()
{
    if (m_onAir)
        return;
    bool ok = false;
    const QString name = askTabName(this, QStringLiteral("New tab"), QStringLiteral("Tab %1").arg(m_project.tabs.size() + 1), &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    m_project.tabs.append(Tab{name.trimmed(), {}, {}});
    setDirty();
    rebuildTabs();
    m_tabs->setCurrentIndex(int(m_project.tabs.size()) - 1);
}

void ControlWindow::renameTab(int index)
{
    if (m_onAir || index < 0 || index >= m_project.tabs.size())
        return;
    bool ok = false;
    const QString name = askTabName(this, QStringLiteral("Rename tab"), m_project.tabs[index].name, &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    m_project.tabs[index].name = name.trimmed();
    m_tabs->setTabText(index, name.trimmed());
    setDirty();
}

void ControlWindow::deleteTab(int index)
{
    if (m_onAir || index < 0 || index >= m_project.tabs.size() || m_project.tabs.size() <= 1)
        return;
    if (!m_project.tabs[index].actions.isEmpty()
        && QMessageBox::question(this, QStringLiteral("Delete tab"),
                                 QStringLiteral("Delete the tab \"%1\" and its %2 actions?").arg(m_project.tabs[index].name).arg(m_project.tabs[index].actions.size()))
               != QMessageBox::Yes)
        return;
    m_project.tabs.removeAt(index);
    links::normalise(m_project); // a copy left alone is no longer linked
    setDirty();
    rebuildTabs();
}

void ControlWindow::sortTab(int index, bool byType)
{
    if (m_onAir || index < 0 || index >= m_project.tabs.size())
        return;
    QList<Action> &list = m_project.tabs[index].actions;
    std::stable_sort(list.begin(), list.end(), [byType](const Action &a, const Action &b) {
        if (byType && a.kind() != b.kind())
            return typeTitle(a.kind()) < typeTitle(b.kind());
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    // The tab's blocks are laid out again in that order, as wide as the tab was.
    const int columns = tabColumns(index);
    for (Action &a : list)
        a.placed = false;
    layout::tidy(list, columns);
    layout::sortReading(list);
    setDirty();
    refreshCanvas(index);
}

bool ControlWindow::playlistsShown() const
{
    return m_main && m_main->currentWidget() == m_playlists;
}

void ControlWindow::setOnAir(bool on)
{
    const bool changed = on != m_onAir;
    m_onAir = on;
    // On Air hides the Action editor; leaving it shows the editor as it was (notes C1.4). On the
    // Playlists tab the editor is hidden anyway: what it was before that tab counts.
    if (changed && playlistsShown()) {
        if (on)
            m_formDockWasShown = m_dockBeforePlaylists;
        else
            m_dockBeforePlaylists = m_formDockWasShown;
    } else if (changed && on) {
        m_formDockWasShown = !m_formDock->isHidden();
        m_formDockWidth = m_formDock->width();
        m_formDock->hide();
    } else if (changed) {
        if (m_formDockWasShown) {
            m_formDock->show();
            if (!m_formDock->isFloating() && m_formDockWidth > 0)
                resizeDocks({m_formDock}, {m_formDockWidth}, Qt::Horizontal);
        }
    }
    if (m_onAirAction->isChecked() != on) {
        m_onAirAction->blockSignals(true);
        m_onAirAction->setChecked(on);
        m_onAirAction->blockSignals(false);
    }
    updateModeUi();
}

void ControlWindow::updateModeUi()
{
    for (QAction *a : std::as_const(m_builderOnly))
        a->setEnabled(!m_onAir);
    m_addButton->setVisible(!m_onAir);
    for (ActionCanvas *c : std::as_const(m_canvases))
        c->setEditable(!m_onAir);
    m_form->setOnAir(m_onAir);
    m_playlists->setOnAir(m_onAir);
    m_formDock->toggleViewAction()->setEnabled(!m_onAir && !playlistsShown());
    updateVerbActions();
    m_onAirAction->setText(m_onAir ? QStringLiteral("On Air") : QStringLiteral("Builder"));
    if (m_onAirButton)
        m_onAirButton->setStyleSheet(m_onAir ? theme::onAirButtonStyleSheet() : QString());
    updateTitle();
    if (m_rest)
        m_rest->projectChanged(); // the panel shows the window's mode
}

void ControlWindow::editEngines()
{
    EnginesDialog d(m_pool->setup(), this);
    if (d.exec() != QDialog::Accepted)
        return;
    const EngineSetup s = d.setup();
    {
        auto settings = openSettings();
        s.save(*settings);
    }
    m_pool->apply(s);
}

void ControlWindow::updateStatus()
{
    auto *layout = static_cast<QHBoxLayout *>(m_engineBar->layout());
    const EngineSetup &setup = m_pool->setup();
    // Rebuild when the engine list changed.
    QStringList ids;
    for (const EngineDef &e : setup.engines)
        ids << e.id;
    const QStringList have = m_engineLabels.keys();
    if (QSet<QString>(have.begin(), have.end()) != QSet<QString>(ids.begin(), ids.end())) {
        qDeleteAll(m_engineLabels);
        m_engineLabels.clear();
        for (const EngineDef &e : setup.engines) {
            auto *l = new QLabel;
            l->setTextFormat(Qt::RichText);
            layout->addWidget(l);
            m_engineLabels.insert(e.id, l);
        }
    }
    for (const EngineDef &e : setup.engines) {
        QLabel *l = m_engineLabels.value(e.id);
        const EngineConnection *c = m_pool->connection(e.id);
        const EngineConnection::State st = c ? c->state() : EngineConnection::State::Disabled;
        QString colour, word;
        switch (st) {
        case EngineConnection::State::Connected: colour = QStringLiteral("#4cb86a"); word = QStringLiteral("connected"); break;
        case EngineConnection::State::Connecting: colour = QStringLiteral("#70a5e0"); word = QStringLiteral("connecting"); break;
        case EngineConnection::State::Unreachable: colour = QStringLiteral("#e0574c"); word = QStringLiteral("unreachable, retrying every 3 s"); break;
        case EngineConnection::State::Disabled: colour = QStringLiteral("#6a6e73"); word = QStringLiteral("disabled"); break;
        }
        l->setText(QStringLiteral("<span style=\"color:%1\">●</span> %2").arg(colour, e.name.toHtmlEscaped()));
        QStringList channels;
        for (const ChannelDef &ch : setup.channels)
            if (ch.engines.contains(e.id))
                channels << ch.name;
        QString tip = QStringLiteral("%1 (%2): %3").arg(e.name, e.address(), word);
        if (c && !c->lastError().isEmpty() && st != EngineConnection::State::Connected)
            tip += QStringLiteral("\n") + c->lastError();
        tip += QStringLiteral("\nChannels: ") + (channels.isEmpty() ? QStringLiteral("none") : channels.join(QStringLiteral(", ")));
        l->setToolTip(tip);
    }
}

void ControlWindow::appendLog(const LogEntry &e)
{
    QScrollBar *bar = m_log->verticalScrollBar();
    const bool atEnd = bar->value() >= bar->maximum() - 2;
    auto *it = new QTreeWidgetItem({e.time.toString(QStringLiteral("HH:mm:ss.zzz")), e.action, e.engine.isEmpty() ? e.source : e.engine,
                                    e.command, e.reply});
    it->setToolTip(3, e.command);
    it->setToolTip(4, e.reply);
    if (e.error)
        for (int c = 0; c < 5; ++c)
            it->setForeground(c, QColor(0xf0, 0x8a, 0x80));
    m_log->addTopLevelItem(it);
    while (m_log->topLevelItemCount() > kMaxLogRows)
        delete m_log->takeTopLevelItem(0);
    if (atEnd)
        m_log->scrollToBottom();
}

void ControlWindow::setDirty(bool dirty)
{
    m_dirty = dirty;
    updateTitle();
    // Notes C4: every change of the project reaches the web panel's browsers.
    if (m_rest)
        m_rest->projectChanged();
}

void ControlWindow::updateTitle()
{
    const QString name = m_dbRef.isValid() ? QStringLiteral("%1 (database)").arg(m_dbRef.path)
                         : m_path.isEmpty() ? QStringLiteral("Untitled")
                                            : QFileInfo(m_path).fileName();
    setWindowTitle(QStringLiteral("%1[*] — OBC Control%2").arg(name, m_onAir ? QStringLiteral(" (On Air)") : QString()));
    setWindowModified(m_dirty);
}

void ControlWindow::newProject()
{
    m_project = Project::createDefault();
    m_path.clear();
    m_dbRef = {};
    m_runner->stopAllCarousels();
    m_exec->reset();
    m_form->clear();
    setDirty(false);
    rebuildTabs();
    m_playlists->reload();
}

bool ControlWindow::openProject(const QString &path)
{
    Project p;
    QString error;
    if (!p.load(path, &error)) {
        QMessageBox::warning(this, QStringLiteral("Open project"), QStringLiteral("%1 cannot be opened: %2").arg(path, error));
        return false;
    }
    m_project = p;
    m_path = QFileInfo(path).absoluteFilePath();
    m_dbRef = {};
    m_runner->stopAllCarousels();
    m_exec->reset();
    m_form->clear();
    setDirty(false);
    rebuildTabs();
    m_playlists->reload();
    rememberLastProject();
    return true;
}

void ControlWindow::open()
{
    if (!maybeSave())
        return;
    const QString dir = m_path.isEmpty() ? QString() : QFileInfo(m_path).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open project"), dir, QString::fromLatin1(kFileFilter));
    if (!path.isEmpty())
        openProject(path);
}

bool ControlWindow::save()
{
    if (m_dbRef.isValid())
        return saveToDatabaseAndWait();
    if (m_path.isEmpty())
        return saveAs();
    QString error;
    if (!m_project.save(m_path, &error)) {
        QMessageBox::warning(this, QStringLiteral("Save project"), QStringLiteral("%1 cannot be saved: %2").arg(m_path, error));
        return false;
    }
    setDirty(false);
    rememberLastProject();
    return true;
}

bool ControlWindow::saveAs()
{
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save project"), m_path.isEmpty() ? QStringLiteral("untitled.obcctl") : m_path,
                                                QString::fromLatin1(kFileFilter));
    if (path.isEmpty())
        return false;
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".obcctl");
    m_path = path;
    m_dbRef = {}; // a local file from now on
    return save();
}

// --- projects in the OBC Database (notes C3c) ------------------------------------------------

bool ControlWindow::reopenLastProject()
{
    return openSettings()->value(QStringLiteral("control/reopenLast"), true).toBool();
}

void ControlWindow::rememberLastProject()
{
    // The project opened at the next start: a file (lastProject) or a database project
    // (lastDatabaseProject with its database and user; never a password).
    auto st = openSettings();
    const bool db = m_dbRef.isValid();
    st->setValue(QStringLiteral("control/lastProject"), db ? QString() : m_path);
    st->setValue(QStringLiteral("control/lastDatabaseProject"), db ? m_dbRef.path : QString());
    if (db) {
        const gh::GhServerConfig c = m_db->client()->config();
        st->setValue(QStringLiteral("control/lastDatabaseHost"), c.namingHost);
        st->setValue(QStringLiteral("control/lastDatabasePort"), int(c.namingPort));
        st->setValue(QStringLiteral("control/lastDatabaseName"), c.serverName);
        st->setValue(QStringLiteral("control/lastDatabaseUser"), m_db->client()->userName());
    }
    // Open Recent: this project first, at most kMaxRecent, no duplicates.
    QJsonObject e;
    if (db) {
        const gh::GhServerConfig c = m_db->client()->config();
        e = {{QStringLiteral("kind"), QStringLiteral("db")},
             {QStringLiteral("path"), m_dbRef.path},
             {QStringLiteral("host"), c.namingHost},
             {QStringLiteral("port"), int(c.namingPort)},
             {QStringLiteral("server"), c.serverName},
             {QStringLiteral("user"), m_db->client()->userName()}};
    } else if (!m_path.isEmpty()) {
        e = {{QStringLiteral("kind"), QStringLiteral("file")}, {QStringLiteral("path"), m_path}};
    }
    if (!e.isEmpty()) {
        QList<QJsonObject> list = recentProjects();
        list.erase(std::remove_if(list.begin(), list.end(), [&e](const QJsonObject &o) { return sameRecent(o, e); }), list.end());
        list.prepend(e);
        storeRecentProjects(list.mid(0, kMaxRecent));
    }
}

bool ControlWindow::sameRecent(const QJsonObject &a, const QJsonObject &b)
{
    const auto v = [](const QJsonObject &o, const char *k) { return o.value(QLatin1String(k)).toVariant(); };
    if (v(a, "kind") != v(b, "kind") || v(a, "path") != v(b, "path"))
        return false;
    return a.value(QLatin1String("kind")).toString() != QLatin1String("db")
        || (v(a, "host") == v(b, "host") && v(a, "port") == v(b, "port") && v(a, "server") == v(b, "server"));
}

QList<QJsonObject> ControlWindow::recentProjects()
{
    QList<QJsonObject> list;
    const QStringList raw = openSettings()->value(QStringLiteral("control/recentProjects")).toStringList();
    for (const QString &r : raw) {
        const QJsonObject o = QJsonDocument::fromJson(r.toUtf8()).object();
        if (!o.value(QLatin1String("path")).toString().isEmpty())
            list << o;
    }
    return list;
}

void ControlWindow::storeRecentProjects(const QList<QJsonObject> &list)
{
    QStringList raw;
    for (const QJsonObject &o : list)
        raw << QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    openSettings()->setValue(QStringLiteral("control/recentProjects"), raw);
    rebuildRecentMenu();
}

void ControlWindow::rebuildRecentMenu()
{
    if (!m_recentMenu)
        return;
    m_recentMenu->clear();
    const QList<QJsonObject> list = recentProjects();
    m_recentMenu->setEnabled(!list.isEmpty());
    int n = 0;
    for (const QJsonObject &o : list) {
        const QString path = o.value(QLatin1String("path")).toString();
        const bool db = o.value(QLatin1String("kind")).toString() == QLatin1String("db");
        const QString name = db ? path.mid(path.lastIndexOf(u'/') + 1) : QFileInfo(path).completeBaseName();
        const QString where = db ? QStringLiteral("database %1").arg(path) : QDir::toNativeSeparators(path);
        const QString num = ++n < 10 ? QStringLiteral("&%1 ").arg(n) : QString();
        QAction *a = m_recentMenu->addAction(theme::icon(db ? QStringLiteral("database") : QStringLiteral("folder")),
                                             QStringLiteral("%1%2 — %3").arg(num, QString(name).replace(u'&', QStringLiteral("&&")),
                                                                            QString(where).replace(u'&', QStringLiteral("&&"))));
        a->setToolTip(where);
        connect(a, &QAction::triggered, this, [this, o] { openRecent(o); });
    }
    m_recentMenu->addSeparator();
    m_recentMenu->addAction(QStringLiteral("&Clear Recent Projects"), this, [this] { storeRecentProjects({}); })
        ->setObjectName(QStringLiteral("clearRecent"));
}

void ControlWindow::openRecent(const QJsonObject &o)
{
    const QString path = o.value(QLatin1String("path")).toString();
    if (o.value(QLatin1String("kind")).toString() == QLatin1String("db")) {
        gh::GhServerConfig c;
        c.namingHost = o.value(QLatin1String("host")).toString(c.namingHost);
        c.namingPort = quint16(o.value(QLatin1String("port")).toInt(c.namingPort));
        c.serverName = o.value(QLatin1String("server")).toString(c.serverName);
        openHandedOver(path, c, o.value(QLatin1String("user")).toString()); // asks about unsaved changes first
        return;
    }
    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, QStringLiteral("Open project"), QStringLiteral("%1 no longer exists; it is removed from the list.").arg(path));
        QList<QJsonObject> list = recentProjects();
        list.erase(std::remove_if(list.begin(), list.end(), [&o](const QJsonObject &x) { return sameRecent(x, o); }), list.end());
        storeRecentProjects(list);
        return;
    }
    if (maybeSave())
        openProject(path);
}

bool ControlWindow::openLastDatabaseProject()
{
    auto st = openSettings();
    const QString path = st->value(QStringLiteral("control/lastDatabaseProject")).toString();
    if (path.isEmpty())
        return false;
    gh::GhServerConfig c;
    c.namingHost = st->value(QStringLiteral("control/lastDatabaseHost"), c.namingHost).toString();
    c.namingPort = quint16(st->value(QStringLiteral("control/lastDatabasePort"), int(c.namingPort)).toInt());
    c.serverName = st->value(QStringLiteral("control/lastDatabaseName"), c.serverName).toString();
    const QString user = st->value(QStringLiteral("control/lastDatabaseUser")).toString();
    // Like a project handed over by OBC Editor: the remembered password or the login dialog.
    openHandedOver(path, c, user);
    return true;
}

void ControlWindow::openFromDatabase(const QString &path, DbDone done)
{
    m_dbProjects->open(path, [this, done](const QString &error, DatabaseProjects::Opened o) {
        Project p;
        QString why = error;
        if (why.isEmpty() && !p.fromJson(o.json, &why))
            why = QStringLiteral("%1 is not an OBC Control project: %2").arg(o.ref.path, why);
        if (!why.isEmpty()) {
            statusBar()->showMessage(QStringLiteral("Open from the database failed: %1").arg(why), 8000);
            if (done)
                done(false, why);
            return;
        }
        m_project = p;
        m_path.clear();
        m_dbRef = o.ref;
        m_runner->stopAllCarousels();
        m_exec->reset();
        m_form->clear();
        setDirty(false);
        rebuildTabs();
        m_playlists->reload();
        updateProjectScenes();
        rememberLastProject();
        statusBar()->showMessage(QStringLiteral("Opened %1 from the database (%2)").arg(o.ref.path, o.ref.savedText()), 10000);
        if (done)
            done(true, {});
    });
}

void ControlWindow::saveToDatabase(const QString &path, DbDone done)
{
    saveToDatabaseRun(path, false, std::move(done));
}

void ControlWindow::saveToDatabaseRun(const QString &path, bool force, DbDone done)
{
    const QByteArray json = m_project.toJson();
    QPointer<ControlWindow> self(this);
    m_dbProjects->save(path, json, m_dbRef, force, [self, path, done](const QString &error, DatabaseProjects::Saved s) {
        if (!self)
            return;
        if (!error.isEmpty()) {
            self->statusBar()->showMessage(QStringLiteral("Save to the database failed: %1").arg(error), 8000);
            if (done)
                done(false, error);
            return;
        }
        if (s.conflict || s.exists) {
            const QString question = s.exists
                ? QStringLiteral("A project named \"%1\" is already in %2 (%3). Replace it?").arg(s.current.name(), s.current.folder(), s.current.savedText())
                : QStringLiteral("%1 was changed in the database since you opened it (%2). Save over those changes?").arg(s.current.path, s.current.savedText());
            const bool yes = self->confirmDatabaseOverwrite
                ? self->confirmDatabaseOverwrite(question)
                : QMessageBox::warning(self, QStringLiteral("Save to Database"), question, QMessageBox::Save | QMessageBox::Cancel,
                                       QMessageBox::Cancel) == QMessageBox::Save;
            if (!yes) {
                if (done)
                    done(false, QStringLiteral("cancelled"));
                return;
            }
            self->saveToDatabaseRun(path, true, done);
            return;
        }
        self->m_dbRef = s.ref;
        self->m_path.clear();
        self->setDirty(false);
        self->rememberLastProject();
        self->statusBar()->showMessage(QStringLiteral("Saved to the database: %1").arg(s.ref.path), 6000);
        if (done)
            done(true, {});
    });
}

bool ControlWindow::saveToDatabaseAndWait()
{
    // Save (Ctrl+S) and "save the changes?" answer at once: wait for the database here.
    QEventLoop loop;
    bool ok = false, finished = false;
    QPointer<QEventLoop> guard(&loop);
    QTimer::singleShot(60000, &loop, &QEventLoop::quit);
    saveToDatabase(m_dbRef.path, [&ok, &finished, guard](bool success, const QString &) {
        ok = success;
        finished = true;
        if (guard)
            guard->quit();
    });
    if (!finished)
        loop.exec();
    return ok;
}

void ControlWindow::openFromDatabaseDialog()
{
    if (!maybeSave())
        return;
    QPointer<ControlWindow> self(this);
    m_db->ensureLoggedIn(this, [self](bool ok) {
        if (!ok || !self)
            return;
        self->m_dbProjects->lookupType([self](const QString &error, int type) {
            if (!self)
                return;
            if (!error.isEmpty() || type <= 0) {
                QMessageBox::information(self, QStringLiteral("Open from Database"),
                                         error.isEmpty() ? QStringLiteral("No OBC Control project has been saved to this database yet.") : error);
                return;
            }
            auto *d = new AssetPickerDialog(self->m_db->client(), type, self->m_dbRef.path, self);
            d->setAttribute(Qt::WA_DeleteOnClose);
            d->setWindowTitle(QStringLiteral("Open a project from the database"));
            d->setDetail([self](const QString &path, std::function<void(const QString &)> show) {
                if (self)
                    self->m_dbProjects->info(path, [show](const QString &e, DbProjectRef ref) { show(e.isEmpty() ? ref.savedText() : QString()); });
            });
            connect(d, &QDialog::accepted, self, [self, d] {
                if (self)
                    self->openFromDatabase(d->path());
            });
            d->open();
        });
    });
}

// --- projects handed over by OBC Editor (notes C5) ----------------------------------------------

bool ControlWindow::listenForEditor(QString *error)
{
    if (!m_instance) {
        m_instance = new controlhandoff::InstanceServer(this);
        m_instance->stateProvider = [this] {
            return QJsonObject{{QStringLiteral("project"), m_dbRef.isValid() ? m_dbRef.path : m_path},
                               {QStringLiteral("database"), m_dbRef.isValid()},
                               {QStringLiteral("dirty"), m_dirty}};
        };
        connect(m_instance, &controlhandoff::InstanceServer::openRequested, this,
                [this](const controlhandoff::OpenRequest &r) { openHandedOver(r.path, r.server, r.user); });
    }
    return m_instance->listen(error);
}

void ControlWindow::stopListening()
{
    if (m_instance)
        m_instance->close();
}

void ControlWindow::openHandedOver(const QString &path, const gh::GhServerConfig &server, const QString &user, DbDone done)
{
    if (isMinimized())
        showNormal();
    show();
    raise();
    activateWindow();
    if (!maybeSave()) {
        if (done)
            done(false, QStringLiteral("cancelled"));
        return;
    }
    QPointer<ControlWindow> self(this);
    m_db->ensureLoggedInTo(server, user, this, [self, path, done](bool ok) {
        if (!self)
            return;
        if (!ok) {
            self->statusBar()->showMessage(QStringLiteral("%1 was not opened: not logged in to the database").arg(path), 8000);
            if (done)
                done(false, QStringLiteral("not logged in"));
            return;
        }
        self->openFromDatabase(path, done);
    });
}

void ControlWindow::saveToDatabaseDialog()
{
    QPointer<ControlWindow> self(this);
    m_db->ensureLoggedIn(this, [self](bool ok) {
        if (!ok || !self)
            return;
        self->m_dbProjects->lookupType([self](const QString &, int type) {
            if (!self)
                return;
            QString name = self->m_dbRef.isValid() ? self->m_dbRef.name()
                         : self->m_path.isEmpty() ? QStringLiteral("project")
                                                  : QFileInfo(self->m_path).completeBaseName();
            name.replace(u' ', u'_');
            // Without the type yet nothing is listed (type -1 matches no file).
            auto *d = new AssetPickerDialog(self->m_db->client(), type > 0 ? type : -1, self->m_dbRef.path, self);
            d->setAttribute(Qt::WA_DeleteOnClose);
            d->setWindowTitle(QStringLiteral("Save the project to the database"));
            d->setSaveMode(name);
            connect(d, &QDialog::accepted, self, [self, d] {
                if (self)
                    self->saveToDatabase(d->path());
            });
            d->open();
        });
    });
}

bool ControlWindow::maybeSave()
{
    if (!m_dirty)
        return true;
    const auto answer = saveChangesAnswer
        ? QMessageBox::StandardButton(saveChangesAnswer())
        : QMessageBox::question(this, QStringLiteral("OBC Control"), QStringLiteral("Save the changes to the project?"),
                                QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel)
        return false;
    if (answer == QMessageBox::Save)
        return save();
    return true;
}

void ControlWindow::closeEvent(QCloseEvent *e)
{
    if (!maybeSave()) {
        e->ignore();
        return;
    }
    auto s = openSettings();
    s->beginGroup(QLatin1String(kSettingsGroup));
    s->setValue(QStringLiteral("window/geometry"), saveGeometry());
    // The layout as in Builder mode: On Air's hidden editor is not remembered as closed.
    // Nor the Playlists tab's.
    const bool restoreEditor = (m_onAir && m_formDockWasShown) || (!m_onAir && playlistsShown() && m_dockBeforePlaylists);
    if (restoreEditor)
        m_formDock->show();
    s->setValue(QStringLiteral("window/state"), saveState());
    if (restoreEditor)
        m_formDock->hide();
    s->setValue(QStringLiteral("onAir"), m_onAir);
    s->endGroup();
    e->accept();
}

// --- groups (CT§2 Action Group) -----------------------------------------------------------

namespace {
bool containsId(const Action &a, const QString &id)
{
    if (a.id == id)
        return true;
    for (const Action &c : a.children)
        if (containsId(c, id))
            return true;
    return false;
}
} // namespace

bool ControlWindow::takeTopLevel(const QString &id, Action *out)
{
    for (Tab &t : m_project.tabs)
        for (int i = 0; i < t.actions.size(); ++i)
            if (t.actions[i].id == id) {
                if (out)
                    *out = t.actions[i];
                t.actions.removeAt(i);
                return true;
            }
    return false;
}

bool ControlWindow::moveIntoGroup(const QString &id, const QString &groupId)
{
    if (m_onAir || id.isEmpty() || id == groupId)
        return false;
    const Action *g = m_project.find(groupId);
    const Action *src = m_project.find(id);
    if (!g || g->kind() != ActionType::Group || !src || containsId(*src, groupId))
        return false;
    const int from = tabOf(id), to = tabOf(groupId);
    Action taken;
    if (!layout::take(m_project.tabs[from].actions, id, &taken))
        return false;
    layout::appendToGroup(m_project.tabs[to].actions, groupId, taken);
    const QString groupName = m_project.find(groupId)->name;
    setDirty();
    layoutChanged();
    statusBar()->showMessage(QStringLiteral("\"%1\" moved into the group \"%2\"").arg(taken.name, groupName), 5000);
    return true;
}

bool ControlWindow::moveOutOfGroup(const QString &id)
{
    const int t = tabOf(id);
    QString parent;
    if (m_onAir || t < 0 || !layout::parentOf(m_project.tabs[t].actions, id, &parent) || parent.isEmpty())
        return false;
    Action taken;
    layout::take(m_project.tabs[t].actions, id, &taken);
    layout::appendTopLevel(m_project.tabs[t].actions, taken, tabColumns(t));
    setDirty();
    layoutChanged();
    statusBar()->showMessage(QStringLiteral("\"%1\" moved out of its group").arg(taken.name), 5000);
    return true;
}

bool ControlWindow::moveAction(const QString &id, const QString &parentId, QPoint cell)
{
    const int t = tabOf(id);
    if (m_onAir || t < 0 || (!parentId.isEmpty() && tabOf(parentId) != t))
        return false;
    if (!layout::move(m_project.tabs[t].actions, id, parentId, cell))
        return false;
    setDirty();
    layoutChanged();
    return true;
}

bool ControlWindow::resizeAction(const QString &id, QSize cells)
{
    const int t = tabOf(id);
    if (m_onAir || t < 0 || !layout::resize(m_project.tabs[t].actions, id, cells))
        return false;
    setDirty();
    layoutChanged();
    return true;
}

void ControlWindow::editSize(const QString &id)
{
    const Action *a = m_project.find(id);
    if (m_onAir || !a)
        return;
    QSize cells = layout::size(*a);
    if (sizeChooser) {
        if (!sizeChooser(*a, &cells))
            return;
    } else {
        QDialog d(this);
        d.setWindowTitle(QStringLiteral("Size of \"%1\"").arg(a->name));
        help::setHelpId(&d, help::id::ControlCanvas);
        auto *v = new QVBoxLayout(&d);
        auto *row = new QHBoxLayout;
        auto *cols = new QSpinBox;
        auto *rows = new QSpinBox;
        cols->setRange(1, 64);
        rows->setRange(1, 64);
        cols->setValue(cells.width());
        rows->setValue(cells.height());
        setCountSuffix(cols, QStringLiteral(" column"), QStringLiteral(" columns"));
        setCountSuffix(rows, QStringLiteral(" row"), QStringLiteral(" rows"));
        row->addWidget(cols);
        row->addWidget(new QLabel(QStringLiteral("×")));
        row->addWidget(rows);
        v->addWidget(new QLabel(QStringLiteral("Size in grid cells (a group shows its actions below its own row; those that do not fit are hidden):")));
        v->addLayout(row);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        v->addWidget(box);
        if (d.exec() != QDialog::Accepted)
            return;
        cells = QSize(cols->value(), rows->value());
    }
    if (!resizeAction(id, cells))
        QMessageBox::information(this, QStringLiteral("Size"), QStringLiteral("There is no room for that size: the block would cover another one. Move the blocks next to it first."));
}

void ControlWindow::layoutChanged()
{
    links::normalise(m_project); // after a delete: a copy left alone is no longer linked
    for (int t = 0; t < m_canvases.size() && t < m_project.tabs.size(); ++t) {
        QSignalBlocker block(m_canvases[t]);
        m_canvases[t]->setActions(m_project.tabs[t].actions);
    }
    rebuildActionShortcuts();
    updateProjectScenes();
    // The editor shows the selected action as it is now (a group's children, a moved child's place).
    m_form->clear();
    onSelectionChanged();
}

QList<Action> ControlWindow::pickExisting(const QString &topLevelId)
{
    QList<const Action *> candidates;
    for (const Action *a : m_project.allActions())
        if (a->id != topLevelId)
            candidates << a;
    if (candidates.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Add existing actions"),
                                 QStringLiteral("There is no other action in the project. Use Add to make a new one in the group."));
        return {};
    }
    ExistingChoice choice;
    if (chooser) {
        if (!chooser(candidates, &choice))
            return {};
    } else {
        QDialog d(this);
        d.setWindowTitle(QStringLiteral("Add existing actions to the group"));
        help::setHelpId(&d, help::id::ControlActionGroup);
        auto *v = new QVBoxLayout(&d);
        v->addWidget(new QLabel(QStringLiteral("Actions of the project (a group holds its own actions):")));
        auto *list = new QListWidget;
        list->setSelectionMode(QAbstractItemView::ExtendedSelection);
        for (const Action *a : std::as_const(candidates)) {
            QString tab;
            for (const Tab &t : std::as_const(m_project.tabs))
                for (const Action &x : t.actions)
                    if (x.id == a->id)
                        tab = t.name;
            auto *it = new QListWidgetItem(QStringLiteral("%1  (%2, tab %3)").arg(a->name, typeTitle(a->kind()), tab), list);
            it->setData(Qt::UserRole, a->id);
        }
        v->addWidget(list, 1);
        auto *move = new QRadioButton(QStringLiteral("Move into the group (the tile leaves its tab)"));
        auto *copy = new QRadioButton(QStringLiteral("Copy into the group (the action stays where it is)"));
        move->setChecked(true);
        v->addWidget(move);
        v->addWidget(copy);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        connect(list, &QListWidget::itemDoubleClicked, &d, &QDialog::accept);
        v->addWidget(box);
        d.resize(420, 380);
        if (d.exec() != QDialog::Accepted)
            return {};
        for (QListWidgetItem *it : list->selectedItems())
            choice.ids << it->data(Qt::UserRole).toString();
        choice.copy = copy->isChecked();
    }
    QList<Action> out;
    bool moved = false;
    // In the order of the project, not of the clicks.
    for (const Action *a : std::as_const(candidates)) {
        if (!choice.ids.contains(a->id))
            continue;
        if (choice.copy) {
            Action c = a->duplicate();
            out << c;
        } else {
            out << *a;
        }
    }
    if (!choice.copy)
        for (const Action &a : std::as_const(out))
            moved |= takeTopLevel(a.id, nullptr);
    for (Action &a : out)
        a.placed = false; // a cell in the group, given when the group takes it
    if (moved) {
        setDirty();
        for (int t = 0; t < m_canvases.size(); ++t) {
            QSignalBlocker block(m_canvases[t]);
            m_canvases[t]->setActions(m_project.tabs[t].actions);
        }
        rebuildActionShortcuts();
    }
    return out;
}

void ControlWindow::updateProjectScenes()
{
    QList<QPair<QString, QString>> scenes;
    QSet<QString> seen;
    std::function<void(const Action &)> walk = [&](const Action &a) {
        if (a.kind() == ActionType::SceneLoader || a.kind() == ActionType::Template) {
            const QString scene = a.str("scene").trimmed();
            if (!scene.isEmpty() && !seen.contains(scene)) {
                seen.insert(scene);
                scenes << qMakePair(a.name, scene);
            }
        }
        for (const Action &c : a.children)
            walk(c);
    };
    for (const Tab &t : std::as_const(m_project.tabs))
        for (const Action &a : t.actions)
            walk(a);
    m_form->setProjectScenes(scenes);
}

void ControlWindow::updateDatabaseStatus()
{
    const bool in = m_db->isLoggedIn();
    m_dbButton->setIcon(theme::icon(in ? QStringLiteral("database-ok") : QStringLiteral("database-off")));
    m_dbButton->setText(QStringLiteral("Database: %1").arg(m_db->stateText()));
    m_dbButton->setToolTip(in ? QStringLiteral("OBC Database: scenes are chosen from it with the … buttons")
                              : QStringLiteral("OBC Database: not logged in — the … buttons log in; scene paths can be typed without it"));
}

} // namespace obc::control
