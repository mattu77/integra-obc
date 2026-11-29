// Field tables of the Stage object editor (ui/stage-editor.md §7): director,
// channel, key frame and event editors are M4 EditorForms over a
// PropertyModel whose target object is the director / channel / key / event
// handle, so every edit is one REMEMBER bracket on that handle (A§9) with
// the labels of A§9. Pure.
#pragma once

#include "PropertyModel.h"

#include <QList>
#include <QString>

namespace obc::anim {

QList<props::FieldDef> directorFields();                       // #d (A§3.3)
QList<props::FieldDef> channelFields(const QString &channelClass); // #ch (A§4.6)
// Key frame editor (A§5.3–§5.7): name, time, value(s), handles of `curve`.
QList<props::FieldDef> keyFields(const QString &keyClass, int curve);
// The seven properties of one BEZIER_HANDLE object ("HANDLE", "SPEED_HANDLE", "HANDLE_X" …).
QList<props::FieldDef> handleFields(const QString &object, const QString &labelPrefix);
QList<props::FieldDef> eventFields();                          // #ev (A§7)
// Actor offset on the container (`#c*ANIMATION*OFFSET`, bracket #S*STAGE):
// use a Target with object = "#c" and container = "#S*STAGE".
QList<props::FieldDef> actorFields();

} // namespace obc::anim
