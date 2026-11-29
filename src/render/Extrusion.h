// Extrude, the EXTRUSION container built-in (specs/plugins/b4a.md PB4A§1): the
// flat 2D geometry of a container swept along −z with an optional mitred bevel.
// One mesh builder for V3 and V4 (V4 is an OBC extension, PB4A§1.4) and for
// every flat source: plugin geometry (Rectangle, Circle, Noggi, …), classic and
// V4 text, flat custom / imported meshes. 3D geometries are left unchanged.
#pragma once

#include "Geometry.h"

#include <QList>
#include <QString>

#include <array>
#include <optional>

namespace obc::codec {
class Element;
} // namespace obc::codec

namespace obc::render {

struct ExtrusionParams {
    double depth = 10;          // PATH*DEPTH: −z of the last point of path 0479 (negative: towards +z)
    double bevelSize = 0;       // BSIZE (0473), ≤ 0: no bevel
    int bevelType = 0;          // BTYPE index (0474) 0 … 8; anything else draws as TYPE1 [I]
    double closeness = 2;       // BCLOSENESS (0472): strips of the curved profiles (TYPE4–9)
    double shadingAngle = 30;   // SHADING_ANGLE (0477), degrees
    bool backface = true;       // 047A 0x01
    bool bevelBack = true;      // 047A 0x10 (no measured effect, PB4A-Q2)
    bool colorPerVertex = false; // 047A 0x20
    bool pathMode = false;      // MODE: the extrusion follows path 0476 (047A 0x02 [?], PB4A-Q2)
    double pathDepth = 10;      // MODE 1: −z of the last point of path 0476
    std::array<float, 4> front{1, 1, 1, 1}, side{1, 1, 1, 1}, back{1, 1, 1, 1}; // 0475 / 0478 / 0471

    bool operator==(const ExtrusionParams &o) const;
    bool operator!=(const ExtrusionParams &o) const { return !(*this == o); }
};

// The 047A bits (PB4A§1.5).
enum ExtrusionFlags : quint32 {
    ExtrusionBackface = 0x01,
    ExtrusionPathMode = 0x02, // [?] not seen in a save (PB4A-Q2): OBC's choice
    ExtrusionBevelBack = 0x10,
    ExtrusionColorPerVertex = 0x20,
};

// The extrusion of a container element (0300): the 030A → 0470 object when the
// flag 030B is set; nullopt when absent or switched off (ACTIVE 0).
std::optional<ExtrusionParams> extrusionOf(const codec::Element *container);
// −z of the last 12-byte point (0737) of a path element (0479 / 0476), or `fallback`.
double extrusionPathDepth(const codec::Element *path, double fallback);

// The bevel the parameters give (PB4A§1.3 items 3–4).
struct BevelPlan {
    double depth = 0;       // |extrusion length|
    double width = 0;       // effective w = min(BSIZE, depth·k(type)); 0: no bevel
    double rise = 0;        // z extent of one bevel
    bool meet = false;      // front and back bevels meet (the width was clamped): no side wall
    int frontStrips = 0, backStrips = 0; // strips of the front / back bevel
    bool curved = false;    // TYPE4–9
    bool approximate = false; // a curved strip count outside the measured table (PB4A-Q1)
};
BevelPlan bevelPlan(const ExtrusionParams &p);
// k(type) of w = min(BSIZE, |depth|·k): 1/(2√3) TYPE1, 1/2 TYPE2 and TYPE4–9, √3/2 TYPE3.
double bevelSlope(int bevelType);

// Whether a mesh is flat (every vertex at z = 0): only those are extruded.
bool isFlatMesh(const Mesh &m);

// The extruded mesh of a flat one: the flat mesh's primitives as the front cap
// (z = 0, +z), the back cap at −depth (−z, mirrored u) unless BACKFACE 0, per
// contour one strip for the side wall and one per bevel strip. Normals from the
// profile, merged across edges below SHADING_ANGLE; UVs: caps from the flat
// mesh, sides u = arc length / contour length, v = 0 … 1 over the depth;
// tangents along u (PB4A§1.4 mesh design). `groups` (optional, one entry per
// vertex of `flat`): vertices of different groups are never joined (the glyphs
// of a text); the result's groups are written to `outGroups`. Null when the
// mesh has no outline. `note` receives the reason when the result is approximate.
std::optional<Mesh> extrudeMesh(const Mesh &flat, const ExtrusionParams &p, const QList<int> *groups = nullptr,
                                QList<int> *outGroups = nullptr, QString *note = nullptr);

// The outline of a flat mesh: its boundary edges chained into closed loops, each
// running with the material on its left (outer contours counter-clockwise).
QList<QList<std::array<double, 2>>> meshOutlines(const Mesh &flat, const QList<int> *groups = nullptr, QList<int> *loopGroups = nullptr);

} // namespace obc::render
