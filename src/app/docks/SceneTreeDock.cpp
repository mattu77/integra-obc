#include "SceneTreeDock.h"

#include "DragMime.h"
#include "PluginOverlay.h"
#include "OverflowRow.h"
#include "Theme.h"
#include "TreeIcons.h"
#include "Widgets.h"
#include "assets/ServerTreeModel.h"
#include "model/SceneSession.h"

#include <QApplication>
#include <QComboBox>
#include <QDrag>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpressionValidator>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

namespace obc {

namespace {

const QColor kRowNormal(0x36, 0x39, 0x3d);
const QColor kRowHover(0x3e, 0x41, 0x46);
const QColor kRowHidden(0x50, 0x53, 0x57);
const QColor kRowSelected(0x86, 0xbe, 0xff);
const QColor kClusterSelected(0x3b, 0x3f, 0x44);
const QColor kTextDark(0x10, 0x14, 0x18);

// SVG icon rendered in a colour (dark icons on the light selected row).
QPixmap tintedIcon(const QString &name, int px, const QColor &color, qreal dpr)
{
    static QHash<QString, QPixmap> cache;
    const QString key = QStringLiteral("%1/%2/%3/%4").arg(name).arg(px).arg(color.rgba()).arg(dpr);
    auto it = cache.constFind(key);
    if (it != cache.constEnd())
        return *it;
    QPixmap pm = theme::icon(name).pixmap(QSize(px, px), dpr);
    {
        QPainter p(&pm);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(pm.rect(), color);
    }
    cache.insert(key, pm);
    return pm;
}

bool hasMime(const QMimeData *m, const char *type)
{
    return m && m->hasFormat(QString::fromLatin1(type));
}

} // namespace

// ===========================================================================
// Delegate

SceneTreeDelegate::SceneTreeDelegate(EngineIconCache *icons, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_icons(icons)
{
}

SceneTreeRowLayout SceneTreeDelegate::layout(const QStyleOptionViewItem &opt, const QModelIndex &index) const
{
    SceneTreeRowLayout l;
    const QList<TreeItem> items = index.data(SceneTreeModel::ItemsRole).value<QList<TreeItem>>();
    const QRect r = opt.rect;
    const int top = r.top() + 2;
    const int x0 = r.left() + 2;
    l.strip = QRect(x0, top, 3, 32);
    l.eye = QRect(x0 + 6, top + 2, 14, 14);
    l.lock = QRect(x0 + 6, top + 16, 14, 14);
    int cx = x0 + 26;
    const int clusterLeft = cx - 2;
    for (int i = 0; i < items.size(); ++i) {
        const bool transform = items[i].kind == TreeItem::Kind::Transformation;
        const int w = transform ? 22 : kIconCell;
        l.icons.append(QRect(cx + (w - 22) / 2, top + 5, 22, 22));
        cx += w;
    }
    if (items.isEmpty())
        cx += 22;
    l.cluster = QRect(clusterLeft, top + 2, cx - clusterLeft + 2, 28);
    l.plus = QRect(cx + 8, top + 10, 12, 12);
    const QString name = index.data().toString();
    const int textW = qMax(24, opt.fontMetrics.horizontalAdvance(name));
    l.name = QRect(l.plus.right() + 9, top, textW + 2, 32);
    l.box = QRect(x0, top, l.name.right() + 14 - x0, 32);
    return l;
}

QSize SceneTreeDelegate::sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &index) const
{
    const SceneTreeRowLayout l = layout(opt, index);
    return {l.box.width() + 8, kRowHeight};
}

QPixmap SceneTreeDelegate::iconFor(const TreeItem &item, int px) const
{
    if (m_icons) {
        const QPixmap pm = m_icons->get(EngineIconCache::keyFor(item));
        if (!pm.isNull())
            return pm;
    }
    return theme::icon(EngineIconCache::fallbackFor(item)).pixmap(px, px);
}

void SceneTreeDelegate::paint(QPainter *p, const QStyleOptionViewItem &optIn, const QModelIndex &index) const
{
    QStyleOptionViewItem opt = optIn;
    initStyleOption(&opt, index);
    const SceneTreeRowLayout l = layout(opt, index);
    const bool selected = opt.state & QStyle::State_Selected;
    const bool hover = opt.state & QStyle::State_MouseOver;
    const bool active = index.data(SceneTreeModel::ActiveRole).toBool();
    const bool effectiveActive = index.data(SceneTreeModel::EffectiveActiveRole).toBool();
    const bool locked = index.data(SceneTreeModel::LockedRole).toBool();
    const bool merged = index.data(SceneTreeModel::MergedRole).toBool();
    const int label = index.data(SceneTreeModel::LabelRole).toInt();
    const int handle = index.data(SceneTreeModel::HandleRole).toInt();
    const QList<TreeItem> items = index.data(SceneTreeModel::ItemsRole).value<QList<TreeItem>>();
    const qreal dpr = p->device()->devicePixelRatioF();

    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setRenderHint(QPainter::SmoothPixmapTransform);

    QColor bg = selected ? kRowSelected : (!active ? kRowHidden : (hover ? kRowHover : kRowNormal));
    const QColor labelColor = (label > 0 && label < m_colors.size()) ? m_colors[label] : QColor();
    if (labelColor.isValid() && m_highlightComplete && !selected)
        bg = labelColor;
    QPainterPath box;
    box.addRoundedRect(QRectF(l.box), 3, 3);
    p->fillPath(box, bg);
    if (labelColor.isValid()) {
        QPainterPath strip;
        strip.addRoundedRect(QRectF(l.strip), 1.5, 1.5);
        p->fillPath(strip, labelColor);
    }
    if (handle && handle == m_dropTarget) {
        p->setPen(QPen(Qt::white, 1.5));
        p->drawPath(box);
    }

    // Dim hidden containers and their subtrees.
    if (!effectiveActive)
        p->setOpacity(0.55);

    const QColor iconColor = selected ? kTextDark : QColor(0xc9, 0xcd, 0xd2);
    p->drawPixmap(l.eye, tintedIcon(active ? QStringLiteral("eye") : QStringLiteral("eye-off"), l.eye.width(), iconColor, dpr));
    p->drawPixmap(l.lock, tintedIcon(locked ? QStringLiteral("lock") : QStringLiteral("lock-open"), l.lock.width(), iconColor, dpr));

    if (selected) {
        QPainterPath cl;
        cl.addRoundedRect(QRectF(l.cluster), 3, 3);
        p->fillPath(cl, kClusterSelected);
    }
    for (int i = 0; i < items.size() && i < l.icons.size(); ++i) {
        const TreeItem &it = items[i];
        QPixmap pm;
        if (it.kind == TreeItem::Kind::Transformation)
            pm = tintedIcon(QStringLiteral("axes"), 22, QColor(0xc9, 0xcd, 0xd2), dpr);
        else if (merged && it.kind == TreeItem::Kind::Geometry && (!m_icons || m_icons->get(EngineIconCache::keyFor(it)).isNull()))
            pm = theme::icon(QStringLiteral("merged")).pixmap(22, 22);
        else
            pm = iconFor(it, 22);
        p->drawPixmap(l.icons[i], pm);
    }

    p->drawPixmap(l.plus, tintedIcon(QStringLiteral("plus"), l.plus.width(), selected ? kTextDark : Qt::white, dpr));
    p->setPen(selected ? kTextDark : theme::kText);
    p->setFont(opt.font);
    p->drawText(l.name, Qt::AlignVCenter | Qt::AlignLeft, index.data().toString());
    p->restore();
}

// ===========================================================================
// View

SceneTreeView::SceneTreeView(SceneSession *session, SceneTreeModel *model, SceneTreeDelegate *delegate, QWidget *parent)
    : QTreeView(parent)
    , m_session(session)
    , m_model(model)
    , m_delegate(delegate)
{
    setModel(model);
    setItemDelegate(delegate);
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setIndentation(15);
    setRootIsDecorated(true);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setMouseTracking(true);
    setAcceptDrops(true);
    setDragEnabled(false); // we start drags ourselves
    setDropIndicatorShown(false);
    setExpandsOnDoubleClick(false);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    setStyleSheet(QStringLiteral("QTreeView { padding-left: 12px; padding-top: 4px; background: #1e2226; border: none; }"
                                 "QTreeView::item:selected, QTreeView::item:hover { background: transparent; }"));
    viewport()->setAcceptDrops(true);

    connect(this, &QTreeView::expanded, this, [this](const QModelIndex &i) {
        if (!m_syncing)
            m_session->setOpen(handleAt(i), true);
    });
    connect(this, &QTreeView::collapsed, this, [this](const QModelIndex &i) {
        if (!m_syncing)
            m_session->setOpen(handleAt(i), false);
    });
}

int SceneTreeView::handleAt(const QModelIndex &i) const
{
    return i.isValid() ? i.data(SceneTreeModel::HandleRole).toInt() : 0;
}

QStyleOptionViewItem SceneTreeView::optionFor(const QModelIndex &index) const
{
    QStyleOptionViewItem opt;
    initViewItemOption(&opt);
    opt.rect = visualRect(index);
    opt.fontMetrics = QFontMetrics(font());
    return opt;
}

SceneTreeView::Hit SceneTreeView::hitTest(const QPoint &pos) const
{
    Hit h;
    h.index = indexAt(pos);
    if (!h.index.isValid())
        return h;
    const QStyleOptionViewItem opt = optionFor(h.index);
    if (pos.x() < opt.rect.left()) {
        h.zone = Zone::Branch;
        return h;
    }
    const SceneTreeRowLayout l = m_delegate->layout(opt, h.index);
    if (l.eye.adjusted(-2, -1, 2, 0).contains(pos)) {
        h.zone = Zone::Eye;
    } else if (l.lock.adjusted(-2, 0, 2, 1).contains(pos)) {
        h.zone = Zone::Lock;
    } else if (l.plus.adjusted(-4, -6, 4, 6).contains(pos)) {
        h.zone = Zone::Plus;
    } else if (l.cluster.contains(pos)) {
        h.zone = Zone::Box;
        for (int i = 0; i < l.icons.size(); ++i)
            if (l.icons[i].adjusted(-2, -3, 2, 3).contains(pos)) {
                h.zone = Zone::Icon;
                h.item = i;
            }
    } else if (l.name.adjusted(-4, 0, 8, 0).contains(pos)) {
        h.zone = Zone::Name;
    } else if (l.box.contains(pos)) {
        h.zone = Zone::Box;
    } else if (pos.x() > l.box.right()) {
        h.zone = Zone::RightOfBox;
    }
    return h;
}

QList<int> SceneTreeView::selectedHandles() const
{
    return m_session->selection();
}

QList<QModelIndex> SceneTreeView::visibleIndexes() const
{
    QList<QModelIndex> out;
    QModelIndex i = m_model->index(0, 0);
    while (i.isValid()) {
        out.append(i);
        i = indexBelow(i);
    }
    return out;
}

void SceneTreeView::applySelection(const QList<int> &handles, bool reveal)
{
    m_syncing = true;
    QItemSelection sel;
    for (int h : handles) {
        const QModelIndex i = m_model->indexForHandle(h);
        if (i.isValid())
            sel.select(i, i);
    }
    selectionModel()->select(sel, QItemSelectionModel::ClearAndSelect);
    if (!handles.isEmpty()) {
        const QModelIndex primary = m_model->indexForHandle(handles.first());
        if (primary.isValid()) {
            selectionModel()->setCurrentIndex(primary, QItemSelectionModel::NoUpdate);
            if (reveal) {
                for (QModelIndex p = primary.parent(); p.isValid(); p = p.parent())
                    setExpanded(p, true);
                scrollTo(primary, QAbstractItemView::EnsureVisible);
            }
        }
    }
    m_syncing = false;
    viewport()->update();
}

void SceneTreeView::applyExpansion()
{
    // The open state is stored in the scene (GET_EX `open`, §4.9).
    m_syncing = true;
    for (const SceneTreeRow &r : m_model->rows()) {
        if (!r.hasChildren())
            continue;
        const QModelIndex i = m_model->indexForHandle(r.handle);
        if (i.isValid() && isExpanded(i) != (r.open == 1))
            setExpanded(i, r.open == 1);
    }
    m_syncing = false;
}

void SceneTreeView::clickSelect(const QModelIndex &index, Qt::KeyboardModifiers mods)
{
    const int h = handleAt(index);
    if (!h)
        return;
    QList<int> sel = m_session->selection();
    if (mods & Qt::ControlModifier) {
        // Add or remove; the clicked one becomes primary (first).
        if (sel.contains(h)) {
            sel.removeAll(h);
        } else {
            sel.prepend(h);
        }
        m_anchor = h;
    } else if ((mods & Qt::ShiftModifier) && m_anchor && m_model->contains(m_anchor)) {
        const QList<QModelIndex> vis = visibleIndexes();
        int a = -1, b = -1;
        for (int i = 0; i < vis.size(); ++i) {
            if (handleAt(vis[i]) == m_anchor)
                a = i;
            if (handleAt(vis[i]) == h)
                b = i;
        }
        sel.clear();
        if (a >= 0 && b >= 0) {
            sel.append(h);
            for (int i = qMin(a, b); i <= qMax(a, b); ++i)
                if (handleAt(vis[i]) != h)
                    sel.append(handleAt(vis[i]));
        } else {
            sel = {h};
        }
    } else {
        sel = {h};
        m_anchor = h;
    }
    m_session->select(sel);
}

void SceneTreeView::mousePressEvent(QMouseEvent *e)
{
    cancelRename();
    m_pressed = false;
    m_pressToggles = false;
    m_pressModifiers = Qt::NoModifier;
    if (e->button() == Qt::RightButton) {
        // Right-click never changes the selection (ui §3.1).
        e->accept();
        return;
    }
    if (e->button() != Qt::LeftButton) {
        QTreeView::mousePressEvent(e);
        return;
    }
    setFocus(Qt::MouseFocusReason);
    const Hit hit = hitTest(e->position().toPoint());
    m_pressHit = hit;
    m_pressPos = e->position().toPoint();
    if (!hit.index.isValid()) {
        // Click on empty space: no traffic, the selection is kept.
        return;
    }
    const int h = handleAt(hit.index);
    const SceneTreeRow *row = m_model->row(h);
    if (!row)
        return;
    switch (hit.zone) {
    case Zone::Branch:
        if (row->hasChildren())
            setExpanded(hit.index, !isExpanded(hit.index));
        return;
    case Zone::Eye: {
        QList<int> targets{h};
        m_session->setActive(targets, !row->active);
        // The original selects the row ~0.5 s after an eye/lock click.
        QTimer::singleShot(500, this, [this, h] {
            if (m_model->contains(h) && !m_session->selection().contains(h))
                m_session->select({h});
        });
        return;
    }
    case Zone::Lock:
        m_session->setLocked({h}, !row->locked);
        QTimer::singleShot(500, this, [this, h] {
            if (m_model->contains(h) && !m_session->selection().contains(h))
                m_session->select({h});
        });
        return;
    case Zone::Plus:
        if (!m_session->selection().contains(h))
            m_session->select({h});
        emit overlayRequested(h);
        return;
    case Zone::Icon:
        // Selection and the property panel follow on the release, so a drag from here leaves
        // the panels as they are (a drop onto a container slot of the shown plugin) (ui §3.4).
        m_pressed = true;
        return;
    case Zone::Name:
    case Zone::Box:
    case Zone::RightOfBox:
        m_pressed = true;
        // Ctrl+click adds or removes the row, Ctrl+drag copies (ui §3.4): which of the two it
        // is shows only on the release, so the selection changes there. The drag then takes
        // the selection the row is part of, or the row alone.
        m_pressToggles = (e->modifiers() & Qt::ControlModifier) != 0;
        if (m_pressToggles)
            return;
        // The selection changes on the release, as in the original: a drag leaves the panels
        // showing what they show (a drop onto a container slot of a script or plugin), and
        // takes the selection the row is part of, or the row alone. A multi-selection is
        // reduced on the release.
        m_pressModifiers = e->modifiers();
        return;
    case Zone::None:
        return;
    }
}

void SceneTreeView::mouseMoveEvent(QMouseEvent *e)
{
    if (m_pressed && (e->buttons() & Qt::LeftButton)
        && (e->position().toPoint() - m_pressPos).manhattanLength() >= QApplication::startDragDistance()) {
        m_pressed = false;
        startDragFrom(m_pressHit);
        return;
    }
    // Presses are handled here, never by QTreeView (it has no press of its own):
    // its drag-selection would select from a stale press point to the cursor
    // (seen while dragging the transformation icon). Hover moves still go on.
    if (e->buttons() != Qt::NoButton) {
        e->accept();
        return;
    }
    QTreeView::mouseMoveEvent(e);
}

void SceneTreeView::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_pressed && e->button() == Qt::LeftButton && m_pressHit.index.isValid()
        && (m_pressHit.zone == Zone::Name || m_pressHit.zone == Zone::Box || m_pressHit.zone == Zone::RightOfBox)) {
        const int h = handleAt(m_pressHit.index);
        if (m_pressToggles) {
            clickSelect(m_pressHit.index, Qt::ControlModifier);
        } else if (m_pressModifiers & Qt::ShiftModifier) {
            clickSelect(m_pressHit.index, m_pressModifiers);
        } else if (m_session->selection().contains(h) && m_session->selection().size() > 1) {
            m_session->select({h});
            m_anchor = h;
        } else if (!m_session->selection().contains(h)) {
            clickSelect(m_pressHit.index, m_pressModifiers);
        }
    } else if (m_pressed && e->button() == Qt::LeftButton && m_pressHit.index.isValid() && m_pressHit.zone == Zone::Icon) {
        const int h = handleAt(m_pressHit.index);
        if (const SceneTreeRow *row = m_model->row(h)) {
            if (!m_session->selection().contains(h) || m_session->selection().size() > 1) {
                m_session->select({h});
                m_anchor = h;
            }
            if (const QList<TreeItem> shown = row->shownItems(); m_pressHit.item >= 0 && m_pressHit.item < shown.size())
                emit propertyClicked(h, shown[m_pressHit.item]);
        }
    }
    m_pressed = false;
    m_pressToggles = false;
    e->accept();
}

