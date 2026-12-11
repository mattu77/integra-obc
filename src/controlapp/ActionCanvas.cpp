#include "ActionCanvas.h"

#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "TemplateFieldsForm.h"
#include "Theme.h"
#include "TileFields.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QHash>
#include <QAbstractSpinBox>
#include <QHelpEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QToolTip>
#include <QVariantAnimation>

#include <algorithm>

namespace obc::control {

namespace {
constexpr int kPad = 4;      // canvas margin
constexpr int kEdge = 24;    // auto-scroll band while dragging
const QColor kBackground(0x1e, 0x22, 0x26);
const QColor kInner(0x17, 0x1a, 0x1e);
const QColor kGridDot(0x34, 0x39, 0x40);
const QColor kOnAir(0xe0, 0x57, 0x4c);
const QColor kPreview(0x4c, 0xb8, 0x6a);
const QColor kError(0xf0, 0xa8, 0x30);
const QColor kRefused(0xe0, 0x44, 0x44);

int margin(int depth)
{
    return 3 + 5 * depth;
}

bool subtreeMatches(const Action &a, const QString &filter)
{
    if (a.name.contains(filter, Qt::CaseInsensitive))
        return true;
    for (const Action &c : a.children)
        if (subtreeMatches(c, filter))
            return true;
    return false;
}

int floorDiv(int v, int d)
{
    return v >= 0 ? v / d : -1 - (-v - 1) / d;
}

const QRect kNoClip(QPoint(-1000000, -1000000), QSize(2000000, 2000000));

QRectF lerp(const QRectF &a, const QRectF &b, qreal t)
{
    return QRectF(a.left() + (b.left() - a.left()) * t, a.top() + (b.top() - a.top()) * t,
                  a.width() + (b.width() - a.width()) * t, a.height() + (b.height() - a.height()) * t);
}
} // namespace

int headerHeight(const Action &a)
{
    if (a.titleSize == QLatin1String("xlarge"))
        return 42;
    if (a.titleSize == QLatin1String("large"))
        return 34;
    return ActionCanvas::kHeader;
}

namespace {
qreal titleScale(const Action &a)
{
    if (a.titleSize == QLatin1String("xlarge"))
        return 1.75;
    if (a.titleSize == QLatin1String("large"))
        return 1.3;
    return 1.0;
}

// The name's font: the canvas font scaled by the title size. The theme sets fonts in
// pixels (pointSizeF() is -1 then), so scale whichever size the font carries.
QFont titleFont(const QFont &base, const Action &a)
{
    QFont f = base;
    f.setBold(true);
    const qreal k = titleScale(a);
    if (base.pixelSize() > 0)
        f.setPixelSize(qRound(base.pixelSize() * k));
    else
        f.setPointSizeF(base.pointSizeF() * k);
    return f;
}

// The name strip's text area: padding above, a wider margin below (the colour bar must
// not end at the text's baseline).
constexpr int kStripTopPad = 3;
constexpr int kStripBottomPad = 7;
} // namespace

ActionCanvas::ActionCanvas(ControlExecutor *exec, QWidget *parent)
    : QAbstractScrollArea(parent)
    , m_exec(exec)
{
    setFocusPolicy(Qt::StrongFocus);
    setFrameShape(QFrame::NoFrame);
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
    horizontalScrollBar()->setSingleStep(kCellW / 4);
    verticalScrollBar()->setSingleStep(kCellH / 4);
    connect(m_exec, &ControlExecutor::stateChanged, viewport(), qOverload<>(&QWidget::update));
    m_anim = new QVariantAnimation(this);
    m_anim->setStartValue(0.0);
    m_anim->setEndValue(1.0);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_anim, &QVariantAnimation::valueChanged, viewport(), qOverload<>(&QWidget::update));
    connect(m_anim, &QVariantAnimation::finished, this, [this] {
        m_from.clear();
        m_floating.clear();
        placeFieldHosts();
        viewport()->update();
    });
}

// --- model ---------------------------------------------------------------------------------

void ActionCanvas::setActions(const QList<Action> &actions)
{
    m_actions = actions;
    cancelDrag();
    rebuild();
    if (!m_selected.isEmpty() && !action(m_selected)) {
        m_selected.clear();
        emit selectionChanged();
    }
}

void ActionCanvas::rebuild()
{
    ++m_rebuilds;
    // Where each block is drawn now and in which group: a block whose place changes glides
    // from there (notes C1.3); a release says where the dragged block was let go.
    QHash<QString, QRectF> before;
    QHash<QString, QString> parentBefore;
    for (const Block &b : std::as_const(m_blocks))
        if (isDrawn(b)) {
            before.insert(b.id, drawn(b));
            parentBefore.insert(b.id, b.p.parentId);
        }
    for (auto it = m_pendingFrom.cbegin(); it != m_pendingFrom.cend(); ++it)
        before.insert(it.key(), it.value());
    const QSet<QString> wasFloating = isAnimating() ? m_floating : QSet<QString>{};

    m_blocks.clear();
    QHash<QString, int> index;
    int cols = 0, rows = 0;
    for (const layout::Placed &p : layout::flatten(m_actions)) {
        Block b;
        b.id = p.action->id;
        b.p = p;
        const int m = margin(p.depth);
        b.tile = QRect(kPad + p.abs.col * kCellW, kPad + p.abs.row * kCellH, p.abs.cols * kCellW, p.abs.rows * kCellH).adjusted(m, m, -m, -m);
        b.parent = p.parentId.isEmpty() ? -1 : index.value(p.parentId, -1);
        const Block *parent = b.parent >= 0 ? &m_blocks[b.parent] : nullptr;
        b.filterOk = parent ? parent->filterOk : (m_filter.isEmpty() || subtreeMatches(*p.action, m_filter));
        b.fits = !parent || layout::shows(*parent->p.action, *p.action);
        b.clip = parent ? parent->clip.intersected(parent->tile) : kNoClip;
        b.visible = b.filterOk && p.shown;
        index.insert(p.action->id, int(m_blocks.size()));
        m_blocks << b;
        if (p.shown) {
            cols = qMax(cols, p.abs.right());
            rows = qMax(rows, p.abs.bottom());
        }
    }
    m_extent = QSize(cols, rows);

    m_from.clear();
    m_floating.clear();
    for (const Block &b : std::as_const(m_blocks)) {
        const QString &id = b.id;
        const auto at = before.constFind(id);
        if (at == before.cend() || !b.visible || at.value() == QRectF(b.tile))
            continue;
        m_from.insert(id, at.value());
        // A block let go by the mouse or changing its group: drawn on top, unclipped, while it glides.
        if (id == m_pendingFloat || wasFloating.contains(id) || (parentBefore.contains(id) && parentBefore.value(id) != b.p.parentId))
            m_floating.insert(id);
    }
    startAnimation();
    updateScrollBars();
    syncFieldHosts();
    placeFieldHosts();
    viewport()->update();
}

