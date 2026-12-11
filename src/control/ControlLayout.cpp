#include "ControlLayout.h"

#include <algorithm>

namespace obc::control::layout {

namespace {
constexpr int kMaxCells = 64;

bool meets(const QList<GridRect> &rects, const GridRect &r)
{
    for (const GridRect &o : rects)
        if (o.intersects(r))
            return true;
    return false;
}

QPoint firstFreeIn(const QList<GridRect> &rects, QSize size, int columns, QPoint from)
{
    const int lastCol = qMax(0, columns - size.width());
    for (int row = qMax(0, from.y());; ++row)
        for (int col = row == from.y() ? qMax(0, from.x()) : 0; col <= lastCol; ++col)
            if (!meets(rects, GridRect{col, row, size.width(), size.height()}))
                return {col, row};
}

bool readingLess(const Action &a, const Action &b)
{
    return a.layout.row != b.layout.row ? a.layout.row < b.layout.row : a.layout.col < b.layout.col;
}

// A group that shows all its children keeps doing so: its stored size grows to fit().
void growToFit(Action &group)
{
    const QSize s = size(group).expandedTo(fit(group));
    group.layout.cols = s.width();
    group.layout.rows = s.height();
}

void flattenInto(const QList<Action> &list, const Action *parent, QPoint origin, int depth, bool parentShown, QList<Placed> *out)
{
    for (const Action &a : list) {
        GridRect abs = rect(a);
        abs.col += origin.x();
        abs.row += origin.y();
        const bool shown = parentShown && (!parent || shows(*parent, a));
        out->append(Placed{&a, parent ? parent->id : QString(), abs, depth, shown});
        if (a.kind() == ActionType::Group)
            flattenInto(a.children, &a, innerOrigin(abs), depth + 1, shown, out);
    }
}

int indexIn(const QList<Action> &list, const QString &id)
{
    for (int i = 0; i < list.size(); ++i)
        if (list[i].id == id)
            return i;
    return -1;
}
} // namespace

QSize fit(const Action &group)
{
    int cols = 1, rows = 1;
    for (const Action &c : group.children) {
        if (!c.placed)
            continue;
        const GridRect r = rect(c);
        cols = qMax(cols, r.right());
        rows = qMax(rows, 1 + r.bottom());
    }
    return {cols, rows};
}

QSize size(const Action &a)
{
    return QSize(qBound(1, a.layout.cols, kMaxCells), qBound(1, a.layout.rows, kMaxCells));
}

GridRect rect(const Action &a)
{
    const QSize s = size(a);
    return GridRect{a.layout.col, a.layout.row, s.width(), s.height()};
}

GridRect innerArea(const Action &group)
{
    const QSize s = size(group);
    return GridRect{0, 0, s.width(), s.height() - 1};
}

bool shows(const Action &group, const Action &child)
{
    return innerArea(group).intersects(rect(child));
}

bool showsAll(const Action &group)
{
    const QSize s = size(group), f = fit(group);
    return f.width() <= s.width() && f.height() <= s.height();
}

int hiddenCount(const Action &group)
{
    int n = 0;
    for (const Action &c : group.children)
        if (c.placed && !shows(group, c))
            ++n;
    return n;
}

bool overlaps(const QList<Action> &list, const GridRect &r, const QString &ignoreId)
{
    for (const Action &a : list)
        if (a.id != ignoreId && a.placed && rect(a).intersects(r))
            return true;
    return false;
}

QPoint firstFree(const QList<Action> &list, QSize size, int columns, QPoint from, const QString &ignoreId)
{
    QList<GridRect> rects;
    for (const Action &a : list)
        if (a.id != ignoreId && a.placed)
            rects << rect(a);
    return firstFreeIn(rects, size, columns, from);
}

int columnsUsed(const QList<Action> &list)
{
    int n = 0;
    for (const Action &a : list)
        if (a.placed)
            n = qMax(n, rect(a).right());
    return n;
}

void tidy(QList<Action> &list, int columns)
{
    for (Action &a : list)
        if (a.kind() == ActionType::Group) {
            // A group that had no layout yet: its children flow in a few columns.
            const int w = a.placed ? qMax(1, a.layout.cols) : qBound(1, int(a.children.size()), kGroupFlowColumns);
            // Notes C1.3: only a group that showed all its children grows for new ones.
            const bool all = !a.placed || showsAll(a);
            tidy(a.children, w);
            if (all)
                growToFit(a);
        }
    // Blocks that have a cell keep it unless they overlap an earlier one (reading order).
    QList<int> order;
    for (int i = 0; i < list.size(); ++i)
        if (list[i].placed)
            order << i;
    std::stable_sort(order.begin(), order.end(), [&list](int a, int b) { return readingLess(list[a], list[b]); });
    QList<GridRect> done;
    for (int i : std::as_const(order)) {
        GridRect r = rect(list[i]);
        r.col = qMax(0, r.col);
        r.row = qMax(0, r.row);
        while (meets(done, r))
            ++r.row;
        list[i].layout.col = r.col;
        list[i].layout.row = r.row;
        done << r;
    }
    // New blocks (and a file without layouts): the first free cell, in list order.
    for (Action &a : list) {
        if (a.placed)
            continue;
        const QSize s = size(a);
        const QPoint p = firstFreeIn(done, s, columns, {});
        a.layout.col = p.x();
        a.layout.row = p.y();
        a.placed = true;
        done << rect(a);
    }
}

bool valid(const QList<Action> &list)
{
    for (int i = 0; i < list.size(); ++i) {
        const Action &a = list[i];
        if (!a.placed || a.layout.col < 0 || a.layout.row < 0)
            return false;
        for (int j = i + 1; j < list.size(); ++j)
            if (list[j].placed && rect(a).intersects(rect(list[j])))
                return false;
        if (a.kind() == ActionType::Group && !valid(a.children))
            return false;
    }
    return true;
}

void sortReading(QList<Action> &list)
{
    std::stable_sort(list.begin(), list.end(), readingLess);
}

QList<Placed> flatten(const QList<Action> &list)
{
    QList<Placed> out;
    flattenInto(list, nullptr, {0, 0}, 0, true, &out);
    return out;
}

QPoint innerOrigin(const GridRect &groupAbs)
{
    return {groupAbs.col, groupAbs.row + 1};
}

QString containerAt(const QList<Action> &list, QPoint cell, const QString &excludeId, QPoint *origin)
{
    QString found;
    QPoint at(0, 0);
    // Walk down: the group whose inner grid holds the cell, then its children.
    const QList<Action> *level = &list;
    for (bool deeper = true; deeper;) {
        deeper = false;
        for (const Action &a : *level) {
            if (a.id == excludeId || a.kind() != ActionType::Group)
                continue;
            GridRect abs = rect(a);
            abs.col += at.x();
            abs.row += at.y();
            const QPoint o = innerOrigin(abs);
            if (cell.x() >= abs.col && cell.x() < abs.right() && cell.y() >= o.y() && cell.y() < abs.bottom()) {
                found = a.id;
                at = o;
                level = &a.children;
                deeper = true;
                break;
            }
        }
    }
    if (origin)
        *origin = at;
    return found;
}

Action *find(QList<Action> &list, const QString &id)
{
    for (Action &a : list) {
        if (a.id == id)
            return &a;
        if (Action *c = find(a.children, id))
            return c;
    }
    return nullptr;
}

const Action *find(const QList<Action> &list, const QString &id)
{
    return find(const_cast<QList<Action> &>(list), id);
}

bool parentOf(const QList<Action> &list, const QString &id, QString *parentId)
{
    for (const Action &a : list) {
        if (a.id == id) {
            if (parentId)
                parentId->clear();
            return true;
        }
        for (const Action &c : a.children)
            if (c.id == id) {
                if (parentId)
                    *parentId = a.id;
                return true;
            }
        if (parentOf(a.children, id, parentId))
            return true;
    }
    return false;
}

bool contains(const Action &a, const QString &id)
{
    if (a.id == id)
        return true;
    for (const Action &c : a.children)
        if (contains(c, id))
            return true;
    return false;
}

bool take(QList<Action> &list, const QString &id, Action *out)
{
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].id == id) {
            if (out)
                *out = list[i];
            list.removeAt(i);
            return true;
        }
        if (take(list[i].children, id, out))
            return true;
    }
    return false;
}

