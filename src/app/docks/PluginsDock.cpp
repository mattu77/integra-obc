#include "PluginsDock.h"

#include <QMenu>

#include "DragMime.h"
#include "Theme.h"
#include "assets/ServerTreeModel.h"
#include "engine/CommandBackend.h"
#include "gh/GhRecords.h"
#include "model/MediaAssets.h"

#include <QDragEnterEvent>
#include <QMimeData>

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QSet>
#include <QSplitter>
#include <QVBoxLayout>

namespace obc {

namespace {
constexpr int kTileW = 52;
constexpr int kTileH = 52;
constexpr int kLabelH = 15;

// Grid that drags plugins (kPluginMime) onto the Scene Tree / Scene Editor; a scene from the
// Asset View dropped on a GFX tile becomes that channel's scene (gfx-channels.md GFX§8.6).
class PluginGrid : public QListWidget
{
public:
    using QListWidget::QListWidget;
    std::function<void(int channel, const QString &uuid)> gfxSceneDropped;

protected:
    // The GFX channel (picture number) under `pos` when `m` carries an Asset View scene, else 0.
    int gfxTarget(const QMimeData *m, const QPoint &pos, QString *uuid) const
    {
        if (!m || !m->hasFormat(QString::fromLatin1(kAssetMimeType)))
            return 0;
        const QListWidgetItem *it = itemAt(pos);
        const int n = it ? media::liveChannelOf(it->data(PluginsDock::PluginIdRole).toString()) : 0;
        if (!media::isGfx(n))
            return 0;
        for (const DraggedAsset &a : decodeDraggedAssets(m->data(QString::fromLatin1(kAssetMimeType))))
            if (a.type == gh::ObjectType::Scene) {
                if (uuid)
                    *uuid = a.id.toEngineString();
                return n;
            }
        return 0;
    }
    void dragEnterEvent(QDragEnterEvent *e) override
    {
        // Scenes only (where a GFX tile is): the grid's own tiles are never moved.
        if (e->mimeData()->hasFormat(QString::fromLatin1(kAssetMimeType))) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
        } else {
            e->ignore();
        }
    }
    void dragMoveEvent(QDragMoveEvent *e) override
    {
        if (gfxTarget(e->mimeData(), e->position().toPoint(), nullptr)) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
        } else {
            e->ignore();
        }
    }
    void dropEvent(QDropEvent *e) override
    {
        QString uuid;
        const int n = gfxTarget(e->mimeData(), e->position().toPoint(), &uuid);
        if (!n) {
            e->ignore();
            return;
        }
        e->setDropAction(Qt::CopyAction);
        e->accept();
        if (gfxSceneDropped)
            gfxSceneDropped(n, uuid);
    }
    QStringList mimeTypes() const override { return {QString::fromLatin1(kPluginMime)}; }
    QMimeData *mimeData(const QList<QListWidgetItem *> &items) const override
    {
        if (items.isEmpty())
            return nullptr;
        const QListWidgetItem *it = items.first();
        auto *m = new QMimeData;
        m->setData(QString::fromLatin1(kPluginMime),
                   encodePlugin({it->data(PluginsDock::PluginIdRole).toString(),
                                 it->data(PluginsDock::PluginKindRole).toInt(), it->text()}));
        return m;
    }
    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }
};
} // namespace

QSize PluginTileDelegate::sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const
{
    return {kTileW + 2, kTileH + 2};
}

void PluginTileDelegate::paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const
{
    p->save();
    const QRect r = opt.rect.adjusted(1, 1, -1, -1);
    const bool selected = opt.state & QStyle::State_Selected;
    p->fillRect(r, theme::kPanel);
    const QRect label(r.left(), r.top(), r.width(), kLabelH);
    p->fillRect(label, selected ? theme::kSelection : theme::kLabel);
    QFont f = opt.font;
    f.setPixelSize(11);
    QString text = index.data().toString();
    QFontMetrics fm(f);
    if (fm.horizontalAdvance(text) > label.width() - 4) {
        f.setPixelSize(9);
        fm = QFontMetrics(f);
    }
    p->setFont(f);
    p->setPen(selected ? QColor(0x10, 0x14, 0x18) : QColor(Qt::white));
    p->drawText(label.adjusted(2, 0, -2, 0), Qt::AlignCenter, fm.elidedText(text, Qt::ElideRight, label.width() - 4));

    const QPixmap pm = index.data(Qt::DecorationRole).value<QPixmap>();
    const QRect iconRect(r.left(), label.bottom() + 1, r.width(), r.bottom() - label.bottom() - 1);
    if (!pm.isNull()) {
        const QSize s = pm.size().scaled(iconRect.size() - QSize(6, 4), Qt::KeepAspectRatio);
        const QRect target(QPoint(iconRect.center().x() - s.width() / 2, iconRect.center().y() - s.height() / 2), s);
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        p->drawPixmap(target, pm);
    }
    if (!(opt.state & QStyle::State_Enabled)) {
        p->fillRect(r, QColor(30, 34, 38, 150));
    }
    p->restore();
}