void SceneTreeView::mouseDoubleClickEvent(QMouseEvent *e)
{
    const Hit hit = hitTest(e->position().toPoint());
    if (e->button() == Qt::LeftButton && hit.index.isValid() && hit.zone == Zone::Name) {
        startRename(handleAt(hit.index));
        return;
    }
    e->accept();
}

void SceneTreeView::startDragFrom(const Hit &hit)
{
    if (!hit.index.isValid())
        return;
    const int h = handleAt(hit.index);
    const SceneTreeRow *row = m_model->row(h);
    if (!row)
        return;
    auto *mime = new QMimeData;
    QPixmap pm;
    const QList<TreeItem> shown = row->shownItems();
    if (hit.zone == Zone::Icon && hit.item >= 0 && hit.item < shown.size()) {
        const TreeItem &it = shown[hit.item];
        if (!it.copyable()) {
            delete mime;
            return;
        }
        mime->setData(QString::fromLatin1(kPropertyMime), encodeProperty(m_session->scene(), h, it.token));
        pm = theme::icon(EngineIconCache::fallbackFor(it)).pixmap(22, 22);
    } else {
        QList<int> handles = m_session->selection().contains(h) ? m_session->selection() : QList<int>{h};
        mime->setData(QString::fromLatin1(kContainersMime), encodeContainers(m_session->scene(), handles));
        const QStyleOptionViewItem opt = optionFor(hit.index);
        const SceneTreeRowLayout l = m_delegate->layout(opt, hit.index);
        pm = viewport()->grab(l.box);
    }
    auto *drag = new QDrag(this);
    drag->setMimeData(mime);
    if (!pm.isNull())
        drag->setPixmap(pm);
    drag->exec(Qt::MoveAction | Qt::CopyAction | Qt::LinkAction, Qt::MoveAction);
}

