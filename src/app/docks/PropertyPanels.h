// The property dock tabs (ui/property-editors.md §1, §8–§11):
// Container (selection column, icon column, editor area), Camera (16-row
// list), Light (8-row list) and Scene (vertical strip of panels); the Media tab is m6/MediaAssetsPanel.
#pragma once

#include <functional>

#include "model/PropertyEditors.h"
#include "model/PropertyModel.h"
#include "model/PropertyRefresher.h"
#include "model/SceneTree.h"
#include "props/EditorPages.h"

#include <QHash>
#include <QPointer>
#include <QWidget>

class QLabel;
class QLineEdit;
class QScrollArea;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace obc {

namespace ui {
class OnOffDot;
}

// --- Container tab -----------------------------------------------------------
class ContainerPanel : public QWidget
{
    Q_OBJECT
public:
    explicit ContainerPanel(ui::PanelContext ctx, QWidget *parent = nullptr);

    void setSelectionCount(int n);
    // Eye / padlock for the whole selection (ui §1.2).
    void setSelectionToggles(bool visible, bool allActive, bool allLocked);
    void setSelection(const QList<int> &handles);
    // A property icon clicked in a tree row: show that editor.
    void showProperty(int handle, const TreeItem &item);
    void treeRefreshed();
    void notifyUndoRedo(const QString &payload);

    // Automation / inspection.
    ui::EditorPage *currentPage() const { return m_page; }
    props::EditorKind currentKind() const;
    QString currentPropertyPath() const { return m_suffix; }
    // Opens the editor of the primary container's property at `path`
    // ("TRANSFORMATION", "ALPHA", "GEOM", "FUNCTION*Coco" …).
    bool openProperty(const QString &path);
    // Pictures of the manual (--doc-shots): the page of `kind` (type `typeId`) for the
    // primary container's property at `path`, which need not exist — for pages the renderer
    // cannot make (Box Transformation); the fields then show their defaults. Not for editing.
    bool showPageForPicture(const QString &path, props::EditorKind kind, const QString &typeId);
    QList<ContainerData::Property> properties() const;
    bool loading() const { return m_loading; }
    bool dotState(const QString &path, bool *known = nullptr) const;
    void toggleDot(const QString &path, bool on);
    // The Subscene property page (ui/editor-m6.md §4.2) lives in this panel, not
    // in a dock of its own; `setHost` points it at the container shown.
    void setSubscenePage(QWidget *page, std::function<void(int)> setHost);

signals:
    void visibilityToggled(bool active);
    void lockToggled(bool locked);
    void statusMessage(const QString &text);
    void editorChanged();

private:
    void readSelection();
    void rebuildColumn();
    void readDots();
    void choosePage();
    void buildPage();
    void onRefresh(bool poll);
    QString suffixOf(const ContainerData::Property &p) const;
    const ContainerData::Property *primaryProperty(const QString &suffix) const;
    void releaseSubscenePage(); // takes the shared page out of the scroll area before another widget goes in

    ui::PanelContext m_ctx;
    QLabel *m_sel = nullptr;
    QToolButton *m_eye = nullptr;
    QToolButton *m_lock = nullptr;
    bool m_active = true;
    bool m_locked = false;
    QWidget *m_iconHost = nullptr;
    QVBoxLayout *m_iconLayout = nullptr;
    QScrollArea *m_scroll = nullptr;
    QLabel *m_placeholder = nullptr;
    QPointer<ui::EditorPage> m_page;
    QPointer<QWidget> m_subscenePage;
    std::function<void(int)> m_subsceneHost;
    props::PropertyRefresher *m_refresher = nullptr;

    QList<int> m_selection;
    QHash<int, ContainerData> m_data;
    QHash<QString, bool> m_dots;     // property path of the primary -> on
    QHash<QString, ui::OnOffDot *> m_dotWidgets;
    QHash<QString, QToolButton *> m_iconButtons;
    QString m_suffix = QStringLiteral("TRANSFORMATION");
    QString m_pageKey;  // what the page shows: suffix + targets
    int m_gen = 0;
    int m_pollCount = 0;
    bool m_loading = false;
};

// --- Camera tab --------------------------------------------------------------
class CameraPanel : public QWidget
{
    Q_OBJECT
public:
    explicit CameraPanel(ui::PanelContext ctx, QWidget *parent = nullptr);
    void setScene(const QString &scene);
    void notifyUndoRedo(const QString &payload);
    void expand(int camera); // 0 collapses
    int expanded() const { return m_expanded; }
    int currentCamera() const { return m_current; }
    void selectCamera(int camera);
    props::PropertyModel *rowModel(int camera) const { return m_rowModels.value(camera - 1); }
    // The row's View toggle (its icon names the view: property "viewIcon"), for the self-test.
    QToolButton *viewButton(int camera) const { return camera >= 1 && camera <= m_rows.size() ? m_rows[camera - 1].view : nullptr; }
    props::PropertyModel *detailModel() const { return m_detailModel; }
    ui::EditorForm *detailForm() const { return m_detailForm; }
    void copyCamera(int camera) { m_copied = camera; }
    void pasteCamera(int camera);

signals:
    void currentCameraChanged(int camera); // 0: no scene

private:
    struct Row {
        QWidget *w = nullptr;
        QToolButton *chevron = nullptr;
        QLineEdit *name = nullptr;
        QToolButton *lock = nullptr;
        QToolButton *control = nullptr;
        QToolButton *vis = nullptr;
        QToolButton *view = nullptr;
        QToolButton *paste = nullptr;
    };
    void buildRows();
    void updateRow(int camera);
    void refreshAll(bool poll);
    void readCurrent();
    bool eventFilter(QObject *o, QEvent *e) override;

