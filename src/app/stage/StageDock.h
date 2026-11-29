// The Stage dock (ui/stage-editor.md §1–§7): stage tree, top bar, dopesheet,
// ruler, spline editor, bottom bar and the Stage object editor. Our own Qt
// drawing (QUESTIONS.md M5-Q1); every edit goes through anim::StageSession.
#pragma once

#include "StageView.h"
#include "props/EditorPages.h"

#include <QPointer>
#include <QWidget>

class QComboBox;
class QMenu;
class QLabel;
class QLineEdit;
class QScrollArea;
class QScrollBar;
class QSpinBox;
class QSplitter;
class QToolButton;
class QVBoxLayout;

namespace obc::ui {
class EditorForm;
}

namespace obc::stage {

class StageController;

// The editor of the last clicked director / actor / channel / key / event (§7).
class StageObjectEditor : public QWidget
{
    Q_OBJECT
public:
    StageObjectEditor(StageViewState *state, ui::PanelContext ctx, QWidget *parent = nullptr);
    void rebuild();
    props::PropertyModel *model() const { return m_model; }
    ui::EditorForm *form() const { return m_form; }
    QString subject() const { return m_subject; }

private:
    void buildDirector(const QString &d);
    void buildActor(const QString &actor, const QString &cls);
    void buildChannel(const QString &ch);
    void buildKey(const QString &k);
    void buildEvent(const QString &ev);
    void makeModel(const QList<props::FieldDef> &fields, const props::Target &target);

    StageViewState *m_s;
    ui::PanelContext m_ctx;
    QScrollArea *m_scroll = nullptr;
    QLabel *m_title = nullptr;
    QPointer<QWidget> m_body;
    props::PropertyModel *m_model = nullptr;
    QPointer<ui::EditorForm> m_form;
    QString m_subject;
};

class StageDock : public QWidget
{
    Q_OBJECT
public:
    StageDock(StageController *controller, ui::PanelContext ctx, QWidget *parent = nullptr);

    StageViewState *state() const { return m_state; }
    StageTreePane *tree() const { return m_tree; }
    DopesheetPane *dopesheet() const { return m_dope; }
    SplinePane *spline() const { return m_spline; }
    StageObjectEditor *objectEditor() const { return m_editor; }

    // "Show in Stage": select and reveal a channel / the first actor row of a container.
    void showChannel(const QString &channel);
    void showContainer(int handle);
    // Toolbar actions (also used by the self-test).
    void addDirector(bool asChild);
    void addKeysAtMarker();
    void deleteSelection();
    void addEventAtMarker(const QString &type);
    void setInterpolation(const QString &preset);
    void copyKeys();
    void reverseKeys();
    void pasteKeys();

signals:
    void statusMessage(const QString &text);

protected:
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    QWidget *buildTreeBar();
    QWidget *buildTopBar();
    QWidget *buildBottomBar();
    void buildShortcuts();
    void treeContextMenu(int row, const QPoint &global);
    void keyContextMenu(const QString &key, const QPoint &global);
    void actorMenu(QMenu *menu, const VisRow &row);
    void updateScrollBar();
    void updateEnabled();
    void search(int dir);
    void setViewMode(int mode); // 2 dopesheet, 3 spline, 4 both

    StageController *m_controller;
    ui::PanelContext m_ctx;
    StageViewState *m_state = nullptr;
    StageTreePane *m_tree = nullptr;
    DopesheetPane *m_dope = nullptr;
    TimeRuler *m_ruler = nullptr;
    SplinePane *m_spline = nullptr;
    StageObjectEditor *m_editor = nullptr;
    QScrollBar *m_vscroll = nullptr;
    QSplitter *m_hsplit = nullptr;
    QSplitter *m_vsplit = nullptr;
    QWidget *m_editorHost = nullptr;
    QComboBox *m_unit = nullptr;
    QList<QToolButton *> m_curveButtons;
    QList<QToolButton *> m_needsKeys;
    QLineEdit *m_search = nullptr;
    QToolButton *m_info = nullptr;
    int m_searchIndex = -1;
};

} // namespace obc::stage