void SceneTreeView::startRename(int handle, const QList<int> &handles)
{
    cancelRename();
    const QModelIndex i = m_model->indexForHandle(handle);
    if (!i.isValid())
        return;
    scrollTo(i);
    const QStyleOptionViewItem opt = optionFor(i);
    const SceneTreeRowLayout l = m_delegate->layout(opt, i);
    auto *edit = new QLineEdit(viewport());
    edit->setObjectName(QStringLiteral("sceneTreeRename"));
    edit->setText(i.data().toString());
    // Names may not contain $ / \ @ * ? % " { } (docs).
    edit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[^$/\\\\@*?%\"{}]*")), edit));
    edit->setGeometry(QRect(l.name.left() - 3, l.box.top() + 5, qMax(140, l.name.width() + 40), l.box.height() - 10));
    edit->selectAll();
    edit->show();
    edit->setFocus();
    m_renameEdit = edit;
    m_renameHandles = handles.isEmpty() ? QList<int>{handle} : handles;
    connect(edit, &QLineEdit::returnPressed, this, [this, edit] {
        // Enter commits (§4.2); losing focus cancels.
        const QString text = edit->text();
        const QList<int> targets = m_renameHandles;
        m_renameHandles.clear();
        edit->deleteLater();
        m_renameEdit = nullptr;
        setFocus();
        if (!text.trimmed().isEmpty())
            m_session->rename(targets, text);
    });
    edit->installEventFilter(this);
    connect(edit, &QLineEdit::editingFinished, this, [this, edit] {
        if (m_renameEdit == edit && !edit->hasFocus())
            cancelRename();
    });
}

void SceneTreeView::cancelRename()
{
    if (m_renameEdit) {
        QLineEdit *e = m_renameEdit;
        m_renameEdit = nullptr;
        m_renameHandles.clear();
        e->hide();
        e->deleteLater();
    }
}

void SceneTreeView::moveCurrent(int delta, bool toEnd)
{
    const QList<QModelIndex> vis = visibleIndexes();
    if (vis.isEmpty())
        return;
    const QList<int> sel = m_session->selection();
    int cur = -1;
    if (!sel.isEmpty())
        for (int i = 0; i < vis.size(); ++i)
            if (handleAt(vis[i]) == sel.first())
                cur = i;
    int next;
    if (toEnd)
        next = delta < 0 ? 0 : int(vis.size()) - 1;
    else
        next = cur < 0 ? 0 : qBound(0, cur + delta, int(vis.size()) - 1);
    const int h = handleAt(vis[next]);
    m_session->select({h});
    m_anchor = h;
    scrollTo(vis[next]);
}

