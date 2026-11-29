// The Arrow geometry plugin (specs/render/geometry-plugins.md RP§11), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "ArrowParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Arrow;

namespace {

void arrow(const Values &p, MeshOut &m)
{
    const Pt a{p.number(P_Point1X), p.number(P_Point1Y)};
    const Pt b{p.number(P_Point2X), p.number(P_Point2Y)};
    const double width = p.number(P_Width), headW = p.number(P_ArrowWidth), headL = p.number(P_ArrowLength);
    const bool head1 = p.number(P_Style1) != 0, head2 = p.number(P_Style2) != 0;
    const double len = std::hypot(b.x - a.x, b.y - a.y);
    const double ux = len > 0 ? (b.x - a.x) / len : 1, uy = len > 0 ? (b.y - a.y) / len : 0;
    // Shaft strip and one triangle per arrow head (10 vertices, 3 primitives) [I: layout].
    auto putv = [&](double s, double t) {
        const double x = a.x + ux * s - uy * t, y = a.y + uy * s + ux * t;
        m.add(vtx(x, y, 0, len > 0 ? s / len : 0, t / (2 * headW) + 0.5));
    };
    const double s0 = head1 ? headL : 0, s1 = len - (head2 ? headL : 0);
    m.beginPrimitive(P::TriangleStrip);
    putv(s0, width / 2);
    putv(s0, -width / 2);
    putv(s1, width / 2);
    putv(s1, -width / 2);
    m.endPrimitive();
    if (head1) {
        m.beginPrimitive(P::Triangles);
        putv(0, 0);
        putv(s0, -headW);
        putv(s0, headW);
        m.endPrimitive();
    }
    if (head2) {
        m.beginPrimitive(P::Triangles);
        putv(len, 0);
        putv(s1, headW);
        putv(s1, -headW);
        m.endPrimitive();
    }
}

} // namespace

class ArrowGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Arrow.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Arrow::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        arrow(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.arrow", OBC_VERSION(1, 0, 0), "Arrow geometry", ArrowGeometry)
