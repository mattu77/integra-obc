#pragma once

#include <functional>
#include "assets/AssetItemsModel.h"
#include "assets/ServerTreeModel.h"
#include "gh/AssetServerClient.h"

#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QListView;
class QListWidget;
class QSlider;
class QStackedWidget;
class QToolButton;
class QTreeView;
class QMenu;
class QTimer;

namespace obc {

class AssetPropertiesPanel;

// Asset server browser: server tree, saved searches, type tabs, search,
// thumbnail grid, properties side panel.
class AssetViewDock : public QWidget
{
    Q_OBJECT
public:
    explicit AssetViewDock(gh::AssetServerClient *client, QWidget *parent = nullptr);
    ~AssetViewDock() override;

    gh::GhUuid currentFolder() const { return m_folder; }
    QString currentFolderPath() const { return m_folderPath; }
    // Reveals and selects a folder by path ("/a/b"); `done` gets success.
    void selectFolderPath(const QString &path, std::function<void(bool)> done = {});
    // Shows the folder that holds asset `id` and selects it in the grid (the
    // slot "double-click to locate" of the property editors); `done` gets success.
    void revealAsset(const gh::GhUuid &id, std::function<void(bool)> done = {});
    ServerTreeModel *treeModel() const { return m_treeModel; }
    AssetItemsModel *itemsModel() const { return m_items; }
    AssetFilterProxy *proxy() const { return m_proxy; }
    QListView *grid() const { return m_grid; }
    // Enables exactly the given type tab letters (empty = all); for tests/CLI.
    void setTypeTabs(const QStringList &letters);
    int visibleCount() const;
    // M6: the selected grid items (archive export, ui/editor-m6.md §8.1).
    QList<DraggedAsset> selectedAssets() const;
    // Which asset types (ObjectType::Geometry, ObjectType::Scene) "Export…" is offered for.
    void setExportFilter(std::function<bool(int type)> filter) { m_exportFilter = std::move(filter); }
    // Deletes the links of these items from their folders after a confirmation
    // (Delete key, context menu, and items dropped on the Scene Tree trash).
    void deleteAssets(const QList<DraggedAsset> &items);