void SceneTreeView::keyPressEvent(QKeyEvent *e)
{
    if (m_renameEdit && e->key() == Qt::Key_Escape) {
        cancelRename();
        return;
    }
    const int page = qMax(1, viewport()->height() / SceneTreeDelegate::kRowHeight - 1);
    switch (e->key()) {
    case Qt::Key_Up:
        moveCurrent(-1);
        return;
    case Qt::Key_Down:
        moveCurrent(1);
        return;
    case Qt::Key_PageUp:
        moveCurrent(-page);
        return;
    case Qt::Key_PageDown:
        moveCurrent(page);
        return;
    case Qt::Key_Home:
        moveCurrent(-1, true);
        return;
    case Qt::Key_End:
        moveCurrent(1, true);
        return;
    case Qt::Key_Right:
    case Qt::Key_Left:
        if (!(e->modifiers() & Qt::AltModifier)) {
            const QList<int> sel = m_session->selection();
            if (!sel.isEmpty()) {
                const QModelIndex i = m_model->indexForHandle(sel.first());
                if (i.isValid() && m_model->rowCount(i) > 0)
                    setExpanded(i, e->key() == Qt::Key_Right);
            }
            return;
        }
        break;
    default:
        break;
    }
    // Everything else goes through the dock's shortcuts; never let QTreeView
    // change the selection behind the session's back.
    e->ignore();
}

void SceneTreeView::contextMenuEvent(QContextMenuEvent *e)
{
    const QModelIndex i = indexAt(e->pos());
    // On a property icon: the property's menu (ui/scene-tree.md §3.2).
    if (const Hit hit = hitTest(e->pos()); hit.zone == Zone::Icon && hit.index.isValid()) {
        const int h = handleAt(hit.index);
        const SceneTreeRow *row = m_model->row(h);
        const QList<TreeItem> shown = row ? row->shownItems() : QList<TreeItem>{};
        if (hit.item >= 0 && hit.item < shown.size() && shown[hit.item].deletable()) {
            emit contextMenuForProperty(h, shown[hit.item], e->globalPos());
            return;
        }
    }
    // 0 = the empty area (Paste, ui/editor-m6.md §3).
    emit contextMenuForRow(i.isValid() ? handleAt(i) : 0, e->globalPos());
}

SceneTreeView::DropInfo SceneTreeView::dropInfoAt(const QPoint &pos, const QMimeData *mime) const
{
    DropInfo d;
    const bool containers = hasMime(mime, kContainersMime);
    const bool newContainer = hasMime(mime, kNewContainerMime);
    const bool plugin = hasMime(mime, kPluginMime);
    const bool property = hasMime(mime, kPropertyMime);
    const bool asset = hasMime(mime, kAssetMimeType);
    if (!containers && !newContainer && !plugin && !property && !asset)
        return d;
    const QModelIndex i = indexAt(pos);
    if (!i.isValid()) {
        // Below the last row (a plugin there gets a new container, OBC rule).
        if (containers || newContainer || asset || plugin) {
            d.valid = true;
            d.empty = true;
        }
        return d;
    }
    d.handle = handleAt(i);
    if (plugin || property || asset) {
        d.valid = true;
        d.rowTarget = true;
        return d;
    }
    const QStyleOptionViewItem opt = optionFor(i);
    const SceneTreeRowLayout l = m_delegate->layout(opt, i);
    d.valid = true;
    if (pos.x() > l.box.right() + 2)
        d.pos = TreePos::Right; // "next to" the row: first child
    else if (pos.y() < l.box.center().y())
        d.pos = TreePos::Top;
    else
        d.pos = TreePos::Bottom;
    return d;
}

void SceneTreeView::updateDropIndicator(const DropInfo &d)
{
    m_drop = d;
    m_delegate->setDropTarget(d.valid && d.rowTarget ? d.handle : 0);
    viewport()->update();
}

// The modifier keys of a drag event. Under Wayland the keys pressed or released while the
// drag is on do not always reach the event; the platform's own key state is read as well.
static Qt::KeyboardModifiers dragModifiers(const QDropEvent *e)
{
    return e->modifiers() | QGuiApplication::queryKeyboardModifiers();
}

void SceneTreeView::dragEnterEvent(QDragEnterEvent *e)
{
    const DropInfo d = dropInfoAt(e->position().toPoint(), e->mimeData());
    const bool ours = hasMime(e->mimeData(), kContainersMime) || hasMime(e->mimeData(), kNewContainerMime)
                      || hasMime(e->mimeData(), kPluginMime) || hasMime(e->mimeData(), kPropertyMime)
                      || hasMime(e->mimeData(), kAssetMimeType);
    if (!ours) {
        e->ignore();
        return;
    }
    e->acceptProposedAction();
    updateDropIndicator(d);
}

void SceneTreeView::dragMoveEvent(QDragMoveEvent *e)
{
    const DropInfo d = dropInfoAt(e->position().toPoint(), e->mimeData());
    if (!d.valid) {
        e->ignore();
        updateDropIndicator({});
        return;
    }
    // Ctrl = copy, Alt = move keeping the world transform (ui §3.4).
    if (hasMime(e->mimeData(), kContainersMime))
        e->setDropAction((dragModifiers(e) & Qt::ControlModifier) ? Qt::CopyAction : Qt::MoveAction);
    else
        e->setDropAction(Qt::CopyAction);
    e->accept();
    updateDropIndicator(d);
    // Auto-scroll near the edges.
    const int y = e->position().toPoint().y();
    if (y < 20)
        verticalScrollBar()->setValue(verticalScrollBar()->value() - 8);
    else if (y > viewport()->height() - 20)
        verticalScrollBar()->setValue(verticalScrollBar()->value() + 8);
}

void SceneTreeView::dragLeaveEvent(QDragLeaveEvent *e)
{
    updateDropIndicator({});
    QTreeView::dragLeaveEvent(e);
}

void SceneTreeView::dropEvent(QDropEvent *e)
{
    const DropInfo d = dropInfoAt(e->position().toPoint(), e->mimeData());
    updateDropIndicator({});
    if (!d.valid) {
        e->ignore();
        return;
    }
    const QMimeData *m = e->mimeData();
    e->setDropAction(Qt::CopyAction);
    e->accept();
    if (hasMime(m, kContainersMime)) {
        QString scene;
        const QList<int> handles = decodeContainers(m->data(QString::fromLatin1(kContainersMime)), &scene);
        if (scene != m_session->scene())
            return;
        const Qt::KeyboardModifiers mods = dragModifiers(e);
        SceneSession::DropMode mode = SceneSession::DropMode::Move;
        if (mods & Qt::ControlModifier)
            mode = SceneSession::DropMode::Copy;
        else if (mods & Qt::AltModifier)
            mode = SceneSession::DropMode::MoveKeepWorld;
        // A copy may land next to its original (the duplicate, E§2.4); a move onto itself is nothing.
        if (d.empty)
            m_session->moveContainersToEnd(handles, mode);
        else if (!handles.contains(d.handle) || (mode == SceneSession::DropMode::Copy && d.pos != TreePos::Right))
            m_session->moveContainers(handles, d.handle, d.pos, mode);
        return;
    }
    if (hasMime(m, kNewContainerMime)) {
        if (d.empty)
            m_session->createAtEnd(QStringLiteral("Create Container"));
        else
            m_session->createContainer(d.pos, d.handle, QStringLiteral("Create Container"));
        return;
    }
    if (hasMime(m, kPropertyMime)) {
        QString scene, token;
        int src = 0;
        if (!decodeProperty(m->data(QString::fromLatin1(kPropertyMime)), &scene, &src, &token) || scene != m_session->scene())
            return;
        m_session->copyProperty(src, TreeItem::fromToken(token), d.handle);
        return;
    }
    if (hasMime(m, kPluginMime)) {
        const DraggedPlugin p = decodePlugin(m->data(QString::fromLatin1(kPluginMime)));
        const PropertySource src = PropertySource::fromId(p.id, p.name);
        if (!src.valid()) {
            emit statusMessage(tr("%1 cannot be added to a container.").arg(p.name));
            return;
        }
        if (d.empty) {
            m_session->addPropertyInNewContainer(src, p.name);
            return;
        }
        // Docs: dropped onto a selected container, it goes to every selected one.
        QList<int> targets{d.handle};
        if (m_session->selection().contains(d.handle))
            targets = m_session->selection();
        m_session->addProperty(targets, src);
        return;
    }
    if (hasMime(m, kAssetMimeType)) {
        emit assetDropped(d.empty ? 0 : d.handle, m->data(QString::fromLatin1(kAssetMimeType)));
        return;
    }
}

