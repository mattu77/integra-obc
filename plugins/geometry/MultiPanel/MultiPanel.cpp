// The MultiPanel geometry plugin (specs/plugins/b2-geometry.md PB2G§1): a
// video-wall panel of `segments` quads, bent into a half-ellipse (Geometry
// mode) or turned `angle` per segment (Segment mode). One triangle list, six
// vertices per segment [V]; UV and normals [I].
#include "MultiPanelParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::MultiPanel;

namespace {

void multiPanel(const Values &p, MeshOut &m)
{
    const bool segmentMode = roundInt(p.number(P_mode)) == 1;
    const double w = p.number(P_width), h = p.number(P_height);
    const double angle = radians(p.number(P_angle));
    const int s = std::max(1, roundInt(p.number(P_segments)));
    // Column points P_k in the xz plane.
    std::vector<Pt> col(size_t(s) + 1);
    if (segmentMode) {
        for (int k = 0; k < s; ++k)
            col[size_t(k) + 1] = {col[size_t(k)].x + w * std::cos(k * angle), col[size_t(k)].y + w * std::sin(k * angle)};
    } else {
        for (int k = 0; k <= s; ++k) {
            const double t = Pi * k / s;
            col[size_t(k)] = {-(w / 2) * std::cos(t), (w / 2) * std::sin(angle) * std::sin(t)};
        }
    }
    const double l = p.number(P_leftUV), r = p.number(P_rightUV), b = p.number(P_bottomUV), tp = p.number(P_topUV);
    const double cu = (l + r) / 2, cv = (b + tp) / 2;
    const double rot = radians(p.number(P_uvRotation)), cr = std::cos(rot), sr = std::sin(rot);
    auto uv = [&](int k, bool top) {
        const double u = l + (r - l) * k / s - cu, v = (top ? tp : b) - cv;
        return Pt{cu + u * cr - v * sr, cv + u * sr + v * cr};
    };
    m.builder().reserve(uint32_t(6 * s), 1);
    m.beginPrimitive(P::Triangles);
    for (int k = 0; k < s; ++k) {
        const Pt a = col[size_t(k)], c = col[size_t(k) + 1];
        const double dx = c.x - a.x, dz = c.y - a.y, len = std::hypot(dx, dz);
        const Vec3d n = len > 0 ? Vec3d{-dz / len, 0, dx / len} : Vec3d{0, 0, 1};
        auto put = [&](int kk, const Pt &q, bool top) {
            const Pt t = uv(kk, top);
            m.add(vtx(q.x, top ? h : 0, q.y, t.x, t.y, n));
        };
        put(k, a, false);
        put(k + 1, c, false);
        put(k + 1, c, true);
        put(k, a, false);
        put(k + 1, c, true);
        put(k, a, true);
    }
    m.endPrimitive();
}

} // namespace

class MultiPanelGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/MultiPanel.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::MultiPanel::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        multiPanel(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.multipanel", OBC_VERSION(1, 0, 0), "MultiPanel geometry (bent video-wall panel)", MultiPanelGeometry)
