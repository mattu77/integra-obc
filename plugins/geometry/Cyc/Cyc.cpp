// The Cyc ("Cyclotron") geometry plugin (specs/plugins/b4b.md PB4B§5): a virtual-studio
// cyclorama in two parts, the inner backdrop (`DrawCyc`) and the outer extension
// (`DrawCoCyc`), as Back Wall, One Corner, Two Corner or a flat Test Pattern. Boxes and
// primitive / vertex counts follow the measured tables for every type and parameter state
// (PB4B§5 [V]); the wall meshes themselves — the profile of the floor-to-wall transition,
// the round / quad ground pieces, the extra pieces — are plausible fillers with the measured
// counts [I]. Placement values (X Y Z R, ExtAngleAdd), `sideLock` and the parameters of the
// other types change nothing, as measured. `GenerateNow` does nothing (the mesh follows the
// parameters at once).
#include "CycParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Cyc;

namespace {

struct Emitter {
    MeshOut &m;
    // A quad a b c d (counter-clockwise) as one strip; the normal from the winding.
    void quad(const Vec3d &a, const Vec3d &b, const Vec3d &c, const Vec3d &d)
    {
        const Vec3d e1{b.x - a.x, b.y - a.y, b.z - a.z}, e2{d.x - a.x, d.y - a.y, d.z - a.z};
        Vec3d n{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
        const double l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        n = l > 1e-12 ? Vec3d{n.x / l, n.y / l, n.z / l} : Vec3d{0, 0, 1};
        m.beginPrimitive(P::TriangleStrip);
        m.add(vtx(a.x, a.y, a.z, 0, 0, n));
        m.add(vtx(b.x, b.y, b.z, 1, 0, n));
        m.add(vtx(d.x, d.y, d.z, 0, 1, n));
        m.add(vtx(c.x, c.y, c.z, 1, 1, n));
        m.endPrimitive();
    }
    // A floor triangle (normal +y), counter-clockwise seen from above (PRX§1.5).
    void tri(const Vec3d &a, const Vec3d &b, const Vec3d &c)
    {
        const double up = (c.x - a.x) * (b.z - a.z) - (b.x - a.x) * (c.z - a.z); // ((b − a) × (c − a)).y
        m.beginPrimitive(P::Triangles);
        m.add(vtx(a.x, a.y, a.z, 0, 0, {0, 1, 0}));
        if (up >= 0) {
            m.add(vtx(b.x, b.y, b.z, 1, 0, {0, 1, 0}));
            m.add(vtx(c.x, c.y, c.z, 0.5, 1, {0, 1, 0}));
        } else {
            m.add(vtx(c.x, c.y, c.z, 0.5, 1, {0, 1, 0}));
            m.add(vtx(b.x, b.y, b.z, 1, 0, {0, 1, 0}));
        }
        m.endPrimitive();
    }
    // A vertical wall from p to q (on the floor), height h, in `slices` quads.
    void wall(const Vec3d &p, const Vec3d &q, double y0, double h, int slices)
    {
        for (int i = 0; i < slices; ++i) {
            const double f0 = double(i) / slices, f1 = double(i + 1) / slices;
            const Vec3d a{p.x + (q.x - p.x) * f0, y0, p.z + (q.z - p.z) * f0}, b{p.x + (q.x - p.x) * f1, y0, p.z + (q.z - p.z) * f1};
            quad(a, b, {b.x, y0 + h, b.z}, {a.x, y0 + h, a.z});
        }
    }
    // A horizontal rectangle x0 … x1 × z0 … z1 at height y in `slices` quads along x.
    void floor(double x0, double x1, double z0, double z1, double y, int slices)
    {
        for (int i = 0; i < slices; ++i) {
            const double a = x0 + (x1 - x0) * i / slices, b = x0 + (x1 - x0) * (i + 1) / slices;
            quad({a, y, z1}, {b, y, z1}, {b, y, z0}, {a, y, z0});
        }
    }
};

// The floor-to-wall profile of a backdrop of depth d and height h: 9 points (y, z) from the
// floor's far edge to the wall's top with a rounded transition.
std::vector<std::pair<double, double>> profile(double d, double h)
{
    const double rc = std::min(d, h) / 4;
    std::vector<std::pair<double, double>> pts;
    pts.push_back({0, d});
    pts.push_back({0, (d + rc) / 2});
    pts.push_back({0, rc});
    for (int k = 1; k <= 3; ++k) {
        const double a = Pi / 2 * k / 4;
        pts.push_back({rc - rc * std::cos(a), rc - rc * std::sin(a)});
    }
    pts.push_back({rc, 0});
    pts.push_back({(h + rc) / 2, 0});
    pts.push_back({h, 0});
    return pts;
}

void backdrop(Emitter &e, double x0, double x1, double depth, double height, double zBase)
{
    const auto pr = profile(depth, height);
    for (size_t k = 0; k + 1 < pr.size(); ++k) {
        const Vec3d a{x0, pr[k].first, zBase + pr[k].second}, b{x1, pr[k].first, zBase + pr[k].second};
        const Vec3d c{x1, pr[k + 1].first, zBase + pr[k + 1].second}, d{x0, pr[k + 1].first, zBase + pr[k + 1].second};
        e.quad(a, b, c, d);
    }
}

void cyc(const Values &p, MeshOut &m)
{
    Emitter e{m};
    const int type = std::clamp(roundInt(p.number(P_Type)), 0, 3);
    const double H = std::max(1.0, p.number(P_Height)), C = std::max(1.0, p.number(P_CoCycHeight));
    const double E = std::max(1.0, p.number(P_ExtDistAdd)), Dd = std::max(1.0, p.number(P_ExtDepthDist));
    const double overlap = std::clamp(p.number(P_Overlap), 0.0, 200.0);
    const double W = std::max(0.0, p.number(P_cycWidth)), D = std::max(0.0, p.number(P_cycDepth));
    const double L1 = std::max(0.0, p.number(P_cycSideOne)), L2 = std::max(0.0, p.number(P_cycSideTwo));
    const double alpha = radians(std::clamp(p.number(P_openingAngle), -180.0, 180.0));
    const double alphaL = radians(std::clamp(p.number(P_openingAngleLeft), -180.0, 180.0)), alphaR = radians(std::clamp(p.number(P_openingAngleRight), -180.0, 180.0));
    const bool right = roundInt(p.number(P_Direction)) == 1;
    const int ground = std::clamp(roundInt(p.number(P_Ground)), 0, 2);
    const double bw = std::max(0.0, p.number(P_backWidth));
    const double extraLeft = std::max(0.0, p.number(P_extraLeft)), extraRight = std::max(0.0, p.number(P_extraRight)), extraDepth = std::max(0.0, p.number(P_extraDepth));
    const double wallLeft = std::max(0.0, p.number(P_wallLeft)), wallRight = std::max(0.0, p.number(P_wallRight));
    const bool extraFloor = p.flag(P_extraFloor), drawCyc = p.flag(P_DrawCyc), drawCoCyc = p.flag(P_DrawCoCyc);

    if (type == 3) {
        // Test pattern: a flat 4 × 2 grid over x −10 … 85, y −35 … 10 [V].
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 4; ++i) {
                const double xa = -10 + 95.0 * i / 4, xb = -10 + 95.0 * (i + 1) / 4, ya = -35 + 45.0 * j / 2, yb = -35 + 45.0 * (j + 1) / 2;
                e.quad({xa, ya, 0}, {xb, ya, 0}, {xb, yb, 0}, {xa, yb, 0});
            }
        m.note = "Cyc test pattern: a plain grid (the original's pattern is not known)";
        return;
    }
    if (type == 0) {
        // Back wall: inner backdrop 8 quads; outer 8 quads + two side walls of 4 [V counts].
        const double eX = std::max(E, overlap), eY = std::max(C, overlap), eZ = std::max(Dd, overlap);
        if (drawCyc)
            backdrop(e, -W / 2, W / 2, D, H, 0);
        if (drawCoCyc) {
            const double ox = W / 2 + eX, oh = H + eY, od = D + eZ;
            backdrop(e, -ox, ox, od, oh, 0);
            for (const double sx : {-1.0, 1.0}) {
                const Vec3d a{sx * ox, 0, 0}, b{sx * ox, 0, od};
                e.wall(sx < 0 ? a : b, sx < 0 ? b : a, 0, oh, 4);
            }
        }
        m.note = "Cyc meshes approximate (boxes and counts as measured, PB4B§5)";
        return;
    }
    if (type == 1) {
        // One corner: wall one along +x (length cycSideOne), wall two from the origin at the
        // opening angle (length cycSideTwo); the outer part extends both by ExtDistAdd along their
        // directions and the height by CoCycHeight [V boxes]. Direction Right mirrors x.
        const double sx = right ? -1 : 1;
        const Vec3d dir2{std::cos(alpha), 0, std::sin(alpha)};
        auto M = [&](double x, double y, double z) { return Vec3d{sx * x, y, z}; };
        if (drawCyc) {
            const int slices1 = right ? 3 : 4; // the Right variant has one quad fewer [V]
            if (ground == 1) {
                e.wall(M(0, 0, 0), M(L1, 0, 0), 0, H, 4);
                e.wall(M(0, 0, 0), M(dir2.x * L2, 0, dir2.z * L2), 0, H, 4);
                // A rounded fillet along both wall feet (17 × 3 quads) and a 19-triangle floor fan.
                const double rc = std::min({L1, L2, H}) / 8;
                for (int i = 0; i < 17; ++i) {
                    const double f0 = double(i) / 17, f1 = double(i + 1) / 17;
                    for (int k = 0; k < 3; ++k) {
                        const double a0 = Pi / 2 * k / 3, a1 = Pi / 2 * (k + 1) / 3;
                        auto pt = [&](double f, double a) {
                            // Along wall one for the first half, along wall two for the second.
                            const bool one = f < 0.5;
                            const double g = one ? f * 2 : (f - 0.5) * 2;
                            const Vec3d base = one ? Vec3d{L1 * (1 - g), 0, 0} : Vec3d{dir2.x * L2 * g, 0, dir2.z * L2 * g};
                            const Vec3d in = one ? Vec3d{0, 0, 1} : Vec3d{dir2.z, 0, -dir2.x};
                            return M(base.x + in.x * rc * (1 - std::sin(a)), rc * (1 - std::cos(a)), base.z + in.z * rc * (1 - std::sin(a)));
                        };
                        e.quad(pt(f0, a0), pt(f1, a0), pt(f1, a1), pt(f0, a1));
                    }
                }
                for (int i = 0; i < 19; ++i) {
                    const double a0 = alpha * i / 19, a1 = alpha * (i + 1) / 19, r = std::min(L1, L2);
                    e.tri(M(0, 0, 0), M(r * std::cos(a0), 0, r * std::sin(a0)), M(r * std::cos(a1), 0, r * std::sin(a1)));
                }
            } else if (ground == 2) {
                e.wall(M(0, 0, 0), M(L1, 0, 0), 0, H, 2);
                e.wall(M(0, 0, 0), M(dir2.x * L2, 0, dir2.z * L2), 0, H, 2);
                e.quad(M(0, 0, 0), M(L1, 0, 0), M((L1 + dir2.x * L2) / 2, 0, dir2.z * L2 / 2), M(dir2.x * L2, 0, dir2.z * L2));
                e.tri(M(0, 0, 0), M(L1 / 2, 0, 0), M(dir2.x * L2 / 2, 0, dir2.z * L2 / 2));
                e.tri(M(L1, 0, 0), M((L1 + dir2.x * L2) / 2, 0, dir2.z * L2 / 2), M(L1 / 2, 0, 0));
            } else {
                e.wall(M(0, 0, 0), M(L1, 0, 0), 0, H, slices1);
                e.wall(M(0, 0, 0), M(dir2.x * L2, 0, dir2.z * L2), 0, H, 4);
                e.quad(M(0, 0, 0), M(L1, 0, 0), M((L1 + dir2.x * L2) / 2, 0, dir2.z * L2 / 2), M(dir2.x * L2, 0, dir2.z * L2));
            }
        }
        if (drawCoCyc) {
            const double l1 = L1 + E, l2 = L2 + E, h = H + C;
            e.wall(M(0, 0, 0), M(l1, 0, 0), 0, h, 4);
            e.wall(M(0, 0, 0), M(dir2.x * l2, 0, dir2.z * l2), 0, h, 4);
            // The floor between the extended walls and a rim at the top, 4 quads each.
            for (int i = 0; i < 4; ++i) {
                const double f0 = double(i) / 4, f1 = double(i + 1) / 4;
                // Between the two walls (a kite inside their hull) and a rim along wall one.
                e.quad(M(l1 * f0, 0, 0), M(l1 * f1, 0, 0), M(dir2.x * l2 * f1, 0, dir2.z * l2 * f1), M(dir2.x * l2 * f0, 0, dir2.z * l2 * f0));
                e.quad(M(l1 * f0, h, 0), M(l1 * f1, h, 0), M(l1 * f1 * 0.9 + dir2.x * l2 * f1 * 0.1, h, dir2.z * l2 * f1 * 0.1), M(l1 * f0 * 0.9 + dir2.x * l2 * f0 * 0.1, h, dir2.z * l2 * f0 * 0.1));
            }
        }
        m.note = "Cyc meshes approximate (boxes and counts as measured, PB4B§5)";
        return;
    }
    // Two corners: a back wall of backWidth with corner walls of cycSideOne / cycSideTwo from its
    // ends at the left / right opening angles, straight side pieces wallLeft / wallRight along +z,
    // the outer part padded by ExtDistAdd around the corner walls' ends [V boxes].
    const Vec3d lStart{-bw / 2, 0, 0}, rStart{bw / 2, 0, 0};
    const Vec3d lEnd{-bw / 2 + std::cos(alphaL) * L1, 0, std::sin(alphaL) * L1}, rEnd{bw / 2 + std::cos(alphaR) * L2, 0, std::sin(alphaR) * L2};
    const double zMaxInner = std::max({0.0, lEnd.z, rEnd.z});
    if (drawCyc) {
        e.wall(lStart, rStart, 0, H, 5);
        e.wall(lStart, lEnd, 0, H, 5);
        e.wall(rStart, rEnd, 0, H, 5);
        e.wall({-bw / 2, 0, wallLeft}, lStart, 0, H, 4);
        e.wall(rStart, {bw / 2, 0, wallRight}, 0, H, 4);
        if (extraFloor)
            e.floor(-bw / 2, bw / 2, 0, std::max(zMaxInner, std::max(wallLeft, wallRight)), 0, 6);
        e.tri(lStart, rStart, {0, 0, zMaxInner / 2});
    }
    if (drawCoCyc) {
        const double h = H + C;
        const double xMin = lEnd.x - E, xMax = rEnd.x + E; // the corner walls' ends padded [V]
        const double zMax = zMaxInner + E + extraDepth, zBack = -overlap;
        e.wall({xMin, 0, zBack}, {xMax, 0, zBack}, 0, h, 6);
        e.wall({xMin, 0, zMax}, {xMin, 0, zBack}, 0, h, 6);
        e.wall({xMax, 0, zBack}, {xMax, 0, zMax}, 0, h, 6);
        if (extraFloor)
            e.floor(xMin, xMax, zBack, zMax, 0, 6);
        e.floor(xMin, xMax, zBack, zBack + (zMax - zBack) * 0.1, h, 6); // the rim
        e.wall({xMin, 0, zMax}, {xMin + (xMax - xMin) / 2, 0, zMax}, 0, h, 4);
        e.wall({xMin + (xMax - xMin) / 2, 0, zMax}, {xMax, 0, zMax}, 0, h, 4);
        e.tri({xMin, h, zBack}, {xMax, h, zBack}, {(xMin + xMax) / 2, h, zMax});
        if (extraLeft > 0)
            e.wall({xMin - extraLeft, 0, zBack}, {xMin, 0, zBack}, 0, h, 7);
        if (extraRight > 0)
            e.wall({xMax, 0, zBack}, {xMax + extraRight, 0, zBack}, 0, h, 5);
    }
    m.note = "Cyc meshes approximate (boxes and counts as measured, PB4B§5)";
}

} // namespace

class CycGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cyc.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cyc::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        cyc(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.cyc", OBC_VERSION(1, 0, 0), "Cyclotron geometry (virtual-studio cyclorama: back wall, corners, test pattern)", CycGeometry)