void SceneTreeView::paintEvent(QPaintEvent *e)
{
    QTreeView::paintEvent(e);
    if (!m_drop.valid || m_drop.rowTarget)
        return;
    QPainter p(viewport());
    p.setPen(QPen(Qt::white, 2));
    if (m_drop.empty) {
        const QList<QModelIndex> vis = visibleIndexes();
        if (vis.isEmpty())
            return;
        const int last = m_model->lastRootHandle();
        const QModelIndex li = m_model->indexForHandle(last);
        const QRect lastRect = visualRect(vis.last());
        const QStyleOptionViewItem opt = optionFor(li.isValid() ? li : vis.last());
        const SceneTreeRowLayout l = m_delegate->layout(opt, li.isValid() ? li : vis.last());
        const int y = lastRect.bottom();
        p.drawLine(l.box.left(), y, l.box.right(), y);
        return;
    }
    const QModelIndex i = m_model->indexForHandle(m_drop.handle);
    if (!i.isValid())
        return;
    const SceneTreeRowLayout l = m_delegate->layout(optionFor(i), i);
    switch (m_drop.pos) {
    case TreePos::Top:
        p.drawLine(l.box.left(), l.box.top() - 1, l.box.right(), l.box.top() - 1);
        break;
    case TreePos::Bottom:
        p.drawLine(l.box.left(), l.box.bottom() + 2, l.box.right(), l.box.bottom() + 2);
        break;
    case TreePos::Right:
    case TreePos::Left:
        p.drawLine(l.box.right() + 1, l.box.top() + 2, l.box.right() + 1, l.box.bottom() - 2);
        break;
    }
}

void SceneTreeView::drawBranches(QPainter *p, const QRect &rect, const QModelIndex &index) const
{
    if (m_model->rowCount(index) == 0)
        return;
    const QString name = isExpanded(index) ? QStringLiteral("arrow-down") : QStringLiteral("arrow-right");
    const int px = 12;
    const QRect r(rect.right() - indentation() + (indentation() - px) / 2 - 1, rect.center().y() - px / 2, px, px);
    theme::icon(name).paint(p, r);
}

// ===========================================================================
// Trash and new-container buttons

TrashButton::TrashButton(QWidget *parent)
    : QToolButton(parent)
{
    setAcceptDrops(true);
    setIcon(theme::icon(QStringLiteral("trash")));
    setIconSize(QSize(16, 16));
    setAutoRaise(true);
    setFixedSize(24, 24);
    setToolTip(tr("Drop containers, property icons or Asset View items here to delete them"));
}

void TrashButton::dragEnterEvent(QDragEnterEvent *e)
{
    if (hasMime(e->mimeData(), kAssetMimeType)) {
        // Copy, so the Asset View's own move logic never runs for this drop.
        e->setDropAction(Qt::CopyAction);
        e->accept();
        setDown(true);
        return;
    }
    if (hasMime(e->mimeData(), kContainersMime) || hasMime(e->mimeData(), kPropertyMime)) {
        e->setDropAction(Qt::MoveAction);
        e->accept();
        setDown(true);
        return;
    }
    e->ignore();
}

void TrashButton::dragLeaveEvent(QDragLeaveEvent *)
{
    setDown(false);
}

void TrashButton::dropEvent(QDropEvent *e)
{
    setDown(false);
    const QMimeData *m = e->mimeData();
    if (hasMime(m, kAssetMimeType)) {
        e->setDropAction(Qt::CopyAction);
        e->accept();
        // Queued: the confirmation dialog must not run inside the drag's event loop.
        const QByteArray payload = m->data(QString::fromLatin1(kAssetMimeType));
        QMetaObject::invokeMethod(this, [this, payload] { emit assetsDropped(payload); }, Qt::QueuedConnection);
        return;
    }
    if (hasMime(m, kContainersMime)) {
        emit containersDropped(decodeContainers(m->data(QString::fromLatin1(kContainersMime))));
    } else if (hasMime(m, kPropertyMime)) {
        QString scene, token;
        int h = 0;
        if (decodeProperty(m->data(QString::fromLatin1(kPropertyMime)), &scene, &h, &token))
            emit propertyDropped(h, token);
    }
    e->setDropAction(Qt::MoveAction);
    e->accept();
}

NewContainerButton::NewContainerButton(QWidget *parent)
    : QToolButton(parent)
{
    setIcon(theme::icon(QStringLiteral("new-container")));
    setIconSize(QSize(16, 16));
    setAutoRaise(true);
    setFixedSize(24, 24);
    setToolTip(tr("Click or drag to add a new group"));
}

void NewContainerButton::mousePressEvent(QMouseEvent *e)
{
    m_pressPos = e->position().toPoint();
    QToolButton::mousePressEvent(e);
}

void NewContainerButton::mouseMoveEvent(QMouseEvent *e)
{
    if ((e->buttons() & Qt::LeftButton)
        && (e->position().toPoint() - m_pressPos).manhattanLength() >= QApplication::startDragDistance()) {
        setDown(false);
        auto *mime = new QMimeData;
        mime->setData(QString::fromLatin1(kNewContainerMime), QByteArray("1"));
        auto *drag = new QDrag(this);
        drag->setMimeData(mime);
        drag->setPixmap(icon().pixmap(20, 20));
        drag->exec(Qt::CopyAction);
        return;
    }
    QToolButton::mouseMoveEvent(e);
}

// ===========================================================================
// Dock

