// The Cycloid geometry plugin (specs/plugins/b4b.md PB4B§4): a flat epi- or hypocycloid
// outline in xy. Outer radius R = 50, k = `radius` (Petals) cusps, rolling radius r = R/k,
// pen distance d = r·(1 − 3·factor/50) clamped at −r [V, k 3]; the hypocycloid takes k 1 and
// 2 as 3 [V]. `corners` samples over t ∈ [0, 2π), the first at the +x cusp; a triangle fan
// (centre + corners + closing point, corners + 2 vertices) [V]. `slice`: the visible fraction
// min(1, |slice − 180| / 180) of the curve from t = 0, the points re-spaced over it [V].
// `hole`: a strip between the outline and an inner cycloid (2·(corners + 1) vertices [V]) of
// radius R·(1 − cradius/100) whose pen distance follows `ifactor` like `factor` [I].
#include "CycloidParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Cycloid;

namespace {

Pt curve(bool epi, double R, int k, double factor, double t)
{
    const double r = R / k;
    const double d = std::max(-r, r * (1 - 3 * factor / 50));
    if (epi) {
        const double q = (R + r) / r;
        return {(R + r) * std::cos(t) - d * std::cos(q * t), (R + r) * std::sin(t) - d * std::sin(q * t)};
    }
    const double q = (R - r) / r;
    return {(R - r) * std::cos(t) + d * std::cos(q * t), (R - r) * std::sin(t) - d * std::sin(q * t)};
}

void cycloid(const Values &p, MeshOut &m)
{
    const bool epi = roundInt(p.number(P_geometryType)) == 0;
    const int corners = std::clamp(roundInt(p.number(P_corners)), 3, 300);
    const bool hole = p.flag(P_hole);
    const int cradius = std::clamp(roundInt(p.number(P_cradius)), 1, 49);
    const double factor = std::clamp(p.number(P_factor), 0.0, 100.0), ifactor = std::clamp(p.number(P_ifactor), 0.0, 100.0);
    int k = std::clamp(roundInt(p.number(P_radius)), 1, 100);
    if (!epi && k < 3)
        k = 3;
    const double slice = std::clamp(p.number(P_slice), 0.0, 720.0);
    const double visible = std::min(1.0, std::abs(slice - 180) / 180);
    const double R = 50;
    std::vector<double> ts(static_cast<size_t>(corners), 0.0);
    for (int i = 0; i < corners; ++i)
        ts[size_t(i)] = 2 * Pi * visible * i / corners; // [V] slice 10 / 90 / 180 boxes
    auto outer = [&](double t) { return curve(epi, R, k, factor, t); };
    auto inner = [&](double t) { return curve(epi, R * (1 - cradius / 100.0), k, ifactor, t); };
    // Texture: the outline's extent maps to 0 … 1.
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    for (double t : ts) {
        const Pt q = outer(t);
        minX = std::min(minX, q.x);
        maxX = std::max(maxX, q.x);
        minY = std::min(minY, q.y);
        maxY = std::max(maxY, q.y);
    }
    auto uv = [&](const Pt &q, double &u, double &v) {
        u = maxX > minX ? (q.x - minX) / (maxX - minX) : 0.5;
        v = maxY > minY ? (q.y - minY) / (maxY - minY) : 0.5;
    };
    double u, v;
    if (hole) {
        m.builder().reserve(uint32_t(2 * (corners + 1)), 1);
        m.beginPrimitive(P::TriangleStrip);
        for (int i = 0; i <= corners; ++i) {
            const double t = ts[size_t(i % corners)];
            const Pt o = outer(t), q = inner(t);
            uv(q, u, v); // inner first: counter-clockwise (PRX§1.5)
            m.add(vtx(q.x, q.y, 0, u, v));
            uv(o, u, v);
            m.add(vtx(o.x, o.y, 0, u, v));
        }
        m.endPrimitive();
        return;
    }
    m.builder().reserve(uint32_t(corners + 2), 1);
    m.beginPrimitive(P::TriangleFan);
    m.add(vtx(0, 0, 0, maxX > minX ? -minX / (maxX - minX) : 0.5, maxY > minY ? -minY / (maxY - minY) : 0.5));
    for (int i = 0; i <= corners; ++i) {
        const Pt q = outer(ts[size_t(i % corners)]);
        uv(q, u, v);
        m.add(vtx(q.x, q.y, 0, u, v));
    }
    m.endPrimitive();
}

} // namespace

class CycloidGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cycloid.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cycloid::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        cycloid(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.cycloid", OBC_VERSION(1, 0, 0), "Cycloid geometry (epi- / hypocycloid outline, optional hole)", CycloidGeometry)
