// The Action editor of OBC Control (specs/control/README.md CT§6): the common
// properties (CT§2) and the page of the action's type (CT§4): Command, Scene
// Loader, Director, Action Group (its children edited in a nested form), the
// container types (Visibility, Transformation, Text, Image, Alpha, Omo: layer,
// container path with Pick…, the type's value), Camera and Template (CT§5: scene,
// ControlObject, Read fields, the generated field form). Scene and image paths are
// typed or picked from the OBC Database (ScenePathEdit); the Director's names, the
// scene trees and a template's fields are read from the renderer (SceneQueries).
// Notes C2.1: the title size, which value fields the tile shows, Scene Out and Cleanup
// Renderer pages, and for the value types "Show edits on the renderer" with *Reset to
// scene values* (the window sends the edits through LivePreview).
#pragma once

#include "ControlProject.h"
#include "SceneQueries.h"

#include <QPair>
#include <QPointer>
#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QToolButton;
class QFormLayout;

namespace obc::control {

class DatabaseSession;
class EnginePool;
class ScenePathEdit;
class ContainerPathEdit;
class ContainerPickDialog;
class TemplateFieldsForm;

class ActionForm : public QWidget
{
    Q_OBJECT
public:
    // `nested`: a group child's form inside the group's form (no colour, shortcut,
    // tooltip or size: those are edited with the child's own block selected).
    explicit ActionForm(bool nested = false, QWidget *parent = nullptr);

    void setAction(const Action &a);
    void clear();
    bool hasAction() const { return m_has; }
    const Action &action() const { return m_action; }
    // The names of the configured channels (the override choices).
    void setChannels(const QStringList &names);
    // On Air mode (CT§6): no type changes, no adding or removing group children.
    void setOnAir(bool on);
    // The database for the scene pickers and the engines for the Director's lists.
    void setContext(DatabaseSession *db, EnginePool *pool);
    // The project's Scene Loaders ({name, scene}): offered as the Director's scene.
    void setProjectScenes(const QList<QPair<QString, QString>> &scenes);
    // "Add existing…" of a group: the window asks the user for project actions,
    // takes them out of their tab (moved) or copies them, and returns them; the
    // form appends them to the group. Not set → no such button.
    using PickExisting = std::function<QList<Action>(const QString &topLevelId)>;
    void setPickExisting(PickExisting fn);
    // The top-level action this (nested) form belongs to.
    void setTopLevelId(const QString &id) { m_topLevelId = id; }
    // The action shown is a group child (selected on the canvas): no shortcut field.
    void setChildMode(bool child);
    // CT§13.3: the page editor of a playlist shows only the template part (no name, type,
    // channel, tile or live rows); On Air keeps the field values editable.
    void setPageMode(bool on);
    bool pageMode() const { return m_pageMode; }
    // Notes C3b: how many other copies the action is linked with (the window counts);
    // the editor shows "Linked with N others" and Unlink (unlinkRequested).
    std::function<int(const QString &id)> linkCounter;
    QLabel *linkLabel() const { return m_linkLabel; }
    QPushButton *unlinkButton() const { return m_unlink; }
    // Remove of a group child asks first; tests answer here instead of the dialog.
    std::function<bool(const QString &name)> confirmRemove;

