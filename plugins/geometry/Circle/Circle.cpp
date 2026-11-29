// The Circle geometry plugin (specs/render/geometry-plugins.md RP§3), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "CircleParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Circle;

namespace {

void circle(const Values &p, MeshOut &m)
{
    const double r = p.number(P_radius);
    const int corners = std::max(3, int(p.number(P_corners)));
    const int mode = int(p.number(P_Mode));
    m.reverseWinding = planarMirrored(mode);
    m.beginPrimitive(P::TriangleFan);
    m.add(planar(0, 0, 0.5, 0.5, mode));
    for (int k = 0; k <= corners; ++k) {
        const double a = radians(360.0 * k / corners);
        const double x = r * std::cos(a), y = r * std::sin(a);
        m.add(planar(x, y, x / (2 * r) + 0.5, y / (2 * r) + 0.5, mode));
    }
    m.endPrimitive();
}

} // namespace

class CircleGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Circle.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Circle::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        circle(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.circle", OBC_VERSION(1, 0, 0), "Circle geometry", CircleGeometry)
