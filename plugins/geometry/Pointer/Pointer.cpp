// The Pointer geometry plugin (specs/render/geometry-plugins.md RP§11), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "PointerParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Pointer;

namespace {

void pointer(const Values &p, MeshOut &m)
{
    const Pt p0{0, 0};
    const Pt p1{p.number(P_p1x), p.number(P_p1y)};
    const Pt p2{p.number(P_p2x), p.number(P_p2y)};
    const double thick = p.number(P_thick), arlen = p.number(P_arlen), arth = p.number(P_arth), cirad = p.number(P_cirad);
    const int ciseg = std::max(3, int(p.number(P_ciseg)));
    auto putv = [&](double x, double y) { m.add(vtx(x, y, 0, x / 160 + 0.5, y / 160 + 0.5)); };
    auto segment = [&](Pt a, Pt b) {
        const double dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy);
        const double nx = l > 0 ? -dy / l * thick / 2 : 0, ny = l > 0 ? dx / l * thick / 2 : 0;
        m.beginPrimitive(P::TriangleStrip);
        putv(a.x + nx, a.y + ny);
        putv(a.x - nx, a.y - ny);
        putv(b.x + nx, b.y + ny);
        putv(b.x - nx, b.y - ny);
        m.endPrimitive();
    };
    // Circle cap at the start, two segments, an arrow head beyond p2 [I: layout].
    m.beginPrimitive(P::TriangleFan);
    putv(p0.x, p0.y);
    for (int k = 0; k <= ciseg; ++k) {
        const double a = radians(360.0 * k / ciseg);
        putv(cirad * std::cos(a), cirad * std::sin(a));
    }
    m.endPrimitive();
    segment(p0, p1);
    segment(p1, p2);
    const double dx = p2.x - p1.x, dy = p2.y - p1.y, l = std::hypot(dx, dy);
    if (l > 0) {
        const double ux = dx / l, uy = dy / l;
        m.beginPrimitive(P::Triangles);
        putv(p2.x + ux * arlen, p2.y + uy * arlen);
        putv(p2.x - uy * arth, p2.y + ux * arth);
        putv(p2.x + uy * arth, p2.y - ux * arth);
        m.endPrimitive();
    }
    m.layoutKnown = false;
    m.note = "Pointer layout inferred";
}

} // namespace

class PointerGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Pointer.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Pointer::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        pointer(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.pointer", OBC_VERSION(1, 0, 0), "Pointer geometry", PointerGeometry)