    // After a material was saved into `folder`: refresh the tree and the shown list.
    void assetSaved(const gh::GhUuid &folder);
    // A file of `type` named `name` in `folder` (null id when none).
    void findFile(const gh::GhUuid &folder, const QString &name, int type, std::function<void(gh::GhUuid)> done);

signals:
    void openSceneRequested(const QString &uuid, const QString &name);
    // An OBC Control project activated (double-click, Enter, context menu): the editor
    // asks whether to open it in OBC Control (specs/ui/editor-m6.md §2.9).
    void controlProjectOpenRequested(const obc::DraggedAsset &asset);
    // A double-clicked file that is not a scene or a project (MainWindow adds it to the scene).
    void addToSceneRequested(const obc::DraggedAsset &asset);
    void loginRequested();
    void statusMessage(const QString &text, int timeoutMs);
    void errorMessage(const QString &text);
    void folderShown(const obc::gh::GhUuid &folder, const QString &path, int count);
    // M6 context-menu actions (ui/editor-m6.md §2.4, §8.1).
    void createSceneRequested(const QString &folderPath);
    void addToArchiveRequested(const QList<obc::DraggedAsset> &items);
    // Export… on a selection of images only (specs/protocol/image-export.md §7).
    void geometrySaveRequested(const obc::gh::GhUuid &folder, const QString &folderPath, const QString &scene, int handle);
    // Files from the file manager dropped on a folder (tree) or the shown folder (grid).
    void filesDropped(const obc::gh::GhUuid &folder, const QString &folderPath, const QStringList &files);
    void exportImagesRequested(const QList<obc::DraggedAsset> &items);
    // Geometries (→ OBJ) or scenes (→ FBX), one type per request; only when the export
    // filter admits the type (OBC renderers).
    void exportAssetsRequested(const QList<obc::DraggedAsset> &items);
    // A Scene Tree material icon dropped on a folder (tree) or the shown folder (grid).
    void materialSaveRequested(const obc::gh::GhUuid &folder, const QString &folderPath, const QString &scene,
                               int handle, bool definition);

private:
    void buildUi();
    QWidget *buildLeft(QWidget *parent);
    QWidget *buildRight(QWidget *parent);
    void onLoggedIn();
    void onLoggedOut();
    void showFolder(const gh::GhUuid &id, const QString &path);
    void reloadFiles();
    void scheduleReload();
    void updateStatus();
    void updateTypeFilter();
    void onTypeTabClicked(int i);
    void refreshTypeAvailability();
    void checkUnknownTypes();
    void runSearch(const QString &text);
    void leaveSearch();
    void onActivated(const QModelIndex &proxyIndex);
    void treeContextMenu(const QPoint &pos);
    void gridContextMenu(const QPoint &pos);
    QList<int> selectedRows() const; // source rows
    void createFolder(const gh::GhUuid &parent);
    void deleteFolder(const QModelIndex &idx);
    void renameSelected();
    void deleteSelected();
    bool canExport(const QList<DraggedAsset> &items) const;
    void exportSelected(); // images, or geometries / scenes the export filter admits; otherwise nothing
    void duplicateSelected();
    void checkOutSelected(bool out);
    void copySelectedIds(bool paths);
    void showProperties(bool on);
    void updateProperties();
    void onAssetsDropped(const gh::GhUuid &folder, const QList<DraggedAsset> &items, Qt::DropAction action);
    void setIconSize(int px);
    void setListMode(bool on);
    void addHistory(const QString &path);
    void rebuildBookmarkMenu();
    void rebuildHistoryMenu();
    void saveSearches();
    void loadSearches();
    void handleFolderChanged(const gh::GhUuid &folder, int what);
    void handleFileChanged(const gh::GhUuid &id, int what);
    void handleDbEvent(const gh::GhUuid &a, const gh::GhUuid &b, const gh::GhUuid &c, int event);
    bool eventFilter(QObject *o, QEvent *e) override;

    gh::AssetServerClient *m_client;
    ServerTreeModel *m_treeModel = nullptr;
    AssetItemsModel *m_items = nullptr;
    AssetFilterProxy *m_proxy = nullptr;
    AssetTileDelegate *m_delegate = nullptr;

    QTreeView *m_tree = nullptr;
    QListWidget *m_saved = nullptr;
    QList<QToolButton *> m_typeButtons;
    QToolButton *m_sortButton = nullptr;
    QToolButton *m_propsButton = nullptr;
    QToolButton *m_bookmarks = nullptr;
    QToolButton *m_history = nullptr;
    QToolButton *m_lastResults = nullptr;
    QToolButton *m_viewButton = nullptr;
    QMenu *m_bookmarkMenu = nullptr;
    QMenu *m_historyMenu = nullptr;
    QLineEdit *m_search = nullptr;
    QLineEdit *m_filter = nullptr;
    QSlider *m_slider = nullptr;
    QLabel *m_count = nullptr;
    QWidget *m_resultBar = nullptr;
    QLabel *m_resultLabel = nullptr;
    QStackedWidget *m_stack = nullptr;
    QLabel *m_offlineLabel = nullptr;
    QListView *m_grid = nullptr;
    AssetPropertiesPanel *m_props = nullptr;
    QTimer *m_reloadTimer = nullptr;

    gh::GhUuid m_folder;
    QString m_folderPath;
    std::function<bool(int)> m_exportFilter;
    int m_folderGeneration = 0;
    gh::GhUuid m_pendingReveal; // selected once its folder's list arrives
    bool selectFileInGrid(const gh::GhUuid &id);
    bool m_explicitSelection = false; // a folder was requested; don't restore the last one
    QString m_lastSearch;
    QList<gh::SearchHit> m_lastHits;
    QStringList m_savedSearches;
    QSet<int> m_typesChecked; // unknown type ids the database's types were read again for
};

} // namespace obc
