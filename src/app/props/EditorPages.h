// The editor pages of the Container tab (ui/property-editors.md §3–§7, §9.1):
// one page per property kind, each owning its model. Pages are rebuilt on
// selection change; the panel refreshes the visible one (P§12.2).
#pragma once

#include "EditorForm.h"
#include "model/PluginEditorModel.h"
#include "model/PluginPageLayout.h"
#include "model/PropertyEditors.h"
#include "model/PropertyModel.h"

#include <QPointer>
#include <QWidget>

namespace obc {
class EngineController;
class EngineIconCache;
} // namespace obc

namespace obc::ui {

struct PanelContext {
    EngineController *engine = nullptr;
    EngineIconCache *icons = nullptr;
};

class EditorPage : public QWidget
{
    Q_OBJECT
public:
    explicit EditorPage(QWidget *parent = nullptr) : QWidget(parent) {}
    // poll: periodic re-read (big pages poll less often).
    virtual void refresh(bool poll) = 0;
    // A gesture, text edit, open dialog or outstanding read: skip polls.
    virtual bool isBusy() const = 0;
    virtual QStringList watchedObjects() const = 0;
    virtual props::EditorKind kind() const = 0;
    virtual props::PropertyModel *model() const { return nullptr; }
    virtual props::PluginEditorModel *pluginModel() const { return nullptr; }
    virtual EditorForm *form() const { return nullptr; }

signals:
    void statusMessage(const QString &text);
};

// A page made of one EditorForm over one PropertyModel.
class FormPage : public EditorPage
{
    Q_OBJECT
public:
    FormPage(PanelContext ctx, props::EditorKind kind, const QList<props::FieldDef> &fields,
             const QList<props::Target> &targets, QWidget *parent = nullptr);
    void refresh(bool poll) override;
    bool isBusy() const override;
    QStringList watchedObjects() const override;
    props::EditorKind kind() const override { return m_kind; }
    props::PropertyModel *model() const override { return m_model; }
    EditorForm *form() const override { return m_form; }
    PanelContext context() const { return m_ctx; }
    const QList<props::Target> &targets() const { return m_targets; }
    // Value helpers for builders.
    QString enumValue(const QString &key) const;
    bool boolValue(const QString &key) const;

protected:
    PanelContext m_ctx;
    props::EditorKind m_kind;
    QList<props::Target> m_targets;
    props::PropertyModel *m_model = nullptr;
    EditorForm *m_form = nullptr;
    int m_pollCount = 0;
};

// Generated plugin page (geometry / function plugins).
class PluginPage : public EditorPage
{
    Q_OBJECT
public:
    PluginPage(PanelContext ctx, props::EditorKind kind, const QString &container, const QString &instance,
               const QString &pluginId, QWidget *parent = nullptr);
    // The parameters a script registers (editor-commands-m6.md §8.6, script/sg.md
    // VSG§5), owner "#S" or "#c". `nameField`: the "Script Plugin Name:" line
    // edit at the top (the Container editor's script tab and Scene Script;
    // the Script dock has its own).
    struct ScriptParameters {
        bool nameField = false;
    };
    PluginPage(PanelContext ctx, ScriptParameters, const QString &owner, QWidget *parent = nullptr);
    void reloadDescriptors(); // after a compile
    const QString &scriptOwner() const { return m_owner; } // empty on plugin pages
    void refresh(bool poll) override;
    bool isBusy() const override;
    QStringList watchedObjects() const override { return {m_pm->instance()}; }
    props::EditorKind kind() const override { return m_kind; }
    props::PluginEditorModel *pluginModel() const override { return m_pm; }
    // In-process automation: the numeric field of a parameter.
    NumberField *numberField(const QString &name) const;
    // The key button of an animatable parameter row (M5, ui/stage-editor.md §8.1).
    KeyButton *keyButton(const QString &name) const { return m_keyButtons.value(name); }

private:
    struct Row {
        QString name;
        QPointer<QWidget> row;
        FieldLabel *label = nullptr;
        std::function<void()> update;
        std::function<bool()> editing;
    };
    void init(const QString &container, const QString &instance, const QString &pluginId, bool scriptMode);
    void readScriptName();
    void rebuild();
    void updateRows();
    QWidget *makeParamRow(int index);
    // The custom pages' editors (PluginPageLayout): curves, colour ramps, the Wave envelope.
    QWidget *makeCurveRow(int index, const props::Item &item);
    QWidget *makeGradientRow(int index, const props::Item &item);
    QWidget *makeEnvelopeRow(int index, const props::Item &item);
    void editAsText(const QString &name);

    PanelContext m_ctx;
    props::EditorKind m_kind;
    props::PluginEditorModel *m_pm = nullptr;
    QWidget *m_header = nullptr;
    QLabel *m_title = nullptr;
    QCheckBox *m_activeBox = nullptr;
    QLabel *m_note = nullptr;
    QLineEdit *m_scriptName = nullptr; // "Script Plugin Name:" (VSG§3.7)
    QString m_owner;                   // script pages: "#S" / "#c"
    QWidget *m_rowsHost = nullptr;
    const props::PageLayout *m_layout = nullptr; // the custom page's layout, if any
    QList<Row> m_rows;
    QHash<QString, NumberField *> m_numbers;
    QHash<QString, KeyButton *> m_keyButtons;
    int m_pollCount = 0;
};

// Builds the page of one editor kind for `targets` (all of the same kind).
// `typeId` is the DATA_EX type id (plugin id for plugin pages).
EditorPage *createEditorPage(PanelContext ctx, props::EditorKind kind, const QList<props::Target> &targets,
                             const QString &typeId, QWidget *parent = nullptr);

} // namespace obc::ui
