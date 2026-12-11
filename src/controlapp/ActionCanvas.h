// One tab of OBC Control: the action blocks on a free grid (specs/control/README.md
// CT§6 Canvas, notes C1.2, C1.3). A block sits at any column and row and spans any number
// of cells (ControlLayout); empty cells are allowed and the canvas grows and scrolls.
// A block = colour strip with the name (normal, large or extra large) and the type
// icon, the state (CT§3), the shortcut hint, a Director's operation icon and the
// value fields chosen for the tile (notes C2.1: editable, On Air too). A
// group block draws its children on its inner grid (the rows below its own first
// row); each child is a normal block. A group may be smaller than its children
// need (down to 1 × 1): children partly outside its area are clipped, those wholly
// outside are hidden and counted by a "+N" badge on the group's header.
//
// Click on the play area = Execute, Ctrl+click = Preview (CT§3); the name strip and
// the field area only select; right-click = the block menu (Builder mode only, notes
// C2.1); double-click = edit (Builder mode). Builder mode: drag a block by its name strip or play area to
// another cell (into / out of a group by dropping on a free cell of its inner grid);
// the block follows the mouse in pixels, the outline shows the snapped target cell
// (red where the block does not fit: the drop is refused, nothing else moves); the
// handle at the bottom-right corner resizes the same way. On release the block
// glides to its snapped cells (or back, when refused); every other layout change
// glides too. The model changes once, on release.
#pragma once

#include "ActionCommands.h"
#include "ControlLayout.h"
#include "ControlProject.h"

#include <QAbstractScrollArea>
#include <QHash>
#include <QSet>

class QVariantAnimation;

namespace obc::control {

class ControlExecutor;
class DatabaseSession;
class TemplateFieldsForm;

// The height of a tile's name strip for the action's title size (notes C2.1).
int headerHeight(const Action &a);

class ActionCanvas : public QAbstractScrollArea
{
    Q_OBJECT
public:
    explicit ActionCanvas(ControlExecutor *exec, QWidget *parent = nullptr);

    // The tab's actions (a copy; keeps the selection by id when it still exists).
    void setActions(const QList<Action> &actions);
    const QList<Action> &actions() const { return m_actions; }
    // Top-level ids in reading order; their number.
    QStringList order() const;
    int count() const { return int(m_actions.size()); }
    // The selected block (any depth), "" = none.
    QString selectedId() const { return m_selected; }
    void selectId(const QString &id);
    // Builder mode: blocks can be moved and resized (not in On Air mode, nor while filtered).
    void setEditable(bool on);
    bool isEditable() const { return m_editable && m_filter.isEmpty(); }
    void setFilter(const QString &text);
    // The Preview channel's name ("" = none): tiles show their preview state too.
    QString previewChannel() const { return m_previewChannel; }
    void setPreviewChannel(const QString &name);

    enum class Region { None, Header, Body, Fields, Resize, Interior };
    // What is under a viewport position: the deepest block there, and which part.
    Region regionAt(const QPoint &pos, QString *id = nullptr) const;

    // Geometry (viewport coordinates). The tile of a block as drawn; its play row
    // (a group: its first row; another block: the whole tile).
    QRect tileRect(const QString &id) const;
    QRect headRect(const QString &id) const;
    // The absolute cell under a viewport position, and a cell's rectangle.
    QPoint cellAt(const QPoint &pos) const;
    QRect cellRect(QPoint cell) const;
    static QRect resizeRect(const QRect &tile);
    // The area of a tile's value fields (viewport coordinates; empty = none shown).
    QRect fieldRect(const QString &id) const;
    // The compact field form inside a tile (nullptr = none, tests).
    TemplateFieldsForm *tileForm(const QString &id) const;
    // The Director's operation icon on its tile (viewport coordinates).
    QRect opIconRect(const QString &id) const;
    // For image fields on tiles.
    void setDatabase(DatabaseSession *db) { m_db = db; }
    static constexpr int kHeader = 28;      // the name strip, normal title
    static constexpr int kStripeGap = 9;    // between the name strip and the state line
    static constexpr int kCellW = 172;
    static constexpr int kCellH = 96;

    // A move of `id` with its top-left to the absolute cell: where it would land.
    struct Drop
    {
        bool ok = false;
        QString parentId; // "" = the tab
        QPoint cell;      // in the parent's grid
        GridRect abs;     // the block's absolute target cells
    };
    Drop checkMove(const QString &id, QPoint absCell) const;
    bool checkResize(const QString &id, QSize cells) const;
    // While dragging or resizing: the outline shown and whether the drop is allowed.
    bool isDragging() const { return m_mode != Mode::None; }
    GridRect ghost() const { return m_ghost; }
    bool ghostValid() const { return m_ghostOk; }