SceneTreeDock::SceneTreeDock(SceneSession *session, SceneTreeModel *model, EngineIconCache *icons, QWidget *parent)
    : QWidget(parent)
    , m_session(session)
    , m_model(model)
{
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    // --- top toolbar (ui §1.1) ---
    QWidget *top = ui::bar(QStringLiteral("dockToolbar"), this, 28);
    auto *tl = static_cast<QHBoxLayout *>(top->layout());
    // Open Scenes (ui/editor-m6.md §2.7): every scene OBC has in memory.
    m_scenes = new QComboBox(top);
    m_scenes->setObjectName(QStringLiteral("openScenes"));
    m_scenes->setToolTip(tr("Open scenes (switch without reloading)"));
    // The combo keeps room for about ten characters; the buttons that do not fit the dock's
    // width go into the "»" menu of the row (OverflowRow), so nothing paints over it.
    m_scenes->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_scenes->setMinimumContentsLength(10);
    m_scenes->setMaximumWidth(220);
    m_scenes->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    tl->addWidget(m_scenes);
    m_scenesMenu = ui::toolButton(top, QStringLiteral("menu-down"), tr("Open scenes menu"));
    tl->addWidget(m_scenesMenu);
    connect(m_scenes, &QComboBox::activated, this, [this](int i) {
        const QString h = m_scenes->itemData(i).toString();
        if (!h.isEmpty() && h != m_currentScene)
            emit sceneChosen(h);
    });
    connect(m_scenesMenu, &QToolButton::clicked, this, [this] {
        QMenu menu(this);
        const QString cur = m_scenes->currentText();
        menu.addAction(tr("Close %1").arg(cur), this, [this] { emit closeSceneRequested(m_currentScene); })
            ->setEnabled(!m_currentScene.isEmpty());
        menu.addAction(tr("Close Other Scenes"), this, &SceneTreeDock::closeOthersRequested)->setEnabled(m_scenes->count() > 1);
        menu.exec(QCursor::pos());
    });
    tl->addWidget(ui::separator(top));
    auto *row = new ui::OverflowRow(top);
    row->setObjectName(QStringLiteral("treeTools"));
    auto *expand = ui::toolButton(top, QStringLiteral("plus"), tr("Expand the whole scene tree (Ctrl+O)"));
    auto *collapse = ui::toolButton(top, QStringLiteral("minus"), tr("Collapse the whole scene tree (Ctrl+I)"));
    row->addButton(expand);
    row->addButton(collapse);
    row->addSeparator();
    auto *runAll = ui::toolButton(top, QStringLiteral("run-scripts"), tr("Compile and run all scripts"));
    auto *stopAll = ui::toolButton(top, QStringLiteral("stop-scripts"), tr("Stop all scripts"));
    connect(runAll, &QToolButton::clicked, this, &SceneTreeDock::compileAllRequested);
    connect(stopAll, &QToolButton::clicked, this, &SceneTreeDock::stopAllRequested);
    row->addButton(runAll);
    row->addButton(stopAll);
    row->addSeparator();
    m_group = ui::toolButton(top, QStringLiteral("group"), tr("Group the selected containers (Ctrl+G)"));
    m_ungroup = ui::toolButton(top, QStringLiteral("ungroup"), tr("Ungroup (Ctrl+Shift+G)"));
    row->addButton(m_group);
    row->addButton(m_ungroup);
    row->addSeparator();
    m_merge = ui::toolButton(top, QStringLiteral("merge"), tr("Merges containers (Ctrl+M)"));
    m_split = ui::toolButton(top, QStringLiteral("split"), tr("Splits merged geometry (Ctrl+Shift+M)"));
    row->addButton(m_merge);
    row->addButton(m_split);
    row->addSeparator();
    auto *newContainer = new NewContainerButton(top);
    row->addButton(newContainer, tr("New Container (above the selection)"));
    row->addSeparator();
    auto *refresh = ui::toolButton(top, QStringLiteral("refresh"), tr("Refresh the tree"));
    row->addButton(refresh);
    tl->addWidget(row, 1);
    m_searchButton = ui::toolButton(top, QStringLiteral("search"), tr("Search (Ctrl+F)"), true);
    tl->addWidget(m_searchButton);
    lay->addWidget(top);

    // --- tree ---
    m_delegate = new SceneTreeDelegate(icons, this);
    m_view = new SceneTreeView(session, model, m_delegate, this);
    lay->addWidget(m_view, 1);
    if (icons)
        connect(icons, &EngineIconCache::updated, m_view->viewport(), qOverload<>(&QWidget::update));

    // --- bottom bar (ui §1.2) ---
    QWidget *bottom = ui::bar(QStringLiteral("dockBottomBar"), this, 28);
    auto *bl = static_cast<QHBoxLayout *>(bottom->layout());
    m_undo = ui::toolButton(bottom, QStringLiteral("undo"), tr("Undo (Ctrl+Z)"));
    m_redo = ui::toolButton(bottom, QStringLiteral("redo"), tr("Redo (Ctrl+Y)"));
    m_undo->setEnabled(false);
    m_redo->setEnabled(false);
    bl->addWidget(m_undo);
    bl->addWidget(m_redo);
    auto *save = ui::toolButton(bottom, QStringLiteral("save"), tr("Save scene (Ctrl+S)"));
    connect(save, &QToolButton::clicked, this, &SceneTreeDock::saveRequested);
    bl->addWidget(save);
    auto *saveAs = ui::toolButton(bottom, QStringLiteral("save-as"), tr("Save scene as… (Ctrl+Shift+S)"));
    connect(saveAs, &QToolButton::clicked, this, &SceneTreeDock::saveAsRequested);
    bl->addWidget(saveAs);
    m_save = save;
    auto *closeScene = ui::toolButton(bottom, QStringLiteral("close-scene"), tr("Close scene (Ctrl+W)"));
    connect(closeScene, &QToolButton::clicked, this, [this] { emit closeSceneRequested(m_currentScene); });
    bl->addWidget(closeScene);
    auto *locate = ui::toolButton(bottom, QStringLiteral("locate"), tr("Show scene in Asset View"));
    connect(locate, &QToolButton::clicked, this, [this] { emit locateRequested(m_currentScene); });
    bl->addWidget(locate);
    bl->addStretch(1);
    auto *trash = new TrashButton(bottom);
    bl->addWidget(trash);
    lay->addWidget(bottom);

    // --- search bar (ui §6), floating under the toolbar ---
    m_searchBar = new QFrame(this);
    m_searchBar->setObjectName(QStringLiteral("treeSearchBar"));
    m_searchBar->setAttribute(Qt::WA_StyledBackground, true);
    m_searchBar->setStyleSheet(QStringLiteral(
        "QFrame#treeSearchBar { background: #2b2e33; border: 1px solid #4a4d52; border-radius: 3px; }"));
    auto *sv = new QVBoxLayout(m_searchBar);
    sv->setContentsMargins(6, 6, 6, 6);
    sv->setSpacing(4);
    auto *row1 = new QHBoxLayout;
    m_searchEdit = new QLineEdit(m_searchBar);
    m_searchEdit->setPlaceholderText(tr("Search containers…"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->addAction(theme::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    row1->addWidget(m_searchEdit, 1);
    m_matchCase = ui::toolButton(m_searchBar, QStringLiteral("match-case"), tr("Match case"), true);
    m_matchWord = ui::toolButton(m_searchBar, QStringLiteral("match-word"), tr("Match the whole name"), true);
    m_regex = ui::toolButton(m_searchBar, QStringLiteral("regex"), tr("Regular expression"), true);
    row1->addWidget(m_matchCase);
    row1->addWidget(m_matchWord);
    row1->addWidget(m_regex);
    // Name search only (scene-tree-commands.md §4.10): the original's search-type list (Plugin,
    // Colour label, …) is left out (OBC: removed, user decision 2026-11-20).
    sv->addLayout(row1);
    auto *row2 = new QHBoxLayout;
    const struct {
        const char *icon;
        const char *tip;
        const char *mode;
    } nav[] = {{"nav-next", "Next", "NEXT"},  {"nav-prev", "Previous", "PREVIOUS"}, {"nav-first", "First", "FIRST"},
               {"nav-last", "Last", "LAST"}, {"select-all", "Select all hits", "ALL"}};
    for (const auto &n : nav) {
        auto *b = ui::toolButton(m_searchBar, QString::fromLatin1(n.icon), tr(n.tip));
        const QString mode = QString::fromLatin1(n.mode);
        connect(b, &QToolButton::clicked, this, [this, mode] { runSearch(mode); });
        row2->addWidget(b);
    }
    row2->addStretch(1);
    m_searchCount = new QLabel(m_searchBar);
    row2->addWidget(m_searchCount);
    sv->addLayout(row2);
    m_searchBar->hide();
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this] { runSearch(QStringLiteral("FIRST")); });
    connect(m_searchButton, &QToolButton::toggled, this, [this](bool on) {
        m_searchBar->setVisible(on);
        if (on) {
            resizeEvent(nullptr);
            m_searchBar->raise();
            m_searchEdit->setFocus();
            m_searchEdit->selectAll();
        }
    });
    connect(session, &SceneSession::searchFinished, this,
            [this](int count, const QList<int> &) { m_searchCount->setText(tr("%n found", nullptr, count)); });

    // --- Plug-in Overlay ---
    m_overlay = new PluginOverlay(this);

    // --- wiring ---
    connect(expand, &QToolButton::clicked, session, &SceneSession::expandAll);
    connect(collapse, &QToolButton::clicked, session, &SceneSession::collapseAll);
    connect(refresh, &QToolButton::clicked, session, &SceneSession::refresh);
    connect(newContainer, &QToolButton::clicked, session, &SceneSession::createAboveSelection);
    connect(m_group, &QToolButton::clicked, this, [this] { m_session->group(m_session->selection()); });
    connect(m_ungroup, &QToolButton::clicked, this, [this] { m_session->ungroup(m_session->selection()); });
    connect(m_merge, &QToolButton::clicked, this, [this] {
        if (!m_session->selection().isEmpty())
            m_session->mergeDefault(m_session->selection().first());
    });
    connect(m_split, &QToolButton::clicked, this, [this] {
        if (!m_session->selection().isEmpty())
            m_session->splitDefault(m_session->selection().first());
    });
    connect(m_undo, &QToolButton::clicked, session, &SceneSession::undo);
    connect(m_redo, &QToolButton::clicked, session, &SceneSession::redo);
    connect(trash, &TrashButton::containersDropped, session, &SceneSession::deleteContainers);
    connect(trash, &TrashButton::assetsDropped, this, &SceneTreeDock::assetsTrashed);
    connect(trash, &TrashButton::propertyDropped, this, [this](int h, const QString &token) {
        m_session->deleteProperty(h, TreeItem::fromToken(token));
    });
    connect(session, &SceneSession::undoStateChanged, this, [this](const UndoStackState &s) {
        m_undo->setEnabled(s.canUndo());
        m_redo->setEnabled(s.canRedo());
        m_undo->setToolTip(s.canUndo() ? tr("Undo %1 (Ctrl+Z)").arg(s.undoLabel()) : tr("Undo (Ctrl+Z)"));
        m_redo->setToolTip(s.canRedo() ? tr("Redo %1 (Ctrl+Y)").arg(s.redoLabel()) : tr("Redo (Ctrl+Y)"));
    });
    connect(session, &SceneSession::selectionChanged, this, [this](const QList<int> &handles, bool fromEngine) {
        m_view->applySelection(handles, fromEngine);
        updateActions();
    });
    connect(session, &SceneSession::treeRefreshed, this, [this](bool) {
        m_view->applyExpansion();
        m_view->applySelection(m_session->selection(), false);
        updateActions();
    });
    connect(session, &SceneSession::iconChanged, this, [icons](const QString &object, const QString &location) {
        if (!icons)
            return;
        icons->invalidateObject(object);
        icons->invalidate(location); // "#c*MATERIAL_DEFINITION": the material page's preview (PMT§5.6)
    });
    connect(m_view, &SceneTreeView::overlayRequested, this, [this](int h) {
        QList<int> targets{h};
        if (m_session->selection().contains(h))
            targets = m_session->selection();
        showOverlay(targets);
    });
    connect(m_view, &SceneTreeView::contextMenuForRow, this, &SceneTreeDock::showContextMenu);
    connect(m_view, &SceneTreeView::contextMenuForProperty, this, &SceneTreeDock::showPropertyMenu);
    connect(m_view, &SceneTreeView::assetDropped, this, &SceneTreeDock::assetDropped);
    connect(m_view, &SceneTreeView::propertyClicked, this, &SceneTreeDock::propertyClicked);
    connect(m_overlay, &PluginOverlay::pluginChosen, this, [this](const QList<int> &handles, const PluginInfo &p) {
        m_session->addProperty(handles, PropertySource::fromId(p.id, p.displayName));
        m_view->setFocus();
    });
    connect(m_overlay, &PluginOverlay::closed, this, [this] { m_view->setFocus(); });

    buildShortcuts();
    updateActions();
}

void SceneTreeDock::setTreeColors(const QList<QColor> &colors)
{
    m_delegate->setColors(colors);
    m_view->viewport()->update();
}

void SceneTreeDock::resizeEvent(QResizeEvent *e)
{
    if (e)
        QWidget::resizeEvent(e);
    // Search bar: right-aligned under the toolbar; overlay: over the tree.
    const int w = qMin(width() - 16, 330);
    m_searchBar->setGeometry(width() - w - 6, 30, w, m_searchBar->sizeHint().height());
    m_overlay->setGeometry(QRect(8, 30, width() - 16, qMax(200, height() - 30 - 36)));
}

void SceneTreeDock::showOverlay(const QList<int> &handles)
{
    if (handles.isEmpty())
        return;
    resizeEvent(nullptr);
    m_overlay->openFor(handles);
}

void SceneTreeDock::runSearch(const QString &mode)
{
    const QString text = m_searchEdit->text().trimmed();
    if (text.isEmpty())
        return;
    m_session->search(text, m_matchCase->isChecked(), m_matchWord->isChecked(), m_regex->isChecked(), mode);
}

void SceneTreeDock::openSearch(const QString &text)
{
    if (!m_searchButton->isChecked())
        m_searchButton->setChecked(true);
    m_searchEdit->setText(text);
    runSearch(QStringLiteral("FIRST"));
}

void SceneTreeDock::toggleSearch()
{
    m_searchButton->toggle();
}

QList<int> SceneTreeDock::targetsOrSelection(int clicked) const
{
    const QList<int> sel = m_session->selection();
    if (!sel.isEmpty())
        return sel;
    return clicked ? QList<int>{clicked} : QList<int>{};
}

void SceneTreeDock::setOpenScenes(const QList<QPair<QString, QString>> &scenes, const QString &current, bool currentDirty,
                                  bool currentReadOnly)
{
    QSignalBlocker block(m_scenes);
    m_scenes->clear();
    for (const auto &[handle, label] : scenes) {
        m_scenes->addItem(label, handle);
        if (handle == current)
            m_scenes->setCurrentIndex(m_scenes->count() - 1);
    }
    m_currentScene = current;
    // The Save button gets a dot while dirty (ui/editor-m6.md §2.2).
    if (m_save) {
        m_save->setIcon(theme::icon(currentDirty ? QStringLiteral("save-dirty") : QStringLiteral("save")));
        m_save->setEnabled(!currentReadOnly);
        m_save->setToolTip(currentReadOnly ? tr("Read-only scene: use Save As") : currentDirty ? tr("Save scene (Ctrl+S) — unsaved changes") : tr("Save scene (Ctrl+S)"));
    }
}

void SceneTreeDock::updateActions()
{
    const QList<int> sel = m_session->selection();
    const SceneTreeRow *primary = sel.isEmpty() ? nullptr : m_model->row(sel.first());
    bool anyChildren = false;
    for (int h : sel)
        if (const SceneTreeRow *r = m_model->row(h); r && r->hasChildren())
            anyChildren = true;
    m_group->setEnabled(!sel.isEmpty());
    m_ungroup->setEnabled(anyChildren);
    m_merge->setEnabled(primary && primary->hasChildren() && !primary->merged());
    m_split->setEnabled(primary && primary->merged());
}

void SceneTreeDock::propertyMenu(QMenu *menu, int handle, const TreeItem &item)
{
    // The docs' property menu is Delete property / Tree Search / Database Search (ui §3.2, not
    // captured); the editor has the delete: `#c*<KIND> DELETE` (P-14), as a drop on the trash.
    if (!item.deletable())
        return;
    menu->addAction(tr("Delete %1").arg(item.displayName()), this, [this, handle, item] { m_session->deleteProperty(handle, item); });
}

void SceneTreeDock::showPropertyMenu(int handle, const TreeItem &item, const QPoint &globalPos)
{
    QMenu menu(this);
    propertyMenu(&menu, handle, item);
    if (!menu.isEmpty())
        menu.exec(globalPos);
}

void SceneTreeDock::showContextMenu(int handle, const QPoint &globalPos)
{
    const SceneTreeRow *row = m_model->row(handle);
    if (!row) {
        // Empty tree area: paste after the last root container (E§2.3).
        if (!m_session->hasClipboard())
            return;
        QMenu menu(this);
        menu.addAction(tr("Paste CONTAINER"), this, [this] {
            m_session->clearSelection();
            m_session->paste();
        });
        menu.exec(globalPos);
        return;
    }
    const QString name = row->name;
    QMenu menu(this);
    // Rename acts on the clicked row; with several selected it renames them
    // all ('#' numbers them).
    menu.addAction(tr("Rename Container '%1'").arg(name), this, [this, handle] {
        const QList<int> sel = m_session->selection();
        if (sel.size() > 1 && sel.contains(handle))
            m_view->startRename(handle, sel);
        else
            m_view->startRename(handle);
    });
    // Delete acts on the current selection, even if another row was clicked.
    menu.addAction(tr("Delete Container '%1'").arg(name), this,
                   [this, handle] { m_session->deleteContainers(targetsOrSelection(handle)); });
    menu.addSeparator();
    menu.addAction(tr("Create Subcontainer"), this, [this, handle] { m_session->createContainer(TreePos::Right, handle); });
    menu.addSeparator();
    if (row->merged()) {
        // MS§4.1: SPLIT 0 / SPLIT 1.
        menu.addAction(tr("Split Container '%1'").arg(name), this, [this, handle] { m_session->split(handle, false); });
        menu.addAction(tr("Split Container '%1' to existing Director").arg(name), this, [this, handle] { m_session->split(handle, true); });
    } else {
        // MS§3.2: the four merge modes (actions & events, new director or sub director).
        const bool can = row->hasChildren();
        menu.addAction(tr("Merge Container '%1'").arg(name), this, [this, handle] { m_session->merge(handle, false, true); })->setEnabled(can);
        menu.addAction(tr("Merge Container '%1' to Sub Director").arg(name), this, [this, handle] { m_session->merge(handle, false, false); })
            ->setEnabled(can);
        menu.addAction(tr("Merge Container '%1' w/ Actions && Events").arg(name), this, [this, handle] { m_session->merge(handle, true, true); })
            ->setEnabled(can);
        menu.addAction(tr("Merge Container '%1' w/ Actions && Events to Sub Director").arg(name), this,
                       [this, handle] { m_session->merge(handle, true, false); })
            ->setEnabled(can);
    }
    menu.addSeparator();
    menu.addAction(tr("Copy"), this, [this, handle] { m_session->copyToClipboard(targetsOrSelection(handle)); });
    menu.addAction(tr("Cut"), this, [this, handle] { m_session->cutToClipboard(targetsOrSelection(handle)); });
    if (m_session->hasClipboard()) {
        auto *paste = menu.addAction(tr("Paste CONTAINER"), m_session, &SceneSession::paste);
        if (m_session->clipboardScene() != m_session->scene())
            paste->setToolTip(tr("From another open scene"));
    }
    menu.addAction(tr("Duplicate (Ctrl+D)"), this, [this, handle] { m_session->duplicate(targetsOrSelection(handle)); });
    menu.addSeparator();
    menu.addAction(tr("Add Script"), this, [this, handle] { emit addScriptRequested(handle); });
    menu.addAction(tr("Add Subscene"), this, [this, handle] { emit addSubsceneRequested(handle); });
    menu.exec(globalPos);
}

void SceneTreeDock::buildShortcuts()
{
    auto add = [this](const QKeySequence &k, auto fn) {
        auto *s = new QShortcut(k, this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, fn);
        return s;
    };
    SceneSession *s = m_session;
    add(QKeySequence(Qt::CTRL | Qt::Key_Insert), [s] { s->createAboveSelection(); });
    add(QKeySequence(Qt::Key_F2), [this] {
        const QList<int> sel = m_session->selection();
        if (!sel.isEmpty())
            m_view->startRename(sel.first());
    });
    add(QKeySequence(Qt::CTRL | Qt::Key_Delete), [s] { s->deleteContainers(s->selection()); });
    add(QKeySequence(Qt::CTRL | Qt::Key_O), [s] { s->expandAll(); });
    add(QKeySequence(Qt::CTRL | Qt::Key_I), [s] { s->collapseAll(); });
    for (const QKeySequence &k : {QKeySequence(Qt::ALT | Qt::Key_Plus), QKeySequence(Qt::ALT | Qt::Key_Right)})
        add(k, [s] {
            for (int h : s->selection())
                s->openSubtree(h);
        });
    for (const QKeySequence &k : {QKeySequence(Qt::ALT | Qt::Key_Minus), QKeySequence(Qt::ALT | Qt::Key_Left)})
        add(k, [s] {
            for (int h : s->selection())
                s->collapseSubtree(h);
        });
    add(QKeySequence(Qt::CTRL | Qt::Key_L), [s] { s->setLocked(s->selection(), true); });
    add(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L), [s] { s->setLocked(s->selection(), false); });
    add(QKeySequence(Qt::CTRL | Qt::Key_G), [s] { s->group(s->selection()); });
    add(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G), [s] { s->ungroup(s->selection()); });
    add(QKeySequence(Qt::CTRL | Qt::Key_H), [s] { s->setActive(s->selection(), false); });
    add(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H), [s] { s->setActive(s->selection(), true); });
    add(QKeySequence(Qt::CTRL | Qt::Key_M), [s] {
        if (!s->selection().isEmpty())
            s->mergeDefault(s->selection().first());
    });
    add(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M), [s] {
        if (!s->selection().isEmpty())
            s->splitDefault(s->selection().first());
    });
    add(QKeySequence(Qt::CTRL | Qt::Key_F), [this] {
        if (!m_searchButton->isChecked())
            m_searchButton->setChecked(true);
        m_searchEdit->setFocus();
        m_searchEdit->selectAll();
    });
    add(QKeySequence(Qt::CTRL | Qt::Key_C), [s] { s->copyToClipboard(s->selection()); });
    add(QKeySequence(Qt::CTRL | Qt::Key_X), [s] { s->cutToClipboard(s->selection()); });
    add(QKeySequence(Qt::CTRL | Qt::Key_V), [s] { s->paste(); });
    add(QKeySequence(Qt::CTRL | Qt::Key_D), [s] { s->duplicate(s->selection()); }); // ours (ui/editor-m6.md §3)
    add(QKeySequence(Qt::CTRL | Qt::Key_A), [this] { m_session->select(m_model->handlesInOrder()); });
    // Keypad '+' opens the Plug-in Overlay for the selection.
    add(QKeySequence(Qt::KeypadModifier | Qt::Key_Plus), [this] { showOverlay(m_session->selection()); });
}

} // namespace obc
