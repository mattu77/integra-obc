// The Icosahedron geometry plugin (specs/plugins/b4b.md PB4B§1): an icosahedron of
// circumradius 70 whose 20 faces are subdivided L times, L = base(tessel) + (depth ≥ 1),
// base 2 Low / 3 Middle / 4 High, except Low with depth 4 → L 4 [V]. With depth 0 the
// subdivision stays planar (box ±59.5456 [V]); depth ≥ 1 projects the vertices onto the
// sphere of radius 70 (box ±70 [V]). The measured primitive count 20·4ᴸ + 2ᴸ⁺³ + 4 is
// reproduced: the 2ᴸ⁺³ + 4 extra triangles are repeats of the first faces (the original's
// extra primitives are unexplained, PB4B-Q2) [I]. `smooth` selects averaged (spherical)
// or flat normals [I]. Non-indexed triangles, three vertices each.
#include "IcosahedronParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Icosahedron;

namespace {

constexpr double Radius = 70.0;

struct Tri {
    Vec3d a, b, c;
};

Vec3d unit(const Vec3d &v)
{
    const double l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 0 ? Vec3d{v.x / l, v.y / l, v.z / l} : Vec3d{0, 0, 1};
}

Vec3d mid(const Vec3d &a, const Vec3d &b, bool sphere)
{
    const Vec3d m{(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2};
    if (!sphere)
        return m;
    const Vec3d u = unit(m);
    return {u.x * Radius, u.y * Radius, u.z * Radius};
}

std::vector<Tri> icosahedron()
{
    const double phi = (1 + std::sqrt(5.0)) / 2;
    const double s = Radius / std::sqrt(1 + phi * phi);
    const double a = s, b = phi * s;
    const std::array<Vec3d, 12> v{{{0, a, b}, {0, -a, b}, {0, a, -b}, {0, -a, -b}, {a, b, 0}, {-a, b, 0}, {a, -b, 0}, {-a, -b, 0},
                                   {b, 0, a}, {b, 0, -a}, {-b, 0, a}, {-b, 0, -a}}};
    // The 20 faces (counter-clockwise seen from outside).
    static const int f[20][3] = {{0, 1, 8},  {0, 8, 4},  {0, 4, 5},  {0, 5, 10}, {0, 10, 1}, {1, 6, 8},  {8, 6, 9},  {8, 9, 4},  {4, 9, 2},  {4, 2, 5},
                                 {5, 2, 11}, {5, 11, 10}, {10, 11, 7}, {10, 7, 1}, {1, 7, 6},  {3, 9, 6},  {3, 2, 9},  {3, 11, 2}, {3, 7, 11}, {3, 6, 7}};
    std::vector<Tri> out;
    out.reserve(20);
    for (const auto &t : f) {
        Tri tri{v[size_t(t[0])], v[size_t(t[1])], v[size_t(t[2])]};
        // Orientation: the normal must point away from the centre.
        const Vec3d e1{tri.b.x - tri.a.x, tri.b.y - tri.a.y, tri.b.z - tri.a.z}, e2{tri.c.x - tri.a.x, tri.c.y - tri.a.y, tri.c.z - tri.a.z};
        const Vec3d n{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
        if (n.x * tri.a.x + n.y * tri.a.y + n.z * tri.a.z < 0)
            std::swap(tri.b, tri.c);
        out.push_back(tri);
    }
    return out;
}

void build(const Values &p, MeshOut &m)
{
    const int depth = std::clamp(roundInt(p.number(P_depth)), 0, 4);
    const int tessel = std::clamp(roundInt(p.number(P_tessel)), 0, 2);
    const bool smooth = p.flag(P_smooth);
    const int base = tessel == 0 ? 4 : (tessel == 1 ? 3 : 2);
    int level = base + (depth >= 1 ? 1 : 0);
    if (tessel == 2 && depth == 4)
        level = 4; // [V] odd but measured
    const bool sphere = depth >= 1;

    std::vector<Tri> tris = icosahedron();
    for (int l = 0; l < level; ++l) {
        std::vector<Tri> next;
        next.reserve(tris.size() * 4);
        for (const Tri &t : tris) {
            const Vec3d ab = mid(t.a, t.b, sphere), bc = mid(t.b, t.c, sphere), ca = mid(t.c, t.a, sphere);
            next.push_back({t.a, ab, ca});
            next.push_back({ab, t.b, bc});
            next.push_back({ca, bc, t.c});
            next.push_back({ab, bc, ca});
        }
        tris.swap(next);
    }
    const size_t extra = (size_t(1) << (level + 3)) + 4;
    const size_t total = tris.size() + extra;
    m.builder().reserve(uint32_t(total * 3), uint32_t(total));
    auto emit = [&](const Tri &t) {
        const Vec3d e1{t.b.x - t.a.x, t.b.y - t.a.y, t.b.z - t.a.z}, e2{t.c.x - t.a.x, t.c.y - t.a.y, t.c.z - t.a.z};
        const Vec3d fn = unit({e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x});
        m.beginPrimitive(P::Triangles);
        for (const Vec3d *v : {&t.a, &t.b, &t.c}) {
            const Vec3d n = smooth ? unit(*v) : fn;
            const double u = 0.5 + std::atan2(v->z, v->x) / (2 * Pi), vv = 0.5 - std::asin(std::clamp(v->y / Radius, -1.0, 1.0)) / Pi;
            m.add(vtx(v->x, v->y, v->z, u, vv, n));
        }
        m.endPrimitive();
    };
    for (const Tri &t : tris)
        emit(t);
    for (size_t i = 0; i < extra; ++i)
        emit(tris[i % tris.size()]);
    m.note = "Icosahedron: the 2^(L+3)+4 extra primitives repeat faces (PB4B-Q2)";
}

} // namespace

class IcosahedronGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Icosahedron.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Icosahedron::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        ::build(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.icosahedron", OBC_VERSION(1, 0, 0), "Icosahedron geometry (subdivided, flat or spherical)", IcosahedronGeometry)
