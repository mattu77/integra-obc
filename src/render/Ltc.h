// Linearly transformed cosines (Heitz, Dupuy, Hill, Neubelt 2016) for the
// GGX specular of V4 area lights with LTC_ENABLED 1 (v4/lights.md R4L§5.1).
// The table is fitted offline (`obcrender ltc-fit`, fitLtc) to the BRDF of
// scene.frag (GGX D, Schlick-Smith k = α/2, F = 1, α = max(r², 0.002)) and
// shipped in the resources (data/ltc_ggx.bin); the renderer uploads it with
// the DFG table as one texture (dfgLtcTable).
#pragma once

#include "RenderMath.h"

#include <QByteArray>

#include <array>
#include <vector>

namespace obc::render {

// One cell: the inverse matrix M⁻¹ (divided by its middle entry) as rows
// (m00 0 m02), (0 1 0), (m20 0 m22) in the frame x = the tangent towards V,
// z = N; and the lobe's magnitude ∫ f·cos dω.
struct LtcCell {
    std::array<float, 4> inverse{1, 0, 0, 1}; // m00, m02, m20, m22
    float magnitude = 0;
};

// The fit at N·V = nv, roughness r; `start` seeds it (m11, m22, m13 of M).
// In the table, texel (i, j) holds the inverse fitted at √(1 − N·V) = i/(DfgSize − 1)
// (normal incidence exactly in column 0, where the lobe's offset from N
// changes fastest) and the magnitude at N·V = (i + 0.5)/DfgSize as the DFG
// terms; roughness r = (j + 0.5)/DfgSize in both.
struct LtcFit {
    LtcCell cell;
    std::array<double, 3> params{};
    double error = 0;
};
LtcFit fitLtc(double nv, double roughness, const std::array<double, 3> &start);
double ltcMagnitude(double nv, double roughness);

// The full table (DfgSize² cells, row = roughness), fitted on all cores.
std::vector<LtcCell> fitLtcTable();

// The shipped table (empty magnitudes when the resource is missing).
const std::vector<LtcCell> &ltcTable();
QByteArray serializeLtcTable(const std::vector<LtcCell> &table);

// CPU references of the shader: the GGX lobe f·cos at (nv, r) for a light
// direction l in the frame of LtcCell, and the LTC density times magnitude.
double ltcBrdf(double nv, double roughness, const Vec3d &l);
double ltcEvaluate(const LtcCell &cell, const Vec3d &l);

// The texture of scene.frag's `dfgTable`: DfgSize × 2·DfgSize RGBA16F, rows
// [0, DfgSize) the DFG terms with b = the LTC magnitude, rows [DfgSize, 2·DfgSize)
// the inverse matrices.
QByteArray dfgLtcTable();

} // namespace obc::render