    // For tests: reads the directors now (the Refresh button).
    void refreshDirectors();
    const DirectorList &directorList() const { return m_dirList; }
    QComboBox *directorCombo() const { return m_director; }
    // The Template's director list (its Refresh button reads the template scene's directors).
    void refreshTemplateDirectors();
    QComboBox *templateDirectorCombo() const { return m_tDirector; }
    QComboBox *gotoFromCombo() const { return m_from; }
    ScenePathEdit *sceneEdit() const { return m_scene; }
    ScenePathEdit *directorSceneEdit() const { return m_dirScene; }
    QListWidget *childList() const { return m_children; }
    // C2: the container path, the image, the template's parts (tests).
    ContainerPathEdit *containerEdit() const { return m_container; }
    ContainerPathEdit *controlObjectEdit() const { return m_coPath; }
    ScenePathEdit *imageEdit() const { return m_image; }
    ScenePathEdit *templateSceneEdit() const { return m_tScene; }
    TemplateFieldsForm *fieldsForm() const { return m_fields; }
    QLabel *templateStatus() const { return m_tStatus; }
    // CT§12.1: the Transition Logic line of a template; the Initialize page's master scene.
    QLabel *tlInfoLabel() const { return m_tlInfo; }
    ScenePathEdit *tlMasterEdit() const { return m_tlMaster; }
    QLabel *pickStatus() const { return m_pickStatus; }
    // Reads the scene's tree and opens the Pick dialog (the Pick… buttons); the dialog
    // while it is open.
    void pickContainer();
    ContainerPickDialog *pickDialog() const;
    // Reads the template's fields (the Read fields button).
    void readFields();
    ActionForm *childForm() const { return m_childForm; }
    // C2.1: the live-edit row (value types), the title size, the tile check boxes.
    QCheckBox *liveCheck() const { return m_liveCheck; }
    QPushButton *resetButton() const { return m_resetDefaults; }
    QLabel *liveStatus() const { return m_liveStatus; }
    QComboBox *titleSizeCombo() const { return m_titleSize; }
    QCheckBox *valueTileBox() const { return m_cTile; }
    QCheckBox *cameraTileBox() const { return m_camTile; }
    QCheckBox *allLayersBox() const { return m_allLayers; }
    // The window's "Show edits on the renderer" setting (all forms show it).
    void setLiveEnabled(bool on);
    // The values the renderer had (LivePreview::defaultsRead) for the action `id`
    // (this form's action or one of its children): stored without reloading the form.
    void updateSceneDefaults(const QString &id, const QJsonObject &defaults);
    // The hint of the last live edit of `id` ("" = none).
    void setLiveStatus(const QString &id, const QString &text);
    // The Reset to scene values button.
    void resetToSceneValues();
    void addChild(ActionType t);
    void addExisting();
    void moveChild(int delta);
    void removeChild();

signals:
    void edited();
    void liveToggled(bool on);
    void unlinkRequested(const QString &id);
    // Read fields found the ControlObject's description (the page editor's Description takes it).
    void descriptionRead(const QString &description);

private:
    void build();
    void load();
    void commit();
    void updateVisibility();
    void loadChildren();
    void syncChildOrder();
    void pickColour();
    void fillDirectors();
    void fillStops();
    QString directorKey() const;
    QString templateDirectorKey() const;
    void fillTemplateDirectors();
    void loadTemplateFields();
    void updateTlRows();
    void onFieldValue(const QString &id, const QString &value);
    void onFieldLabel(const QString &id, const QString &label);
    void updateLiveRow();

    bool m_nested;
    bool m_has = false;
    bool m_loading = false;
    bool m_onAir = false;
    bool m_pageMode = false;
    Action m_action;
    QStringList m_channels;
    DatabaseSession *m_db = nullptr;
    EnginePool *m_pool = nullptr;
    QList<QPair<QString, QString>> m_projectScenes;
    PickExisting m_pickExisting;
    QString m_topLevelId;
    DirectorList m_dirList;
    int m_dirGeneration = 0;

