// The Stage's own drawing (ui/stage-editor.md §2–§4; QUESTIONS.md M5-Q1:
// OBC draws its own Stage, it never hosts the engine's dopesheet editor):
//  - StageViewState: visible rows (tree rows = dopesheet rows, 1:1), the
//    shared time mapping, zoom/pan, the key / event / row selection;
//  - StageTreePane: directors, actors, sub-objects and channels;
//  - DopesheetPane: director bars with events, actor bars, keys;
//  - TimeRuler: ticks in seconds / frames / fields, scrubbing;
//  - SplinePane: value curves of the selected channel with handles.
// Edits go through anim::StageSession (one bracket per gesture).
#pragma once

#include "model/AnimTime.h"
#include "model/StageData.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QWidget>

#include <functional>

class QLineEdit;
class QScrollBar;

namespace obc::anim {
class StageSession;
}
namespace obc::props {
class PropertyModel;
}

namespace obc::stage {

class StageController;

struct VisRow {
    anim::RowKind kind = anim::RowKind::Channel;
    int modelRow = -1;
    int depth = 0;
    QString handle;
    QString name;
    QString cls;
    QString director; // owning director (the row itself for directors)
    QString actor;    // actor handle for actor / sub-object / channel rows
    bool hasChildren = false;
    bool expanded = true;
    QString expandKey; // path|handle
};

class StageViewState : public QObject
{
    Q_OBJECT
public:
    enum class Focus { None, Director, Actor, Channel, Key, Event };

    StageViewState(anim::StageSession *session, StageController *controller, QObject *parent = nullptr);
    anim::StageSession *session() const { return m_session; }
    StageController *controller() const { return m_controller; }
    const anim::FieldRate &rate() const;

    // --- rows ---
    void rebuildRows();
    const QList<VisRow> &rows() const { return m_rows; }
    int rowHeight() const { return 18; }
    int scrollY() const { return m_scrollY; }
    void setScrollY(int y);
    int contentHeight() const { return int(m_rows.size()) * rowHeight(); }
    int rowAt(int y) const; // widget y -> row index, -1 outside
    int rowOfChannel(const QString &channel) const;
    int rowOfHandle(const QString &handle, anim::RowKind kind) const;
    void toggleExpanded(int row, bool branch);
    void setAllExpanded(bool on);
    void ensureRowVisible(int row, int viewHeight);
    bool showEmpty() const { return m_showEmpty; }
    void setShowEmpty(bool on);

    // --- time mapping (shared by dopesheet, ruler and spline editor) ---
    double t0() const { return m_t0; }
    double pxPerSec() const { return m_pxPerSec; }
    double timeAt(double x) const { return m_t0 + x / m_pxPerSec; }
    double xAt(double t) const { return (t - m_t0) * m_pxPerSec; }
    void zoomAround(double x, double factor);
    void pan(double dx);
    void setMapping(double t0, double pxPerSec);
    void zoomToRange(double a, double b, int width);
    anim::TimeUnit unit() const { return m_unit; }
    void setUnit(anim::TimeUnit u);
    bool snap() const { return m_snap; }
    void setSnap(bool on) { m_snap = on; }
    bool showGrid() const { return m_grid; }
    void setShowGrid(bool on);
    bool showInfo() const { return m_info; }
    void setShowInfo(bool on) { m_info = on; }
    int gridFields() const { return m_gridFields; }
    void setGridFields(int n);
    double snapTime(double t) const; // to the grid when snapping, else to whole fields
    double fieldTime(double t) const; // to whole fields: scrubbing ignores the grid

    // --- selection ---
    QSet<QString> selectedKeys() const { return m_selKeys; }
    QSet<QString> selectedEvents() const { return m_selEvents; }
    QList<int> selectedRows() const;
    bool isKeySelected(const QString &k) const { return m_selKeys.contains(k); }
    void selectKeys(const QSet<QString> &keys, bool add = false);
    void toggleKey(const QString &k);
    void selectEvent(const QString &e, bool add = false);
    // Director bars: dragging them moves their offset, with everything else selected.
    QSet<QString> selectedDirectorBars() const { return m_selDirectors; }
    void selectDirectorBar(const QString &d, bool add = false);
    void selectItems(const QSet<QString> &keys, const QSet<QString> &events, bool add);
    void toggleEvent(const QString &e);
    void toggleDirectorBar(const QString &d);
    void toggleKeys(const QSet<QString> &keys); // all selected: off, else all on
    // The drag preview moves this director with its contents: it or a parent is selected.
    bool dragMovesDirector(const QString &d) const;
    // Stage time where a finite director's bar ends: its last key, repeated key or event. The
    // engine's LENGTH is only recomputed when keys are added or deleted (as in Viz), so moved
    // keys would leave it behind or past the end.
    double directorBarEnd(const QString &d) const;
    void selectRow(int row, Qt::KeyboardModifiers mods);
    void clearKeySelection();
    QString currentKey() const { return m_currentKey; }
    QString currentEvent() const { return m_currentEvent; }
    QString currentChannel() const { return m_currentChannel; } // the spline editor's channel
    int currentRow() const { return m_currentRow; }
    Focus focus() const { return m_focus; }
    void setCurrentKey(const QString &k);
    void setCurrentChannel(const QString &ch);
    int currentCurve() const { return m_curve; }
    void setCurrentCurve(int c);
    // Selected channel rows (for "Add Key Frame").
    QStringList selectedChannels() const;

