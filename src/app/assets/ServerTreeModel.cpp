#include "ServerTreeModel.h"

#include "DragMime.h"
#include "Theme.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QUrl>

#include <algorithm>

namespace obc {

using namespace gh;

QByteArray encodeDraggedAssets(const QList<DraggedAsset> &items)
{
    QJsonArray a;
    for (const DraggedAsset &d : items)
        a.append(QJsonObject{{QStringLiteral("id"), d.id.toEngineString()},
                             {QStringLiteral("type"), d.type},
                             {QStringLiteral("name"), d.name},
                             {QStringLiteral("folder"), d.folder.toEngineString()}});
    return QJsonDocument(a).toJson(QJsonDocument::Compact);
}

QList<DraggedAsset> decodeDraggedAssets(const QByteArray &data)
{
    QList<DraggedAsset> out;
    const QJsonArray a = QJsonDocument::fromJson(data).array();
    for (const QJsonValue &v : a) {
        const QJsonObject o = v.toObject();
        DraggedAsset d;
        d.id = GhUuid::parse(o.value(QStringLiteral("id")).toString());
        d.type = o.value(QStringLiteral("type")).toInt();
        d.name = o.value(QStringLiteral("name")).toString();
        d.folder = GhUuid::parse(o.value(QStringLiteral("folder")).toString());
        if (!d.id.isNull())
            out.append(d);
    }
    return out;
}

int ServerTreeModel::Node::row() const
{
    if (!parent)
        return 0;
    for (size_t i = 0; i < parent->children.size(); ++i)
        if (parent->children[i].get() == this)
            return int(i);
    return 0;
}

ServerTreeModel::ServerTreeModel(AssetServerClient *client, QObject *parent)
    : QAbstractItemModel(parent)
    , m_client(client)
    , m_root(std::make_unique<Node>())
{
    qRegisterMetaType<DraggedAsset>();
}

ServerTreeModel::~ServerTreeModel() = default;

void ServerTreeModel::clear()
{
    beginResetModel();
    ++m_generation;
    m_root = std::make_unique<Node>();
    m_byId.clear();
    endResetModel();
}

void ServerTreeModel::reload()
{
    clear();
    if (!m_client->isLoggedIn())
        return;
    m_root->id = m_client->rootId();
    m_byId.insert(m_root->id, m_root.get());
    load(m_root.get());
}

ServerTreeModel::Node *ServerTreeModel::nodeFor(const QModelIndex &idx) const
{
    return idx.isValid() ? static_cast<Node *>(idx.internalPointer()) : m_root.get();
}

QModelIndex ServerTreeModel::indexOf(Node *n) const
{
    if (!n || n == m_root.get())
        return {};
    return createIndex(n->row(), 0, n);
}

QModelIndex ServerTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    Node *p = nodeFor(parent);
    if (column != 0 || row < 0 || row >= int(p->children.size()))
        return {};
    return createIndex(row, 0, p->children[size_t(row)].get());
}

QModelIndex ServerTreeModel::parent(const QModelIndex &child) const
{
    if (!child.isValid())
        return {};
    Node *n = nodeFor(child);
    return indexOf(n->parent);
}

int ServerTreeModel::rowCount(const QModelIndex &parent) const
{
    if (parent.column() > 0)
        return 0;
    return int(nodeFor(parent)->children.size());
}

int ServerTreeModel::columnCount(const QModelIndex &) const
{
    return 1;
}

bool ServerTreeModel::hasChildren(const QModelIndex &parent) const
{
    const Node *n = nodeFor(parent);
    if (n->loaded)
        return !n->children.empty();
    return n == m_root.get() || n->childCount > 0;
}

bool ServerTreeModel::canFetchMore(const QModelIndex &parent) const
{
    const Node *n = nodeFor(parent);
    return !n->loaded && !n->loading && (n == m_root.get() || n->childCount > 0) && m_client->isLoggedIn();
}

void ServerTreeModel::fetchMore(const QModelIndex &parent)
{
    load(nodeFor(parent));
}

void ServerTreeModel::load(Node *n)
{
    if (n->loading || !m_client->isLoggedIn())
        return;
    n->loading = true;
    const GhUuid id = n->id;
    const int gen = m_generation;
    m_client->listChildren(id, this, [this, id, gen](const GhError &e, QList<FolderRecord> recs) {
        if (gen != m_generation)
            return;
        Node *node = m_byId.value(id);
        if (!node)
            return;
        node->loading = false;
        if (e) {
            emit loadError(tr("Cannot read folder: %1").arg(e.message()));
            return;
        }
        applyChildren(node, recs);
        emit childrenLoaded(id);
    });
}

