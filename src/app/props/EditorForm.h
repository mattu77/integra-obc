// Builds editor rows bound to a props::PropertyModel: every widget shows the
// model's merged value (mixed "-", hidden when unavailable, blue label when
// non-default) and turns user gestures into model gestures (one undo step
// each; drags coalesced by the model).
#pragma once

#include "KeyButton.h"
#include "PropWidgets.h"
#include "model/PropertyModel.h"

#include <QHash>
#include <QPointer>
#include <QWidget>

#include <functional>

class QVBoxLayout;
class QComboBox;
class QCheckBox;
class QLineEdit;
class QHBoxLayout;

namespace obc::ui {

class EditorForm : public QWidget
{
    Q_OBJECT
public:
    using Write = props::PropertyModel::Write;
    // Maps one edited value to the writes of a gesture (scaling lock, cone
    // ordering …). Default: the value itself.
    using WriteMapper = std::function<QList<Write>(const QString &key, const QVariant &value)>;

    EditorForm(props::PropertyModel *model, const QString &settingsKind, QWidget *parent = nullptr);
    props::PropertyModel *model() const { return m_model; }

    // Layout
    Section *beginSection(const QString &title, bool collapsedByDefault = false);
    Section *beginSwitchSection(const QString &title, const QString &switchKey, bool collapsedByDefault = false);
    // A header switch over an enumeration (AO*MODE): on writes `onValue`, off
    // `offValue`; it shows on for every value but `offValue`.
    Section *beginSwitchSection(const QString &title, const QString &switchKey, const QString &onValue,
                                const QString &offValue, bool collapsedByDefault = false);
    void endSection();
    // Tabs: a row of exclusive buttons over the pages, one page shown. The rows added between
    // beginTab(i) and endTab() go to page i. The tab shown is remembered per editor kind, as
    // the sections' state is (the pages are built again at every selection).
    void beginTabs(const QStringList &titles);
    void beginTab(int index);
    void endTab();
    int currentTab() const { return m_tab; }
    void setCurrentTab(int index);
    Segmented *tabBar() const { return m_tabBar; }
    QWidget *tabPage(int index) const { return m_tabPages.value(index); }
    QVBoxLayout *currentLayout() const;
    QWidget *addWidgetRow(const QString &label, QWidget *w, int indent = 0);
    QLabel *addNote(const QString &text);
    void addStretch();

    // Rows bound to fields. `label` defaults to the field label.
    QWidget *addNumber(const QString &key, const QString &label = {}, const QString &suffix = {});
    // One label, several numeric fields in a row ("Position" X Y Z). The label
    // resets all keys of the group.
    QWidget *addNumberRow(const QString &label, const QStringList &keys, const QStringList &axisLabels,
                          const QString &resetLabel = {});
    // A Floats field shown as one spin box per component (U/V pairs, 3 floats).
    QWidget *addFloats(const QString &key, const QStringList &axisLabels, const QString &label = {});
    QWidget *addBool(const QString &key, const QString &label = {});
    // A layer set ("1 3 8", render/masks.md RK§2.1) as one toggle per layer 1 … `layers`.
    QWidget *addLayerSet(const QString &key, const QString &label = {}, int layers = 8);
    QWidget *addCombo(const QString &key, const QString &label = {});
    // An enumeration of two names as a box: checked writes `onValue`, unchecked `offValue`.
    QWidget *addEnumBool(const QString &key, const QString &onValue, const QString &offValue, const QString &label = {});
    QWidget *addSegmented(const QString &key, const QString &label = {});
    QWidget *addColor(const QString &key, const QString &label = {});
    // One row: the on/off box of `switchKey` and the colour of `colorKey`, which can be edited
    // while the box is on. `alpha`: whether the dialog edits the alpha (off: it is kept).
    QWidget *addSwitchColor(const QString &switchKey, const QString &colorKey, const QString &label = {}, bool alpha = true);
    QWidget *addLine(const QString &key, const QString &label = {});
    QWidget *addTextEdit(const QString &key, const QString &label = {}, int height = 70);
    QWidget *addReadOnly(const QString &key, const QString &label = {});
    QWidget *addSlot(const QString &key, AssetSlot::Accept accept, const QString &label = {});
    // A numeric field bound to `key` without a row (for custom rows).
    NumberField *boundNumber(const QString &key, QWidget *parent);
    // The small label in front of one component's field (X, Y, Z …): blue while `key` is not
    // at its default, and a click resets that component alone.
    FieldLabel *axisLabel(const QString &text, const QString &key, QWidget *parent, const QString &resetLabel = {});
    // A row with custom content; the label is blue when one of `resetKeys` is
    // non-default and a click resets them ("Reset <label>").
    QWidget *addCustomRow(const QString &label, QWidget *content, const QStringList &resetKeys = {},
                          const QString &bindKey = {});

