#include "AssetItemsModel.h"

#include "Theme.h"

#include <QDateTime>
#include <QImage>
#include <QLineEdit>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

namespace obc {

using namespace gh;

const QList<AssetTypeTab> &assetTypeTabs()
{
    // Letters and titles from the public Asset View guide; ids from spec §7.2.
    static const QList<AssetTypeTab> tabs = {
        {QStringLiteral("S"), QObject::tr("Scenes"), {ObjectType::Scene}, {}},
        {QStringLiteral("G"), QObject::tr("Geometries"), {ObjectType::Geometry}, {}},
        {QStringLiteral("M"), QObject::tr("Materials (Classic)"), {ObjectType::Material}, {}},
        {QStringLiteral("MA"), QObject::tr("Materials Advanced"), {}, {QStringLiteral("MATERIAL_ADVANCED")}},
        {QStringLiteral("MD"), QObject::tr("Material Definitions"), {}, {QStringLiteral("MATERIAL_DEFINITION")}},
        {QStringLiteral("I"), QObject::tr("Images"), {ObjectType::Image}, {}},
        {QStringLiteral("F"), QObject::tr("Fontstyles (Classic)"), {ObjectType::Font, ObjectType::BaseFont}, {}},
        {QStringLiteral("FF"), QObject::tr("Font faces"), {ObjectType::FontFace}, {}},
        {QStringLiteral("FL"), QObject::tr("Font files"), {ObjectType::FontFile}, {}},
        {QStringLiteral("A"), QObject::tr("Audio"), {}, {QStringLiteral("AUDIO")}},
        {QStringLiteral("SB"), QObject::tr("Substances"), {}, {QStringLiteral("SUBSTANCE")}},
        {QStringLiteral("SH"), QObject::tr("Shaders"), {}, {QStringLiteral("SHADER")}},
        {QStringLiteral("TR"), QObject::tr("Texture Renderers"), {}, {QStringLiteral("TEXTURE_RENDERER")}},
        {QStringLiteral("FC"), QObject::tr("File Collections"), {}, {QStringLiteral("FILE_COLLECTION")}},
    };
    return tabs;
}

namespace {
QHash<int, QString> &hubTypeNames()
{
    static QHash<int, QString> names;
    return names;
}
} // namespace

void registerHubTypes(const QList<QPair<int, QString>> &types)
{
    QHash<int, QString> &names = hubTypeNames();
    names.clear();
    for (const auto &t : types)
        names.insert(t.first, t.second.toUpper());
}

QString hubTypeName(int type)
{
    return hubTypeNames().value(type);
}

int hubTypeId(const QString &name)
{
    const QHash<int, QString> &names = hubTypeNames();
    for (auto it = names.cbegin(); it != names.cend(); ++it)
        if (it.value() == name.toUpper())
            return it.key();
    return 0;
}

QList<int> tabTypeIds(int tab)
{
    const AssetTypeTab &t = assetTypeTabs().at(tab);
    QList<int> ids = t.typeIds;
    const QHash<int, QString> &names = hubTypeNames();
    for (auto it = names.cbegin(); it != names.cend(); ++it)
        if (t.typeNames.contains(it.value()) && !ids.contains(it.key()))
            ids.append(it.key());
    return ids;
}

bool isControlProjectType(int type)
{
    return type > 0 && hubTypeNames().value(type) == QLatin1String("CONTROL_PROJECT");
}

QString assetTypeName(int type)
{
    return isControlProjectType(type) ? QStringLiteral("OBC Control Project") : objectTypeName(type);
}

QString typeBadge(int type)
{
    if (isControlProjectType(type))
        return QStringLiteral("CT");
    const QList<AssetTypeTab> &tabs = assetTypeTabs();
    for (int i = 0; i < tabs.size(); ++i)
        if (tabTypeIds(i).contains(type))
            return tabs[i].letter;
    return QStringLiteral("?");
}

QString typeIconName(int type)
{
    switch (type) {
    case ObjectType::Scene:
        return QStringLiteral("scene");
    case ObjectType::Image:
        return QStringLiteral("texture");
    case ObjectType::Geometry:
        return QStringLiteral("geometry");
    case ObjectType::Material:
        return QStringLiteral("material");
    case ObjectType::Font:
    case ObjectType::BaseFont:
    case ObjectType::FontFace:
    case ObjectType::FontFile:
        return QStringLiteral("all");
    default:
        if (isControlProjectType(type))
            return QStringLiteral("obc-control");
        return hubTypeNames().value(type) == QLatin1String("MATERIAL_DEFINITION") ? QStringLiteral("material") : QStringLiteral("container");
    }
}

// --- model -------------------------------------------------------------------------

void AssetItemsModel::setEngineThumbnails(EngineThumbnails thumbnails)
{
    m_engineThumbs = std::move(thumbnails);
    engineIconsUpdated();
}

void AssetItemsModel::engineIconsUpdated()
{
    for (int r = 0; r < m_items.size(); ++r)
        if (hubTypeNames().value(m_items[r].rec.type) == QLatin1String("MATERIAL_DEFINITION"))
            emit dataChanged(index(r), index(r), {ThumbRole});
}

void AssetItemsModel::typesRegistered()
{
    if (!m_items.isEmpty())
        emit dataChanged(index(0), index(int(m_items.size()) - 1), {ThumbRole, BadgeRole, Qt::ToolTipRole});
}

void AssetItemsModel::refreshDefinitionIcons()
{
    if (!m_engineThumbs.invalidate)
        return;
    for (const Item &it : std::as_const(m_items))
        if (hubTypeNames().value(it.rec.type) == QLatin1String("MATERIAL_DEFINITION"))
            m_engineThumbs.invalidate(it.rec.id.toEngineString());
}

AssetItemsModel::AssetItemsModel(AssetServerClient *client, QObject *parent)
    : QAbstractListModel(parent)
    , m_client(client)
{
}

void AssetItemsModel::clear()
{
    beginResetModel();
    ++m_generation;
    m_items.clear();
    m_folder = {};
    m_search = false;
    endResetModel();
}

void AssetItemsModel::setItems(const GhUuid &folder, const QList<FileRecord> &records)
{
    QHash<GhUuid, Item> old;
    if (folder == m_folder && !m_search)
        for (const Item &i : std::as_const(m_items))
            old.insert(i.rec.id, i);
    beginResetModel();
    ++m_generation;
    m_items.clear();
    m_folder = folder;
    m_search = false;
    for (const FileRecord &r : records) {
        Item it;
        it.rec = r;
        it.folder = folder;
        const auto o = old.constFind(r.id);
        if (o != old.cend() && o->rec.modified == r.modified) {
            it.thumb = o->thumb;
            it.thumbRequested = !o->thumb.isNull();
            if (o->rec.locked == r.locked)
                it.checkedOutBy = o->checkedOutBy;
        }
        m_items.append(it);
    }
    endResetModel();
}

void AssetItemsModel::setSearchResults(const QList<SearchHit> &hits)
{
    beginResetModel();
    ++m_generation;
    m_items.clear();
    m_folder = {};
    m_search = true;
    for (const SearchHit &h : hits) {
        Item it;
        it.rec.id = h.id;
        it.rec.name = h.name;
        it.rec.type = h.type;
        it.rec.owner = h.owner;
        it.rec.size = h.size;
        it.rec.created = h.created;
        it.rec.modified = h.modified;
        m_items.append(it);
    }
    endResetModel();
}

void AssetItemsModel::setThumbnailUnit(const QString &unit)
{
    if (unit == m_unit)
        return;
    m_unit = unit;
    for (Item &i : m_items) {
        i.thumbRequested = false;
    }
    if (!m_items.isEmpty())
        emit dataChanged(index(0), index(int(m_items.size()) - 1), {ThumbRole});
}

const AssetItemsModel::Item *AssetItemsModel::itemAt(int row) const
{
    return row >= 0 && row < m_items.size() ? &m_items[row] : nullptr;
}

int AssetItemsModel::rowOf(const GhUuid &id) const
{
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].rec.id == id)
            return i;
    return -1;
}

