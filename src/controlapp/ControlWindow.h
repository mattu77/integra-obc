// OBC Control's main window (specs/control/README.md CT§6): toolbar (project, Engines
// & Channels, new actions, Builder ↔ On Air), tabs of action canvases, the Action
// editor dock, the log dock and the status bar with one indicator per engine;
// the keyboard shortcuts of CT§3.
#pragma once

#include "ControlExecutor.h"
#include "ControlProject.h"
#include "DatabaseProjects.h"
#include "RestServer.h"

#include <QHash>
#include <QPoint>
#include <QSize>

#include <functional>
#include <QJsonObject>
#include <QMainWindow>

class QAction;
class QDockWidget;
class QLabel;
class QLineEdit;
class QMenu;
class QShortcut;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QUrl;

namespace obc::controlhandoff {
class InstanceServer;
}

namespace obc::control {

class ActionCanvas;
class ActionForm;
class DatabaseSession;
class LivePreview;
class PlaylistRunner;
class PlaylistView;

class ControlWindow : public QMainWindow, public RestHost
{
    Q_OBJECT
public:
    explicit ControlWindow(QWidget *parent = nullptr);
    ~ControlWindow() override;

    bool openProject(const QString &path);
    void newProject();
    bool isOnAir() const { return m_onAir; }
    // On Air (CT§6, notes C1.4): execution only. Nothing in the project can be changed,
    // the Action editor is hidden (shown again as it was when leaving), the On Air
    // button is red, and a group member's verbs run its whole top-level group.
    void setOnAir(bool on);
    QDockWidget *formDock() const { return m_formDock; }
    QToolButton *onAirButton() const { return m_onAirButton; }

    // For tests and the shortcuts: the selected top-level action of the current tab.
    QString selectedId() const;
    void selectAction(const QString &id);
    // The verbs of the Actions menu (Execute, Continue, Update, Out, Preview) are enabled
    // only for a selected action that has them (Preview: with a Preview channel too).
    void updateVerbActions();
    void trigger(const QString &id, Verb v);
    EnginePool *pool() const { return m_pool; }
    ControlExecutor *executor() const { return m_exec; }
    const Project &project() const { return m_project; }
    ActionForm *form() const { return m_form; }
    DatabaseSession *database() const { return m_db; }
    QToolButton *databaseIndicator() const { return m_dbButton; }
    // Notes C2.1: editor changes shown on the renderer (View → Show edits on the renderer).
    LivePreview *livePreview() const { return m_live; }
    QString projectPath() const { return m_path; }
    void setLiveEdits(bool on);
    // At start-up: opens the last project when it was a database project (false: none).
    bool openLastDatabaseProject();
    // Settings → Reopen Last Project at Start (on by default).
    static bool reopenLastProject();
    // File → Open Recent: files and database projects ({kind file|db, path, host, port,
    // server, user}; never a password), the latest first.
    static QList<QJsonObject> recentProjects();
    void openRecent(const QJsonObject &entry);
    static constexpr int kMaxRecent = 10;
    // Actions → Clean Up All Channels…: the Cleanup Renderer commands on every channel.
    // Asks first; tests answer through `confirmCleanup`.
    void cleanUpAllChannels();
    std::function<bool()> confirmCleanup;

    // Projects in the OBC Database (notes C3c). File → Open from Database… / Save to
    // Database… use these after their dialogs; tests call them directly. `done(ok, error)`.
    // A project from the database is saved there again by Save (Ctrl+S); Save As… saves
    // a local file instead. Saving over a file changed by someone else since it was
    // opened, or over another project of that name, asks `confirmDatabaseOverwrite`.
    using DbDone = std::function<void(bool ok, const QString &error)>;
    void openFromDatabase(const QString &path, DbDone done = {});
    void saveToDatabase(const QString &path, DbDone done = {});
    const DbProjectRef &databaseProject() const { return m_dbRef; }
    DatabaseProjects *databaseProjects() const { return m_dbProjects; }
    std::function<bool(const QString &question)> confirmDatabaseOverwrite;

