// The Torus geometry plugin (specs/render/geometry-plugins.md RP§10), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "TorusParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Torus;

namespace {

void torus(const Values &p, MeshOut &m)
{
    const int tess = std::max(3, int(p.number(P_Tesselation)));
    const int corners = std::max(3, int(p.number(P_Corners)));
    const double R = p.number(P_RadiusTorus), r = p.number(P_RadiusCross);
    auto putv = [&](int i, int j) {
        const double a = radians(360.0 * i / tess), b = radians(360.0 * j / corners);
        const Vec3d n{std::cos(b) * std::cos(a), std::cos(b) * std::sin(a), std::sin(b)};
        const double rr = R + r * std::cos(b);
        // u around the tube, v around the ring clockwise (geo_torus_*_t) [I].
        m.add(vtx(rr * std::cos(a), rr * std::sin(a), r * std::sin(b), 0.5 + double(j) / corners, 1.0 - double(i) / tess, n));
    };
    for (int i = 0; i < tess; ++i) {
        m.beginPrimitive(P::TriangleStrip);
        for (int j = 0; j <= corners; ++j) { // counter-clockwise seen from outside (PRX§1.5)
            putv(i, j);
            putv(i + 1, j);
        }
        m.endPrimitive();
    }
}

} // namespace

class TorusGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Torus.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Torus::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        torus(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.torus", OBC_VERSION(1, 0, 0), "Torus geometry", TorusGeometry)