void AssetItemsModel::ensureDetails(int row) const
{
    if (row < 0 || row >= m_items.size() || m_items[row].thumbRequested)
        return;
    // Requests are issued from paint(); defer the state change.
    const_cast<AssetItemsModel *>(this)->requestDetails(row);
}

void AssetItemsModel::requestDetails(int row)
{
    Item &it = m_items[row];
    it.thumbRequested = true;
    if (!m_client->isLoggedIn())
        return;
    const GhUuid id = it.rec.id;
    const quint32 modified = it.rec.modified;
    const int gen = m_generation;
    auto apply = [this, id, gen](const QByteArray &img) {
        if (gen != m_generation)
            return;
        const int r = rowOf(id);
        if (r < 0)
            return;
        QImage image;
        if (!img.isEmpty())
            image.loadFromData(img);
        m_items[r].thumb = QPixmap::fromImage(image);
        const QModelIndex i = index(r);
        emit dataChanged(i, i, {ThumbRole});
    };
    const QString unit = m_unit;
    if (isControlProjectType(it.rec.type)) {
        // OBC Control's icon stands for the project (it has no Icon unit).
        if (it.checkedOutBy < 0)
            refreshLockState(id);
        return;
    }
    m_client->thumbnail(id, modified, this, [this, id, modified, unit, apply](const GhError &, QByteArray img) {
        // Only scenes have IconLarge; fall back to the regular icon unit.
        if (img.isEmpty() && unit != QLatin1String("Icon")) {
            m_client->thumbnail(id, modified, this, [apply](const GhError &, QByteArray small) { apply(small); },
                                QStringLiteral("Icon"));
            return;
        }
        apply(img);
    }, unit);
    if (it.checkedOutBy < 0)
        refreshLockState(id);
}

