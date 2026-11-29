// The Triangle geometry plugin (specs/render/geometry-plugins.md RP§11), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "TriangleParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Triangle;

namespace {

void triangle(const Values &p, MeshOut &m)
{
    const double x[3] = {p.number(P_x1), p.number(P_x2), p.number(P_x3)};
    const double y[3] = {p.number(P_y1), p.number(P_y2), p.number(P_y3)};
    m.beginPrimitive(P::Triangles);
    for (int i = 0; i < 3; ++i)
        m.add(vtx(x[i], y[i], 0, x[i] / 100 + 0.5, y[i] / 100 + 0.5));
    m.endPrimitive();
}

} // namespace

class TriangleGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Triangle.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Triangle::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        triangle(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.triangle", OBC_VERSION(1, 0, 0), "Triangle geometry", TriangleGeometry)
