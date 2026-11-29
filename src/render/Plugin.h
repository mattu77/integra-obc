// The OBC Renderer's side of the plugin boundary (specs/plugins/README.md §3,
// cited PL§n, now through the plugin SDK: specs/plugins/sdk/, SK). Plugins are
// separately built modules loaded by the plugin host (src/pluginhost); here are
// the evaluation modes, the shader-stage binding a draw item carries, the
// classification of plugins no module implements, and the host-level helpers
// the tools and tests use.
#pragma once

#include "Geometry.h"

#include "pluginhost/InstanceRecord.h"
#include "pluginhost/PluginHost.h"

#include <QImage>
#include <QString>

#include <array>
#include <memory>
#include <optional>

namespace obc::render {

using pluginhost::ClassRecord;
using pluginhost::InstanceRecord;
using pluginhost::ParamInfo;

// Destroys a plugin instance: the module's destroy() (unless its module was
// quarantined: then the instance is dropped without a call, SK§7.4.3).
struct InstanceDeleter {
    void operator()(InstanceRecord *p) const;
};
using InstancePtr = std::unique_ptr<InstanceRecord, InstanceDeleter>;

// The function plugin pass of PL§3.3 runs only for these modes; geometry and
// shader plugins are drawn in every mode (census.md §3.2).
enum class PluginMode {
    Off,      // "as saved": stored property values, function plugins not run
    Animated, // function plugins run, but write only when their inputs differ from the scene as loaded
    Live,     // function plugins run every frame like the engine's editor view
};
QString pluginModeName(PluginMode mode); // off | animated | live
std::optional<PluginMode> parsePluginMode(const QString &name);

// A classic shader plugin's stage for the owner's fragments (PL§3.4, SKA§10.2):
// the stage class (its shader variant), the uniform rows and the textures.
struct StageBinding {
    const ClassRecord *stageClass = nullptr;
    std::array<float, 64> uniforms{};
    std::array<QImage, 4> textures;
    std::array<uint32_t, 4> samplers{};
    int textureCount = 0;
    uint32_t scope = 0;
};

// Plugins the census names but no module implements, by their effect on a
// frame (census.md §3.1): neutral ones never make a frame approximate.
enum class UnimplementedClass { Neutral, RenderEffect, Layout, PostEffect };
UnimplementedClass classifyUnimplemented(const QString &plugin);

// The process-wide plugin host with the renderer's scene interfaces provided
// and the modules loaded (SK§3.2).
pluginhost::PluginHost &pluginHost();

// Geometry of a plugin by stored name from parameters by name (a temporary
// instance of the loaded class; QUAD and RECT are built-ins that draw nothing
// fresh, RP§11); nullopt when no class is loaded.
std::optional<Mesh> buildPluginGeometry(const QString &plugin, const PluginParams &params);
bool isKnownPlugin(const QString &plugin);

} // namespace obc::render