void ActionCanvas::startAnimation()
{
    m_anim->stop();
    if (m_animMs <= 0 || m_from.isEmpty()) {
        m_from.clear();
        m_floating.clear();
        return;
    }
    m_anim->setDuration(m_animMs);
    m_anim->start();
    placeFieldHosts(); // hidden while gliding
}

bool ActionCanvas::isAnimating() const
{
    return m_anim->state() == QAbstractAnimation::Running;
}

bool ActionCanvas::inSubtree(const Block &b, const QString &rootId) const
{
    for (const Block *x = &b;; x = &m_blocks[x->parent]) {
        if (x->id == rootId)
            return true;
        if (x->parent < 0)
            return false;
    }
}

QRectF ActionCanvas::drawn(const Block &b) const
{
    const QString &id = b.id;
    if (m_mode == Mode::Move && inSubtree(b, m_pressId))
        return QRectF(b.tile).translated(m_delta);
    if (m_mode == Mode::Resize && id == m_pressId)
        return QRectF(b.tile.topLeft(), QSizeF(m_liveSize));
    if (!m_from.isEmpty() && isAnimating()) {
        const auto it = m_from.constFind(id);
        if (it != m_from.cend())
            return lerp(it.value(), QRectF(b.tile), m_anim->currentValue().toReal());
    }
    return QRectF(b.tile);
}

bool ActionCanvas::isDrawn(const Block &b) const
{
    if (!b.filterOk)
        return false;
    // A block outside its group's visible area is hidden; while that group is resized or
    // glides to a new size, its children are drawn (clipped by it) so that they come and go smoothly.
    for (const Block *x = &b; x->parent >= 0; x = &m_blocks[x->parent]) {
        const QString &pid = m_blocks[x->parent].id;
        const bool live = (m_mode == Mode::Resize && pid == m_pressId) || (isAnimating() && m_from.contains(pid));
        if (!x->fits && !live)
            return false;
    }
    return true;
}

const ActionCanvas::Block *ActionCanvas::floatRoot(const Block &b) const
{
    const Block *found = nullptr;
    for (const Block *x = &b;; x = &m_blocks[x->parent]) {
        const QString &id = x->id;
        if ((m_mode == Mode::Move && id == m_pressId) || (isAnimating() && m_floating.contains(id)))
            found = x;
        if (x->parent < 0)
            return found;
    }
}

QRectF ActionCanvas::drawnClip(const Block &b) const
{
    // The drawn tiles of its groups, up to a dragged / gliding block (which is not clipped).
    const Block *root = floatRoot(b);
    QRectF clip(kNoClip);
    if (root == &b)
        return clip;
    for (const Block *x = &b; x->parent >= 0;) {
        x = &m_blocks[x->parent];
        clip = clip.intersected(drawn(*x));
        if (x == root)
            break;
    }
    return clip;
}

QRect ActionCanvas::drawnRect(const QString &id) const
{
    const Block *b = block(id);
    return b ? toViewport(drawn(*b).toRect()) : QRect();
}

QStringList ActionCanvas::order() const
{
    QStringList ids;
    for (const Action &a : m_actions)
        ids << a.id;
    return ids;
}

void ActionCanvas::selectId(const QString &id)
{
    select(id, true);
}

void ActionCanvas::select(const QString &id, bool scroll)
{
    const QString next = action(id) ? id : QString();
    if (next == m_selected)
        return;
    m_selected = next;
    if (const Block *b = block(next); b && scroll) {
        // Keep the selected block in view.
        const QRect r = b->tile;
        QScrollBar *h = horizontalScrollBar(), *v = verticalScrollBar();
        if (r.left() < h->value())
            h->setValue(r.left() - kPad);
        else if (r.right() > h->value() + viewport()->width())
            h->setValue(qMin(r.left() - kPad, r.right() - viewport()->width() + kPad));
        if (r.top() < v->value())
            v->setValue(r.top() - kPad);
        else if (r.bottom() > v->value() + viewport()->height())
            v->setValue(qMin(r.top() - kPad, r.bottom() - viewport()->height() + kPad));
    }
    viewport()->update();
    emit selectionChanged();
}

void ActionCanvas::setEditable(bool on)
{
    m_editable = on;
    cancelDrag();
    updateScrollBars();
    placeFieldHosts();
    viewport()->update();
}

void ActionCanvas::setFilter(const QString &text)
{
    m_filter = text.trimmed();
    cancelDrag();
    rebuild();
}

void ActionCanvas::setPreviewChannel(const QString &name)
{
    m_previewChannel = name;
    viewport()->update();
}

// --- geometry ------------------------------------------------------------------------------

QPoint ActionCanvas::offset() const
{
    return {horizontalScrollBar()->value(), verticalScrollBar()->value()};
}

QRect ActionCanvas::toViewport(const QRect &content) const
{
    return content.translated(-offset());
}

