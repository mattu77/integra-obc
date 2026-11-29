// The V4 scene settings of a native scene as the renderer applies them
// (render/V4Settings.h): AO*MODE, GLOBALS*SSAO*…, GLOBALS*SSR*…, GLOBALS*TONEMAPPING…, the
// colour limits and gamma correction, ENVIRONMENT_MAP*… (NC§14). One mapping
// for the live renderer (SceneSource / ViewDelta::Globals) and the probe replay.
#pragma once

#include "render/V4Settings.h"

#include <QString>

namespace obc::codec {
class Element;
struct SceneSettingKey;
}

namespace obc::native {

struct Scene;

// A file-stored setting (codec::SceneSettingKey) in its GET form, or a null
// string when the element is absent or malformed.
QString settingText(const codec::Element *e, const codec::SceneSettingKey &k);
// SET from the row's canonical value text (Props parseValue); false when the
// value has no file form (an unknown enum name) or the element is absent.
bool writeSetting(codec::Element *e, const codec::SceneSettingKey &k, const QString &canonical);

render::V4Settings v4Settings(const Scene &s);
// A scene property path (without the scene) that v4Settings() reads.
bool affectsV4Settings(const QString &prop);

} // namespace obc::native
