// CPU reference of the shading the shaders implement (materials-lighting.md,
// cited RM§n): the classic per-vertex model, the unlit classic material, the
// V4 output encoding. The shaders in shaders/ follow these functions line by
// line; the unit tests check them against vectors/numeric/lighting.json.
#pragma once

#include "SceneEvaluator.h"

#include <QImage>

namespace obc::render {

// Classic lit colour at one vertex (RM§2): E + 0.2·A + Σ spot·(D·Ld·max(0, N·L)
// + S·Ld·max(0, N·H)^shininess), clamped; infinite viewer along `toViewer`.
Color4 classicLit(const MaterialInfo &m, const QList<SceneLightInfo> &lights, const Vec3d &worldPos,
                  const Vec3d &worldNormal, const Vec3d &toViewer);
// Unlit classic material (RM§3): the stored colour 0603 (MaterialInfo::unlit) — which the engine
// keeps at max(D, 0.2·A) on DIFFUSE SET and at c on COLOR SET c; without it max(D, 0.2·A).
Color4 classicUnlit(const MaterialInfo &m);

// V4 snapshot encoding of a linear value. The m4_calib and ord_*_v4 values fit
// a pure 2.2 power (0.5 → 186, 0.25 → 136, 0.2 → 123) rather than the sRGB
// curve (188, 137, 124) (QUESTIONS.md R-I3).
constexpr double V4Gamma = 2.2;
double v4Encode(double linear);
double v4Decode(double encoded);
// The encode table of the V4 output pass (v4/tonemapping.md R4T§7): for every
// half-float bit pattern y·256 + x the 8-bit code of a colour channel (r:
// round(255·v4Encode(c))) and of alpha or a linear channel (g:
// round(255·clamp(c))). The program compose pass uses the same table.
QImage v4EncodeTable();

} // namespace obc::render
