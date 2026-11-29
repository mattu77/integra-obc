// The Ring geometry plugin (specs/render/geometry-plugins.md RP§4), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "RingParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Ring;

namespace {

void ring(const Values &p, MeshOut &m)
{
    const int corners = std::max(3, int(p.number(P_corners)));
    const double ri = p.number(P_InnerRadius), ro = p.number(P_OuterRadius);
    const double rotation = p.number(P_Rotation), angle = p.number(P_Angle);
    const int mode = int(p.number(P_Mode));
    m.reverseWinding = planarMirrored(mode);
    const int segments = std::max(1, roundInt(corners * angle / 360.0));
    const double start = 90.0 - rotation - angle; // RP§4: ends at the top for Rotation 0
    const double R = std::max(std::abs(ro), std::abs(ri));
    m.beginPrimitive(P::TriangleStrip);
    for (int k = 0; k <= segments; ++k) {
        const double a = radians(start + angle * k / segments);
        for (double r : {ri, ro}) {
            const double x = r * std::cos(a), y = r * std::sin(a);
            m.add(planar(x, y, x / (2 * R) + 0.5, y / (2 * R) + 0.5, mode));
        }
    }
    m.endPrimitive();
}

} // namespace

class RingGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Ring.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Ring::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        ring(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.ring", OBC_VERSION(1, 0, 0), "Ring geometry (an arc band)", RingGeometry)
