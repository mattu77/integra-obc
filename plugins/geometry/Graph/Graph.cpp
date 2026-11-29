// The Graph geometry (specs/plugins/b4m.md PB4M§9): a polyline through (X_k, Y_k), k = 0 … N − 1 with
// N = 1 + the index of the last non-zero X (all X 0 or N = 1: nothing) [V], `lineWidth` thick
// (perpendicular to the segments, miter joins: the 51.9 peak of 0 0 / 50 50 / 100 20 [V]); the
// centre line is clipped to x ∈ [startX, endX] with the end interpolated [V]. A zero-length first
// segment draws nothing [V]. Lines going back in x are drawn; their join overshoot is approximate
// [I]. `width`, `height`, `3d` + `depth`, `StartEndInterpol`, `backside` and the vertex colours had
// no visible effect and are not modelled (PB4M-Q7).
#include "GraphParams.h"

#include <ChartKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::charts;
using namespace obc::plugins::Graph;

namespace {

class GraphGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Graph.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Graph::params(); }
    static OBCResult build(const obc::Params &p, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        int last = -1;
        for (int k = 0; k < 50; ++k)
            if (p.f(P_X0 + uint32_t(2 * k)) != 0)
                last = k;
        std::vector<Pt> pts;
        for (int k = 0; k <= last; ++k)
            pts.push_back({p.f(P_X0 + uint32_t(2 * k)), p.f(P_Y0 + uint32_t(2 * k))});
        if (pts.size() >= 2 && !(pts[0].x == pts[1].x && pts[0].y == pts[1].y)) {
            bool back = false;
            for (size_t k = 1; k < pts.size(); ++k)
                back = back || pts[k].x < pts[k - 1].x;
            if (back)
                m.note = "Graph: the joins of a line going back in x are approximate (PB4M§9)";
            const std::vector<Pt> line = clipX(pts, p.f(P_startX), p.f(P_endX));
            ribbon(m, line, std::max(0.0, p.f(P_lineWidth)), true, 0);
        }
        m.finish();
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.graph", OBC_VERSION(1, 0, 0), "Graph geometry (a polyline of up to 50 points)", GraphGeometry)
