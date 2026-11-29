// Which engine computes the reflections of a V4 scene's GLOBALS*SSR: the
// screen-space trace (v4/postfx-v4.md R4P§2) or hardware ray queries, an OBC
// extension (specs/render/v4/rt-reflections.md, cited RTR§n). A setting of the
// renderer, not of the scene (RTR§1); the device side is RtDevice.h.
#pragma once

#include <QString>

namespace obc::render {

enum class ReflectionsEngine { Ssr, RayTraced };

// The engine asked for: OBC_REFLECTIONS (ssr | raytraced) when set, else what
// setRequestedReflections() stored (the renderer's `render.reflections`,
// obcrender's --reflections), else Ssr. Process-wide, thread-safe.
ReflectionsEngine requestedReflections();
void setRequestedReflections(ReflectionsEngine engine);
bool parseReflectionsEngine(const QString &text, ReflectionsEngine *engine);
QString reflectionsEngineName(ReflectionsEngine engine);

// The Vulkan device this process would render with offers ray-traced
// reflections (probed once with a private instance; false without Vulkan or
// with OBC_RHI=gl). The capability token `rt-reflections` (RTR§1).
bool rtReflectionsSupported();

} // namespace obc::render
