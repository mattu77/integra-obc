// Template actions of OBC Control (specs/control/README.md CT§5): the field list a
// scene's ControlObject answers to `in SET LIST` (specs/plugins/control.md PCT§2.3,
// one line per field `id:location:type:min:max:maxchar:description[:aux]`), the
// fields as the action stores them (`data.fields`, `data.values`) and the
// ControlObject's command locations (PCT§2.2). Pure functions (CT§10
// tst_control_template).
#pragma once

#include "ControlProject.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace obc::control {

struct TemplateField
{
    QString id;          // the field id (`ON <id> …`)
    QString type;        // text, richtext, integer, float, image, geom, material, duplet, triplet, …
    QString min;         // as listed ("" = none; duplets "x y")
    QString max;
    int maxchar = -1;    // < 0 = no limit
    QString description; // the label (the plugin's description, else the container's name)
    bool upper = false;      // aux `upper` (ControlText upper_case)
    bool singleLine = false; // aux `single_line`
    QString location;    // as listed (session handles: shown, never sent)
    // CT§12.1: where a Transition Logic take sets this field in the loaded copy: the
    // container's name path from the object scene's root and the property below it
    // (`FUNCTION*ControlText*input`, `GEOM*UTF8_TEXT`). Empty = no target.
    QStringList target;
    QString property;

    QJsonObject toJson() const; // without `location`
    static TemplateField fromJson(const QJsonObject &o);
    bool operator==(const TemplateField &o) const;
};

// One LIST line; false when it has fewer than seven columns or no id.
bool parseFieldLine(const QString &line, TemplateField *out);
// The whole `result` (lines joined with "\n", a trailing newline allowed); lines that
// do not parse are skipped. The order is kept (the engine sorts by id).
QList<TemplateField> parseFieldList(const QString &result);

// `data.fields` / `data.values` of a Template action.
QList<TemplateField> templateFields(const Action &a);
void setTemplateFields(Action &a, const QList<TemplateField> &fields);
QHash<QString, QString> templateValues(const Action &a);
void setTemplateValue(Action &a, const QString &id, const QString &value);

// What `ON <id> GET` answered, as the form shows it: a classic richtext field's
// `<fo:wrapper …><![CDATA[v]]></fo:wrapper>` (PCT§3.1) becomes `v`; anything else
// is kept.
QString unwrapFieldValue(const QString &reply);

// `<base>*TREE*$a$b*FUNCTION*ControlObject` (`base` = `RENDERER*<L>` or a scene handle;
// no names = the scene's root, which is not a container: empty).
QString controlObjectLocation(const QString &base, const QStringList &names);
// `<co>*in SET ON <id> SET <value>` (the value verbatim, PCT§2.2; no value: `… SET`).
QString fieldSetCommand(const QString &co, const QString &id, const QString &value);

} // namespace obc::control
