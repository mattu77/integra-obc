// Lazily loaded folder/project tree of the asset server.
#pragma once

#include "gh/AssetServerClient.h"

#include <QAbstractItemModel>
#include <QHash>

#include <memory>
#include <optional>
#include <vector>

namespace obc {

// Mime type of items dragged out of the Asset View (JSON array of
// {id, type, name, folder}).
inline constexpr char kAssetMimeType[] = "application/x-obc-asset-items";

struct DraggedAsset {
    gh::GhUuid id;
    int type = 0;
    QString name;
    gh::GhUuid folder;
};
QByteArray encodeDraggedAssets(const QList<DraggedAsset> &items);
QList<DraggedAsset> decodeDraggedAssets(const QByteArray &data);

class ServerTreeModel : public QAbstractItemModel
{
    Q_OBJECT
public:
    enum Roles { IdRole = Qt::UserRole + 1, KindRole, PathRole, ChildCountRole };

    explicit ServerTreeModel(gh::AssetServerClient *client, QObject *parent = nullptr);
    ~ServerTreeModel() override;

    // Clears and (if logged in) loads the top level.
    void reload();
    void clear();
    // Re-reads the children of `folder` if they were loaded (root: the null id or the root id).
    void refresh(const gh::GhUuid &folder);
    QModelIndex indexFor(const gh::GhUuid &id) const;
    gh::GhUuid idAt(const QModelIndex &idx) const;
    gh::GhUuid parentIdOf(const gh::GhUuid &id) const;
    QString pathOf(const QModelIndex &idx) const; // "/a/b" below the root
    bool isLoaded(const gh::GhUuid &id) const;
    // Expands a "/a/b/c" path step by step, calling `done` with the final index.
    void revealPath(const QString &path, std::function<void(const QModelIndex &)> done);

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    bool hasChildren(const QModelIndex &parent = {}) const override;
    bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QStringList mimeTypes() const override;
    // A Scene Tree material icon drag (DragMime kPropertyMime), else nullopt.
    struct MaterialDrag {
        QString scene;
        int handle = 0;
        bool definition = false;
        bool geometry = false; // a geometry icon (GEOM*#g): saved as a geometry asset (MS§11.5)
    };
    static std::optional<MaterialDrag> materialDrag(const QMimeData *data);
    // The local files of a file-manager drag (ui/editor-m6.md §7.5); empty for our own drags.
    static QStringList localFiles(const QMimeData *data);
    Qt::DropActions supportedDropActions() const override;
    bool canDropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                         const QModelIndex &parent) const override;
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                      const QModelIndex &parent) override;

signals:
    void renameRequested(const obc::gh::GhUuid &folder, const QString &newName);
    void assetsDropped(const obc::gh::GhUuid &folder, const QList<obc::DraggedAsset> &items, Qt::DropAction action);
    // A material / material definition icon dragged from a Scene Tree row onto
    // a folder (guide "To Save the Container Material"): save it there.
    void materialSaveRequested(const obc::gh::GhUuid &folder, const QString &folderPath, const QString &scene,
                               int handle, bool definition);
    // A geometry icon dragged from a Scene Tree row onto a folder (MS§11.5).
    void filesDropped(const obc::gh::GhUuid &folder, const QString &folderPath, const QStringList &files);
    void geometrySaveRequested(const obc::gh::GhUuid &folder, const QString &folderPath, const QString &scene, int handle);
    void loadError(const QString &message);
    void childrenLoaded(const obc::gh::GhUuid &folder);

private:
    struct Node {
        gh::GhUuid id;
        QString name;
        int kind = 0; // 0 root, 1 folder, 2 project
        quint32 childCount = 0;
        bool loaded = false;
        bool loading = false;
        Node *parent = nullptr;
        std::vector<std::unique_ptr<Node>> children;
        int row() const;
    };

    Node *nodeFor(const QModelIndex &idx) const;
    QModelIndex indexOf(Node *n) const;
    void load(Node *n);
    void applyChildren(Node *n, QList<gh::FolderRecord> recs);
    void forget(Node *n);

    gh::AssetServerClient *m_client;
    std::unique_ptr<Node> m_root;
    QHash<gh::GhUuid, Node *> m_byId;
    int m_generation = 0;
};

} // namespace obc

Q_DECLARE_METATYPE(obc::DraggedAsset)
