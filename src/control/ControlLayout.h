// The free grid layout of OBC Control's canvas (specs/control/README.md CT§6 Canvas,
// CT§9 `layout`, notes C1.2, C1.3): every action is a block at a column and row,
// sized in cells (default 1 × 1). A group is a block whose first row is its own
// (header and play area) and whose further rows are its inner grid: its children sit
// there at their own cells, relative to the group. A group's size is independent of
// its children (down to 1 × 1): it is how much of the inner grid is visible; a child
// outside that area is hidden (one partly inside is clipped), never moved. Blocks of
// one list (a tab, a group's children) never overlap.
//
// Pure functions on action lists, so the window, tests and a later web panel share
// the same rules. The order of a group's children is its execution order and is not
// changed here by a move inside the group; a tab's top-level list is kept in
// reading order (row, then column) by sortReading().
#pragma once

#include "ControlProject.h"

#include <QPoint>
#include <QSize>

namespace obc::control::layout {

// Columns of the reading-order placement (migration, new actions on an empty tab).
constexpr int kDefaultColumns = 6;
// Inner columns of a group that gets its first layout (its children flow in them).
constexpr int kGroupFlowColumns = 3;

// The cells a group needs to show all its (placed) children: columns = the
// right-most child's end, rows = one (the group's own row) + the lowest child's end.
QSize fit(const Action &group);
// The block's size in cells: its stored size (1 × 1 to 64 × 64; a group too, whatever
// its children are).
QSize size(const Action &a);
// layout position + size().
GridRect rect(const Action &a);
// A group's visible inner area in its inner grid's cells: {0, 0, cols, rows - 1}
// (empty for a group one row high).
GridRect innerArea(const Action &group);
// True when the child is (at least partly) in the group's visible inner area.
bool shows(const Action &group, const Action &child);
// True when every child of the group is completely in its visible inner area.
bool showsAll(const Action &group);
// The number of the group's children that are completely outside its visible inner
// area (the "+N" badge on the group's header).
int hiddenCount(const Action &group);

// True when `r` meets a block of `list` other than `ignoreId`.
bool overlaps(const QList<Action> &list, const GridRect &r, const QString &ignoreId = {});
// The first cell in reading order (from `from` on) where a block of `size` fits in
// `columns` columns (wider blocks start at column 0).
QPoint firstFree(const QList<Action> &list, QSize size, int columns, QPoint from = {}, const QString &ignoreId = {});
// The number of columns the list's blocks span (0 for an empty list).
int columnsUsed(const QList<Action> &list);

// Gives every block without a cell the first free one in list order (group
// children: in the group's columns), and moves a block that overlaps an earlier one
// (reading order) down until it fits. Recursive. Group sizes (notes C1.3): a group
// without a cell gets at least fit(); a group that showed all its children before
// grows (never shrinks) to show them all again, a group that hid some keeps its
// size. A valid layout is left as it is.
void tidy(QList<Action> &list, int columns = kDefaultColumns);
// No overlaps and no negative cells, at any depth.
bool valid(const QList<Action> &list);
// Reading order (row, then column); stable.
void sortReading(QList<Action> &list);

// A block and where it is on the canvas.
struct Placed
{
    const Action *action = nullptr;
    QString parentId;   // "" = top level
    GridRect abs;       // absolute cells on the tab's grid
    int depth = 0;      // 0 = top level
    bool shown = true;  // it and every group above it are in their parents' visible areas
};
// Every block of the list at any depth, parents before their children (paint order).
QList<Placed> flatten(const QList<Action> &list);
// The absolute cells of a group's inner grid's origin (its column, its row + 1).
QPoint innerOrigin(const GridRect &groupAbs);

// The deepest group (not `excludeId` nor inside it) whose visible inner area holds
// the absolute cell; "" = the tab itself. `origin` = that grid's absolute origin.
QString containerAt(const QList<Action> &list, QPoint cell, const QString &excludeId, QPoint *origin = nullptr);

// Tree helpers (any depth).
Action *find(QList<Action> &list, const QString &id);
const Action *find(const QList<Action> &list, const QString &id);
// The id of the group that holds `id` ("" = top level); false when not in the list.
bool parentOf(const QList<Action> &list, const QString &id, QString *parentId);
bool contains(const Action &a, const QString &id); // a itself or a descendant
bool take(QList<Action> &list, const QString &id, Action *out = nullptr);

// Moves `id` to `cell` of the grid of `parentId` ("" = the tab): into, out of or
// within a group. Refused (false, nothing changed) when the block would overlap
// another one, the cell is negative, the parent is not a group or is the block
// itself or inside it. The group the block lands in (and the groups above it) grow
// to show it when they showed all their children before and there is room; else
// they keep their size (the block may then be clipped or hidden). A block that
// becomes a child loses its shortcut (children have none).
// `apply` false = only the check.
bool move(QList<Action> &list, const QString &id, const QString &parentId, QPoint cell, bool apply = true);
// Resizes `id` to `cells` (at least 1 × 1, a group too: its children keep their
// cells and are hidden where they do not fit); refused when it would overlap.
bool resize(QList<Action> &list, const QString &id, QSize cells, bool apply = true);
// Appends `a` to the group `groupId` as its last child (execution order) at the
// first free cell of the group's columns, a new row when they are full. A group that
// showed all its children grows to show the new one too (the blocks below it move
// down); one that hides some keeps its size (see tidy()). False when there is no
// such group.
bool appendToGroup(QList<Action> &list, const QString &groupId, Action a);
// Puts `a` at the first free cell of the tab (reading order, in `columns`).
void appendTopLevel(QList<Action> &list, Action a, int columns = kDefaultColumns);

} // namespace obc::control::layout
