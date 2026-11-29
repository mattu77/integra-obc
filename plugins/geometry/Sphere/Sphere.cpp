// The Sphere geometry plugin (specs/render/geometry-plugins.md RP§8), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "SphereParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Sphere;

namespace {

void sphere(const Values &p, MeshOut &m)
{
    const int n = std::clamp(int(p.number(P_tesselation)), 3, 360);
    const double rotation = p.number(P_rotation_lon);
    const double open = std::clamp(p.number(P_angle_lon), 0.0, 360.0);
    const int texMode = int(p.number(P_texture));
    const double R = 50, span = 360.0 - open;
    // Longitude λ from +x towards +z (x = cos λ, z = sin λ), latitude θ from
    // the bottom pole; u around Y decreasing with λ (seam at −z, 0.5 at +z,
    // repeating), v bottom → top (RP§8; geo_sphere_t12_t, geo_sphere_open_t) [I].
    auto putv = [&](int j, int k) {
        const double th = radians(-90.0 + 180.0 * j / n);
        const double lam = radians(rotation + span * k / n);
        const Vec3d dir{std::cos(th) * std::cos(lam), std::sin(th), std::cos(th) * std::sin(lam)};
        double u = 0.75 - span * k / n / 360.0;
        if (texMode == 1) // Relative: the image once over the open part [?]
            u = 1.0 - double(k) / n;
        else if (texMode == 2) // Centred [?]
            u = 0.5 - (span * k / n - span / 2) / 360.0;
        m.add(vtx(R * dir.x, R * dir.y, R * dir.z, u, double(j) / n, dir));
    };
    // The strips run against λ: the quads' diagonals then match the
    // per-vertex lighting of the classic frames (m3_spec20, m3_l_spot) [I].
    for (int j = 0; j < n; ++j) {
        m.beginPrimitive(P::TriangleStrip);
        for (int k = n; k >= 0; --k) {
            putv(j + 1, k);
            putv(j, k);
        }
        m.endPrimitive();
    }
    if (open > 0) {
        m.layoutKnown = true;
        m.note = "Sphere open angle: texture modes inferred";
    }
}

} // namespace

class SphereGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Sphere.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Sphere::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        sphere(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.sphere", OBC_VERSION(1, 0, 0), "Sphere geometry", SphereGeometry)