void ActionCanvas::updateScrollBars()
{
    // Builder: two free columns and rows beyond the last block to drop on; a drag adds more.
    QSize cells = m_extent;
    if (isEditable())
        cells += QSize(2, 2);
    if (m_mode != Mode::None)
        cells = cells.expandedTo(QSize(m_ghost.right() + 2, m_ghost.bottom() + 2));
    const QSize content(2 * kPad + cells.width() * kCellW, 2 * kPad + cells.height() * kCellH);
    const QSize view = viewport()->size();
    horizontalScrollBar()->setRange(0, qMax(0, content.width() - view.width()));
    horizontalScrollBar()->setPageStep(view.width());
    verticalScrollBar()->setRange(0, qMax(0, content.height() - view.height()));
    verticalScrollBar()->setPageStep(view.height());
}

const ActionCanvas::Block *ActionCanvas::block(const QString &id) const
{
    for (const Block &b : m_blocks)
        if (b.id == id)
            return &b;
    return nullptr;
}

const ActionCanvas::Block *ActionCanvas::blockAt(const QPoint &pos) const
{
    const QPoint c = pos + offset();
    // Children are painted over their group: the last hit is the deepest.
    for (auto it = m_blocks.crbegin(); it != m_blocks.crend(); ++it)
        if (it->visible && it->tile.contains(c) && it->clip.contains(c))
            return &*it;
    return nullptr;
}

QRect ActionCanvas::tileRect(const QString &id) const
{
    const Block *b = block(id);
    return b ? toViewport(b->tile) : QRect();
}

QRect ActionCanvas::headRect(const QString &id) const
{
    const Block *b = block(id);
    if (!b)
        return {};
    QRect r = toViewport(b->tile);
    if (b->p.action->kind() == ActionType::Group)
        r.setHeight(kCellH - 2 * margin(b->p.depth));
    return r;
}

QPoint ActionCanvas::cellAt(const QPoint &pos) const
{
    const QPoint c = pos + offset() - QPoint(kPad, kPad);
    return {floorDiv(c.x(), kCellW), floorDiv(c.y(), kCellH)};
}

QRect ActionCanvas::cellRect(QPoint cell) const
{
    return toViewport(QRect(kPad + cell.x() * kCellW, kPad + cell.y() * kCellH, kCellW, kCellH));
}

QRect ActionCanvas::opIconRect(const QString &id) const
{
    const QRect head = headRect(id);
    return head.isValid() ? QRect(head.right() - 33, head.bottom() - 33, 24, 24) : QRect();
}

QRect ActionCanvas::resizeRect(const QRect &tile)
{
    return QRect(tile.right() - 8, tile.bottom() - 8, 9, 9);
}

ActionCanvas::Region ActionCanvas::regionAt(const QPoint &pos, QString *id) const
{
    const Block *b = blockAt(pos);
    if (!b)
        return Region::None;
    const Action *a = b->p.action;
    if (id)
        *id = a->id;
    const QRect tile = toViewport(b->tile);
    if (isEditable() && resizeRect(tile).contains(pos))
        return Region::Resize;
    if (pos.y() < tile.top() + headerHeight(*a))
        return Region::Header;
    const QRect head = headRect(a->id);
    if (!head.contains(pos))
        return Region::Interior; // a group's inner grid, between its children
    if (hasTileFields(*b) && fieldArea(*b, tile).contains(pos))
        return Region::Fields; // selects (and drags), never executes
    return Region::Body;
}

ActionCanvas::Drop ActionCanvas::checkMove(const QString &id, QPoint absCell) const
{
    Drop d;
    const Block *b = block(id);
    if (!b)
        return d;
    QPoint origin;
    d.parentId = layout::containerAt(m_actions, absCell, id, &origin);
    d.cell = absCell - origin;
    d.abs = GridRect{absCell.x(), absCell.y(), b->p.abs.cols, b->p.abs.rows};
    QList<Action> copy = m_actions;
    d.ok = layout::move(copy, id, d.parentId, d.cell, false);
    return d;
}

bool ActionCanvas::checkResize(const QString &id, QSize cells) const
{
    QList<Action> copy = m_actions;
    return layout::resize(copy, id, cells, false);
}

// --- painting ------------------------------------------------------------------------------

void ActionCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), kBackground);
    p.setRenderHint(QPainter::Antialiasing);
    if (isEditable()) {
        // The grid's cell corners, so that a free cell can be seen.
        const QPoint first = cellAt(QPoint(0, 0));
        const QPoint last = cellAt(QPoint(viewport()->width(), viewport()->height()));
        p.setPen(QPen(kGridDot, 2));
        for (int r = qMax(0, first.y()); r <= last.y() + 1; ++r)
            for (int c = qMax(0, first.x()); c <= last.x() + 1; ++c)
                p.drawPoint(cellRect(QPoint(c, r)).topLeft());
    }
    // Blocks in place first; dragged and gliding blocks (and their children) over them.
    const QRectF view = QRectF(viewport()->rect()).translated(offset());
    QList<const Block *> above;
    for (const Block &b : std::as_const(m_blocks)) {
        if (!isDrawn(b))
            continue;
        if (floatRoot(b)) {
            above << &b;
            continue;
        }
        const QRectF clip = drawnClip(b);
        if (drawn(b).intersects(view) && clip.intersects(drawn(b)))
            paintBlock(&p, b, clip);
    }
    if (m_mode != Mode::None) {
        const QRect g = toViewport(QRect(kPad + m_ghost.col * kCellW, kPad + m_ghost.row * kCellH, m_ghost.cols * kCellW, m_ghost.rows * kCellH))
                            .adjusted(3, 3, -3, -3);
        const QColor c = m_ghostOk ? theme::kAccent : kRefused;
        QColor fill = c;
        fill.setAlpha(50);
        p.setPen(QPen(c, 2, m_ghostOk ? Qt::SolidLine : Qt::DashLine));
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(g).adjusted(1, 1, -1, -1), 4, 4);
        p.setBrush(Qt::NoBrush);
        if (!m_ghostOk) {
            p.setPen(c);
            p.drawText(g, Qt::AlignCenter, QStringLiteral("no room here"));
        }
    }
    for (const Block *b : std::as_const(above))
        paintBlock(&p, *b, drawnClip(*b));
}