    // Behaviour
    void setWriteMapper(WriteMapper m) { m_mapper = std::move(m); }
    // Number rows added after this send each keystroke, as a gesture closed by Enter or focus-out.
    void setLiveTyping(bool on) { m_liveTyping = on; }
    void setRelative(bool on);
    bool relative() const { return m_relative; }
    // Row enabled only while `pred` holds (re-evaluated on every update).
    void enableWhen(QWidget *row, std::function<bool()> pred);
    void showWhen(QWidget *row, std::function<bool()> pred);
    // Extra update hook (custom widgets).
    void onUpdate(std::function<void()> fn) { m_extraUpdates.append(std::move(fn)); }

    void updateFromModel();
    bool isUserEditing() const;

    // In-process automation (self-test): the widget paths of a user edit.
    NumberField *numberField(const QString &key) const { return m_numbers.value(key); }
    ColorWell *colorWell(const QString &key) const { return m_colors.value(key); }
    QComboBox *combo(const QString &key) const { return m_combos.value(key); }
    QCheckBox *checkBox(const QString &key) const { return m_checks.value(key); }
    Segmented *segmented(const QString &key) const { return m_segments.value(key); }
    QLineEdit *lineEdit(const QString &key) const { return m_lines.value(key); }
    // The key button of the row that holds `key` (M5, ui/stage-editor.md §8).
    KeyButton *keyButton(const QString &key) const { return m_keyButtons.value(key); }

    // Commit paths shared by the widgets (also used by custom rows).
    void commitValue(const QString &key, const QVariant &v);
    void dragBegin(const QString &key);
    void dragValue(const QString &key, const QVariant &v);
    void dragEnd();

signals:
    void edited();

private:
    struct Binding {
        QString key;
        QPointer<QWidget> row;
        std::function<void()> update;
    };
    // `animKeys`: the fields the row's key button covers (default: `key`).
    QWidget *makeRow(const QString &label, const QString &key, QWidget *content, FieldLabel **labelOut,
                     const QStringList &animKeys = {});
    void addKeyButton(QHBoxLayout *row, FieldLabel *label, const QStringList &keys);
    QString labelFor(const QString &key, const QString &label) const;
    void bind(const QString &key, QWidget *row, std::function<void()> update);
    void colorGesture(const QString &key, ColorWell *well);
    void connectNumber(NumberField *nf, const QString &key);

    props::PropertyModel *m_model;
    QString m_kind;
    QVBoxLayout *m_root = nullptr;
    QList<QVBoxLayout *> m_layouts; // the open sections and tab page, innermost last
    Segmented *m_tabBar = nullptr;
    QList<QWidget *> m_tabPages;
    int m_tab = 0;
    QList<Binding> m_bindings;
    QList<QPair<QPointer<QWidget>, std::function<bool()>>> m_enableWhen;
    QList<QPair<QPointer<QWidget>, std::function<bool()>>> m_showWhen;
    QList<std::function<void()>> m_extraUpdates;
    QHash<QString, NumberField *> m_numbers;
    QHash<QString, ColorWell *> m_colors;
    QHash<QString, QComboBox *> m_combos;
    QHash<QString, QCheckBox *> m_checks;
    QHash<QString, Segmented *> m_segments;
    QHash<QString, QLineEdit *> m_lines;
    QHash<QString, KeyButton *> m_keyButtons;
    WriteMapper m_mapper;
    bool m_liveTyping = false;
    bool m_relative = false;
    double m_relStart = 0;
    QString m_dragKey;
    // The row labels: their column grows with the form's width (wider docks show the
    // long labels whole), from kLabelWidth up.
    QList<QPair<QPointer<QWidget>, QPointer<FieldLabel>>> m_rowLabels; // row, its label
    int labelWidth() const;

protected:
    void resizeEvent(QResizeEvent *e) override;
};

// Plain text of an asset reference ("bleu1", "512 x 512").
QString assetName(const props::AssetRef &a);
QString assetInfo(const props::AssetRef &a);
// The 6998 key of an image slot's thumbnail (empty: none).
QString imageThumbnailKey(const props::AssetRef &a);

} // namespace obc::ui
