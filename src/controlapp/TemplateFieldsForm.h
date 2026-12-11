// The automatically generated form of a Template action (specs/control/README.md
// CT§5 "Form"): one row per field in the LIST order, labelled with the field's
// description (renamed from the label's context menu), an editor per field type:
// text → line edit (maxchar, upper honoured), richtext → multi-line edit,
// integer → spin box, float → double spin box (min / max when listed), image →
// image path with the OBC Database picker, geom / material → asset path field,
// duplet / triplet → two / three doubles, anything else → line edit.
// Notes C2.1: the same form serves the value fields of the other value types, a
// "Tile" check box per row chooses what the tile shows, and a compact variant (small
// font, no spin buttons, no renaming) is drawn inside the tiles themselves.
#pragma once

#include "TemplateFields.h"

#include <QHash>
#include <QWidget>

#include <functional>

class QCheckBox;
class QFormLayout;
class QLabel;

namespace obc::control {

class DatabaseSession;

class TemplateFieldsForm : public QWidget
{
    Q_OBJECT
public:
    explicit TemplateFieldsForm(QWidget *parent = nullptr);

    // Rebuilds the rows. `labels`: the user's labels by field id (else the description).
    void setFields(const QList<TemplateField> &fields, const QHash<QString, QString> &values, const QHash<QString, QString> &labels = {});
    void setDatabase(DatabaseSession *db) { m_db = db; }
    // Read only (On Air).
    void setReadOnly(bool ro);
    // The compact variant for tiles (call before setFields()).
    void setCompact(bool on);
    bool isCompact() const { return m_compact; }
    // A "Tile" check box after each row (the editor), checked for `shown` (call before setFields()).
    void setTileChoice(bool on, const QStringList &shown = {});
    QCheckBox *tileBox(const QString &id) const { return m_tileBoxes.value(id); }
    // The text shown when there are no fields.
    void setEmptyText(const QString &text);
    // Sets an editor's value without emitting valueEdited.
    void setValue(const QString &id, const QString &value);
    // Shows the rows that fit into `height` pixels, hides the rest (compact tiles).
    void fitHeight(int height);

    int rowCount() const { return int(m_ids.size()); }
    QStringList fieldIds() const { return m_ids; }
    QWidget *editor(const QString &id) const { return m_editors.value(id); }
    QLabel *label(const QString &id) const { return m_labels.value(id); }
    // The editor's value as it is sent (`ON <id> SET <value>`).
    QString value(const QString &id) const;
    // Renames a label as its context menu does (tests).
    void renameLabel(const QString &id, const QString &text);

signals:
    void valueEdited(const QString &id, const QString &value);
    void labelEdited(const QString &id, const QString &label);
    void tileShownChanged(const QString &id, bool shown);

private:
    QWidget *makeEditor(const TemplateField &f, const QString &value);
    void changed(const QString &id);

    QFormLayout *m_form = nullptr;
    QLabel *m_empty = nullptr;
    DatabaseSession *m_db = nullptr;
    bool m_loading = false;
    bool m_compact = false;
    bool m_tileChoice = false;
    QStringList m_tileShown;
    QStringList m_ids;
    QHash<QString, QCheckBox *> m_tileBoxes;
    QHash<QString, QWidget *> m_rows;
    QHash<QString, std::function<void(const QString &)>> m_setters;
    QHash<QString, QWidget *> m_editors;
    QHash<QString, QLabel *> m_labels;
    QHash<QString, std::function<QString()>> m_getters;
};

} // namespace obc::control