void AssetItemsModel::refreshLockState(const GhUuid &id)
{
    const int gen = m_generation;
    m_client->lockState(id, this, [this, id, gen](const GhError &e, QPair<int, int> st) {
        if (e || gen != m_generation)
            return;
        const int r = rowOf(id);
        if (r < 0)
            return;
        m_items[r].lockedBy = st.first;
        m_items[r].checkedOutBy = st.second;
        m_items[r].rec.locked = st.first != 0;
        const QModelIndex i = index(r);
        emit dataChanged(i, i, {LockedRole, CheckedOutRole});
    });
}

int AssetItemsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QVariant AssetItemsModel::data(const QModelIndex &index, int role) const
{
    const Item *it = itemAt(index.row());
    if (!it || !index.isValid())
        return {};
    switch (role) {
    case Qt::DisplayRole:
    case Qt::EditRole:
        return it->rec.name;
    case Qt::ToolTipRole: {
        QString lock;
        if (it->rec.locked || it->lockedBy > 0)
            lock += tr("\nLocked by %1").arg(m_client->userNick(it->lockedBy > 0 ? it->lockedBy : 0));
        if (it->checkedOutBy > 0)
            lock += tr("\nChecked out by %1").arg(m_client->userNick(it->checkedOutBy));
        return QStringLiteral("%1 (%2)\n%3\n%4: %5%6")
            .arg(it->rec.name, assetTypeName(it->rec.type), it->rec.id.toEngineString(), tr("Modified"),
                 QDateTime::fromSecsSinceEpoch(it->rec.modified ? it->rec.modified : it->rec.created)
                     .toString(QStringLiteral("yyyy-MM-dd HH:mm")),
                 lock);
    }
    case IdRole:
        return QVariant::fromValue(it->rec.id);
    case TypeRole:
        return it->rec.type;
    case BadgeRole:
        return typeBadge(it->rec.type);
    case ThumbRole:
        if (isControlProjectType(it->rec.type))
            return theme::icon(QStringLiteral("obc-control")).pixmap(m_unit == QLatin1String("IconLarge") ? 256 : 128);
        if (m_engineThumbs.get && hubTypeNames().value(it->rec.type) == QLatin1String("MATERIAL_DEFINITION")) {
            const QPixmap pm = m_engineThumbs.get(it->rec.id.toEngineString(), m_unit == QLatin1String("IconLarge") ? 256 : 64);
            if (!pm.isNull())
                return pm;
        }
        return it->thumb;
    case LockedRole:
        return it->lockedBy >= 0 ? it->lockedBy > 0 : it->rec.locked;
    case CheckedOutRole:
        return it->checkedOutBy > 0;
    case LinksRole:
        return it->rec.links;
    case ModifiedRole:
        return it->rec.modified;
    case CreatedRole:
        return it->rec.created;
    case SizeRole:
        return it->rec.size;
    case FolderRole:
        return QVariant::fromValue(it->folder);
    case OwnerRole:
        return it->rec.owner;
    }
    return {};
}

bool AssetItemsModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    const Item *it = itemAt(index.row());
    if (!it || role != Qt::EditRole)
        return false;
    const QString name = value.toString().trimmed();
    if (name.isEmpty() || name == it->rec.name)
        return false;
    emit renameRequested(it->folder, it->rec.id, name);
    return false; // applied after the hub confirms (callback refresh)
}

Qt::ItemFlags AssetItemsModel::flags(const QModelIndex &index) const
{
    if (!index.isValid())
        return Qt::NoItemFlags;
    Qt::ItemFlags f = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
    const Item *it = itemAt(index.row());
    if (it && !it->folder.isNull() && it->checkedOutBy <= 0)
        f |= Qt::ItemIsEditable; // checked-out files cannot be renamed
    return f;
}

QStringList AssetItemsModel::mimeTypes() const
{
    return {QString::fromLatin1(kAssetMimeType)};
}