    // Notes C5: a project of the OBC Database handed over by OBC Editor (its local
    // socket, or `obc-control --open-db`): the window comes up, the unsaved-changes
    // question as for Open, the login to that database (DatabaseSession::ensureLoggedInTo),
    // then openFromDatabase(). `done(ok, error)`.
    void openHandedOver(const QString &path, const gh::GhServerConfig &server, const QString &user, DbDone done = {});
    // Listens for OBC Editor's requests (controlhandoff::InstanceServer); false when
    // another OBC Control of this user and settings already does.
    bool listenForEditor(QString *error = nullptr);
    void stopListening();
    // "Save the changes to the project?" — tests answer it (Save / Discard / Cancel).
    std::function<int()> saveChangesAnswer;

    // Settings → Remote Access… (CT§8, notes C3a, C4): the REST API and the web panel;
    // stores the settings (group `control`) and starts / stops the server; the status bar
    // shows it (or the port error) and the web panel's address.
    RestServer *restServer() const { return m_rest; }
    void applyRestSettings(const RestSettings &s);
    QLabel *restIndicator() const { return m_restLabel; }
    QLabel *webIndicator() const { return m_webLabel; }
    // Settings → Open Web Panel in Browser: opens webUrl() (tests replace the opener so
    // that no browser starts).
    std::function<void(const QUrl &)> urlOpener;

    // RestHost: the REST API reads the project and stores field values like a tile edit.
    const Project &restProject() const override { return m_project; }
    QString restProjectTitle() const override;
    bool restOnAir() const override { return m_onAir; }
    bool restSetFields(const QString &actionId, const QHash<QString, QString> &values, QString *error) override;
    bool panelSetFields(const QString &actionId, const QHash<QString, QString> &values, QString *error) override;
    // CT§13.5: the playlists over REST.
    PlaylistRunner *restPlaylists() override { return m_runner; }
    bool restSetPageFields(const QString &pageId, const QHash<QString, QString> &values, QString *error) override;
    void restCursorSet(const QString &playlistId, const QString &pageId) override;

    // CT§13: the Actions / Playlists tabs of the window; the Playlists tab and its runner.
    QTabWidget *mainTabs() const { return m_main; }
    PlaylistView *playlistView() const { return m_playlists; }
    PlaylistRunner *playlistRunner() const { return m_runner; }
    void showPlaylists(bool on);
    // Settings → Playlist Keys….
    void editPlaylistKeys();

    // Moves the action `id` (any depth, any tab) into the group `groupId` as its last
    // action, at the group's first free cell (the group grows when it is full); false
    // when that is not possible (the same action, a group into itself, On Air).
    bool moveIntoGroup(const QString &id, const QString &groupId);
    // Notes C3b: a linked copy of `id` (not a group) at the first free cell after it, in
    // the same group or tab; returns the copy's id ("" = refused: On Air, a group).
    QString duplicateLinked(const QString &id);
    // Takes `id` out of its link (the others stay linked; one left = unlinked).
    void unlinkAction(const QString &id);
    // Takes the group child `id` out of its group to the first free cell of its tab.
    bool moveOutOfGroup(const QString &id);
    // CT§6 canvas (notes C1.2): moves `id` to `cell` of the grid of `parentId` ("" = the
    // tab; a group = its inner grid) / resizes it in cells. Refused (false, nothing
    // changes) where it would overlap another block, and in On Air mode.
    bool moveAction(const QString &id, const QString &parentId, QPoint cell);
    bool resizeAction(const QString &id, QSize cells);
    // The canvas of a tab (tests).
    ActionCanvas *canvas(int tab) const { return tab >= 0 && tab < m_canvases.size() ? m_canvases[tab] : nullptr; }
    // The "Size…" dialog's answer; tests set it to answer without the dialog.
    std::function<bool(const Action &a, QSize *cells)> sizeChooser;
    // "Add existing…" of the group editor: the actions chosen in the dialog, taken out
    // of their tab (move) or copied. Tests set `chooser` to answer without the dialog.
    struct ExistingChoice {
        QStringList ids;
        bool copy = false;
    };
    std::function<bool(const QList<const Action *> &candidates, ExistingChoice *choice)> chooser;

