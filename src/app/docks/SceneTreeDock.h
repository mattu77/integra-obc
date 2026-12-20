// Scene Tree panel (specs/ui/scene-tree.md). The engine traffic for every
// action goes through SceneSession (specs/protocol/scene-tree-commands.md).
#pragma once

#include "model/SceneTree.h"
#include "model/TreeCommands.h"

#include <QColor>
#include <QPointer>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeView>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QFrame;

namespace obc {

class EngineIconCache;
class SceneSession;
class PluginOverlay;

// Geometry of one row (all rects in view-viewport coordinates).
struct SceneTreeRowLayout {
    QRect box;        // the rounded row box
    QRect strip;      // colour-label strip
    QRect eye;
    QRect lock;
    QRect cluster;    // icon cluster (transformation + properties)
    QList<QRect> icons; // one per TreeItem, same order as the row's items
    QRect plus;
    QRect name;
};

class SceneTreeDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    SceneTreeDelegate(EngineIconCache *icons, QObject *parent = nullptr);

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &index) const override;
    SceneTreeRowLayout layout(const QStyleOptionViewItem &opt, const QModelIndex &index) const;

    void setColors(const QList<QColor> &colors) { m_colors = colors; }
    void setHighlightCompleteContainer(bool on) { m_highlightComplete = on; }
    void setDropTarget(int handle) { m_dropTarget = handle; } // outline for property / plugin drops

    static constexpr int kRowHeight = 36; // 32 px box + 4 px gap
    static constexpr int kIconCell = 26;
    // The picture of a property item: the renderer's icon (class or object), else our own.
    QPixmap iconFor(const TreeItem &item, int px) const;

private:
    EngineIconCache *m_icons = nullptr;
    QList<QColor> m_colors;
    bool m_highlightComplete = false;
    int m_dropTarget = 0;
};

// The tree itself: hit zones, selection (primary first), drag and drop with
// drop-zone indicators, inline rename, keyboard.
class SceneTreeView : public QTreeView
{
    Q_OBJECT
public:
    enum class Zone { None, Eye, Lock, Icon, Plus, Name, Box, RightOfBox, Branch };
    struct Hit {
        Zone zone = Zone::None;
        QModelIndex index;
        int item = -1; // TreeItem index for Zone::Icon
    };

    SceneTreeView(SceneSession *session, SceneTreeModel *model, SceneTreeDelegate *delegate, QWidget *parent = nullptr);

