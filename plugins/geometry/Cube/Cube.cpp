// The Cube geometry plugin (specs/render/geometry-plugins.md RP§6), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "CubeParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Cube;

namespace {

void cube(const Values &p, MeshOut &m)
{
    const double sx = p.number(P_size_X), sy = p.number(P_size_Y), sz = p.number(P_size_Z);
    const int centerY = int(p.number(P_center_Y));
    const int tess = std::max(1, int(p.number(P_tesselation)));
    const double bevel = std::clamp(p.number(P_bevel), 0.0, std::min({sx, sy, sz}) / 2);
    const bool rounded = p.flag(P_roundedBevel);
    const double oy = centerY == 1 ? sy / 2 : (centerY == 2 ? -sy / 2 : 0);
    const double hx = sx / 2, hy = sy / 2, hz = sz / 2;
    struct Face {
        uint32_t show;
        Vec3d n, u, v; // normal, image right, image up (upright seen from outside)
    };
    const Face faces[6] = {
        {P_Front, {0, 0, 1}, {1, 0, 0}, {0, 1, 0}},  {P_Back, {0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
        {P_Left, {-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},  {P_Right, {1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
        {P_Top, {0, 1, 0}, {1, 0, 0}, {0, 0, -1}},   {P_Bottom, {0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
    };
    const Vec3d half{hx, hy, hz};
    auto scaleBy = [](const Vec3d &a, const Vec3d &b) { return Vec3d{a.x * b.x, a.y * b.y, a.z * b.z}; };
    auto putv = [&](const Vec3d &pos, const Vec3d &n, double u, double v) {
        m.add(vtx(pos.x, pos.y + oy, pos.z, u, v, n));
    };
    for (const Face &f : faces) {
        if (!p.flag(f.show))
            continue;
        // Face extent, reduced by the bevel on the in-plane axes.
        const Vec3d centre = scaleBy(f.n, half);
        const double eu = std::abs(dot(f.u, half)) - bevel, ev = std::abs(dot(f.v, half)) - bevel;
        const int t = bevel > 0 ? 1 : tess;
        for (int j = 0; j < t; ++j) {
            m.beginPrimitive(P::TriangleStrip);
            for (int i = 0; i <= t; ++i)
                for (int dj : {1, 0}) {
                    const double a = -1 + 2.0 * i / t, b = -1 + 2.0 * (j + dj) / t;
                    putv(centre + f.u * (a * eu) + f.v * (b * ev), f.n, (a + 1) / 2, (b + 1) / 2);
                }
            m.endPrimitive();
        }
    }
    if (bevel <= 0)
        return;
    // Chamfer: 12 edge strips and 8 corners (26 primitives, 96 vertices; RP§6.1); one flat colour (0.5, 0.5).
    const double halfA[3] = {hx, hy, hz}, inA[3] = {hx - bevel, hy - bevel, hz - bevel};
    const Vec3d in{inA[0], inA[1], inA[2]};
    auto toVec = [](const double a[3]) { return Vec3d{a[0], a[1], a[2]}; };
    // Counter-clockwise seen from the normal's side (PRX§1.5).
    auto ccw = [](const Vec3d &a, const Vec3d &b, const Vec3d &c, const Vec3d &n) {
        const Vec3d e1 = b - a, e2 = c - a;
        return dot(Vec3d{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x}, n) >= 0;
    };
    for (int axis = 0; axis < 3; ++axis) {
        // The edge runs along `axis`; the other two axes carry the signs.
        const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
        for (int s1 : {-1, 1})
            for (int s2 : {-1, 1}) {
                double nA[3] = {0, 0, 0};
                nA[a1] = s1;
                nA[a2] = s2;
                const Vec3d n = toVec(nA).normalized();
                double naA[3] = {0, 0, 0}, nbA[3] = {0, 0, 0};
                naA[a1] = s1;
                nbA[a2] = s2;
                const Vec3d na = toVec(naA), nb = toVec(nbA); // of the faces rows a and b touch
                auto ends = [&](int e, Vec3d &a, Vec3d &b) {
                    double pa[3], pb[3];
                    pa[axis] = pb[axis] = e * inA[axis];
                    pa[a1] = s1 * halfA[a1];
                    pa[a2] = s2 * inA[a2];
                    pb[a1] = s1 * inA[a1];
                    pb[a2] = s2 * halfA[a2];
                    a = toVec(pa);
                    b = toVec(pb);
                };
                Vec3d a0, b0, a1v, b1v;
                ends(-1, a0, b0);
                ends(1, a1v, b1v);
                const bool aFirst = ccw(a0, b0, a1v, n);
                m.beginPrimitive(P::TriangleStrip);
                for (int e : {-1, 1}) {
                    Vec3d pa, pb;
                    ends(e, pa, pb);
                    // Rounded: the row takes the normal of the face it touches (RP§6.2).
                    putv(aFirst ? pa : pb, rounded ? (aFirst ? na : nb) : n, 0.5, 0.5);
                    putv(aFirst ? pb : pa, rounded ? (aFirst ? nb : na) : n, 0.5, 0.5);
                }
                m.endPrimitive();
            }
    }
    for (int cx : {-1, 1})
        for (int cy : {-1, 1})
            for (int cz : {-1, 1}) {
                const Vec3d n = Vec3d{double(cx), double(cy), double(cz)}.normalized();
                const Vec3d ca{cx * hx, cy * in.y, cz * in.z}, cb{cx * in.x, cy * hy, cz * in.z}, cc{cx * in.x, cy * in.y, cz * hz};
                const bool forward = ccw(ca, cb, cc, n);
                const Vec3d second = forward ? cb : cc, third = forward ? cc : cb;
                const Vec3d axisX{double(cx), 0, 0}, axisY{0, double(cy), 0}, axisZ{0, 0, double(cz)};
                const Vec3d normal1 = rounded ? axisX : n, normal2 = rounded ? (forward ? axisY : axisZ) : n, normal3 = rounded ? (forward ? axisZ : axisY) : n;
                if (rounded) { // a 4-vertex strip with a repeated point: the same triangle (104 vertices, RP§6.2 [I])
                    m.beginPrimitive(P::TriangleStrip);
                    putv(ca, normal1, 0.5, 0.5);
                    putv(second, normal2, 0.5, 0.5);
                    putv(third, normal3, 0.5, 0.5);
                    putv(third, normal3, 0.5, 0.5);
                } else {
                    m.beginPrimitive(P::Triangles);
                    putv(ca, normal1, 0.5, 0.5);
                    putv(second, normal2, 0.5, 0.5);
                    putv(third, normal3, 0.5, 0.5);
                }
                m.endPrimitive();
            }
}

} // namespace

class CubeGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cube.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cube::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        cube(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.cube", OBC_VERSION(1, 0, 0), "Cube geometry (tessellated, chamfered)", CubeGeometry)