    ui::PanelContext m_ctx;
    QString m_scene;
    QVBoxLayout *m_list = nullptr;
    QList<Row> m_rows;
    QList<props::PropertyModel *> m_rowModels;
    props::PropertyModel *m_detailModel = nullptr;
    QPointer<ui::EditorForm> m_detailForm;
    QWidget *m_detailHost = nullptr;
    props::PropertyRefresher *m_refresher = nullptr;
    int m_expanded = 0;
    int m_current = 0;
    int m_copied = 0;
    int m_pollCount = 0;
};

// --- Light tab ---------------------------------------------------------------
class LightPanel : public QWidget
{
    Q_OBJECT
public:
    explicit LightPanel(ui::PanelContext ctx, QWidget *parent = nullptr);
    void setScene(const QString &scene, const QString &renderEngine);
    void notifyUndoRedo(const QString &payload);
    void expand(int light);
    int expanded() const { return m_expanded; }
    props::PropertyModel *detailModel() const { return m_detailModel; }
    ui::EditorForm *detailForm() const { return m_detailForm; }
    // {type, active, visible} per light from `#S*LIGHT*DATA GET`.
    struct LightInfo {
        QString type;
        bool active = false;
        bool visible = false;
    };
    QList<LightInfo> lights() const { return m_info; }
    void setLightFlag(int light, const QString &property, bool on);
    void pasteLight(int light);

private:
    struct Row {
        QWidget *w = nullptr;
        QToolButton *chevron = nullptr;
        QToolButton *state = nullptr;
        QToolButton *vis = nullptr;
        QLabel *type = nullptr;
        QToolButton *paste = nullptr;
    };
    void buildRows();
    void readList();
    void refreshAll(bool poll);

    ui::PanelContext m_ctx;
    QString m_scene;
    QLabel *m_note = nullptr;
    QVBoxLayout *m_list = nullptr;
    QList<Row> m_rows;
    QList<LightInfo> m_info;
    props::PropertyModel *m_detailModel = nullptr;
    QPointer<ui::EditorForm> m_detailForm;
    QWidget *m_detailHost = nullptr;
    props::PropertyRefresher *m_refresher = nullptr;
    int m_expanded = 0;
    int m_copied = 0;
    bool m_listInFlight = false;
    bool m_listAgain = false;
};

// --- Scene tab ---------------------------------------------------------------
class ScenePanel : public QWidget
{
    Q_OBJECT
public:
    explicit ScenePanel(ui::PanelContext ctx, QWidget *parent = nullptr);
    void setScene(const QString &handle, const QString &name, const QString &renderEngine, const QString &editor);
    void notifyUndoRedo(const QString &payload);
    // 0 Global Settings, 1 Rendering, 2 Global Media Assets, 3 Scene Script.
    static constexpr int kGlobalSettingsPanel = 0;
    static constexpr int kMediaAssetsPanel = 2;
    static constexpr int kScriptPanel = 3;
    void showPanel(int index);
    ui::PluginPage *scriptPage() const { return m_scriptPage; }
    int currentPanel() const;
    props::PropertyModel *panelModel(int index) const { return m_models.value(index); }
    ui::EditorForm *panelForm(int index) const { return m_forms.value(index); }
    // The scene's render engine after a switch here (or a re-read): "V3"/"V4".
    void setRenderEngine(const QString &renderEngine);

signals:
    void renderEngineChanged(const QString &renderEngine);

private:
    void buildPanels();
    void rebuildScriptPage();
    void refreshVisible(bool poll);

    ui::PanelContext m_ctx;
    QString m_scene;
    QString m_renderEngine;
    QString m_editor;
    QLabel *m_name = nullptr;
    QLabel *m_info = nullptr;
    QWidget *m_strip = nullptr;
    QList<QToolButton *> m_stripButtons;
    QStackedWidget *m_stack = nullptr;
    QList<props::PropertyModel *> m_models;
    QList<QPointer<ui::EditorForm>> m_forms;
    QScrollArea *m_scriptScroll = nullptr;
    QPointer<ui::PluginPage> m_scriptPage;
    props::PropertyRefresher *m_refresher = nullptr;
    int m_pollCount = 0;
};

} // namespace obc
