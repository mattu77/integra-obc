// The Eclipse geometry plugin (specs/plugins/b4b.md PB4B§3): a flat elliptic ring sector
// in xy drawn as one triangle strip between the outer ellipse (OuterRadius1 × OuterRadius2)
// and the hole ellipse (InnerRadius1 × InnerRadius2) [V]. Segments n = floor(corners ·
// Angle / 360), vertices 2·(n + 1); the sweep starts at 90° − Rotation and goes clockwise
// over exactly `Angle` degrees; Angle 0 → nothing [V]. The hole ellipse is moved by
// −HoleOffX / −HoleOffY in x / y and +HoleOffZ in z while the outer ellipse stays at z 0
// [V]. UniformNormals: +z everywhere, else the strip's own normal (tilted by HoleOffZ) [I].
#include "EclipseParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::plugins::Eclipse;

namespace {

void eclipse(const Values &p, MeshOut &m)
{
    const int corners = std::clamp(roundInt(p.number(P_corners)), 3, 1000);
    const double ir1 = std::max(0.0, p.number(P_InnerRadius1)), ir2 = std::max(0.0, p.number(P_InnerRadius2));
    const double or1 = std::max(0.0, p.number(P_OuterRadius1)), or2 = std::max(0.0, p.number(P_OuterRadius2));
    const double hx = -p.number(P_HoleOffX), hy = -p.number(P_HoleOffY), hz = p.number(P_HoleOffZ);
    const double rotation = std::fmod(std::max(0.0, p.number(P_Rotation)), 360.0);
    const double angle = std::clamp(p.number(P_Angle), 0.0, 360.0);
    const bool uniform = p.flag(P_UniformNormals);
    const int n = int(std::floor(corners * angle / 360.0 + 1e-9));
    if (n <= 0)
        return;
    const double start = radians(90.0 - rotation);
    const double step = radians(angle) / n;
    Vec3d normal{0, 0, 1};
    if (!uniform) {
        // The strip's plane: the first outer point, its inner point and the next outer point.
        const Vec3d o0{or1 * std::cos(start), or2 * std::sin(start), 0}, i0{hx + ir1 * std::cos(start), hy + ir2 * std::sin(start), hz},
            o1{or1 * std::cos(start - step), or2 * std::sin(start - step), 0};
        const Vec3d e1{i0.x - o0.x, i0.y - o0.y, i0.z - o0.z}, e2{o1.x - o0.x, o1.y - o0.y, o1.z - o0.z};
        Vec3d c{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
        const double l = std::sqrt(c.x * c.x + c.y * c.y + c.z * c.z);
        if (l > 1e-9) {
            c = {c.x / l, c.y / l, c.z / l};
            if (c.z < 0)
                c = {-c.x, -c.y, -c.z};
            normal = c;
        }
    }
    m.builder().reserve(uint32_t(2 * (n + 1)), 1);
    m.beginPrimitive(P::TriangleStrip);
    for (int i = 0; i <= n; ++i) {
        const double a = start - step * i; // clockwise
        const double c = std::cos(a), s = std::sin(a);
        const double u = double(i) / n;
        m.add(vtx(or1 * c, or2 * s, 0, u, 1, normal));
        m.add(vtx(hx + ir1 * c, hy + ir2 * s, hz, u, 0, normal));
    }
    m.endPrimitive();
}

} // namespace

class EclipseGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Eclipse.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Eclipse::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        eclipse(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.eclipse", OBC_VERSION(1, 0, 0), "Eclipse geometry (elliptic ring sector with an offset hole)", EclipseGeometry)