PluginsDock::PluginsDock(QWidget *parent)
    : QWidget(parent)
{
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto *split = new QSplitter(Qt::Horizontal, this);
    split->setHandleWidth(6);
    lay->addWidget(split);

    // Categories
    auto *left = new QWidget(split);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->setSpacing(0);
    auto *hdr = new QLabel(tr("Categories"), left);
    hdr->setObjectName(QStringLiteral("sectionHeader"));
    ll->addWidget(hdr);
    m_categories = new QListWidget(left);
    m_categories->setObjectName(QStringLiteral("categoryList"));
    m_categories->setIconSize(QSize(14, 14));
    ll->addWidget(m_categories, 1);

    // Grid
    auto *right = new QWidget(split);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 4, 0, 4);
    rl->setSpacing(4);
    m_kind = new QComboBox(right);
    m_kind->setObjectName(QStringLiteral("pluginFilterCombo"));
    m_kind->addItem(theme::icon(QStringLiteral("all")), tr("All"), -1);
    m_kind->addItem(theme::icon(QStringLiteral("geometry-plugin")), tr("Geometry"), int(PluginInfo::Kind::Geometry));
    m_kind->addItem(theme::icon(QStringLiteral("function-plugin")), tr("Container"),
                    int(PluginInfo::Kind::ContainerFunction));
    m_kind->addItem(theme::icon(QStringLiteral("scene")), tr("Scene"), int(PluginInfo::Kind::SceneFunction));
    // Classic shader plugins (`#c*SHADER SET`, PSH§2.5) and, in Modern scenes, the renderer shaders
    // (`#c*RENDERER_SHADER_PLUGIN SET`, SKA§34.4; the catalogue's PLUGINTYPE_SHADER group, folder Material).
    m_kind->addItem(theme::icon(QStringLiteral("shader-plugin")), tr("Shader"), int(PluginInfo::Kind::Shader));
    m_kind->addItem(theme::icon(QStringLiteral("image-plugin")), tr("Image"), int(PluginInfo::Kind::Image));
    m_kind->addItem(theme::icon(QStringLiteral("alpha")), tr("Built-in"), int(PluginInfo::Kind::BuiltIn));
    m_kind->addItem(theme::icon(QStringLiteral("material")), tr("Material"), int(PluginInfo::Kind::MaterialDefinition));
    rl->addWidget(m_kind);
    m_grid = new PluginGrid(right);
    m_grid->setViewMode(QListView::IconMode);
    m_grid->setResizeMode(QListView::Adjust);
    m_grid->setMovement(QListView::Static);
    m_grid->setUniformItemSizes(true);
    m_grid->setGridSize(QSize(kTileW + 2, kTileH + 2));
    m_grid->setSpacing(0);
    m_grid->setItemDelegate(new PluginTileDelegate(m_grid));
    // Drag plugins onto containers (scene-tree-commands.md §5.1, §5.4).
    m_grid->setDragEnabled(true);
    m_grid->setDragDropMode(QAbstractItemView::DragDrop); // drops: Asset View scenes on GFX tiles (PluginGrid)
    m_grid->setDefaultDropAction(Qt::CopyAction);
    static_cast<PluginGrid *>(m_grid)->gfxSceneDropped = [this](int channel, const QString &uuid) { emit gfxSceneDropped(channel, uuid); };
    m_grid->setSelectionMode(QAbstractItemView::SingleSelection);
    // Media Assets (live-inputs.md LI§5): a Live entry is added to the scene as DVE / Hybrid.
    m_grid->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_grid, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *it = m_grid->itemAt(pos);
        const QString id = it ? it->data(PluginIdRole).toString() : QString();
        const int n = media::liveChannelOf(id);
        if (!n)
            return; // Live, Clip, GFX and Image channels (LI§5, CL§7, gfx-channels.md GFX§8.6, image-channels.md IC§5)
        QMenu menu(this);
        mediaAssetMenu(&menu, id);
        menu.exec(m_grid->viewport()->mapToGlobal(pos));
    });
    rl->addWidget(m_grid, 1);
    m_search = new QLineEdit(right);
    m_search->setPlaceholderText(tr("Search…"));
    m_search->addAction(theme::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    m_search->setClearButtonEnabled(true);
    rl->addWidget(m_search);

    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({125, 370});

    connect(m_categories, &QListWidget::currentRowChanged, this, &PluginsDock::rebuildGrid);
    connect(m_kind, &QComboBox::currentIndexChanged, this, &PluginsDock::rebuildGrid);
    connect(m_search, &QLineEdit::textChanged, this, &PluginsDock::rebuildGrid);

    rebuildCategories();
}