void ActionCanvas::paintBlock(QPainter *p, const Block &b, const QRectF &clip) const
{
    const Action *a = b.p.action;
    const QString id = a->id;
    const bool group = a->kind() == ActionType::Group;
    const QRect r = toViewport(drawn(b).toRect());
    QRect head = r;
    if (group)
        head.setHeight(qMin(r.height(), kCellH - 2 * margin(b.p.depth)));
    const ActionState st = m_exec->state(id);
    const ActionState pst = m_previewChannel.isEmpty() ? ActionState{} : m_exec->state(id, m_previewChannel);
    p->save();
    if (clip != QRectF(kNoClip))
        p->setClipRect(clip.translated(-offset()));
    QFont base = font();
    // Body.
    QPainterPath path;
    path.addRoundedRect(QRectF(r), 4, 4);
    p->fillPath(path, id == m_hover ? theme::kRaised : theme::kPanel);
    if (group && r.bottom() > head.bottom() + 1) {
        // The inner grid of the group, where its children sit.
        const QRect inner(r.left() + 2, head.bottom() + 1, r.width() - 4, r.bottom() - head.bottom() - 2);
        QPainterPath ip;
        ip.addRoundedRect(QRectF(inner), 3, 3);
        p->fillPath(ip, kInner);
        if (a->children.isEmpty() && isEditable()) {
            p->setPen(theme::kTextDim);
            p->drawText(inner, Qt::AlignCenter, QStringLiteral("Drop actions here"));
        }
    }
    // Header strip in the action's colour.
    const QColor colour = QColor(a->colour).isValid() ? QColor(a->colour) : theme::kRaised;
    const int hh = headerHeight(*a);
    const QRect header(r.left(), r.top(), r.width(), hh);
    QPainterPath hp;
    hp.addRoundedRect(QRectF(header), 4, 4);
    hp.addRect(QRectF(header.left(), header.bottom() - 4, header.width(), 5));
    p->fillPath(hp.simplified(), colour);
    const QRect textBand = header.adjusted(0, kStripTopPad, 0, -kStripBottomPad);
    theme::icon(actionIconName(a->kind())).paint(p, QRect(header.left() + 4, textBand.center().y() - 7, 16, 16));
    const QFont f = titleFont(base, *a);
    p->setFont(f);
    const QColor onColour = colour.lightnessF() > 0.6 ? QColor(0x10, 0x14, 0x18) : QColor(Qt::white);
    p->setPen(onColour);
    QRect nameRect = textBand.adjusted(24, 0, -6, 0);
    if (b.p.depth > 0) {
        // A child's place in its group's execution order.
        const Action *parent = action(b.p.parentId);
        int n = 0;
        for (int i = 0; parent && i < parent->children.size(); ++i)
            if (parent->children[i].id == id)
                n = i + 1;
        QFont nf = base;
        nf.setPointSizeF(base.pointSizeF() * 0.85);
        p->setFont(nf);
        const QString num = QString::number(n);
        const int w = p->fontMetrics().horizontalAdvance(num) + 8;
        const QRect badge(header.right() - w - 4, textBand.center().y() - 7, w, 14);
        p->setOpacity(0.75);
        p->drawText(badge, Qt::AlignCenter, num);
        p->setOpacity(1);
        nameRect.setRight(badge.left() - 2);
        p->setFont(f);
    }
    if (group) {
        // Children outside the group's visible area (a resize in progress counts its outline).
        int hidden = layout::hiddenCount(*a);
        if (m_mode == Mode::Resize && id == m_pressId) {
            Action sized = *a;
            sized.layout.cols = m_ghost.cols;
            sized.layout.rows = m_ghost.rows;
            hidden = layout::hiddenCount(sized);
        }
        if (hidden > 0) {
            QFont nf = base;
            nf.setPointSizeF(base.pointSizeF() * 0.85);
            nf.setBold(true);
            p->setFont(nf);
            const QString more = QStringLiteral("+%1").arg(hidden);
            const int w = p->fontMetrics().horizontalAdvance(more) + 10;
            const QRect badge(nameRect.right() - w + 1, textBand.center().y() - 7, w, 14);
            QPainterPath bp;
            bp.addRoundedRect(QRectF(badge), 6, 6);
            QColor bg = onColour;
            bg.setAlphaF(0.22);
            p->fillPath(bp, bg);
            p->setPen(onColour);
            p->drawText(badge, Qt::AlignCenter, more);
            nameRect.setRight(badge.left() - 4);
            p->setFont(f);
        }
    }
    if (!a->link.isEmpty()) {
        // Notes C3b: a linked copy (its data is shared with other blocks).
        const QRect icon(nameRect.right() - 14, textBand.center().y() - 7, 14, 14);
        p->setOpacity(0.85);
        theme::icon(QStringLiteral("chain")).paint(p, icon);
        p->setOpacity(1);
        nameRect.setRight(icon.left() - 3);
    }
    p->drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft, p->fontMetrics().elidedText(a->name, Qt::ElideRight, nameRect.width()));
    // State.
    QString stateText;
    QColor stateColour = theme::kTextDim;
    switch (st.kind) {
    case StateKind::Idle:
        if (a->kind() == ActionType::Unknown)
            stateText = QStringLiteral("not supported");
        else if (group)
            stateText = a->children.isEmpty() ? QStringLiteral("Group · empty")
                                              : QStringLiteral("Group · %1 action%2").arg(a->children.size()).arg(a->children.size() == 1 ? "" : "s");
        else
            stateText = summary(*a);
        break;
    case StateKind::Sending: stateText = QStringLiteral("sending…"); stateColour = theme::kAccent; break;
    case StateKind::OnAir:
        stateText = QStringLiteral("ON AIR");
        // A template shows the scene it occupies (CT§3).
        if (a->kind() == ActionType::Template)
            if (const QString s = summary(*a); s.contains(QStringLiteral(" · ")))
                stateText += s.mid(s.indexOf(QStringLiteral(" · ")));
        stateColour = kOnAir;
        break;
    case StateKind::Error: stateText = QStringLiteral("ERROR"); stateColour = kError; break;
    }
    // Notes C2.1: a wider gap between the colour strip and the content below it.
    const QRect bodyRect(head.left() + 6, header.bottom() + kStripeGap, head.width() - 12, head.bottom() - header.bottom() - kStripeGap - 2);
    QFont sf = base;
    sf.setBold(st.kind == StateKind::OnAir || st.kind == StateKind::Error);
    p->setFont(sf);
    p->setPen(stateColour);
    p->drawText(bodyRect, Qt::AlignTop | Qt::AlignLeft, p->fontMetrics().elidedText(stateText, Qt::ElideRight, bodyRect.width() - 30));
    p->setFont(base);
    if (pst.kind == StateKind::OnAir || pst.kind == StateKind::Error || pst.kind == StateKind::Sending) {
        p->setPen(pst.kind == StateKind::OnAir ? kPreview : pst.kind == StateKind::Error ? kError : theme::kAccent);
        p->drawText(bodyRect, Qt::AlignTop | Qt::AlignRight, QStringLiteral("PVW"));
    }
    const bool fields = hasTileFields(b);
    if (!a->shortcut.isEmpty()) {
        p->setPen(theme::kTextDim);
        const QString hint = QKeySequence::fromString(a->shortcut, QKeySequence::PortableText).toString(QKeySequence::NativeText);
        if (fields) // the field area takes the bottom: the hint goes on the state line
            p->drawText(bodyRect.adjusted(0, 0, -34, 0), Qt::AlignTop | Qt::AlignRight, hint);
        else
            p->drawText(bodyRect, Qt::AlignBottom | Qt::AlignLeft, hint);
    }
    // A Director shows its operation (notes C2.1: no Continue / Out buttons on tiles).
    if (a->kind() == ActionType::Director) {
        const QRect ir(head.right() - 33, head.bottom() - 33, 24, 24);
        QPainterPath bp;
        bp.addRoundedRect(QRectF(ir).adjusted(-2, -2, 2, 2), 4, 4);
        p->fillPath(bp, theme::kChrome);
        theme::icon(directorOpIconName(a->str("op", QStringLiteral("START")))).paint(p, ir);
    }
    // The tile's fields while their editors are hidden (a drag, a glide): painted.
    if (fields) {
        const auto host = m_fieldHosts.constFind(id);
        if (host == m_fieldHosts.cend() || !host->clip->isVisible()) {
            const QRect area = fieldArea(b, r);
            QFont ff = base;
            ff.setPointSizeF(base.pointSizeF() * 0.85);
            p->setFont(ff);
            const int lh = p->fontMetrics().height() + 4;
            int y = area.top();
            for (const TemplateField &tf : tileFields(*a)) {
                if (y + lh > area.bottom() + 1)
                    break;
                const QRect line(area.left(), y, area.width(), lh);
                p->setPen(theme::kTextDim);
                const QString label = fieldLabel(*a, tf);
                const int lw = qMin(64, p->fontMetrics().horizontalAdvance(label) + 6);
                p->drawText(QRect(line.left(), line.top(), lw, lh), Qt::AlignVCenter | Qt::AlignLeft, p->fontMetrics().elidedText(label, Qt::ElideRight, lw - 4));
                p->setPen(theme::kText);
                const QString v = fieldValue(*a, tf.id).section(u'\n', 0, 0);
                p->drawText(line.adjusted(lw, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, p->fontMetrics().elidedText(v, Qt::ElideRight, line.width() - lw));
                y += lh;
            }
            p->setFont(base);
        }
    }
    // Border: state, a group that a drag would drop into, then selection.
    QColor border;
    if (st.kind == StateKind::OnAir)
        border = kOnAir;
    else if (st.kind == StateKind::Error)
        border = kError;
    else if (st.kind == StateKind::Sending)
        border = theme::kAccent;
    if (m_mode == Mode::Move && m_ghostOk && m_drop.parentId == id)
        border = theme::kAccent;
    if (border.isValid()) {
        p->setPen(QPen(border, 3));
        p->drawRoundedRect(QRectF(r).adjusted(1.5, 1.5, -1.5, -1.5), 4, 4);
    }
    if (id == m_selected) {
        p->setPen(QPen(theme::kSelection, 1.5, Qt::DashLine));
        p->drawRoundedRect(QRectF(r).adjusted(-2, -2, 2, 2), 5, 5);
    }
    // The resize handle (Builder).
    if (isEditable() && (id == m_selected || id == m_hover)) {
        const QRect h = resizeRect(r);
        p->setPen(QPen(theme::kTextDim, 1.2));
        for (int i = 0; i < 3; ++i)
            p->drawLine(h.right() - 1 - 3 * i, h.bottom() - 1, h.right() - 1, h.bottom() - 1 - 3 * i);
    }
    p->restore();
}