    QFormLayout *m_common = nullptr;
    QWidget *m_linkRow = nullptr;
    QLabel *m_linkLabel = nullptr;
    QPushButton *m_unlink = nullptr;
    QLineEdit *m_name = nullptr;
    QComboBox *m_type = nullptr;
    QPushButton *m_colour = nullptr;
    QSpinBox *m_delay = nullptr;
    QKeySequenceEdit *m_shortcut = nullptr;
    QLineEdit *m_tooltip = nullptr;
    QWidget *m_shortcutRow = nullptr;
    QSpinBox *m_cols = nullptr;
    QSpinBox *m_rows = nullptr;
    QComboBox *m_channel = nullptr;
    QComboBox *m_titleSize = nullptr;
    QStackedWidget *m_pages = nullptr;
    // Live edits (C2.1)
    QWidget *m_liveRow = nullptr;
    QCheckBox *m_liveCheck = nullptr;
    QPushButton *m_resetDefaults = nullptr;
    QLabel *m_liveStatus = nullptr;
    bool m_liveOn = true;
    QCheckBox *m_cTile = nullptr;
    QCheckBox *m_camTile = nullptr;
    // Scene Out
    QComboBox *m_outLayer = nullptr;
    QCheckBox *m_allLayers = nullptr;
    // Command
    QPlainTextEdit *m_commands = nullptr;
    // Scene Loader
    ScenePathEdit *m_scene = nullptr;
    QComboBox *m_sceneLayer = nullptr;
    QComboBox *m_mode = nullptr;
    QCheckBox *m_reset = nullptr;
    // Director
    QComboBox *m_dirLayer = nullptr;
    ScenePathEdit *m_dirScene = nullptr;
    QPushButton *m_refresh = nullptr;
    QLabel *m_dirStatus = nullptr;
    QComboBox *m_director = nullptr;
    QComboBox *m_op = nullptr;
    QComboBox *m_from = nullptr;
    QComboBox *m_to = nullptr;
    QDoubleSpinBox *m_time = nullptr;
    QWidget *m_gotoRow = nullptr;
    QWidget *m_showRow = nullptr;
    QLabel *m_gotoLabel = nullptr;
    QLabel *m_showLabel = nullptr;
    // Group
    QListWidget *m_children = nullptr;
    QPushButton *m_addChild = nullptr;
    QPushButton *m_addExisting = nullptr;
    QToolButton *m_removeChild = nullptr;
    QToolButton *m_upChild = nullptr;
    QToolButton *m_downChild = nullptr;
    ActionForm *m_childForm = nullptr;
    QWidget *m_childBox = nullptr;
    // Container types (Visibility, Transformation, Text, Image, Alpha, Omo)
    QFormLayout *m_cForm = nullptr;
    QComboBox *m_cLayer = nullptr;
    ScenePathEdit *m_cScene = nullptr;
    ContainerPathEdit *m_container = nullptr;
    QLabel *m_pickStatus = nullptr;
    QComboBox *m_visMode = nullptr;
    QCheckBox *m_use[3] = {};
    QDoubleSpinBox *m_vec[3][3] = {};
    QWidget *m_vecRow[3] = {};
    QPlainTextEdit *m_text = nullptr;
    ScenePathEdit *m_image = nullptr;
    QDoubleSpinBox *m_alpha = nullptr;
    QSpinBox *m_omo = nullptr;
    int m_pickGeneration = 0;
    QPointer<QWidget> m_pickDialog;
    // Camera
    QComboBox *m_camLayer = nullptr;
    QSpinBox *m_camera = nullptr;
    // Template
    ScenePathEdit *m_tScene = nullptr;
    QComboBox *m_tLayer = nullptr;
    ContainerPathEdit *m_coPath = nullptr;
    QCheckBox *m_loadScene = nullptr;
    QComboBox *m_tDirector = nullptr;
    QPushButton *m_tRefresh = nullptr;
    int m_tDirGeneration = 0;
    QComboBox *m_execOp = nullptr;
    QComboBox *m_contOp = nullptr;
    QPushButton *m_readFields = nullptr;
    QLabel *m_tStatus = nullptr;
    TemplateFieldsForm *m_fields = nullptr;
    int m_readGeneration = 0;
    QFormLayout *m_tForm = nullptr;
    QLabel *m_tlInfo = nullptr;
    // Initialize Transition Logic
    ScenePathEdit *m_tlMaster = nullptr;
    // Unknown
    QLabel *m_unknown = nullptr;
    QWidget *m_body = nullptr;
    QLabel *m_placeholder = nullptr;
};

} // namespace obc::control
