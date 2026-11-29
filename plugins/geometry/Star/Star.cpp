// The Star geometry plugin (specs/render/geometry-plugins.md RP§11), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "StarParams.h"

#include <utility>
#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Star;

namespace {

void star(const Values &p, MeshOut &m)
{
    const int tips = std::max(2, int(p.number(P_corners)));
    const double R = p.number(P_StarRadius);
    const double inner = R / std::max(0.0001, p.number(P_StarInnerFactor));
    const bool hole = p.flag(P_Hole);
    auto uv = [R](double x, double y) { return std::pair{x / (2 * R) + 0.5, y / (2 * R) + 0.5}; };
    if (!hole) {
        m.beginPrimitive(P::TriangleFan);
        m.add(vtx(0, 0, 0, 0.5, 0.5));
        for (int k = 0; k <= 2 * tips; ++k) {
            const double a = radians(180.0 * k / tips), rad = (k % 2) ? inner : R;
            const auto t = uv(rad * std::cos(a), rad * std::sin(a));
            m.add(vtx(rad * std::cos(a), rad * std::sin(a), 0, t.first, t.second));
        }
        m.endPrimitive();
        return;
    }
    // With a hole: a strip between the star and a smaller star, first tip on −x.
    const double hr = p.number(P_HoleRadius);
    const double hInner = hr / std::max(0.0001, p.number(P_HoleInnerFactor));
    m.beginPrimitive(P::TriangleStrip);
    for (int k = 0; k <= 2 * tips; ++k) {
        const double a = radians(180.0 + 180.0 * k / tips);
        for (double rad : {(k % 2) ? hInner : hr, (k % 2) ? inner : R}) { // counter-clockwise (PRX§1.5)
            const auto t = uv(rad * std::cos(a), rad * std::sin(a));
            m.add(vtx(rad * std::cos(a), rad * std::sin(a), 0, t.first, t.second));
        }
    }
    m.endPrimitive();
}

} // namespace

class StarGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Star.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Star::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        star(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.star", OBC_VERSION(1, 0, 0), "Star geometry", StarGeometry)