void ActionCanvas::resizeEvent(QResizeEvent *e)
{
    QAbstractScrollArea::resizeEvent(e);
    updateScrollBars();
    placeFieldHosts();
}

// --- mouse ---------------------------------------------------------------------------------

void ActionCanvas::mousePressEvent(QMouseEvent *e)
{
    setFocus(Qt::MouseFocusReason);
    m_pressPos = e->position().toPoint();
    m_pressContent = m_pressPos + offset();
    m_pressId.clear();
    m_pressRegion = Region::None;
    if (e->button() == Qt::LeftButton || e->button() == Qt::RightButton) {
        QString id;
        const Region region = regionAt(m_pressPos, &id);
        select(id, false); // a click does not scroll the block under the mouse away
        if (e->button() == Qt::LeftButton) {
            m_pressRegion = region;
            m_pressId = id;
        }
    }
}

void ActionCanvas::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    if (!(e->buttons() & Qt::LeftButton)) {
        QString id;
        regionAt(pos, &id);
        if (id != m_hover) {
            m_hover = id;
            viewport()->update();
        }
        return;
    }
    if (m_mode == Mode::None && isEditable() && !m_pressId.isEmpty() && (pos - m_pressPos).manhattanLength() >= QApplication::startDragDistance()) {
        const Block *b = block(m_pressId);
        if (b && m_pressRegion == Region::Resize)
            m_mode = Mode::Resize;
        else if (b && (m_pressRegion == Region::Header || m_pressRegion == Region::Body || m_pressRegion == Region::Interior))
            m_mode = Mode::Move;
        if (m_mode != Mode::None) {
            m_pressRegion = Region::None; // a drag is no click
            // A gesture starts from the blocks' places: a glide still running ends now.
            m_anim->stop();
            m_from.clear();
            m_floating.clear();
        }
    }
    if (m_mode != Mode::None) {
        placeFieldHosts(); // the editors hide while blocks move
        updateDrag(pos);
    }
}

