// The Spring geometry plugin (specs/plugins/b4b.md PB4B§6): a helical tube rising along +y
// around the y axis. Helix radius DiameterTorus/2, tube radius DiameterCross/2, rise
// Gradient per turn, `Turns` turns, `Corners` path samples per turn starting at +x; path
// points P = Corners·Turns + 1 [V]. The tube is `Tesselation` strips of 2·P vertices; each
// cap a fan of Tesselation + 2 vertices [V]. The cross-section rings lie in the plane of the
// radial direction and the y axis (first sample outward; the measured z extents 59.9396 /
// 54.9446 and the Tesselation-3 y extent ±8.66 pin this) [V]; the caps are perpendicular to
// the analytic tangent [I] (the Turns-0 cap tilt 1.213 is not reproduced exactly). `center`:
// Bottom puts the start cross-section centre at y 0, Center halves the rise, Top ends at 0.
#include "SpringParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Spring;

namespace {

void spring(const Values &p, MeshOut &m)
{
    const int tess = std::clamp(roundInt(p.number(P_Tesselation)), 3, 200);
    const int corners = std::clamp(roundInt(p.number(P_Corners)), 3, 200);
    const double turns = std::clamp(p.number(P_Turns), 0.0, 100.0);
    const double gradient = std::clamp(p.number(P_Gradient), -100000.0, 100000.0);
    const double R = std::max(0.0, p.number(P_DiameterTorus)) / 2, rho = std::max(0.0, p.number(P_DiameterCross)) / 2;
    const bool bottom = p.flag(P_Bottom), top = p.flag(P_Top);
    const int centre = roundInt(p.number(P_center));
    const int P = int(std::floor(corners * turns + 1e-9)) + 1;
    const double rise = turns * gradient;
    const double y0 = centre == 0 ? -rise / 2 : (centre == 2 ? -rise : 0);
    const double dAng = 2 * Pi / corners, dY = gradient / corners;
    auto centreAt = [&](int i) { return Vec3d{R * std::cos(dAng * i), y0 + dY * i, R * std::sin(dAng * i)}; };
    // With no torus diameter the rings collapse onto the axis (x, z extent 0 [V]).
    auto radial = [&](int i) { return R > 0 ? Vec3d{std::cos(dAng * i), 0, std::sin(dAng * i)} : Vec3d{0, 0, 0}; };
    // Ring point j of the section at path point i: outward radial, then up (vertical ring plane).
    auto ring = [&](int i, int j) {
        const double a = 2 * Pi * j / tess;
        const Vec3d c = centreAt(i), n = radial(i);
        const double cs = std::cos(a), sn = std::sin(a);
        const Vec3d nrm{n.x * cs, sn, n.z * cs};
        return std::pair<Vec3d, Vec3d>{{c.x + rho * nrm.x, c.y + rho * nrm.y, c.z + rho * nrm.z}, nrm};
    };
    const uint32_t tubeVerts = P >= 2 ? uint32_t(2 * tess * P) : 0u;
    m.builder().reserve(tubeVerts + uint32_t((tess + 2) * ((bottom ? 1 : 0) + (top ? 1 : 0))), uint32_t((P >= 2 ? tess : 0) + (bottom ? 1 : 0) + (top ? 1 : 0)));
    if (P >= 2) {
        for (int j = 0; j < tess; ++j) {
            m.beginPrimitive(P::TriangleStrip);
            for (int i = 0; i < P; ++i) {
                const auto a = ring(i, j), b = ring(i, j + 1);
                const double u = double(i) / (P - 1);
                m.add(vtx(a.first.x, a.first.y, a.first.z, u, double(j) / tess, a.second));
                m.add(vtx(b.first.x, b.first.y, b.first.z, u, double(j + 1) / tess, b.second));
            }
            m.endPrimitive();
        }
    }
    // Caps: fans perpendicular to the analytic tangent at the path ends.
    auto cap = [&](int i, bool first) {
        const Vec3d c = centreAt(i);
        const double ang = dAng * i;
        Vec3d t{-R * std::sin(ang), gradient / (2 * Pi), R * std::cos(ang)};
        double l = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
        if (l < 1e-12) {
            t = {0, 1, 0};
            l = 1;
        }
        t = {t.x / l, t.y / l, t.z / l};
        if (first)
            t = {-t.x, -t.y, -t.z};
        // The radial direction made perpendicular to the tangent; the second axis completes the frame.
        Vec3d n = radial(i);
        const double d = n.x * t.x + n.y * t.y + n.z * t.z;
        n = {n.x - d * t.x, n.y - d * t.y, n.z - d * t.z};
        l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        n = l > 1e-12 ? Vec3d{n.x / l, n.y / l, n.z / l} : Vec3d{0, 0, 0};
        const Vec3d b{t.y * n.z - t.z * n.y, t.z * n.x - t.x * n.z, t.x * n.y - t.y * n.x};
        // Counter-clockwise seen from the cap's normal side (PRX§1.5): around b × n … n × b.
        const Vec3d nb{n.y * b.z - n.z * b.y, n.z * b.x - n.x * b.z, n.x * b.y - n.y * b.x};
        const bool forward = nb.x * t.x + nb.y * t.y + nb.z * t.z >= 0;
        m.beginPrimitive(P::TriangleFan);
        m.add(vtx(c.x, c.y, c.z, 0.5, 0.5, t));
        for (int j = 0; j <= tess; ++j) {
            const double a = 2 * Pi * (forward ? j : tess - j) / tess;
            const double cs = std::cos(a), sn = std::sin(a);
            m.add(vtx(c.x + rho * (n.x * cs + b.x * sn), c.y + rho * (n.y * cs + b.y * sn), c.z + rho * (n.z * cs + b.z * sn), 0.5 + cs / 2, 0.5 + sn / 2, t));
        }
        m.endPrimitive();
    };
    if (bottom)
        cap(0, true);
    if (top)
        cap(P - 1, false);
    if (P < 2)
        m.note = "Spring with no turns: caps only, their tilt approximate";
}

} // namespace

class SpringGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Spring.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Spring::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        spring(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.spring", OBC_VERSION(1, 0, 0), "Spring geometry (helical tube with caps)", SpringGeometry)
