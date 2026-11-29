// The renderer's implementation of the plugin ABI's scene interfaces
// (specs/plugins/sdk/api.md: SCEN, PARM, GEOM, TEXT, ASST, ANIM, CMND) over
// LiveScene, and the mesh builder (SKM§3.1 HostContext, MeshBuilderImpl).
#pragma once

#include "Geometry.h"
#include "Plugin.h"

#include <QString>

#include <functional>
#include <optional>

namespace obc::render {

constexpr int MaxPluginVertices = 16 * 1024 * 1024; // larger meshes are rejected (SK§7.4.6)

// Runs a class's build_geometry with the host's mesh builder (guarded); nullopt on failure.
std::optional<Mesh> buildWithClass(const ClassRecord &cls, const OBCGeomInput &in, const QString &where);
// fn(0 … count-1) on the worker pool, waiting for all (fork-join).
void buildInParallel(size_t count, const std::function<void(size_t)> &fn);

// Makes the scene interfaces available to modules (before the first load).
void provideSceneInterfaces(pluginhost::PluginHost &host);

} // namespace obc::render