void ServerTreeModel::forget(Node *n)
{
    for (auto &c : n->children)
        forget(c.get());
    m_byId.remove(n->id);
}

void ServerTreeModel::applyChildren(Node *n, QList<FolderRecord> recs)
{
    // Sorted like the original: case-insensitive by name, projects and folders mixed.
    std::stable_sort(recs.begin(), recs.end(), [](const FolderRecord &a, const FolderRecord &b) {
        return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
    });
    const QModelIndex pidx = indexOf(n);
    // Remove children that disappeared.
    for (int i = int(n->children.size()) - 1; i >= 0; --i) {
        const GhUuid cid = n->children[size_t(i)]->id;
        const bool keep = std::any_of(recs.cbegin(), recs.cend(), [&](const FolderRecord &r) { return r.id == cid; });
        if (!keep) {
            beginRemoveRows(pidx, i, i);
            forget(n->children[size_t(i)].get());
            n->children.erase(n->children.begin() + i);
            endRemoveRows();
        }
    }
    // Update existing and insert new ones at their sorted position.
    for (int i = 0; i < recs.size(); ++i) {
        const FolderRecord &r = recs[i];
        int at = -1;
        for (size_t j = 0; j < n->children.size(); ++j)
            if (n->children[j]->id == r.id)
                at = int(j);
        if (at >= 0) {
            Node *c = n->children[size_t(at)].get();
            if (at != i && i < int(n->children.size())) {
                beginMoveRows(pidx, at, at, pidx, i > at ? i + 1 : i);
                auto tmp = std::move(n->children[size_t(at)]);
                n->children.erase(n->children.begin() + at);
                n->children.insert(n->children.begin() + i, std::move(tmp));
                endMoveRows();
            }
            const bool changed = c->name != r.name || c->childCount != r.childCount || c->kind != r.kind;
            c->name = r.name;
            c->kind = r.kind;
            c->childCount = r.childCount;
            if (changed) {
                const QModelIndex ci = indexOf(c);
                emit dataChanged(ci, ci);
            }
        } else {
            auto c = std::make_unique<Node>();
            c->id = r.id;
            c->name = r.name;
            c->kind = r.kind;
            c->childCount = r.childCount;
            c->parent = n;
            const int pos = qMin(i, int(n->children.size()));
            beginInsertRows(pidx, pos, pos);
            m_byId.insert(c->id, c.get());
            n->children.insert(n->children.begin() + pos, std::move(c));
            endInsertRows();
        }
    }
    const bool wasLoaded = n->loaded;
    n->loaded = true;
    n->childCount = quint32(n->children.size());
    if (!wasLoaded && pidx.isValid())
        emit dataChanged(pidx, pidx);
}

void ServerTreeModel::refresh(const GhUuid &folder)
{
    Node *n = folder.isNull() ? m_root.get() : m_byId.value(folder);
    if (!n)
        return;
    if (n->loaded || n == m_root.get()) {
        n->loading = false;
        load(n);
    } else if (n->parent && n->childCount == 0) {
        // It may have got its first child: ask the parent for the new count.
        refresh(n->parent->id);
    }
}

QModelIndex ServerTreeModel::indexFor(const GhUuid &id) const
{
    return indexOf(m_byId.value(id));
}

GhUuid ServerTreeModel::idAt(const QModelIndex &idx) const
{
    return idx.isValid() ? nodeFor(idx)->id : m_root->id;
}

GhUuid ServerTreeModel::parentIdOf(const GhUuid &id) const
{
    const Node *n = m_byId.value(id);
    return n && n->parent ? n->parent->id : GhUuid();
}

bool ServerTreeModel::isLoaded(const GhUuid &id) const
{
    const Node *n = m_byId.value(id);
    return n && n->loaded;
}

QString ServerTreeModel::pathOf(const QModelIndex &idx) const
{
    QStringList parts;
    for (const Node *n = nodeFor(idx); n && n != m_root.get(); n = n->parent)
        parts.prepend(n->name);
    return u'/' + parts.join(u'/');
}

void ServerTreeModel::revealPath(const QString &path, std::function<void(const QModelIndex &)> done)
{
    const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
    auto step = std::make_shared<std::function<void(Node *, int)>>();
    *step = [this, parts, done, step](Node *n, int i) {
        if (i >= parts.size()) {
            done(indexOf(n));
            return;
        }
        auto descend = [n, i, parts, done, step]() {
            for (auto &c : n->children)
                if (c->name == parts[i]) {
                    (*step)(c.get(), i + 1);
                    return;
                }
            done({});
        };
        if (n->loaded) {
            descend();
            return;
        }
        // Wait for this node's children.
        auto conn = std::make_shared<QMetaObject::Connection>();
        const GhUuid id = n->id;
        *conn = connect(this, &ServerTreeModel::childrenLoaded, this, [this, id, conn, step, i](const GhUuid &loaded) {
            if (loaded != id)
                return;
            disconnect(*conn);
            if (Node *nn = m_byId.value(id))
                (*step)(nn, i);
        });
        load(n);
    };
    (*step)(m_root.get(), 0);
}