    Hit hitTest(const QPoint &viewportPos) const;
    void applySelection(const QList<int> &handles, bool reveal);
    void applyExpansion();
    void startRename(int handle, const QList<int> &handles = {});
    QList<int> selectedHandles() const; // primary first
    int handleAt(const QModelIndex &i) const;
    void moveCurrent(int delta, bool toEnd = false);

signals:
    void overlayRequested(int handle);
    void propertyClicked(int handle, const obc::TreeItem &item);
    void contextMenuForRow(int handle, const QPoint &globalPos);
    // A right click on a property icon (ui/scene-tree.md §3.2: the property's own menu).
    void contextMenuForProperty(int handle, const obc::TreeItem &item, const QPoint &globalPos);
    void assetDropped(int targetHandle, const QByteArray &mimeData); // 0 = empty area
    void statusMessage(const QString &text);

protected:
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dragLeaveEvent(QDragLeaveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void drawBranches(QPainter *p, const QRect &rect, const QModelIndex &index) const override;

private:
    struct DropInfo {
        bool valid = false;
        bool empty = false; // below the last row / no row
        int handle = 0;
        TreePos pos = TreePos::Top;
        bool rowTarget = false; // plugin / property / asset: the whole row is the target
    };
    DropInfo dropInfoAt(const QPoint &pos, const QMimeData *mime) const;
    void updateDropIndicator(const DropInfo &d);
    void clickSelect(const QModelIndex &index, Qt::KeyboardModifiers mods);
    void startDragFrom(const Hit &hit);
    void cancelRename();
    QStyleOptionViewItem optionFor(const QModelIndex &index) const;
    QList<QModelIndex> visibleIndexes() const;

    SceneSession *m_session = nullptr;
    SceneTreeModel *m_model = nullptr;
    SceneTreeDelegate *m_delegate = nullptr;
    bool m_syncing = false;
    Hit m_pressHit;
    QPoint m_pressPos;
    bool m_pressed = false;
    bool m_pressToggles = false; // the press was a Ctrl+click: the selection changes on the release
    Qt::KeyboardModifiers m_pressModifiers; // of the press; the click selects on the release
    int m_anchor = 0; // shift-click range anchor
    DropInfo m_drop;
    QPointer<QLineEdit> m_renameEdit;
    QList<int> m_renameHandles;
};

// Bottom-bar trash can: drop containers (delete) or property icons (delete property).
class TrashButton : public QToolButton
{
    Q_OBJECT
public:
    explicit TrashButton(QWidget *parent = nullptr);
signals:
    void containersDropped(const QList<int> &handles);
    void propertyDropped(int handle, const QString &token);
    // Items dragged from the Asset View (kAssetMimeType payload).
    void assetsDropped(const QByteArray &payload);

protected:
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragLeaveEvent(QDragLeaveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
};

// Toolbar button that creates a container on click, or where it is dropped.
class NewContainerButton : public QToolButton
{
    Q_OBJECT
public:
    explicit NewContainerButton(QWidget *parent = nullptr);

protected:
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;

private:
    QPoint m_pressPos;
};

class SceneTreeDock : public QWidget
{
    Q_OBJECT
public:
    SceneTreeDock(SceneSession *session, SceneTreeModel *model, EngineIconCache *icons, QWidget *parent = nullptr);
    SceneTreeView *view() const { return m_view; }
    PluginOverlay *overlay() const { return m_overlay; }
    void setTreeColors(const QList<QColor> &colors);
    // Opens the Plug-in Overlay for these containers.
    void showOverlay(const QList<int> &handles);
    // M6 Open Scenes combo: (handle, label) per scene, the active one selected.
    void setOpenScenes(const QList<QPair<QString, QString>> &scenes, const QString &current, bool currentDirty,
                       bool currentReadOnly);
    QComboBox *openScenesCombo() const { return m_scenes; }
    // Opens the search bar with this text and finds the first hit (as Ctrl+F, typing, Enter).
    void openSearch(const QString &text);
    // The menu of a property icon: "Delete <name>" (`#c*<KIND> DELETE`).
    void propertyMenu(class QMenu *menu, int handle, const TreeItem &item);

signals:
    void sceneChosen(const QString &handle);
    void closeSceneRequested(const QString &handle);
    void closeOthersRequested();
    void locateRequested(const QString &handle);
    void compileAllRequested();
    void stopAllRequested();
    void addScriptRequested(int handle);
    void addSubsceneRequested(int handle);
    void saveRequested();
    void saveAsRequested();
    void assetDropped(int targetHandle, const QByteArray &mimeData);
    // Asset View items dropped on the trash (delete them from the asset server).
    void assetsTrashed(const QByteArray &payload);
    void propertyClicked(int handle, const obc::TreeItem &item);

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    void buildShortcuts();
    void updateActions();
    void showContextMenu(int handle, const QPoint &globalPos);
    void showPropertyMenu(int handle, const TreeItem &item, const QPoint &globalPos);
    void toggleSearch();
    void runSearch(const QString &mode);
    QList<int> targetsOrSelection(int clicked) const;

    SceneSession *m_session = nullptr;
    SceneTreeModel *m_model = nullptr;
    SceneTreeDelegate *m_delegate = nullptr;
    SceneTreeView *m_view = nullptr;
    PluginOverlay *m_overlay = nullptr;
    QToolButton *m_group = nullptr;
    QToolButton *m_ungroup = nullptr;
    QToolButton *m_merge = nullptr;
    QToolButton *m_split = nullptr;
    QToolButton *m_undo = nullptr;
    QToolButton *m_redo = nullptr;
    QToolButton *m_searchButton = nullptr;
    QComboBox *m_scenes = nullptr;
    QToolButton *m_scenesMenu = nullptr;
    QToolButton *m_save = nullptr;
    QString m_currentScene;
    // Search bar
    QFrame *m_searchBar = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QToolButton *m_matchCase = nullptr;
    QToolButton *m_matchWord = nullptr;
    QToolButton *m_regex = nullptr;
    QLabel *m_searchCount = nullptr;
};

} // namespace obc
