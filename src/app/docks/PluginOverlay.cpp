#include "PluginOverlay.h"

#include "PluginsDock.h"
#include "Theme.h"
#include "Widgets.h"

#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace obc {

namespace {
constexpr int kTile = 54;

QListWidget *makeGrid(QWidget *parent, bool scroll)
{
    auto *g = new QListWidget(parent);
    g->setViewMode(QListView::IconMode);
    g->setResizeMode(QListView::Adjust);
    g->setMovement(QListView::Static);
    g->setUniformItemSizes(true);
    g->setGridSize(QSize(kTile, kTile));
    g->setSpacing(0);
    g->setItemDelegate(new PluginTileDelegate(g));
    g->setFrameShape(QFrame::NoFrame);
    g->setContextMenuPolicy(Qt::CustomContextMenu);
    if (!scroll) {
        g->setFixedHeight(kTile + 4);
        g->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        g->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        g->setWrapping(false);
        g->setFlow(QListView::LeftToRight);
    }
    return g;
}
} // namespace

PluginOverlay::PluginOverlay(QWidget *parent)
    : QFrame(parent)
{
    setObjectName(QStringLiteral("pluginOverlay"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(QStringLiteral("QFrame#pluginOverlay { background: #2b2e33; border: 1px solid #4a4d52; border-radius: 3px; }"
                                 "QLabel { color: #d4d7db; }"));
    setFocusPolicy(Qt::StrongFocus);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(14, 8, 10, 10);
    lay->setSpacing(4);

    auto *head = new QHBoxLayout;
    head->addWidget(new QLabel(tr("Favorites"), this));
    head->addStretch(1);
    auto *close = ui::toolButton(this, QStringLiteral("close"), tr("Close (Escape)"));
    connect(close, &QToolButton::clicked, this, &PluginOverlay::closeOverlay);
    head->addWidget(close);
    lay->addLayout(head);
    m_favList = makeGrid(this, false);
    lay->addWidget(m_favList);
    lay->addWidget(new QLabel(tr("Recently Used"), this));
    m_recentList = makeGrid(this, false);
    lay->addWidget(m_recentList);
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("Search…"));
    m_search->setClearButtonEnabled(true);
    m_search->installEventFilter(this);
    lay->addWidget(m_search);
    m_grid = makeGrid(this, true);
    lay->addWidget(m_grid, 1);

    for (QListWidget *l : {m_favList, m_recentList, m_grid}) {
        connect(l, &QListWidget::itemClicked, this, &PluginOverlay::choose);
        connect(l, &QListWidget::customContextMenuRequested, this, [this, l](const QPoint &pos) {
            QListWidgetItem *it = l->itemAt(pos);
            if (!it)
                return;
            const QString id = it->data(PluginsDock::PluginIdRole).toString();
            QMenu menu;
            if (m_favorites.contains(id)) {
                menu.addAction(tr("Remove from Favorites"), this, [this, id] {
                    m_favorites.removeAll(id);
                    saveFavorites();
                    rebuildSmallLists();
                });
            } else {
                menu.addAction(tr("Add to Favorites"), this, [this, id] {
                    m_favorites.append(id);
                    saveFavorites();
                    rebuildSmallLists();
                });
            }
            menu.exec(l->viewport()->mapToGlobal(pos));
        });
    }
    connect(m_search, &QLineEdit::textChanged, this, &PluginOverlay::rebuildGrid);
    connect(m_search, &QLineEdit::returnPressed, this, &PluginOverlay::chooseCurrent);

    m_favorites = QSettings().value(QStringLiteral("pluginOverlay/favorites")).toStringList();
    hide();
}

void PluginOverlay::setCatalog(const PluginCatalog &catalog)
{
    m_catalog = catalog;
    m_all = addable();
    rebuildGrid();
    rebuildSmallLists();
}

void PluginOverlay::setRenderEngine(const QString &renderEngine)
{
    m_renderEngine = renderEngine;
    m_all = addable();
    rebuildGrid();
    rebuildSmallLists();
}

void PluginOverlay::setIconProvider(std::function<QPixmap(const PluginInfo &)> fn)
{
    m_icon = std::move(fn);
}

void PluginOverlay::refreshIcons()
{
    if (!m_icon)
        return;
    for (QListWidget *l : {m_favList, m_recentList, m_grid}) {
        for (int i = 0; i < l->count(); ++i) {
            QListWidgetItem *it = l->item(i);
            if (const PluginInfo *p = findPlugin(it->data(PluginsDock::PluginIdRole).toString()))
                it->setData(Qt::DecorationRole, m_icon(*p));
        }
    }
}

QList<PluginInfo> PluginOverlay::addable() const
{
    QList<PluginInfo> out;
    for (const PluginInfo &p : m_catalog.filtered(QString(), m_renderEngine, QString()))
        if (PluginCatalog::isContainerProperty(p.kind))
            out.append(p);
    return out;
}

const PluginInfo *PluginOverlay::findPlugin(const QString &id) const
{
    for (const PluginInfo &p : m_all)
        if (p.id == id)
            return &p;
    return nullptr;
}

QListWidgetItem *PluginOverlay::makeItem(const PluginInfo &p) const
{
    auto *item = new QListWidgetItem(p.displayName);
    item->setData(PluginsDock::PluginIdRole, p.id);
    item->setData(PluginsDock::PluginKindRole, int(p.kind));
    item->setToolTip(QStringLiteral("%1\n%2").arg(p.displayName, p.id));
    if (m_icon)
        item->setData(Qt::DecorationRole, m_icon(p));
    return item;
}

void PluginOverlay::rebuildGrid()
{
    const QString text = m_search->text().trimmed();
    m_grid->clear();
    for (const PluginInfo &p : std::as_const(m_all)) {
        if (!text.isEmpty() && !p.displayName.contains(text, Qt::CaseInsensitive)
            && !p.id.contains(text, Qt::CaseInsensitive))
            continue;
        m_grid->addItem(makeItem(p));
    }
    if (m_grid->count() > 0)
        m_grid->setCurrentRow(0);
}

void PluginOverlay::rebuildSmallLists()
{
    m_favList->clear();
    for (const QString &id : std::as_const(m_favorites))
        if (const PluginInfo *p = findPlugin(id))
            m_favList->addItem(makeItem(*p));
    m_recentList->clear();
    for (const QString &id : std::as_const(m_recent))
        if (const PluginInfo *p = findPlugin(id))
            m_recentList->addItem(makeItem(*p));
}

void PluginOverlay::saveFavorites() const
{
    QSettings().setValue(QStringLiteral("pluginOverlay/favorites"), m_favorites);
}

void PluginOverlay::noteUsed(const PluginInfo &p)
{
    m_recent.removeAll(p.id);
    m_recent.prepend(p.id);
    while (m_recent.size() > 6)
        m_recent.removeLast();
    rebuildSmallLists();
}

void PluginOverlay::openFor(const QList<int> &handles)
{
    m_targets = handles;
    m_search->clear();
    rebuildGrid();
    show();
    raise();
    m_search->setFocus();
}

void PluginOverlay::setSearchText(const QString &text)
{
    m_search->setText(text);
}

bool PluginOverlay::chooseCurrent()
{
    QListWidgetItem *it = m_grid->currentItem();
    if (!it && m_grid->count() > 0)
        it = m_grid->item(0);
    if (!it)
        return false;
    choose(it);
    return true;
}

void PluginOverlay::choose(QListWidgetItem *item)
{
    if (!item)
        return;
    const PluginInfo *p = findPlugin(item->data(PluginsDock::PluginIdRole).toString());
    if (!p)
        return;
    const PluginInfo chosen = *p;
    const QList<int> targets = m_targets;
    noteUsed(chosen);
    closeOverlay();
    emit pluginChosen(targets, chosen);
}

void PluginOverlay::closeOverlay()
{
    hide();
    emit closed();
}

bool PluginOverlay::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_search && e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        switch (k->key()) {
        case Qt::Key_Escape:
            closeOverlay();
            return true;
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_Left:
        case Qt::Key_Right: {
            // The arrow keys move the highlight in the grid.
            const int cols = qMax(1, m_grid->viewport()->width() / kTile);
            int row = qMax(0, m_grid->currentRow());
            const int step = (k->key() == Qt::Key_Left || k->key() == Qt::Key_Right) ? 1 : cols;
            row += (k->key() == Qt::Key_Up || k->key() == Qt::Key_Left) ? -step : step;
            if (m_grid->count() > 0)
                m_grid->setCurrentRow(qBound(0, row, m_grid->count() - 1));
            return true;
        }
        default:
            break;
        }
    }
    return QFrame::eventFilter(o, e);
}

void PluginOverlay::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape) {
        closeOverlay();
        return;
    }
    QFrame::keyPressEvent(e);
}

} // namespace obc