    // Animations of moves and resizes (notes C1.3): duration in ms, 0 = none.
    void setAnimationDuration(int ms) { m_animMs = qMax(0, ms); }
    int animationDuration() const { return m_animMs; }
    bool isAnimating() const;
    // Where the block is drawn now (viewport coordinates): during a drag or an
    // animation this differs from tileRect(), its place on the grid.
    QRect drawnRect(const QString &id) const;
    static constexpr int kDefaultAnimationMs = 140;

    ControlExecutor *executor() const { return m_exec; }
    const Action *action(const QString &id) const { return layout::find(m_actions, id); }

signals:
    void verbRequested(const QString &id, obc::control::Verb verb);
    void editRequested(const QString &id);
    void menuRequested(const QString &id, const QPoint &globalPos);
    void selectionChanged();
    // Builder: move `id` to `cell` of the grid of `parentId` ("" = the tab).
    void moveRequested(const QString &id, const QString &parentId, const QPoint &cell);
    void resizeRequested(const QString &id, const QSize &cells);
    // A value field edited on a tile (stored in the canvas' copy already).
    void fieldEdited(const QString &id, const QString &fieldId, const QString &value);
    // Enter in a tile's field.
    void fieldCommitted(const QString &id);

protected:
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void leaveEvent(QEvent *e) override;
    bool viewportEvent(QEvent *e) override;
    void scrollContentsBy(int dx, int dy) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    enum class Mode { None, Move, Resize };
    struct Block
    {
        QString id;          // kept apart from p.action: a rebuild reads the old blocks after the actions changed
        layout::Placed p;
        QRect tile;         // content coordinates
        QRect clip;         // its groups' tiles (content coordinates): drawn and hit only inside
        bool visible = true; // shown (layout) and matching the filter: hit and painted
        bool filterOk = true;
        bool fits = true;    // in its group's visible inner area (at least partly)
        int parent = -1;     // index in m_blocks
    };
    void rebuild();
    void select(const QString &id, bool scroll);
    void updateScrollBars();
    QPoint offset() const;
    const Block *blockAt(const QPoint &pos) const;
    const Block *block(const QString &id) const;
    QRect toViewport(const QRect &content) const;
    void paintBlock(QPainter *p, const Block &b, const QRectF &clip) const;
    // Drawing during drags and animations (content coordinates).
    QRectF drawn(const Block &b) const;
    bool isDrawn(const Block &b) const;
    const Block *floatRoot(const Block &b) const; // the dragged / gliding block above b (or b), else null
    QRectF drawnClip(const Block &b) const;
    bool inSubtree(const Block &b, const QString &rootId) const;
    void startAnimation();
    void glideBack(const QHash<QString, QRectF> &from, const QString &floatId);
    void updateDrag(const QPoint &pos);
    void cancelDrag();
    void selectNeighbour(int key);
    // Tile fields (notes C2.1): one compact form per block that shows fields, a child of
    // the viewport inside a clipping widget; hidden while blocks are dragged or glide
    // (the tile paints the values then).
    struct FieldHost
    {
        QWidget *clip = nullptr;
        TemplateFieldsForm *form = nullptr;
        QByteArray signature;
    };
    void syncFieldHosts();
    void placeFieldHosts();
    QRect fieldArea(const Block &b, const QRect &tile) const; // in the tile's coordinates space
    bool hasTileFields(const Block &b) const;
    void onTileField(const QString &id, const QString &fieldId, const QString &value);

    ControlExecutor *m_exec;
    QList<Action> m_actions;
    QList<Block> m_blocks; // paint order: parents before children
    QString m_selected;
    QString m_hover;
    bool m_editable = true;
    QString m_previewChannel;
    QString m_filter;
    QSize m_extent; // cells

    // Mouse.
    QPoint m_pressPos;
    QString m_pressId;
    Region m_pressRegion = Region::None;
    Mode m_mode = Mode::None;
    QPoint m_pressContent; // the press in content coordinates
    QPoint m_delta;        // the drag so far (content coordinates)
    QSize m_liveSize;      // a resize: the tile's size following the mouse
    GridRect m_ghost;
    bool m_ghostOk = false;
    Drop m_drop;

    // Animations: blocks glide from where they were drawn to their tiles.
    QVariantAnimation *m_anim = nullptr;
    int m_animMs = kDefaultAnimationMs;
    QHash<QString, QRectF> m_from;
    QSet<QString> m_floating;              // moved blocks: drawn on top, not clipped by a group
    QHash<QString, QRectF> m_pendingFrom;  // set by a release for the rebuild it causes
    QString m_pendingFloat;
    int m_rebuilds = 0;

    QHash<QString, FieldHost> m_fieldHosts;
    DatabaseSession *m_db = nullptr;
};

} // namespace obc::control
