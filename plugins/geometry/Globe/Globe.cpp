// The Globe geometry (specs/plugins/b2-geometry.md PB2G§5) [D / I, approximate]: a UV sphere of
// radius GlobeRadius over longitude West … East and latitude South … North, `Tessellation`
// segments around and half as many in latitude, each subdivided SubTessellation times; y up,
// longitude 0 at +z; u = (lon − West)/(East − West), v = (lat − South)/(North − South). The
// hole rectangle and the Maps pyramid options are not modelled.
#include "GlobeParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::plugins::Globe;

class GlobeGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Globe.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Globe::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        const double r = p.number(P_GlobeRadius);
        const int sub = std::max(1, roundInt(p.number(P_SubTessellation)));
        const int around = std::max(3, roundInt(p.number(P_Tessellation))) * sub;
        const int rings = std::max(2, roundInt(p.number(P_Tessellation)) / 2) * sub;
        const double w = p.number(P_West), e = p.number(P_East), s = p.number(P_South), n = p.number(P_North);
        for (int j = 0; j < rings; ++j) {
            m.beginPrimitive(P::TriangleStrip);
            for (int i = 0; i <= around; ++i) {
                const double u = double(i) / around, lon = radians(w + (e - w) * u);
                for (int k = 1; k >= 0; --k) {
                    const double v = double(j + k) / rings, lat = radians(s + (n - s) * v);
                    const Vec3d d{std::cos(lat) * std::sin(lon), std::sin(lat), std::cos(lat) * std::cos(lon)};
                    m.add(vtx(r * d.x, r * d.y, r * d.z, u, v, d));
                }
            }
            m.endPrimitive();
        }
        m.note = "Globe: not installed in the recorded engine; sphere inferred (PB2G§5)";
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.globe", OBC_VERSION(1, 0, 0), "Globe geometry (approximate map sphere)", GlobeGeometry)