void ActionCanvas::updateDrag(const QPoint &pos)
{
    const Block *b = block(m_pressId);
    if (!b) {
        cancelDrag();
        return;
    }
    // Near an edge: scroll (the canvas grows while dragging).
    if (pos.x() > viewport()->width() - kEdge)
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() + kEdge);
    else if (pos.x() < kEdge)
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - kEdge);
    if (pos.y() > viewport()->height() - kEdge)
        verticalScrollBar()->setValue(verticalScrollBar()->value() + kEdge);
    else if (pos.y() < kEdge)
        verticalScrollBar()->setValue(verticalScrollBar()->value() - kEdge);
    // The block follows the mouse in pixels; the outline is the nearest cell (notes C1.3).
    m_delta = pos + offset() - m_pressContent;
    const int m = margin(b->p.depth);
    if (m_mode == Mode::Move) {
        const QPoint at = QPoint(b->p.abs.col * kCellW, b->p.abs.row * kCellH) + m_delta;
        const QPoint target(qMax(0, qRound(double(at.x()) / kCellW)), qMax(0, qRound(double(at.y()) / kCellH)));
        m_drop = checkMove(m_pressId, target);
        m_ghost = m_drop.abs;
        m_ghostOk = m_drop.ok;
    } else {
        m_liveSize = QSize(qMax(kCellW / 3, b->tile.width() + m_delta.x()), qMax(headerHeight(*b->p.action) + 6, b->tile.height() + m_delta.y()));
        const QSize cells(qMax(1, qRound(double(m_liveSize.width() + 2 * m) / kCellW)), qMax(1, qRound(double(m_liveSize.height() + 2 * m) / kCellH)));
        m_ghost = GridRect{b->p.abs.col, b->p.abs.row, cells.width(), cells.height()};
        m_ghostOk = checkResize(m_pressId, cells);
    }
    updateScrollBars();
    viewport()->update();
}

void ActionCanvas::glideBack(const QHash<QString, QRectF> &from, const QString &floatId)
{
    m_from.clear();
    m_floating.clear();
    for (const Block &x : std::as_const(m_blocks)) {
        const auto it = from.constFind(x.id);
        if (it != from.cend() && it.value() != QRectF(x.tile))
            m_from.insert(x.id, it.value());
    }
    if (m_from.contains(floatId))
        m_floating.insert(floatId);
    startAnimation();
    viewport()->update();
}

void ActionCanvas::cancelDrag()
{
    if (m_mode == Mode::None)
        return;
    m_mode = Mode::None;
    m_drop = {};
    updateScrollBars();
    placeFieldHosts();
    viewport()->update();
}

void ActionCanvas::mouseReleaseEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    if (m_mode != Mode::None) {
        const Mode mode = m_mode;
        const QString id = m_pressId;
        const Drop drop = m_drop;
        const GridRect g = m_ghost;
        const bool ok = m_ghostOk;
        const Block *b = block(id);
        const GridRect was = b ? b->p.abs : GridRect{};
        // Where the block (and its children) were let go: they glide from there.
        QHash<QString, QRectF> from;
        for (const Block &x : std::as_const(m_blocks))
            if (isDrawn(x) && (mode == Mode::Move ? inSubtree(x, id) : x.id == id))
                from.insert(x.id, drawn(x));
        cancelDrag();
        m_pressId.clear();
        QString parent;
        layout::parentOf(m_actions, id, &parent);
        bool request = false;
        if (ok && e->button() == Qt::LeftButton) {
            if (mode == Mode::Move)
                request = drop.parentId != parent || drop.abs.col != was.col || drop.abs.row != was.row;
            else
                request = g.cols != was.cols || g.rows != was.rows;
        }
        const int rebuilds = m_rebuilds;
        if (request) {
            // The window changes the model and gives the canvas the new layout (rebuild glides).
            m_pendingFrom = from;
            m_pendingFloat = mode == Mode::Move ? id : QString();
            if (mode == Mode::Move)
                emit moveRequested(id, drop.parentId, drop.cell);
            else
                emit resizeRequested(id, QSize(g.cols, g.rows));
            m_pendingFrom.clear();
            m_pendingFloat.clear();
        }
        if (m_rebuilds == rebuilds)
            glideBack(from, mode == Mode::Move ? id : QString()); // refused, unchanged or not applied
        return;
    }
    QString id;
    const Region region = e->button() == Qt::LeftButton ? regionAt(pos, &id) : Region::None;
    const bool click = region != Region::None && region == m_pressRegion && id == m_pressId
        && (pos - m_pressPos).manhattanLength() < QApplication::startDragDistance();
    m_pressRegion = Region::None;
    if (!click)
        return;
    switch (region) {
    case Region::Body:
        emit verbRequested(id, (e->modifiers() & Qt::ControlModifier) ? Verb::Preview : Verb::Execute);
        break;
    case Region::Header:
    case Region::Fields:
    case Region::Interior:
    case Region::Resize:
    case Region::None: break;
    }
}

