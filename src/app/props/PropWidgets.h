// Common widget kit of the property editors (ui/property-editors.md §1.4):
// drag spin box with expressions, blue reset label, colour well, segmented
// buttons, collapsible section, asset slot, on/off dot. Look only; the
// protocol lives in obc::props (src/model).
#pragma once

#include <functional>

#include <QFrame>
#include <QLabel>
#include <QList>
#include <QPlainTextEdit>
#include <QPoint>
#include <QString>
#include <QWidget>

class QCheckBox;
class QLineEdit;
class QToolButton;
class QVBoxLayout;
class QHBoxLayout;

namespace obc {
class SceneTreeModel;
}

namespace obc::ui {

// Numeric field: a dark line edit with stacked up/down arrows.
//  - press + move: drag the value (step per 4 px: 1, Ctrl 0.1, Shift+Ctrl 0.01,
//    Alt 10, Shift+Alt 100); one gesture = dragStarted … dragged … dragFinished;
//  - double-click, Enter or typing: text mode; Enter commits, Esc cancels;
//    simple expressions are accepted ("5+3*12");
//  - wheel steps only while the field has focus;
//  - "-" for mixed values (multi-selection).
class NumberField : public QWidget
{
    Q_OBJECT
public:
    explicit NumberField(QWidget *parent = nullptr);

    void setFloat(bool isFloat);
    bool isFloat() const { return m_float; }
    void setRange(double min, double max);
    void setSuffix(const QString &s);
    // Every keystroke that gives a number emits typed(); Enter or focus-out still commits, Esc
    // emits typingCancelled() with the value from before typing.
    void setLiveTyping(bool on) { m_liveTyping = on; }
    void setValue(double v);
    void setMixed();
    double value() const { return m_value; }
    bool isMixed() const { return m_mixed; }
    // Text mode or dragging: refreshes must not overwrite the field.
    bool isEditing() const;
    static double stepFor(Qt::KeyboardModifiers mods, bool isFloat);

    // In-process automation (self-test): exactly what a typed Enter does.
    void typeAndCommit(const QString &text);

signals:
    void dragStarted();
    void dragged(double value);
    void dragFinished();
    void committed(double value);
    void typed(double value);
    void typingCancelled(double value);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void emitTyped();
    void enterTextMode(const QString &initial = {});
    void leaveTextMode(bool commit);
    void showValue();
    void step(int dir, Qt::KeyboardModifiers mods);
    double clampRound(double v) const;

