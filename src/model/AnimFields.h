// Bridges the M4 editor fields to animation fields (ui/stage-editor.md §8.1):
// a FieldDef with an animation descriptor, applied to one editor Target,
// becomes the AnimField the AnimationIndex and StageSession work with.
// Pure functions.
#pragma once

#include "AnimationIndex.h"
#include "PluginParams.h"
#include "PropertyModel.h"

#include <QList>

namespace obc::anim {

// Empty AnimField (invalid) when the field is not animatable.
AnimField fieldFor(const props::Target &t, const props::FieldDef &f);
// One AnimField per distinct channel among `keys` of an editor (a group row
// "Direction" = Pan, Tilt, Twist → three fields; "Position" X/Y/Z → one).
QList<AnimField> fieldsFor(const props::Target &t, const QList<const props::FieldDef *> &defs);

// Plugin parameters animatable through CHANNEL_FORCED (A§4.2 B):
// FLOAT, SLIDER_FLOAT, INT, RADIO, BOOL, COLOR.
bool pluginParamAnimatable(plugin::ParamType t);
// instance: "#c*GEOM" or "#c*FUNCTION*Coco".
AnimField pluginField(const QString &scene, const QString &instance, const QString &param, const QString &label);

} // namespace obc::anim