void ActionCanvas::mouseDoubleClickEvent(QMouseEvent *e)
{
    QString id;
    const Region region = regionAt(e->position().toPoint(), &id);
    if (m_editable && (region == Region::Header || region == Region::Body || region == Region::Interior || region == Region::Fields))
        emit editRequested(id); // On Air: no editing (notes C1.4)
    // The second press of a double-click is no new click: no Execute on its release.
    m_pressRegion = Region::None;
    m_pressId.clear();
}

void ActionCanvas::contextMenuEvent(QContextMenuEvent *e)
{
    // Notes C2.1: no menu On Air; no Continue on a right-click.
    if (m_mode != Mode::None || !m_editable)
        return;
    QString id;
    regionAt(e->pos(), &id);
    select(id, false);
    emit menuRequested(id, e->globalPos());
}

void ActionCanvas::leaveEvent(QEvent *e)
{
    if (!m_hover.isEmpty()) {
        m_hover.clear();
        viewport()->update();
    }
    QAbstractScrollArea::leaveEvent(e);
}

// --- keyboard ------------------------------------------------------------------------------

void ActionCanvas::keyPressEvent(QKeyEvent *e)
{
    switch (e->key()) {
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Home:
    case Qt::Key_End:
        selectNeighbour(e->key());
        return;
    case Qt::Key_Escape:
        if (m_mode != Mode::None) {
            QHash<QString, QRectF> from;
            for (const Block &x : std::as_const(m_blocks))
                if (isDrawn(x) && (m_mode == Mode::Move ? inSubtree(x, m_pressId) : x.id == m_pressId))
                    from.insert(x.id, drawn(x));
            const QString id = m_mode == Mode::Move ? m_pressId : QString();
            cancelDrag();
            m_pressId.clear();
            glideBack(from, id);
            return;
        }
        break;
    default:
        break;
    }
    QAbstractScrollArea::keyPressEvent(e);
}

void ActionCanvas::selectNeighbour(int key)
{
    // Reading order of the visible blocks: row, then column; a group before its children.
    QList<const Block *> list;
    for (const Block &b : std::as_const(m_blocks))
        if (b.visible)
            list << &b;
    if (list.isEmpty())
        return;
    std::stable_sort(list.begin(), list.end(), [](const Block *a, const Block *b) {
        if (a->p.abs.row != b->p.abs.row)
            return a->p.abs.row < b->p.abs.row;
        if (a->p.abs.col != b->p.abs.col)
            return a->p.abs.col < b->p.abs.col;
        return a->p.depth < b->p.depth;
    });
    int cur = -1;
    for (int i = 0; i < list.size(); ++i)
        if (list[i]->id == m_selected)
            cur = i;
    int next = -1;
    if (key == Qt::Key_Home || cur < 0) {
        next = 0;
    } else if (key == Qt::Key_End) {
        next = int(list.size()) - 1;
    } else if (key == Qt::Key_Right) {
        next = qMin(cur + 1, int(list.size()) - 1);
    } else if (key == Qt::Key_Left) {
        next = qMax(cur - 1, 0);
    } else {
        // Up / Down: the nearest block starting in a row above / below, the closest column first.
        const GridRect at = list[cur]->p.abs;
        long best = -1;
        for (int i = 0; i < list.size(); ++i) {
            const GridRect r = list[i]->p.abs;
            const int dr = key == Qt::Key_Down ? r.row - at.row : at.row - r.row;
            if (dr <= 0)
                continue;
            const long score = long(dr) * 10000 + qAbs(r.col - at.col);
            if (best < 0 || score < best) {
                best = score;
                next = i;
            }
        }
        if (next < 0)
            return;
    }
    selectId(list[next]->id);
}

// --- tooltips ------------------------------------------------------------------------------