    // The pictures of the user manual (`obc-control --doc-shots <dir>`, ControlDocShots.cpp):
    // a neutral sample project on a renderer stand-in of this process, the window, its
    // menus, editor pages and dialogs grabbed by Qt (never a screen capture). Quits the
    // application when done (exit code 0, 1 when a picture failed).
    void runDocShots(const QString &dir);

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    void rememberLastProject();
    static bool sameRecent(const QJsonObject &a, const QJsonObject &b);
    void storeRecentProjects(const QList<QJsonObject> &list);
    void rebuildRecentMenu();
    QMenu *m_recentMenu = nullptr;
    bool setFieldsFromRemote(const QString &actionId, const QHash<QString, QString> &values, QString *error, bool live);
    void buildUi();
    void buildShortcuts();
    void rebuildTabs();
    void refreshCanvas(int tab);
    void rebuildActionShortcuts();
    void updateTitle();
    void updateStatus();
    void updateModeUi();
    void setDirty(bool dirty = true);
    bool maybeSave();
    bool save();
    bool saveAs();
    void open();
    void openFromDatabaseDialog();
    void saveToDatabaseDialog();
    bool saveToDatabaseAndWait();
    void saveToDatabaseRun(const QString &path, bool force, DbDone done);
    void editEngines();
    void editRest();
    void updateRestStatus();
    void addAction(ActionType t);
    void deleteSelected();
    void duplicateSelected();
    // Linked copies (notes C3b): the shared part of `ids` written into their other
    // copies, the tiles and the editor refreshed.
    void syncLinks(const QStringList &ids);
    void addTab();
    void renameTab(int index);
    void deleteTab(int index);
    void sortTab(int index, bool byType);
    void onSelectionChanged();
    void onFormEdited();
    void onTileFieldEdited(const QString &id, const QString &fieldId, const QString &value);
    void onTileFieldCommitted(const QString &id);
    void editSize(const QString &id);
    int tabOf(const QString &id) const; // the tab holding `id` at any depth, -1 = none
    void layoutChanged();                // after a change of the tree: canvases, keys, editor
    void showActionMenu(const QString &id, const QPoint &globalPos);
    void appendLog(const LogEntry &e);
    ActionCanvas *currentCanvas() const;
    QStringList channelNames() const;
    QList<Action> pickExisting(const QString &topLevelId);
    void updateProjectScenes();
    void updateDatabaseStatus();
    bool takeTopLevel(const QString &id, Action *out);
    int tabColumns(int tab) const;

    Project m_project;
    QString m_path;
    bool m_dirty = false;
    bool m_onAir = false;
    EnginePool *m_pool = nullptr;
    DatabaseSession *m_db = nullptr;
    QToolButton *m_dbButton = nullptr;
    ControlExecutor *m_exec = nullptr;
    LivePreview *m_live = nullptr;
    RestServer *m_rest = nullptr;
    DatabaseProjects *m_dbProjects = nullptr;
    DbProjectRef m_dbRef; // the project's file in the database (else m_path or untitled)
    controlhandoff::InstanceServer *m_instance = nullptr;
    QLabel *m_restLabel = nullptr;
    QLabel *m_webLabel = nullptr;
    QAction *m_openWebAction = nullptr;
    QAction *m_liveAction = nullptr;

    QTabWidget *m_main = nullptr; // Actions | Playlists
    QTabWidget *m_tabs = nullptr;
    PlaylistRunner *m_runner = nullptr;
    PlaylistView *m_playlists = nullptr;
    QList<ActionCanvas *> m_canvases;
    ActionForm *m_form = nullptr;
    QDockWidget *m_formDock = nullptr;
    QDockWidget *m_logDock = nullptr;
    QTreeWidget *m_log = nullptr;
    QLineEdit *m_filter = nullptr;
    QWidget *m_engineBar = nullptr;
    QHash<QString, QLabel *> m_engineLabels;
    QList<QShortcut *> m_actionShortcuts;
    QAction *m_onAirAction = nullptr;
    QToolButton *m_onAirButton = nullptr; // red while on air
    bool m_formDockWasShown = true;       // the Action editor before On Air hid it
    bool m_dockBeforePlaylists = true;    // the Action editor before the Playlists tab hid it
    bool playlistsShown() const;
    int m_formDockWidth = 0;
    QMenu *m_addMenu = nullptr;
    QAction *m_addButton = nullptr;
    QList<QAction *> m_builderOnly; // disabled in On Air mode
    QList<QPair<Verb, QAction *>> m_verbActions; // the Actions menu's verbs
};

} // namespace obc::control
