// Files of the current folder (or search results) for the Asset View grid.
#pragma once

#include "ServerTreeModel.h"
#include "gh/AssetServerClient.h"

#include <QAbstractListModel>
#include <QPixmap>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QStyledItemDelegate>

#include <functional>

namespace obc {

// Asset View type tabs (content switcher). Ids per spec §7.2; letters
// without a known id stay disabled.
struct AssetTypeTab {
    QString letter;
    QString title;
    QList<int> typeIds;   // fixed ids (§7.2); database-dependent types are resolved by name
    QStringList typeNames = {}; // hub type names (ObjectTypes list), e.g. MATERIAL_DEFINITION
};
const QList<AssetTypeTab> &assetTypeTabs();
// The type ids a tab covers on the connected hub: its fixed ids plus the ids
// registered for its type names (registerHubTypes after login).
QList<int> tabTypeIds(int tab);
void registerHubTypes(const QList<QPair<int, QString>> &types);
// The registered hub type name of an id (upper case), empty when unknown.
QString hubTypeName(int type);
// The id registered for a hub type name, 0 when none.
int hubTypeId(const QString &name);
QString typeBadge(int type);     // "S", "I", … or "?"
QString typeIconName(int type);  // our SVG for placeholder tiles
// OBC Control's projects (hub type CONTROL_PROJECT, any id): listed like other files,
// with OBC Control's application icon as their thumbnail (specs/ui/editor-m6.md §2.9).
bool isControlProjectType(int type);
// The type's name in the UI: objectTypeName(), "OBC Control Project" for those.
QString assetTypeName(int type);

class AssetItemsModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        TypeRole,
        BadgeRole,
        ThumbRole,
        LockedRole,       // bool
        CheckedOutRole,   // bool
        LinksRole,
        ModifiedRole,
        CreatedRole,
        SizeRole,
        FolderRole,
        OwnerRole,
    };

    struct Item {
        gh::FileRecord rec;
        gh::GhUuid folder;
        QPixmap thumb;
        bool thumbRequested = false;
        int lockedBy = -1;     // -1 = unknown (use record flag)
        int checkedOutBy = -1; // -1 = unknown
    };

    explicit AssetItemsModel(gh::AssetServerClient *client, QObject *parent = nullptr);

    void clear();
    // Replaces the content; keeps thumbnails of unchanged files.
    void setItems(const gh::GhUuid &folder, const QList<gh::FileRecord> &records);
    void setSearchResults(const QList<gh::SearchHit> &hits);
    gh::GhUuid folder() const { return m_folder; }
    bool isSearch() const { return m_search; }
    const Item *itemAt(int row) const;
    int rowOf(const gh::GhUuid &id) const;
    // Lazily fetches thumbnail + lock state (called by the delegate when painting).
    void ensureDetails(int row) const;
    void refreshLockState(const gh::GhUuid &id);
    void setThumbnailUnit(const QString &unit);
    // Material-definition tiles show the engine's thumbnail of the asset
    // (GET_ICON_PNG <uuid>: its stored IconSmall, render/mt.md PMT§4, §5.6);
    // refreshDefinitionIcons() fetches them again (ICON_CHANGED),
    // engineIconsUpdated() repaints them when fetched.
    struct EngineThumbnails {
        std::function<QPixmap(const QString &key, int size)> get; // null pixmap: not yet
        std::function<void(const QString &key)> invalidate;
    };
    void setEngineThumbnails(EngineThumbnails thumbnails);
    void refreshDefinitionIcons();
    void engineIconsUpdated();
    // After registerHubTypes(): badges, thumbnails and tooltips that depend on type names.
    void typesRegistered();

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    Qt::DropActions supportedDragActions() const override;

signals:
    void renameRequested(const obc::gh::GhUuid &folder, const obc::gh::GhUuid &file, const QString &name);

private:
    void requestDetails(int row);

    gh::AssetServerClient *m_client;
    QList<Item> m_items;
    gh::GhUuid m_folder;
    bool m_search = false;
    QString m_unit = QStringLiteral("Icon");
    int m_generation = 0;
    EngineThumbnails m_engineThumbs;
};

class AssetFilterProxy : public QSortFilterProxyModel
{
    Q_OBJECT
public:
    enum class SortKey { Name, Modified, Created, Size };
    using QSortFilterProxyModel::QSortFilterProxyModel;

    void setTypeFilter(const QSet<int> &types); // empty = all
    void setTextFilter(const QString &text);
    void setSort(SortKey key, Qt::SortOrder order);
    SortKey sortKey() const { return m_key; }

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool lessThan(const QModelIndex &a, const QModelIndex &b) const override;

private:
    QSet<int> m_types;
    QString m_text;
    SortKey m_key = SortKey::Name;
};

// Tile: thumbnail box, type badge, state overlays, name below.
class AssetTileDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    explicit AssetTileDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}
    void setIconSize(int px) { m_icon = px; }
    int iconSize() const { return m_icon; }
    void setListMode(bool on) { m_list = on; }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &index) const override;
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &opt, const QModelIndex &index) const override;

private:
    QRect thumbRect(const QRect &cell) const;
    QRect nameRect(const QRect &cell, const QFontMetrics &fm) const;
    int m_icon = 80;
    bool m_list = false;
};

} // namespace obc
