// The Wall geometry plugin (specs/plugins/b4b.md PB4B§7): one vertical triangle strip along
// an elliptic arc in xz. θ ∈ [−angle/2, +angle/2], (x, z) = ((width/2)·sin θ,
// −(depth/2)·(cos θ − cos(angle/2))): the ends lie at z 0, the middle bulges towards −z
// (`front` mirrors it to +z). Segments n = max(3, floor(corners·angle/360)), vertices
// 2·(n + 1) [V]. y: Center ±height/2, Bottom 0 … height, Top −height … 0 (a negative height
// with Bottom gives −|h| … 0) [V]. Normals face the bulge side (−z, +z with `front`) [I].
#include "WallParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::plugins::Wall;

namespace {

void wall(const Values &p, MeshOut &m)
{
    const double height = p.number(P_height);
    const double width = std::max(0.0, p.number(P_width)), depth = std::max(0.0, p.number(P_depth));
    const double angle = std::clamp(p.number(P_angle), 0.0, 180.0);
    const int corners = std::clamp(roundInt(p.number(P_corners)), 3, 200);
    const int centre = roundInt(p.number(P_center));
    const bool front = p.flag(P_front);
    const int n = std::max(3, int(std::floor(corners * angle / 360.0 + 1e-9)));
    const double h = std::abs(height);
    const double y0 = centre == 0 ? -h / 2 : (centre == 2 ? -h : (height < 0 ? -h : 0)), y1 = y0 + h;
    const double half = radians(angle) / 2, c0 = std::cos(half);
    const double zs = front ? 1.0 : -1.0;
    m.builder().reserve(uint32_t(2 * (n + 1)), 1);
    m.beginPrimitive(P::TriangleStrip);
    for (int i = 0; i <= n; ++i) {
        const double t = -half + 2 * half * i / n;
        const double x = width / 2 * std::sin(t), z = zs * depth / 2 * (std::cos(t) - c0);
        // Normal of the elliptic arc (x = a sin t, z = zs·b·(cos t − cos half)) at t, outward
        // (towards the bulge side): (b sin t, zs·a cos t).
        Vec3d nrm{0, 0, zs};
        const double nx = depth / 2 * std::sin(t), nz = zs * width / 2 * std::cos(t);
        const double l = std::hypot(nx, nz);
        if (l > 1e-12)
            nrm = {nx / l, 0, nz / l};
        // Counter-clockwise seen from the bulge side (PRX§1.5).
        const double u = double(i) / n;
        const double ya = front ? y1 : y0, yb = front ? y0 : y1;
        m.add(vtx(x, ya, z, u, front ? 1 : 0, nrm));
        m.add(vtx(x, yb, z, u, front ? 0 : 1, nrm));
    }
    m.endPrimitive();
}

} // namespace

class WallGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Wall.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Wall::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        wall(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.wall", OBC_VERSION(1, 0, 0), "Wall geometry (vertical strip along an elliptic arc)", WallGeometry)
