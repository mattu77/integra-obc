// The Cylinder geometry plugin (specs/render/geometry-plugins.md RP§7), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "CylinderParams.h"

#include <CylinderBody.h>
#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Cylinder;

namespace {

void buildCylinder(const Values &p, MeshOut &m)
{
    CylinderInput i;
    i.height = p.number(P_height);
    i.diameter = p.number(P_diameter);
    i.rotation = p.number(P_rotation);
    i.angle = p.number(P_angle);
    i.corners = p.number(P_corners);
    i.hole = p.number(P_hole);
    i.center = p.number(P_center);
    i.bevel = p.number(P_bevel);
    i.showTop = p.flag(P_show_top);
    i.showBottom = p.flag(P_show_bottom);
    i.innerBevel = p.flag(P_inner_bevel);
    cylinder(i, false, m);
}

} // namespace

class CylinderGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cylinder.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cylinder::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        buildCylinder(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.cylinder", OBC_VERSION(1, 0, 0), "Cylinder geometry (open, with a hole)", CylinderGeometry)
