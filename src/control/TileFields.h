// The value fields of OBC Control's actions and which of them a tile shows
// (specs/control/README.md CT§6, notes C2.1). A Template's fields are its ControlObject
// fields (CT§5); the value types have fixed ones with the same descriptors, so the
// tile and the editor build their editors the same way:
//   Text `text` (richtext), Image `image`, Alpha `alpha` (float 0 … 100), Omo `value`
//   (integer ≥ 0), Camera `camera` (integer 1 … 16), Transformation `position`,
//   `rotation`, `scaling` (triplets; only the enabled ones).
// `data.tileFields` = the ids the tile shows. Without that key: a Template shows its
// first kDefaultTileFields fields, the other types none.
#pragma once

#include "TemplateFields.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace obc::control {

constexpr int kDefaultTileFields = 3;

// Every value field the action has (a Template: its fields in LIST order).
QList<TemplateField> valueFields(const Action &a);
// True when the type has value fields a tile can show.
bool hasValueFields(ActionType t);
// The fields the tile shows, in valueFields() order.
QList<TemplateField> tileFields(const Action &a);
bool showsOnTile(const Action &a, const QString &id);
void setShowOnTile(Action &a, const QString &id, bool on);
// The label of a field (a Template's renamed label, else its description).
QString fieldLabel(const Action &a, const TemplateField &f);
// A field's value as the editors show it (numbers %g, triplets "x y z").
QString fieldValue(const Action &a, const QString &id);
// Writes a field's value into the action (Template: data.values).
void setFieldValue(Action &a, const QString &id, const QString &value);

} // namespace obc::control
