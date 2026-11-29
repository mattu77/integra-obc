// The Cone geometry plugin (specs/render/geometry-plugins.md RP§9), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "ConeParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Cone;

namespace {

void cone(const Values &p, MeshOut &m)
{
    const int tess = std::max(1, int(p.number(P_Tesselation)));
    const double height = p.number(P_height), diameter = p.number(P_diameter);
    const int corners = std::max(3, int(p.number(P_corners)));
    const bool bottom = p.flag(P_show_bottom);
    const int center = int(p.number(P_center));
    const bool smooth = p.flag(P_smooth);
    const double R = diameter / 2;
    const double y0 = center == 1 ? 0 : (center == 2 ? -height : -height / 2), y1 = y0 + height;
    // 2·Tesselation side strips (652 vertices / 11 primitives for the default) [I].
    const int bands = 2 * tess;
    auto at = [](double rad, double ph, double y) { return Vec3d{rad * std::sin(ph), y, rad * std::cos(ph)}; };
    auto normalAt = [&](double ph) { return Vec3d{std::sin(ph), R / height, std::cos(ph)}.normalized(); };
    for (int b = 0; b < bands; ++b) {
        const double f0 = double(b) / bands, f1 = double(b + 1) / bands;
        m.beginPrimitive(P::TriangleStrip);
        for (int k = 0; k <= corners; ++k) {
            double ph = radians(360.0 * k / corners);
            Vec3d n = normalAt(ph);
            if (!smooth) // faceted: the normal of the face centre
                n = normalAt(radians(360.0 * (k == corners ? k - 0.5 : k + 0.5) / corners));
            const Vec3d pa = at(R * (1 - f1), ph, y0 + height * f1), pb = at(R * (1 - f0), ph, y0 + height * f0);
            m.add(vtx(pa.x, pa.y, pa.z, 0.5 + double(k) / corners, f1, n));
            m.add(vtx(pb.x, pb.y, pb.z, 0.5 + double(k) / corners, f0, n));
        }
        m.endPrimitive();
    }
    if (bottom) {
        m.beginPrimitive(P::TriangleFan);
        m.add(vtx(0, y0, 0, 0.5, 0.5, {0, -1, 0}));
        for (int j = 0; j <= corners; ++j) { // counter-clockwise seen from below (PRX§1.5)
            const int k = corners - j;
            const double ph = radians(360.0 * k / corners);
            const Vec3d pos = at(R, ph, y0);
            m.add(vtx(pos.x, pos.y, pos.z, pos.x / diameter + 0.5, pos.z / diameter + 0.5, {0, -1, 0}));
        }
        m.endPrimitive();
    }
    (void)y1;
    if (!smooth || p.flag(P_roundedTip)) {
        m.layoutKnown = false;
        m.note = "Cone faceted / rounded-tip layout not specified (R-P3)";
    }
}

} // namespace

class ConeGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cone.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cone::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        cone(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.cone", OBC_VERSION(1, 0, 0), "Cone geometry", ConeGeometry)