    QLineEdit *m_edit = nullptr;
    QToolButton *m_up = nullptr;
    QToolButton *m_down = nullptr;
    QString m_suffix;
    double m_value = 0;
    double m_min = -1e12, m_max = 1e12;
    bool m_float = true;
    bool m_mixed = false;
    bool m_textMode = false;
    bool m_liveTyping = false;
    bool m_typedLive = false; // typed() went out since text mode began
    // drag state
    bool m_pressed = false;
    bool m_dragging = false;
    QPoint m_pressGlobal;
    QPoint m_lastGlobal;
    double m_dragStart = 0;
    double m_dragAccum = 0;
};

// Field label: drawn in the accent blue when the value differs from its
// default; a click on a blue label requests a reset.
class FieldLabel : public QLabel
{
    Q_OBJECT
public:
    explicit FieldLabel(const QString &text, QWidget *parent = nullptr);
    void setNonDefault(bool on);
    bool isNonDefault() const { return m_nonDefault; }
    void setIndent(int px);
    // The label text; elided with "…" (full text in the tooltip) when it does
    // not fit the label column.
    void setFullText(const QString &t);
    QString fullText() const { return m_full; }

signals:
    void resetRequested();

protected:
    void mousePressEvent(QMouseEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    void updateElision();
    bool m_nonDefault = false;
    QString m_full;
};

// Flat colour bar, alpha over a checkerboard. A click opens the colour dialog;
// previews are live, OK commits, Cancel restores.
class ColorWell : public QWidget
{
    Q_OBJECT
public:
    explicit ColorWell(QWidget *parent = nullptr);
    void setColor(const QList<double> &rgba);
    void setMixed();
    QList<double> color() const { return m_rgba; }
    void setAlphaEnabled(bool on) { m_alpha = on; }
    bool dialogOpen() const { return m_dialogOpen; }
    QSize sizeHint() const override { return {120, 20}; }

signals:
    void previewed(const QList<double> &rgba);
    void accepted(const QList<double> &rgba);
    void cancelled(const QList<double> &original);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;

private:
    QList<double> m_rgba{0, 0, 0, 1};
    bool m_mixed = false;
    bool m_alpha = true;
    bool m_dialogOpen = false;
};

// A row of exclusive buttons (Parent | Local | World, XY | XZ | YZ, S | L | P).
class Segmented : public QWidget
{
    Q_OBJECT
public:
    explicit Segmented(const QStringList &labels, QWidget *parent = nullptr, bool compact = false);
    void setCurrent(int index); // -1: none (mixed / invalid)
    int current() const { return m_current; }
    void setItemEnabled(int index, bool on);
    void setItemText(int index, const QString &text);
    void setItemToolTip(int index, const QString &tip);
    int count() const { return int(m_buttons.size()); }
    QToolButton *button(int i) const { return m_buttons.value(i); }

signals:
    void activated(int index);

private:
    QList<QToolButton *> m_buttons;
    int m_current = -1;
};

// Collapsible section: chevron, bold title, optional on/off switch at the
// right end. The collapsed state is remembered per editor kind (QSettings).
class Section : public QWidget
{
    Q_OBJECT
public:
    Section(const QString &title, const QString &settingsKey, bool collapsedByDefault = false,
            QWidget *parent = nullptr);
    QVBoxLayout *body() const { return m_bodyLayout; }
    QWidget *bodyWidget() const { return m_body; }
    QCheckBox *addSwitch();
    QCheckBox *switchBox() const { return m_switch; }
    void setCollapsed(bool c);
    bool collapsed() const { return m_collapsed; }
    QString title() const { return m_title; }

private:
    QString m_title;
    QString m_key;
    QToolButton *m_chevron = nullptr;
    QWidget *m_header = nullptr;
    QHBoxLayout *m_headerLayout = nullptr;
    QCheckBox *m_switch = nullptr;
    QWidget *m_body = nullptr;
    QVBoxLayout *m_bodyLayout = nullptr;
    bool m_collapsed = false;
};

// Square drop zone for an image, container or font, with the name and info
// under it. Accepts asset drags (Asset View) and container drags (Scene Tree).
class AssetSlot : public QWidget
{
    Q_OBJECT
public:
    // Font: any font asset (FONT 51 or FONT_FACE 321, plugin FONT params);
    // ClassicFont: FONT (51) only (classic text `GEOM*FONT SET`);
    // FontFace: FONT_FACE (321) only (V4 text `EDITOR*FONT_FACE SET`) —
    // the engine refuses the other font type (scene-tree-commands.md MA-1/MA-2).
    enum class Accept { Image, Font, Container, ClassicFont, FontFace };
    // Whether a dragged asset of hub type `type` fits `accept`.
    static bool accepts(Accept accept, int type);
    explicit AssetSlot(Accept accept, QWidget *parent = nullptr);
    void setContent(const QString &name, const QString &info);
    // A container slot's value as the renderer answers it: `#<handle>` (plugin and script
    // parameters), `#<handle> <name>` (TRACK*OBJECT) or empty. Shows the container's name with
    // the handle under it; the name is the Scene Tree's and follows a rename there.
    void setContainer(const QString &ref);
    // The tree the container names come from (MainWindow installs it).
    static void setSceneTree(SceneTreeModel *tree);
    // A double-click on a filled container slot's box selects that container through the handler
    // (MainWindow installs it); called after the event, as the slot's page goes with the selection.
    static void setContainerHandler(std::function<void(int handle)> handler);
    // The 6998 key of the filled slot's thumbnail (an image uuid / pool path,
    // L§ "Thumbnails"); shown instead of the generic icon once it arrives.
    void setThumbnailKey(const QString &key);
    void setMixed();
    void setDropEnabled(bool on);
    // Image slots that also take a Live or Clip channel dragged from the Plugins panel
    // (`BUILT_IN*IMAGE*LIVE<n>` / `…*CLIP<n>`, LI§2.1, CL§1.4): the drop emits
    // assetDropped(<that name>, "LIVE<n>").
    void setAcceptMediaChannels(bool on) { m_mediaChannels = on; }
    // The Live / Clip channel name a drag carries, or "" (also GFX when `gfx`).
    static QString mediaChannel(const QMimeData *m, bool gfx = false);
    // The asset of the filled slot: its uuid, or `IMAGE*<path>` as the renderer names a classic
    // texture's image. A double-click on the box then reveals it in the Asset View through the
    // handler (MainWindow installs it; called after the event). Anything else (`IMAGE*#<handle>`
    // and `BUILT_IN*IMAGE*…` of a Live, Clip or GFX channel, an object handle) is no asset.
    void setAssetRef(const QString &ref);
    QString assetRef() const { return m_assetRef; }
    static void setRevealHandler(std::function<void(const QString &ref)> handler);

signals:
    void assetDropped(const QString &uuid, const QString &name);
    void containerDropped(int handle);
    void clearRequested();

protected:
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;

private:
    Accept m_accept;
    QString m_assetRef;
    QFrame *m_box = nullptr;
    QLabel *m_icon = nullptr;
    QLabel *m_name = nullptr;
    QLabel *m_info = nullptr;
    bool m_hasContent = false;
    bool m_dropEnabled = true;
    bool m_mediaChannels = false;
    QString m_thumbKey;
    bool m_thumbConnected = false;
    QString m_containerRef;
    bool m_treeConnected = false;
    void showContainer();
    void showIcon();
    bool canDrop(const QMimeData *m) const;
};

// Small round on/off switch of the icon column (filled = on).
class OnOffDot : public QWidget
{
    Q_OBJECT
public:
    explicit OnOffDot(QWidget *parent = nullptr);
    void setOn(bool on);
    bool isOn() const { return m_on; }
    QSize sizeHint() const override { return {12, 12}; }

signals:
    void toggled(bool on);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;

private:
    bool m_on = true;
};

// Multi-line edit that commits on focus-out or Ctrl+Enter (TEXT parameters,
// text editors), never on every keystroke.
class CommitTextEdit : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit CommitTextEdit(QWidget *parent = nullptr);
    void setTextIfIdle(const QString &t);
    bool isDirty() const { return m_dirty; }

signals:
    void commitRequested(const QString &text);
    void typed(const QString &text); // every change by the user

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;

private:
    bool m_dirty = false;
    bool m_settingText = false;
};

} // namespace obc::ui