QVariant ServerTreeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};
    const Node *n = nodeFor(index);
    switch (role) {
    case Qt::DisplayRole:
    case Qt::EditRole:
        return n->name;
    case Qt::DecorationRole:
        return theme::icon(n->kind == ObjectType::Project ? QStringLiteral("gh-project") : QStringLiteral("gh-folder"));
    case Qt::ToolTipRole:
        return QStringLiteral("%1 %2\n%3")
            .arg(n->kind == ObjectType::Project ? tr("Project") : tr("Folder"), pathOf(index), n->id.toEngineString());
    case IdRole:
        return QVariant::fromValue(n->id);
    case KindRole:
        return n->kind;
    case PathRole:
        return pathOf(index);
    case ChildCountRole:
        return n->childCount;
    }
    return {};
}

bool ServerTreeModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || role != Qt::EditRole)
        return false;
    const QString name = value.toString().trimmed();
    if (name.isEmpty() || name == nodeFor(index)->name)
        return false;
    emit renameRequested(nodeFor(index)->id, name); // applied when the hub confirms
    return false;
}

Qt::ItemFlags ServerTreeModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags f = Qt::ItemIsDropEnabled;
    if (index.isValid())
        f |= Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable;
    return f;
}

QStringList ServerTreeModel::mimeTypes() const
{
    return {QString::fromLatin1(kAssetMimeType), QString::fromLatin1(kPropertyMime), QStringLiteral("text/uri-list")};
}

std::optional<ServerTreeModel::MaterialDrag> ServerTreeModel::materialDrag(const QMimeData *data)
{
    if (!data || !data->hasFormat(QString::fromLatin1(kPropertyMime)))
        return std::nullopt;
    MaterialDrag d;
    QString token;
    if (!decodeProperty(data->data(QString::fromLatin1(kPropertyMime)), &d.scene, &d.handle, &token))
        return std::nullopt;
    if (token.startsWith(QLatin1String("MATERIAL_DEFINITION*")))
        d.definition = true;
    else if (token.startsWith(QLatin1String("GEOM*")))
        d.geometry = true;
    else if (!token.startsWith(QLatin1String("MATERIAL*")))
        return std::nullopt;
    return d;
}

QStringList ServerTreeModel::localFiles(const QMimeData *data)
{
    QStringList files;
    if (!data || !data->hasUrls() || data->hasFormat(QString::fromLatin1(kAssetMimeType)))
        return files;
    for (const QUrl &u : data->urls())
        if (u.isLocalFile() && QFileInfo(u.toLocalFile()).isFile())
            files << u.toLocalFile();
    return files;
}

Qt::DropActions ServerTreeModel::supportedDropActions() const
{
    return Qt::CopyAction | Qt::MoveAction | Qt::LinkAction;
}

bool ServerTreeModel::canDropMimeData(const QMimeData *data, Qt::DropAction, int, int, const QModelIndex &parent) const
{
    return parent.isValid() && (data->hasFormat(QString::fromLatin1(kAssetMimeType)) || materialDrag(data) || !localFiles(data).isEmpty());
}

bool ServerTreeModel::dropMimeData(const QMimeData *data, Qt::DropAction action, int, int, const QModelIndex &parent)
{
    if (!canDropMimeData(data, action, -1, -1, parent))
        return false;
    if (const auto m = materialDrag(data)) {
        if (m->geometry)
            emit geometrySaveRequested(nodeFor(parent)->id, pathOf(parent), m->scene, m->handle);
        else
            emit materialSaveRequested(nodeFor(parent)->id, pathOf(parent), m->scene, m->handle, m->definition);
        return false;
    }
    if (const QStringList files = localFiles(data); !files.isEmpty()) {
        // Files from the file manager (UI §7.5): imported into the folder under the cursor.
        emit filesDropped(nodeFor(parent)->id, pathOf(parent), files);
        return false;
    }
    const QList<DraggedAsset> items = decodeDraggedAssets(data->data(QString::fromLatin1(kAssetMimeType)));
    if (items.isEmpty())
        return false;
    emit assetsDropped(nodeFor(parent)->id, items, action);
    return false; // the source must not remove anything itself
}

} // namespace obc