bool ActionCanvas::viewportEvent(QEvent *e)
{
    if (e->type() == QEvent::ToolTip) {
        auto *he = static_cast<QHelpEvent *>(e);
        QString id;
        const Region region = regionAt(he->pos(), &id);
        const Action *a = action(id);
        if (!a) {
            QToolTip::hideText();
            return true;
        }
        QStringList lines;
        if (region == Region::Resize)
            lines << QStringLiteral("Drag to resize (in grid cells)");
        else {
            if (!a->tooltip.isEmpty())
                lines << a->tooltip;
            if (region == Region::Body && supports(*a, Verb::Execute))
                lines << QStringLiteral("Click: Execute%1 · Ctrl+click: Preview").arg(a->kind() == ActionType::Group ? QStringLiteral(" the whole group") : QString());
        }
        const ActionState st = m_exec->state(id);
        if (st.kind == StateKind::Error)
            lines << QStringLiteral("Error: ") + st.error;
        if (!m_previewChannel.isEmpty()) {
            const ActionState ps = m_exec->state(id, m_previewChannel);
            if (ps.kind == StateKind::Error)
                lines << QStringLiteral("Preview error: ") + ps.error;
        }
        if (lines.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(he->globalPos(), lines.join(u'\n'), viewport());
        return true;
    }
    return QAbstractScrollArea::viewportEvent(e);
}

// --- tile fields (notes C2.1) --------------------------------------------------------------

bool ActionCanvas::hasTileFields(const Block &b) const
{
    const Action *a = b.p.action;
    return a->kind() != ActionType::Group && !tileFields(*a).isEmpty();
}

QRect ActionCanvas::fieldArea(const Block &b, const QRect &tile) const
{
    const int top = tile.top() + headerHeight(*b.p.action) + kStripeGap + fontMetrics().height() + 4;
    return QRect(QPoint(tile.left() + 6, top), QPoint(tile.right() - 10, tile.bottom() - 4));
}

QRect ActionCanvas::fieldRect(const QString &id) const
{
    const Block *b = block(id);
    if (!b || !hasTileFields(*b))
        return {};
    const QRect r = fieldArea(*b, toViewport(b->tile));
    return r.height() > 0 ? r : QRect();
}

TemplateFieldsForm *ActionCanvas::tileForm(const QString &id) const
{
    return m_fieldHosts.value(id).form;
}

void ActionCanvas::syncFieldHosts()
{
    QSet<QString> keep;
    for (const Block &b : std::as_const(m_blocks)) {
        if (!hasTileFields(b))
            continue;
        const Action &a = *b.p.action;
        const QString id = b.id;
        const QList<TemplateField> fields = tileFields(a);
        QHash<QString, QString> values, labels;
        QJsonArray sig;
        for (const TemplateField &f : fields) {
            values.insert(f.id, fieldValue(a, f.id));
            labels.insert(f.id, fieldLabel(a, f));
            QJsonObject o = f.toJson();
            o.insert(QStringLiteral("label"), labels.value(f.id));
            sig.append(o);
        }
        const QByteArray signature = QJsonDocument(sig).toJson(QJsonDocument::Compact);
        keep.insert(id);
        FieldHost &h = m_fieldHosts[id];
        if (h.form && h.signature == signature) {
            // The same fields: new values reach the editors that are not being typed in.
            for (const TemplateField &f : fields) {
                QWidget *ed = h.form->editor(f.id);
                const bool typing = ed && (ed->hasFocus() || ed->isAncestorOf(QApplication::focusWidget()));
                if (!typing && h.form->value(f.id) != values.value(f.id))
                    h.form->setValue(f.id, values.value(f.id));
            }
            continue;
        }
        if (h.clip)
            h.clip->deleteLater();
        h.signature = signature;
        h.clip = new QWidget(viewport());
        h.clip->setObjectName(QStringLiteral("tileFields:") + id);
        h.form = new TemplateFieldsForm(h.clip);
        h.form->setCompact(true);
        h.form->setDatabase(m_db);
        h.form->setFields(fields, values, labels);
        connect(h.form, &TemplateFieldsForm::valueEdited, this, [this, id](const QString &fieldId, const QString &value) {
            onTileField(id, fieldId, value);
        });
        h.form->setProperty("tileAction", id);
        h.form->installEventFilter(this);
        for (QWidget *w : h.form->findChildren<QWidget *>()) {
            w->setProperty("tileAction", id);
            w->installEventFilter(this);
        }
        h.clip->hide();
    }
    for (auto it = m_fieldHosts.begin(); it != m_fieldHosts.end();) {
        if (!keep.contains(it.key())) {
            if (it->clip)
                it->clip->deleteLater();
            it = m_fieldHosts.erase(it);
        } else {
            ++it;
        }
    }
}

void ActionCanvas::placeFieldHosts()
{
    const bool moving = m_mode != Mode::None || isAnimating();
    const QRect view = viewport()->rect();
    for (auto it = m_fieldHosts.begin(); it != m_fieldHosts.end(); ++it) {
        FieldHost &h = it.value();
        const Block *b = block(it.key());
        if (!b || !h.clip || moving || !b->visible || !isDrawn(*b)) {
            if (h.clip)
                h.clip->hide();
            continue;
        }
        const QRect area = fieldArea(*b, toViewport(b->tile));
        QRect clip = area.intersected(view);
        if (b->clip != kNoClip)
            clip = clip.intersected(toViewport(b->clip));
        if (area.height() < 12 || clip.isEmpty()) {
            h.clip->hide();
            continue;
        }
        h.clip->setGeometry(clip);
        h.form->fitHeight(area.height());
        const int height = qMax(area.height(), h.form->sizeHint().height());
        h.form->setGeometry(QRect(area.topLeft() - clip.topLeft(), QSize(area.width(), height)));
        h.clip->show();
    }
}

void ActionCanvas::onTileField(const QString &id, const QString &fieldId, const QString &value)
{
    if (Action *a = layout::find(m_actions, id))
        setFieldValue(*a, fieldId, value);
    emit fieldEdited(id, fieldId, value);
}

void ActionCanvas::scrollContentsBy(int dx, int dy)
{
    QAbstractScrollArea::scrollContentsBy(dx, dy);
    placeFieldHosts();
}

bool ActionCanvas::eventFilter(QObject *o, QEvent *e)
{
    const QString id = o->property("tileAction").toString();
    if (id.isEmpty())
        return QAbstractScrollArea::eventFilter(o, e);
    switch (e->type()) {
    case QEvent::ShortcutOverride: {
        // Keys typed into a tile's field are the field's, not the window's verbs.
        auto *ke = static_cast<QKeyEvent *>(e);
        const int k = ke->key();
        if (k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Space || k == Qt::Key_Delete || k == Qt::Key_Backspace) {
            e->accept();
            return true;
        }
        break;
    }
    case QEvent::KeyPress: {
        auto *ke = static_cast<QKeyEvent *>(e);
        if (ke->key() != Qt::Key_Return && ke->key() != Qt::Key_Enter)
            break;
        // A multi-line field takes a line break; Ctrl+Enter commits there.
        const bool multi = qobject_cast<QPlainTextEdit *>(o) || (o->parent() && qobject_cast<QPlainTextEdit *>(o->parent()));
        if (multi && !(ke->modifiers() & Qt::ControlModifier))
            break;
        for (QObject *x = o; x; x = x->parent())
            if (auto *sb = qobject_cast<QAbstractSpinBox *>(x)) {
                sb->interpretText();
                break;
            }
        emit fieldCommitted(id);
        return true;
    }
    case QEvent::FocusIn:
        select(id, false);
        break;
    default:
        break;
    }
    return QAbstractScrollArea::eventFilter(o, e);
}

} // namespace obc::control