void PluginsDock::setCatalog(const PluginCatalog &catalog)
{
    m_catalog = catalog;
    rebuildCategories();
}

void PluginsDock::setRenderEngine(const QString &renderEngine)
{
    if (m_renderEngine == renderEngine)
        return;
    m_renderEngine = renderEngine;
    rebuildGrid();
}

void PluginsDock::setIconSource(IconService *icons)
{
    m_icons = icons;
}

void PluginsDock::retryIcons()
{
    m_iconRequested.clear();
    requestIcons();
}

namespace {
// Every kind is listed; renderer shaders (V4 materials, SKA§34.4) only for Modern scenes, by their
// engines (PluginCatalog forces V4).
bool listed(const PluginInfo &p)
{
    Q_UNUSED(p);
    return true;
}
} // namespace

void PluginsDock::rebuildCategories()
{
    const QString current = m_categories->currentItem() ? m_categories->currentItem()->text() : QString();
    const QSignalBlocker block(m_categories);
    m_categories->clear();
    m_categories->addItem(new QListWidgetItem(theme::icon(QStringLiteral("folder")), tr("All")));
    QSet<QString> used; // categories with something the dock lists
    for (const PluginInfo &p : m_catalog.filtered(QString(), QString(), QString()))
        if (listed(p))
            used.insert(p.category);
    for (const QString &c : m_catalog.categories())
        if (used.contains(c))
            m_categories->addItem(new QListWidgetItem(theme::icon(QStringLiteral("folder")), c));
    int row = 0;
    for (int i = 0; i < m_categories->count(); ++i) {
        if (m_categories->item(i)->text() == current)
            row = i;
    }
    m_categories->setCurrentRow(row);
    rebuildGrid();
}

void PluginsDock::mediaAssetMenu(QMenu *menu, const QString &id)
{
    const int n = media::liveChannelOf(id);
    if (!n)
        return;
    menu->addAction(tr("Add as DVE"), this, [this, id] { emit mediaAssetRequested(id, false); });
    // An Image channel works as DVE only (IC§5).
    if (!media::isImage(n))
        menu->addAction(tr("Add as Hybrid"), this, [this, id] { emit mediaAssetRequested(id, true); });
    // A GFX channel's scene / an Image channel's image and settings, whatever its target (also
    // a channel only an image zone uses).
    if (media::isGfx(n) || media::isImage(n)) {
        menu->addSeparator();
        menu->addAction(tr("Edit in Media Assets"), this, [this, n] { emit mediaAssetEditRequested(n); });
    }
}