QMimeData *AssetItemsModel::mimeData(const QModelIndexList &indexes) const
{
    QList<DraggedAsset> items;
    QStringList names;
    for (const QModelIndex &i : indexes) {
        const Item *it = itemAt(i.row());
        if (!it)
            continue;
        items.append({it->rec.id, it->rec.type, it->rec.name, it->folder});
        names << it->rec.id.toEngineString();
    }
    auto *md = new QMimeData;
    md->setData(QString::fromLatin1(kAssetMimeType), encodeDraggedAssets(items));
    md->setText(names.join(u' '));
    return md;
}

Qt::DropActions AssetItemsModel::supportedDragActions() const
{
    return Qt::CopyAction | Qt::MoveAction | Qt::LinkAction;
}

// --- proxy -----------------------------------------------------------------------------

void AssetFilterProxy::setTypeFilter(const QSet<int> &types)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    m_types = types;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_types = types;
    invalidateFilter();
#endif
}

void AssetFilterProxy::setTextFilter(const QString &text)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    m_text = text.trimmed();
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_text = text.trimmed();
    invalidateFilter();
#endif
}

void AssetFilterProxy::setSort(SortKey key, Qt::SortOrder order)
{
    m_key = key;
    invalidate();
    sort(0, order);
}

bool AssetFilterProxy::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    const QModelIndex i = sourceModel()->index(row, 0, parent);
    if (!m_types.isEmpty() && !m_types.contains(i.data(AssetItemsModel::TypeRole).toInt()))
        return false;
    if (!m_text.isEmpty()) {
        // The guide: the name and the UUID are taken into account.
        const QString name = i.data(Qt::DisplayRole).toString();
        const GhUuid id = i.data(AssetItemsModel::IdRole).value<GhUuid>();
        if (!name.contains(m_text, Qt::CaseInsensitive) && !id.toEngineString().contains(m_text, Qt::CaseInsensitive))
            return false;
    }
    return true;
}

bool AssetFilterProxy::lessThan(const QModelIndex &a, const QModelIndex &b) const
{
    auto cmpName = [&] {
        return QString::compare(a.data().toString(), b.data().toString(), Qt::CaseInsensitive) < 0;
    };
    auto num = [&](int role) {
        const qint64 x = a.data(role).toLongLong();
        const qint64 y = b.data(role).toLongLong();
        return x == y ? cmpName() : x < y;
    };
    switch (m_key) {
    case SortKey::Name:
        return cmpName();
    case SortKey::Modified:
        return num(AssetItemsModel::ModifiedRole);
    case SortKey::Created:
        return num(AssetItemsModel::CreatedRole);
    case SortKey::Size:
        return num(AssetItemsModel::SizeRole);
    }
    return cmpName();
}

// --- delegate ---------------------------------------------------------------------------

namespace {
constexpr int kPad = 6;
constexpr int kNameH = 18;
} // namespace

QRect AssetTileDelegate::thumbRect(const QRect &cell) const
{
    if (m_list)
        return QRect(cell.left() + 4, cell.top() + 2, cell.height() - 4, cell.height() - 4);
    const int x = cell.left() + (cell.width() - m_icon) / 2;
    return QRect(x, cell.top() + kPad, m_icon, m_icon);
}

QRect AssetTileDelegate::nameRect(const QRect &cell, const QFontMetrics &fm) const
{
    if (m_list) {
        const QRect t = thumbRect(cell);
        return QRect(t.right() + 8, cell.top(), cell.right() - t.right() - 8, cell.height());
    }
    const QRect t = thumbRect(cell);
    Q_UNUSED(fm);
    return QRect(cell.left() + 2, t.bottom() + 3, cell.width() - 4, kNameH);
}

QSize AssetTileDelegate::sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &) const
{
    if (m_list)
        return {qMax(240, opt.rect.width()), 26};
    return {m_icon + 2 * kPad + 8, m_icon + kPad + kNameH + 8};
}

void AssetTileDelegate::updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &opt, const QModelIndex &) const
{
    editor->setGeometry(nameRect(opt.rect, opt.fontMetrics).adjusted(0, -1, 0, 2));
    if (auto *le = qobject_cast<QLineEdit *>(editor))
        le->setAlignment(m_list ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignCenter);
}

