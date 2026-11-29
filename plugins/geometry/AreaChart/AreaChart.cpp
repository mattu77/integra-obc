// The AreaChart geometry (specs/plugins/b4m.md PB4M§3, §6, §10): the filled region between y = 0
// and the polyline through (x_i, y_i), x over [0, Width] (Width Mode Total) or Width per value
// (Gap/Stair), DataX with SpecifyXValues, HAlignment as LineChart; the area splits at the zero
// crossings (−10, 10: two triangles meeting at x 25) [V]. Staircase: one step of the value's height
// per value (Width / n wide, or Width with Gap/Stair) [V boxes]; Spline / Constrained Spline:
// Catmull-Rom (TesselationWidth pieces in all) [I; peak 40.5 V]. Depth extrudes toward +z [V].
// Progress (Selection, Start / Stop): x inside the window [V Stop 50]. A single value draws
// nothing; DataYOriginOffset / DataYOffset need Fit [V]. Render writers: DataMin / DataMax of DataY
// and the Pos. Container placement (x_i, y_i + ContainerOffset, ContainerOffsetZ) [V]. Pointers,
// bevel and the animations are not modelled [D].
// B4n (specs/plugins/b4n.md PB4N§2): below a AreaStackMgr on the parent container the chart of child i
// is drawn on the sum of the later sibling charts' (fitted) Y values (the last child is the bottom):
// the area is the band between the base and base + v; the stored DataMin / DataMax are the cumulative ones [V]. Not a pure geometry
// (the mesh reads the siblings); a change re-writes every sibling's cumulative limits.
#include "AreaChartParams.h"

#include <ChartKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::charts;
using namespace obc::plugins::AreaChart;

namespace {

const FitIndex FitX{P_DataXFit, P_DataXScale, P_DataXOffset, P_DataXAutoScale, P_DataXDetectLimits, P_DataXStart, P_DataXStop};
const FitIndex FitY{P_DataYFit, P_DataYScale, P_DataYOffset, P_DataYAutoScale, P_DataYDetectLimits, P_DataYStart, P_DataYStop};

XY points(const obc::Params &p)
{
    XY r = xyPoints(p, P_DataX, P_DataY, P_DataDelim, P_NumberFormat, P_DecimalPoint, p.b(P_SpecifyXValues), FitX, FitY, p.f(P_Width), p.i(P_StairWidth) == 1);
    double T = 0;
    for (const Pt &q : r.points)
        T = std::max(T, q.x);
    const double shift = alignShift(int(p.i(P_HAlignment)), T);
    for (Pt &q : r.points)
        q.x += shift;
    return r;
}

std::vector<double> stackValues(const obc::Params &p, bool fitted)
{
    const XY xy = points(p);
    if (!fitted)
        return xy.rawY;
    std::vector<double> y;
    for (const Pt &q : xy.points)
        y.push_back(q.y);
    return y;
}

class AreaChartGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/AreaChart.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::AreaChart::params(); }
    static OBCResult build(const obc::Params &p, obc::MeshBuilder &builder, obc::Context &ctx)
    {
        MeshOut m(builder);
        const Stack st = stackOf(ctx, ctx.self(), "AreaStackMgr", Name, &stackValues);
        XY xy = points(p);
        std::vector<double> base;
        if (st.managed) {
            base = st.base;
            base.resize(xy.points.size(), 0.0);
        }
        if (st.managed && xy.points.size() >= 2) {
            // PB4N§2: the band between base and base + v (linear; the spline / staircase types and the
            // depth of a stacked area are not modelled [I]).
            std::vector<Pt> lower, upper;
            for (size_t j = 0; j < xy.points.size(); ++j) {
                lower.push_back({xy.points[j].x, base[j]});
                upper.push_back({xy.points[j].x, base[j] + xy.points[j].y});
            }
            const auto [w0, w1] = progressWindow(upper, int(p.i(P_Selection)), p.f(P_Start), p.f(P_Stop));
            band(m, clipX(lower, w0, w1), clipX(upper, w0, w1));
            if (p.i(P_Type) != 0 || p.f(P_Depth) > 0)
                m.note = "AreaChart: a stacked area is drawn linear and flat (PB4N§2 [I])";
            m.finish();
            return OBC_OK;
        }
        if (xy.points.size() >= 2) {
            std::vector<Pt> line = xy.points;
            const int type = int(p.i(P_Type));
            if (type == 2) {
                // Staircase: n steps over the chart width (or Width each with Gap/Stair).
                const size_t n = line.size();
                const double x0 = line.front().x;
                const double sw = p.i(P_StairWidth) == 1 ? p.f(P_Width) : p.f(P_Width) / double(n);
                std::vector<Pt> st;
                for (size_t i = 0; i < n; ++i) {
                    st.push_back({x0 + double(i) * sw, line[i].y});
                    st.push_back({x0 + double(i + 1) * sw, line[i].y});
                }
                line = st;
            } else if (type == 1 || type == 3) {
                line = spline(line, std::max(1, int(p.i(P_TesselationWidth)) / int(line.size() - 1)));
                m.note = "AreaChart: spline tesselation approximate (PB4M§6)";
            }
            const auto [w0, w1] = progressWindow(line, int(p.i(P_Selection)), p.f(P_Start), p.f(P_Stop));
            line = clipX(line, w0, w1);
            area(m, line, std::max(0.0, p.f(P_Depth)));
        }
        m.finish();
        return OBC_OK;
    }

    void onLoad(obc::Context &ctx) { writers(ctx); }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_DataMin || index == P_DataMax || index == P_AnimationProgress)
            return;
        writers(ctx);
    }

private:
    static void writers(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        const XY xy = points(p);
        auto [lo, hi] = limits(xy.rawY);
        if (const Stack st = stackOf(ctx, ctx.self(), "AreaStackMgr", Name, &stackValues); st.managed) {
            restack(ctx, ctx.self(), "AreaStackMgr", Name, &stackValues);
            lo = st.cumMin;
            hi = st.cumMax;
        }
        if (p.f(P_DataMin) != lo)
            ctx.setParam(P_DataMin, lo);
        if (p.f(P_DataMax) != hi)
            ctx.setParam(P_DataMax, hi);
        if (!p.b(P_PosContainer) || !ctx.self().h)
            return;
        const OBCNode self = ctx.self();
        const uint32_t kids = ctx.childCount(self);
        for (uint32_t i = 0; i < kids && i < xy.points.size(); ++i) {
            const OBCNode k = ctx.child(self, i);
            double x = xy.points[i].x, y = xy.points[i].y + p.f(P_ContainerOffset);
            const OBCBox bx = ctx.box(k);
            if (p.b(P_CenterContainer) && bx.valid) {
                x -= (bx.min[0] + bx.max[0]) / 2;
                y -= (bx.min[1] + bx.max[1]) / 2;
            }
            ctx.setPosition(k, OBCVec3{x, y, p.f(P_ContainerOffsetZ)});
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.areachart", OBC_VERSION(1, 0, 0), "AreaChart geometry (VisualDataTools filled area from a data string)", AreaChartGeometry)