QPixmap PluginsDock::fallbackIcon(const PluginInfo &p) const
{
    QString name;
    switch (p.kind) {
    case PluginInfo::Kind::Geometry:
        name = p.id == QLatin1String("BUILT_IN*GEOM*TEXT") || p.id == QLatin1String("BUILT_IN*GEOM*CLASSIC_TEXT") ? QStringLiteral("text")
                                                                                                               : QStringLiteral("geometry-plugin");
        break;
    case PluginInfo::Kind::ContainerFunction:
    case PluginInfo::Kind::SceneFunction:
        name = QStringLiteral("function-plugin");
        break;
    case PluginInfo::Kind::Shader:
    case PluginInfo::Kind::RendererShader:
        name = QStringLiteral("shader-plugin");
        break;
    case PluginInfo::Kind::Image:
        name = p.id.startsWith(QLatin1String("BUILT_IN*IMAGE*LIVE"))   ? QStringLiteral("live-input")
               : p.id.startsWith(QLatin1String("BUILT_IN*IMAGE*CLIP")) ? QStringLiteral("clip-input")
               : p.id.startsWith(QLatin1String("BUILT_IN*IMAGE*GFX"))  ? QStringLiteral("gfx-channel")
               : p.id.startsWith(QLatin1String("BUILT_IN*IMAGE*IMAGECHANNEL")) ? QStringLiteral("image-channel")
                                                                        : QStringLiteral("image-plugin");
        break;
    case PluginInfo::Kind::BuiltIn: {
        static const QHash<QString, QString> byId = {
            {QStringLiteral("ALPHA"), QStringLiteral("alpha")}, {QStringLiteral("EXPERT"), QStringLiteral("expert")},
            {QStringLiteral("LIGHT"), QStringLiteral("light")}, {QStringLiteral("KEY"), QStringLiteral("key")},
            {QStringLiteral("SUBSCENE"), QStringLiteral("subscene")},
            {QStringLiteral("SCRIPT"), QStringLiteral("script")},
            // B4f global built-ins (PB4F; icons drawn for OBC).
            {QStringLiteral("EXTRUSION"), QStringLiteral("extrusion")},
            {QStringLiteral("GLOW"), QStringLiteral("glow")}, {QStringLiteral("CLIPPER_TARGET"), QStringLiteral("clipper")},
            {QStringLiteral("LOOK_AT"), QStringLiteral("look-at")}, {QStringLiteral("PRIORITY"), QStringLiteral("zsort")},
            {QStringLiteral("WINDOW_MASK"), QStringLiteral("window-mask")}, {QStringLiteral("MASK_SOURCE"), QStringLiteral("mask-source")}, {QStringLiteral("MASK_TARGET"), QStringLiteral("mask-target")}, {QStringLiteral("INSTANCING_PLUGIN"), QStringLiteral("instancing")},
            {QStringLiteral("INSTANCING_PRODUCER_PLUGIN"), QStringLiteral("instancing")}, {QStringLiteral("PROJECTOR"), QStringLiteral("projector")},
            {QStringLiteral("PROJECTION_TARGET"), QStringLiteral("projector")}, {QStringLiteral("VIRTUAL_WINDOW"), QStringLiteral("virtual-window")},
                {QStringLiteral("SHADOW_CASTER"), QStringLiteral("shadow-caster")}, {QStringLiteral("SHADOW_RECEIVER"), QStringLiteral("shadow-receiver")}};
        name = byId.value(p.id, QStringLiteral("plugin"));
        break;
    }
    case PluginInfo::Kind::MaterialDefinition:
        name = QStringLiteral("material");
        break;
    }
    return theme::icon(name).pixmap(28, 28);
}

void PluginsDock::rebuildGrid()
{
    const int row = m_categories->currentRow();
    const QString category = row > 0 ? m_categories->item(row)->text() : QString();
    const int kind = m_kind->currentData().toInt();
    m_grid->clear();
    for (const PluginInfo &p : m_catalog.filtered(category, m_renderEngine, m_search->text())) {
        const bool sameKind = int(p.kind) == kind || (kind == int(PluginInfo::Kind::Shader) && p.kind == PluginInfo::Kind::RendererShader);
        if ((kind >= 0 && !sameKind) || !listed(p))
            continue;
        auto *item = new QListWidgetItem(p.displayName);
        item->setData(PluginIdRole, p.id);
        item->setData(PluginKindRole, int(p.kind));
        item->setToolTip(QStringLiteral("%1\n%2  [%3]").arg(p.displayName, p.id, p.category));
        const QPixmap pm = m_iconCache.value(p.id);
        item->setData(Qt::DecorationRole, pm.isNull() ? fallbackIcon(p) : pm);
        m_grid->addItem(item);
    }
    requestIcons();
}

void PluginsDock::requestIcons()
{
    for (int i = 0; i < m_grid->count(); ++i)
        requestIcon(m_grid->item(i)->data(PluginIdRole).toString());
}

void PluginsDock::requestIcon(const QString &id)
{
    if (!m_icons || !m_icons->isAvailable() || id.isEmpty())
        return;
    if (m_iconCache.contains(id) || m_iconRequested.value(id))
        return;
    m_iconRequested.insert(id, true);
    m_icons->requestIconPng(id, 64, 64, this, [this, id](const QByteArray &png, const QString &) {
        QPixmap pm;
        if (png.isEmpty() || !pm.loadFromData(png, "PNG"))
            return;
        pm = theme::forDarkTheme(pm);
        m_iconCache.insert(id, pm);
        for (int j = 0; j < m_grid->count(); ++j) {
            if (m_grid->item(j)->data(PluginIdRole).toString() == id)
                m_grid->item(j)->setData(Qt::DecorationRole, pm);
        }
        emit iconsUpdated();
    });
}

QPixmap PluginsDock::iconFor(const PluginInfo &p)
{
    const QPixmap pm = m_iconCache.value(p.id);
    if (!pm.isNull())
        return pm;
    requestIcon(p.id);
    return fallbackIcon(p);
}

} // namespace obc