void AssetTileDelegate::paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const
{
    if (auto *m = qobject_cast<const AssetItemsModel *>(index.model()))
        m->ensureDetails(index.row());
    else if (auto *proxy = qobject_cast<const QSortFilterProxyModel *>(index.model()))
        if (auto *src = qobject_cast<const AssetItemsModel *>(proxy->sourceModel()))
            src->ensureDetails(proxy->mapToSource(index).row());

    p->save();
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    const bool selected = opt.state & QStyle::State_Selected;
    const bool hover = opt.state & QStyle::State_MouseOver;
    const QRect cell = opt.rect;
    const QRect box = thumbRect(cell);

    // thumbnail box
    p->fillRect(box, QColor(0x14, 0x16, 0x19));
    const QPixmap thumb = index.data(AssetItemsModel::ThumbRole).value<QPixmap>();
    const int type = index.data(AssetItemsModel::TypeRole).toInt();
    if (!thumb.isNull()) {
        const QSize s = thumb.size().scaled(box.size(), Qt::KeepAspectRatio);
        const QRect r(box.center().x() - s.width() / 2 + 1, box.center().y() - s.height() / 2 + 1, s.width(), s.height());
        p->drawPixmap(r, thumb);
    } else {
        const int is = qMax(16, box.width() / 3);
        theme::icon(typeIconName(type)).paint(p, QRect(box.center().x() - is / 2, box.center().y() - is / 2, is, is));
    }
    if (selected || hover) {
        p->setPen(QPen(selected ? theme::kSelection : QColor(0x6a, 0x6e, 0x73), 1));
        p->setBrush(Qt::NoBrush);
        p->drawRect(box.adjusted(0, 0, -1, -1));
    }

    // type badge, bottom right
    const QString badge = index.data(AssetItemsModel::BadgeRole).toString();
    QFont bf = opt.font;
    bf.setPixelSize(m_list ? 9 : 11);
    bf.setBold(true);
    const QFontMetrics bfm(bf);
    const int bw = qMax(bfm.horizontalAdvance(badge) + 5, m_list ? 11 : 14);
    const int bh = m_list ? 11 : 14;
    const QRect badgeRect(box.right() - bw + 1, box.bottom() - bh + 1, bw, bh);
    p->fillRect(badgeRect, QColor(0x3a, 0x3d, 0x41));
    p->setPen(QColor(0xf0, 0xf2, 0xf4));
    p->setFont(bf);
    p->drawText(badgeRect, Qt::AlignCenter, badge);

    // state overlays, bottom left
    int ox = box.left() + 1;
    const int os = m_list ? 10 : 14;
    auto overlay = [&](const QString &icon) {
        const QRect r(ox, box.bottom() - os + 1, os, os);
        p->fillRect(r, QColor(0, 0, 0, 150));
        theme::icon(icon).paint(p, r.adjusted(1, 1, -1, -1));
        ox += os + 1;
    };
    if (index.data(AssetItemsModel::LockedRole).toBool())
        overlay(QStringLiteral("lock"));
    if (index.data(AssetItemsModel::CheckedOutRole).toBool())
        overlay(QStringLiteral("checked-out"));
    if (index.data(AssetItemsModel::LinksRole).toUInt() > 1)
        overlay(QStringLiteral("link"));

    // name
    QRect nr = nameRect(cell, opt.fontMetrics);
    const QString name = index.data().toString();
    p->setFont(opt.font);
    const QString shown = opt.fontMetrics.elidedText(name, Qt::ElideRight, nr.width() - 4);
    if (selected) {
        const int w = m_list ? opt.fontMetrics.horizontalAdvance(shown) + 8 : qMin(nr.width(), opt.fontMetrics.horizontalAdvance(shown) + 10);
        QRect hl = m_list ? QRect(nr.left() - 4, nr.center().y() - 9, w, 18) : QRect(nr.center().x() - w / 2, nr.top(), w, nr.height());
        p->fillRect(hl, theme::kSelection);
        p->setPen(QColor(0x10, 0x14, 0x18));
    } else {
        p->setPen(theme::kText);
    }
    p->drawText(nr, (m_list ? Qt::AlignLeft : Qt::AlignHCenter) | Qt::AlignVCenter, shown);
    if (m_list) {
        p->setPen(theme::kTextDim);
        const QString info = QStringLiteral("%1   %2")
                                 .arg(assetTypeName(type),
                                      QDateTime::fromSecsSinceEpoch(index.data(AssetItemsModel::ModifiedRole).toUInt()
                                                                        ? index.data(AssetItemsModel::ModifiedRole).toUInt()
                                                                        : index.data(AssetItemsModel::CreatedRole).toUInt())
                                          .toString(QStringLiteral("yyyy-MM-dd HH:mm")));
        p->drawText(nr.adjusted(0, 0, -6, 0), Qt::AlignRight | Qt::AlignVCenter, info);
    }
    p->restore();
}

} // namespace obc
