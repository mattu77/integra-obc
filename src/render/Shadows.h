// V4 shadow maps (render/v4/r2h.md R4H§4.3; QUESTIONS.md R2-7, "Implementation
// notes R2h (part 2)"): which lights get maps, their light-space matrices and
// their tiles in one depth atlas. GPU-free, so the planning is testable.
#pragma once

#include "SceneEvaluator.h"

#include <QList>
#include <QRect>
#include <QSize>

#include <array>

namespace obc::render {

// At most MaxShadowLights shadow lights per frame (in tree order), each with
// up to 4 cascades (directional), 1 map (spot) or 6 faces (point).
constexpr int MaxShadowLights = 4, MaxShadowMaps = 24;

struct ShadowMapPlan {
    int light = -1;      // index into EvaluatedScene::v4Lights
    Mat4d viewProj;      // world → light clip space (OpenGL convention, z/w ∈ [−1, 1])
    bool perspective = false;
    double nearPlane = 0, farPlane = 1; // the projection's distances (linear depth in the compare)
    double splitFar = 0; // directional: the cascade's far view depth (camera space)
    QRect tile;          // in atlas pixels, bottom-left origin (QRhiViewport)
    double offsetFactor = 5, offsetUnits = 1;
};

struct ShadowLightPlan {
    int light = -1;   // index into EvaluatedScene::v4Lights
    int uniform = -1; // index in the frame's V4Lights block
    int first = 0, count = 0; // its maps in ShadowPlan::maps
    int bit = 0;      // 0-based: a Shadow Caster's LIGHTS bit (1-based on the wire)
};

struct ShadowPlan {
    int tileSize = 0;
    QSize atlas;
    QList<ShadowMapPlan> maps;
    QList<ShadowLightPlan> lights;
    bool active() const { return !maps.isEmpty(); }
};

// Shadows take part in a frame: a V4 scene with ENABLE_SHADOWS and a light
// with SHADOW_ENABLED (not an area light) that some item casts into.
bool shadowsActive(const EvaluatedScene &scene);

// The view depths that split [near, far] into `count` cascades (practical
// split scheme, Zhang et al. 2006: λ·log + (1 − λ)·uniform); [0] = near,
// [count] = far.
std::array<double, 5> cascadeSplits(double nearDepth, double farDepth, int count, double lambda);

// The frame's maps. `uniformIndex[i]` is the V4Lights slot of
// scene.v4Lights[i] (−1: not in the frame); maps at 2^SHADOWMAPS*RESOLUTION
// texels, halved until the atlas fits `maxTextureSize`.
ShadowPlan planShadows(const EvaluatedScene &scene, const QList<int> &uniformIndex, int maxTextureSize);

} // namespace obc::render