bool move(QList<Action> &list, const QString &id, const QString &parentId, QPoint cell, bool apply)
{
    if (cell.x() < 0 || cell.y() < 0 || id.isEmpty())
        return false;
    QList<Action> copy = list;
    const Action *src = find(copy, id);
    if (!src || (!parentId.isEmpty() && contains(*src, parentId)))
        return false;
    // The groups the block lands in, outermost first, and whether each showed all its children.
    QList<QPair<QString, bool>> chain;
    for (QString g = parentId; !g.isEmpty();) {
        const Action *ga = find(copy, g);
        if (!ga)
            return false;
        chain.prepend({g, showsAll(*ga)});
        QString up;
        parentOf(copy, g, &up);
        g = up;
    }
    QString oldParent;
    parentOf(copy, id, &oldParent);
    const QList<Action> &oldList = oldParent.isEmpty() ? copy : find(copy, oldParent)->children;
    const int oldIndex = indexIn(oldList, id);
    Action a;
    take(copy, id, &a);
    a.layout.col = cell.x();
    a.layout.row = cell.y();
    a.placed = true;
    QList<Action> *target = &copy;
    if (!parentId.isEmpty()) {
        Action *g = find(copy, parentId);
        if (!g || g->kind() != ActionType::Group)
            return false;
        target = &g->children;
        a.shortcut.clear(); // a child has no key of its own
    }
    // Within the same list the execution order stays; a new parent gets it last.
    if (oldParent == parentId)
        target->insert(qBound(0, oldIndex, int(target->size())), a);
    else
        target->append(a);
    if (!valid(copy))
        return false;
    // Groups that showed all their children grow to show the block too, where there is room.
    QList<Action> grown = copy;
    for (auto it = chain.crbegin(); it != chain.crend(); ++it)
        if (it->second)
            growToFit(*find(grown, it->first));
    if (valid(grown))
        copy = grown;
    if (apply) {
        sortReading(copy);
        list = copy;
    }
    return true;
}

bool resize(QList<Action> &list, const QString &id, QSize cells, bool apply)
{
    QList<Action> copy = list;
    Action *a = find(copy, id);
    if (!a)
        return false;
    a->layout.cols = qBound(1, cells.width(), kMaxCells);
    a->layout.rows = qBound(1, cells.height(), kMaxCells);
    if (!valid(copy))
        return false;
    if (apply)
        list = copy;
    return true;
}

bool appendToGroup(QList<Action> &list, const QString &groupId, Action a)
{
    Action *g = find(list, groupId);
    if (!g || g->kind() != ActionType::Group || contains(a, groupId))
        return false;
    a.placed = false;
    a.shortcut.clear();
    g->children.append(a);
    tidy(list, qMax(kDefaultColumns, columnsUsed(list)));
    sortReading(list);
    return true;
}

void appendTopLevel(QList<Action> &list, Action a, int columns)
{
    a.placed = false;
    list.append(a);
    tidy(list, columns);
    sortReading(list);
}

} // namespace obc::control::layout
