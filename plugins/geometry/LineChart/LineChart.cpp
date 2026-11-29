// The LineChart geometry (specs/plugins/b4m.md PB4M§3, §5, §10): the points x_i = i·Length/(n − 1)
// (Width Mode Total) or i·Length (Single Line), x_i = DataX_i with SpecifyXValues and DataX values,
// then the X Fit; y_i = DataY_i after the Y Fit; HAlignment shifts by −T/2 / −T [V]. A ribbon of
// thickness `Width` perpendicular to each segment (`Width` 0 or one value: nothing) [V]; the inner
// joins are offset by Width/2 along the averaged normal (Linear 10 40 10 peaks at 45 [V]),
// ConstWidth the miter join (47.4 measured, 47.8 modelled) unless Miter [V boxes; join geometry I].
// Spline / Constrained Spline: Catmull-Rom with TesselationLength pieces in all [I] (peak ≈ 45 [V]);
// TesselationLength 0 draws the first value's level only (the measured box) [I]. Depth extrudes
// toward +z (front at z = Depth) [V]. Progress (Selection Relative / Absolute / ID, Start / Stop):
// the line inside the x window with interpolated ends [V]. Render writers (§10, §14): DataMin /
// DataMax of DataY, and with PosContainer child i at (x_i, y_i + ContainerOffset, ContainerOffsetZ);
// ValueDependentPos subtracts the offset at points below the mean [V one case; rule I]. Pointers,
// Compare, bevel and the animations are not modelled [D].
// B4n (specs/plugins/b4n.md PB4N§2): below a LineStackMgr on the parent container the chart of child i
// is drawn on the sum of the later sibling charts' (fitted) Y values (the last child is the bottom):
// the ribbon runs through base + v; the stored DataMin / DataMax are the cumulative ones [V]. Not a pure geometry
// (the mesh reads the siblings); a change re-writes every sibling's cumulative limits.
#include "LineChartParams.h"

#include <ChartKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::charts;
using namespace obc::plugins::LineChart;

namespace {

const FitIndex FitX{P_DataXFit, P_DataXScale, P_DataXOffset, P_DataXAutoScale, P_DataXDetectLimits, P_DataXStart, P_DataXStop};
const FitIndex FitY{P_DataYFit, P_DataYScale, P_DataYOffset, P_DataYAutoScale, P_DataYDetectLimits, P_DataYStart, P_DataYStop};

XY points(const obc::Params &p)
{
    XY r = xyPoints(p, P_DataX, P_DataY, P_DataDelim, P_NumberFormat, P_DecimalPoint, p.b(P_SpecifyXValues), FitX, FitY, p.f(P_Length), p.i(P_LengthMode) == 1);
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

class LineChartGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/LineChart.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::LineChart::params(); }
    static OBCResult build(const obc::Params &p, obc::MeshBuilder &builder, obc::Context &ctx)
    {
        MeshOut m(builder);
        const Stack st = stackOf(ctx, ctx.self(), "LineStackMgr", Name, &stackValues);
        XY xy = points(p);
        std::vector<double> base;
        if (st.managed) {
            base = st.base;
            base.resize(xy.points.size(), 0.0);
            for (size_t j = 0; j < xy.points.size(); ++j)
                xy.points[j].y += base[j]; // through base + v (PB4N§2)
        }
        std::vector<Pt> line = xy.points;
        const int type = int(p.i(P_LineType));
        if (line.size() >= 2 && type != 0) {
            const int tess = int(p.i(P_TesselationLength));
            if (tess <= 0)
                line = {line.front(), Pt{line.back().x, line.front().y}}; // [I] the measured tess-0 box
            else
                line = spline(line, std::max(1, tess / int(line.size() - 1)));
            m.note = "LineChart: spline tesselation approximate (PB4M§5)";
        }
        if (line.size() >= 2) {
            const auto [x0, x1] = progressWindow(xy.points, int(p.i(P_Selection)), p.f(P_Start), p.f(P_Stop));
            line = clipX(line, x0, x1);
            ribbon(m, line, p.f(P_Width), p.b(P_ConstWidth) && !p.b(P_Miter), std::max(0.0, p.f(P_Depth)));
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
        if (const Stack st = stackOf(ctx, ctx.self(), "LineStackMgr", Name, &stackValues); st.managed) {
            restack(ctx, ctx.self(), "LineStackMgr", Name, &stackValues);
            lo = st.cumMin;
            hi = st.cumMax;
        }
        if (p.f(P_DataMin) != lo)
            ctx.setParam(P_DataMin, lo);
        if (p.f(P_DataMax) != hi)
            ctx.setParam(P_DataMax, hi);
        if (!p.b(P_PosContainer) || !ctx.self().h)
            return;
        double mean = 0;
        for (const Pt &q : xy.points)
            mean += q.y / double(xy.points.size());
        const OBCNode self = ctx.self();
        const uint32_t kids = ctx.childCount(self);
        for (uint32_t i = 0; i < kids && i < xy.points.size(); ++i) {
            const OBCNode k = ctx.child(self, i);
            const Pt &q = xy.points[i];
            double off = p.f(P_ContainerOffset);
            if (p.b(P_ValueDependentPos) && q.y < mean)
                off = -off;
            double x = q.x, y = q.y + off;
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

OBC_PLUGIN_MODULE("org.integra.obc.linechart", OBC_VERSION(1, 0, 0), "LineChart geometry (VisualDataTools line from a data string)", LineChartGeometry)