    // Key drag preview (dopesheet): keys shown shifted by `delta`.
    double dragDelta() const { return m_dragDelta; }
    bool dragging() const { return m_dragging; }
    void setDrag(bool on, double delta);

    // Time of a key on the stage (offsets included).
    double keyStageTime(const anim::Channel &c, const anim::Key &k) const;
    // Stage time of the marker (active director).
    double markerTime() const;

signals:
    void rowsChanged();
    void viewChanged();       // mapping, scroll, display options
    void selectionChanged();  // keys / rows / events
    void focusChanged();      // the object editor's subject
    void requestRename(int row);

private:
    void notifyView() { emit viewChanged(); }

    anim::StageSession *m_session;
    StageController *m_controller;
    QList<VisRow> m_rows;
    QSet<QString> m_collapsed;
    bool m_showEmpty = false;
    int m_scrollY = 0;
    double m_t0 = -0.04; // kLeftMargin at the default scale
    double m_pxPerSec = 200;
    anim::TimeUnit m_unit = anim::TimeUnit::Fields;
    bool m_snap = true;
    QSet<QString> m_selDirectors;
    bool m_grid = true;
    bool m_info = true;
    int m_gridFields = 10;
    QSet<QString> m_selKeys;
    QSet<QString> m_selEvents;
    QSet<QString> m_selRowKeys; // expandKey of selected rows
    QString m_currentKey;
    QString m_currentEvent;
    QString m_currentChannel;
    int m_currentRow = -1;
    int m_anchorRow = -1;
    Focus m_focus = Focus::None;
    int m_curve = 0;
    bool m_dragging = false;
    double m_dragDelta = 0;
};

// --- tree pane ---------------------------------------------------------------
class StageTreePane : public QWidget
{
    Q_OBJECT
public:
    explicit StageTreePane(StageViewState *state, QWidget *parent = nullptr);
    void startRename(int row);

signals:
    void contextMenuRequested(int row, const QPoint &global);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    StageViewState *m_s;
    QPointer<QLineEdit> m_edit;
};

// --- dopesheet --------------------------------------------------------------------
class DopesheetPane : public QWidget
{
    Q_OBJECT
public:
    explicit DopesheetPane(StageViewState *state, QWidget *parent = nullptr);

    // Automation paths of a key drag (the mouse handlers use the same).
    void beginKeyDrag();
    void updateKeyDrag(double delta);
    void endKeyDrag(bool copy = false);
    void cancelDrag();

signals:
    void keyContextMenu(const QString &key, const QPoint &global);
    void rowContextMenu(int row, const QPoint &global);
    void keyDoubleClicked(const QString &key);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    bool event(QEvent *e) override;

private:
    struct Hit {
        enum Kind { None, Key, Event, DirectorBar, Segment, Group } kind = None;
        QString handle; // key / event / director
        QSet<QString> keys; // Segment: its two keys; Group: the keys of the bar
        int row = -1;
    };
    Hit hitTest(const QPoint &p) const;

    StageViewState *m_s;
    enum class Drag { None, Keys, Scrub, Rubber, Pan } m_drag = Drag::None;
    QPoint m_press;
    QPoint m_last;
    QRect m_rubber;
    QString m_dragHandle;
    bool m_copyHeld = false;
    bool m_rubberHeld = false;
    // A held hotkey (C, R, S, P) acts while the mouse is over the dopesheet, wherever the
    // keyboard focus is (the original: "with the pointer over the Stage").
    bool holdKey(int key, bool down);
    bool m_stopHeld = false;
};

// --- ruler ---------------------------------------------------------------------------
class TimeRuler : public QWidget
{
    Q_OBJECT
public:
    explicit TimeRuler(StageViewState *state, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {200, 22}; }
    // Tick step (seconds) for a minimum label distance in pixels.
    static double tickStep(double pxPerSec, anim::TimeUnit unit, const anim::FieldRate &rate, double minPx);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    StageViewState *m_s;
    bool m_scrubbing = false;
};

// --- spline editor --------------------------------------------------------------------
class SplinePane : public QWidget
{
    Q_OBJECT
public:
    explicit SplinePane(StageViewState *state, QWidget *parent = nullptr);
    void fitValues();   // "zoom to whole spline"
    void resetValues(); // "zoom to standard"

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;

private:
    struct HandleHit {
        int key = -1;
        int side = 0; // -1 left, +1 right
    };
    double yAt(double v) const { return height() / 2.0 - (v - m_vMid) * m_pxPerValue; }
    double valueAt(double y) const { return m_vMid + (height() / 2.0 - y) / m_pxPerValue; }
    const anim::Channel *channel() const;
    anim::BezierHandle handleOf(const anim::Key &k, int curve) const;
    double segment(const anim::Channel &c, int i, int side) const;
    int keyAt(const QPoint &p) const;
    HandleHit handleAt(const QPoint &p) const;
    double curveValueAt(const anim::Channel &c, int curve, double localT) const;
    void commitKeyMove();
    void beginHandleDrag(const HandleHit &h);

    StageViewState *m_s;
    double m_vMid = 0;
    double m_pxPerValue = 1;
    QString m_fittedFor;
    // drag state
    enum class Drag { None, Key, Handle, Pan } m_drag = Drag::None;
    int m_dragKey = -1;
    int m_dragSide = 0;
    QPoint m_press;
    QPoint m_last;
    double m_previewT = 0, m_previewV = 0;
    anim::HandleSide m_previewSide;
    props::PropertyModel *m_handleModel = nullptr;
    bool m_insHeld = false;
};

} // namespace obc::stage
