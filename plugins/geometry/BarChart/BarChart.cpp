// The BarChart geometry (specs/plugins/b4m.md PB4M§3, §4, §10): one box per value, n values v_i
// after the data pipeline (ChartKit, §3). Bar width w = BarWidth (Single Bar) or BarWidth / (n +
// (n − 1)·g) (Total), capped by BarMaxWidth; pitch w·(1 + g), g = BarGapRatio / 100; bar i spans
// x0 + i·pitch … + w with x0 from HAlignment, y 0 … v_i (negative bars downward; OriginSpread s
// moves them to s … s + v / −s + v … −s), the front face at z = 0 and the depth (BarDepth or w)
// toward −z [V]. OBC draws the front face only: the original's view under its perspective camera
// shows neither the sides nor the top at any depth (0 / 50 / 200) [V], so the depth faces are
// culled or absent there; OBC's renderer does not cull, and no measured view shows them (the depth
// is kept in the layout, Depth / BarDepth are stored) [I]. A zero bar draws nothing (DrawZero changed nothing visible [V]). Map +/− colours
// the bars ColorPositive / ColorNegative (vertex colours) [V]; the other maps draw white [I].
// Progress Start a / TotalLength b [V 14 cases]: Bars — bar i owns the window [Σ_{j<i}|v_j|,
// Σ_{j≤i}|v_j|] / Σ|v|·100 and is drawn to the fraction of it inside [a, b], cut from the top;
// Chart X — clipped to x ∈ [a, b]% of the chart width; Chart Y — heights × (b − a)/100.
// RelativeLength (only bar 0, height v_0·(b/100)² as measured) and ConstSpeed (equal windows)
// are approximate [I, PB4M-Q5]; DataXFit (offset shifts the bars, the scale model of PB4M-Q4: the
// pitch × scale, unchanged below 1) is [I]; Corners > 2 (rounded prisms), Bevel, tesselation and
// the value animation are not modelled [I]. TotalLength reads back at most 100 [V]; with DataXFit a
// DataXScale below 1 reads back 1 [V one case].
// Render writers (§10, §14): the hidden DataMin / DataMax (the parsed minimum / maximum) and, with
// PosContainer, child i at (bar centre x, drawn top + ContainerOffset (not mirrored for negative
// bars), 0) + (ContainerOffsetX, Y, Z), + half the child's height with ContainerSizeCompensation
// (Width [V]; Height the same [I]); CenterContainer moves the child's box centre there [I].
// B4n (specs/plugins/b4n.md PB4N§2): below a BarStackMgr on the parent container the bars of child i
// stand on the sum of the later sibling charts' (fitted) values (the last child is the bottom) and the
// stored DataMin / DataMax are the cumulative ones [V]; the class is therefore not a pure geometry
// (its mesh reads the siblings), and a change re-writes every sibling's cumulative limits.
#include "BarChartParams.h"

#include <ChartKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::charts;
using namespace obc::plugins::BarChart;

namespace {

struct Bar {
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0; // drawn
    double value = 0;                       // after the pipeline
    bool drawn = false;
};

struct Layout {
    std::vector<double> raw;
    std::vector<Bar> bars;
    double width = 0, depth = 0, total = 0;
    bool approximate = false;
};

std::vector<double> data(const obc::Params &p)
{
    return parseData(p.str(P_Data), p.str(P_DataDelim), p.i(P_NumberFormat) == 1, p.str(P_DecimalPoint));
}

Fit fitY(const obc::Params &p)
{
    Fit fy;
    fy.fit = p.b(P_DataFit);
    fy.scale = p.f(P_DataScale);
    fy.offset = p.f(P_DataOffset);
    fy.autoScale = p.b(P_DataAutoScale);
    fy.detect = p.b(P_DataDetectLimits);
    fy.start = p.f(P_DataStart);
    fy.stop = p.f(P_DataStop);
    return fy;
}

std::vector<double> stackValues(const obc::Params &p, bool fitted) { return fitted ? applyFit(data(p), fitY(p)) : data(p); }

Layout layout(const obc::Params &p, const Stack *stack = nullptr)
{
    Layout L;
    L.raw = data(p);
    Fit fy;
    fy.fit = p.b(P_DataFit);
    fy.scale = p.f(P_DataScale);
    fy.offset = p.f(P_DataOffset);
    fy.autoScale = p.b(P_DataAutoScale);
    fy.detect = p.b(P_DataDetectLimits);
    fy.start = p.f(P_DataStart);
    fy.stop = p.f(P_DataStop);
    const std::vector<double> v = applyFit(L.raw, fy);
    const size_t n = v.size();
    if (n == 0)
        return L;
    const double g = std::max(0.0, p.f(P_BarGapRatio)) / 100;
    double w = p.i(P_Width) == 1 ? p.f(P_BarWidth) / (double(n) + double(n - 1) * g) : p.f(P_BarWidth);
    w = std::max(0.0, std::min(w, p.f(P_BarMaxWidth)));
    double pitch = w * (1 + g);
    double xoff = 0;
    if (p.b(P_DataXFit)) {
        // PB4M-Q4 [I]: the offset shifts every bar [V]; a scale above 1 widens the pitch [V 2 → 175].
        xoff = p.f(P_DataXOffset);
        if (p.f(P_DataXScale) > 1) {
            pitch = pitch * p.f(P_DataXScale) + w * (p.f(P_DataXScale) - 1) / 2;
            L.approximate = true;
        }
    }
    L.width = w;
    L.total = double(n) * w + double(n - 1) * w * g;
    L.depth = p.i(P_Depth) == 1 ? std::max(0.0, p.f(P_BarDepth)) : w;
    const double x0 = alignShift(int(p.i(P_HAlignment)), L.total) + xoff;
    const double spread = p.f(P_OriginSpread);
    const double a = std::clamp(p.f(P_Start), 0.0, 100.0), b = std::clamp(p.f(P_TotalLength), 0.0, 100.0);
    const int mode = int(p.i(P_ProgressMode));
    double sum = 0;
    for (double x : v)
        sum += std::abs(x);
    double before = 0;
    L.bars.resize(n);
    for (size_t i = 0; i < n; ++i) {
        Bar &B = L.bars[i];
        B.value = v[i];
        B.x0 = x0 + double(i) * pitch;
        B.x1 = B.x0 + w;
        double frac = 1;
        if (p.b(P_RelativeLength)) {
            // [V 3 cases, rule ?] only bar 0, its height × (b/100)².
            frac = i == 0 ? (b / 100) * (b / 100) : 0;
            L.approximate = true;
        } else if (mode == 0) {
            double lo = 0, hi = 0;
            if (p.b(P_ConstSpeed)) { // [I] equal windows
                lo = 100.0 * double(i) / double(n);
                hi = 100.0 * double(i + 1) / double(n);
                L.approximate = true;
            } else if (sum > 0) {
                lo = before / sum * 100;
                hi = (before + std::abs(v[i])) / sum * 100;
            }
            frac = hi > lo ? std::max(0.0, std::min(b, hi) - std::max(a, lo)) / (hi - lo) : 0;
        } else if (mode == 2) {
            frac = std::max(0.0, b - a) / 100;
        }
        before += std::abs(v[i]);
        const double h = v[i] * frac;
        double base = v[i] >= 0 ? spread : -spread;
        if (stack && stack->managed) { // PB4N§2: on the sum of the charts below
            base = i < stack->base.size() ? stack->base[i] : 0.0;
            if (mode == 2) // Chart Y scales the whole stack [V]
                base *= std::max(0.0, b - a) / 100;
        }
        B.y0 = base;
        B.y1 = base + h;
        if (mode == 1) {
            // Chart X: clipped to [a, b]% of the chart width.
            const double c0 = x0 + a / 100 * L.total, c1 = x0 + b / 100 * L.total;
            B.x0 = std::max(B.x0, c0);
            B.x1 = std::min(B.x1, c1);
        }
        B.drawn = h != 0 && B.x1 > B.x0;
    }
    return L;
}

Rgba colorOf(const obc::Params &p, uint32_t i)
{
    const OBCColor c = p.color(i);
    return {c.r, c.g, c.b, c.a};
}

class BarChartGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/BarChart.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::BarChart::params(); }
    static OBCResult build(const obc::Params &p, obc::MeshBuilder &builder, obc::Context &ctx)
    {
        MeshOut m(builder);
        const Stack st = stackOf(ctx, ctx.self(), "BarStackMgr", Name, &stackValues);
        const Layout L = layout(p, &st);
        const int map = int(p.i(P_Map));
        const Rgba pos = colorOf(p, P_ColorPositive), neg = colorOf(p, P_ColorNegative);
        m.vertexColors = map == 3;
        for (const Bar &B : L.bars) {
            if (!B.drawn)
                continue;
            const Rgba *c = map == 3 ? (B.value >= 0 ? &pos : &neg) : nullptr;
            box(m, B.x0, B.x1, B.y0, B.y1, 0, 0, c); // the front face (see above)
        }
        if (L.approximate || p.i(P_Corners) > 2 || p.b(P_Bevel) || (map != 0 && map != 3))
            m.note = "BarChart: RelativeLength / ConstSpeed / DataX scale, rounded corners, bevel and the colour maps other than +/- are approximate (PB4M§4)";
        m.finish();
        return OBC_OK;
    }

    void onLoad(obc::Context &ctx) { writers(ctx); }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_DataMin || index == P_DataMax || index == P_AnimationProgress || index == P_ColorStorage || index == P_ColorOverrideStorage)
            return;
        const obc::Params p = ctx.params();
        if (index == P_TotalLength && p.f(P_TotalLength) > 100) { // reads back at most 100 [V]
            ctx.setParam(P_TotalLength, 100);
            return; // the SET above comes back here
        }
        // With DataXFit a DataXScale below 1 reads back 1 [V xfitscale05; the rule I].
        if ((index == P_DataXScale || index == P_DataXFit) && p.b(P_DataXFit) && p.f(P_DataXScale) < 1) {
            ctx.setParam(P_DataXScale, 1);
            return;
        }
        writers(ctx);
    }

private:
    static void writers(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        const Stack st = stackOf(ctx, ctx.self(), "BarStackMgr", Name, &stackValues);
        const Layout L = layout(p, &st);
        auto [lo, hi] = limits(L.raw);
        if (st.managed) {
            restack(ctx, ctx.self(), "BarStackMgr", Name, &stackValues);
            lo = st.cumMin;
            hi = st.cumMax;
        }
        if (p.f(P_DataMin) != lo)
            ctx.setParam(P_DataMin, lo);
        if (p.f(P_DataMax) != hi)
            ctx.setParam(P_DataMax, hi);
        if (!p.b(P_PosContainer))
            return;
        const OBCNode self = ctx.self();
        if (!self.h)
            return;
        const uint32_t kids = ctx.childCount(self);
        for (uint32_t i = 0; i < kids && i < L.bars.size(); ++i) {
            const OBCNode k = ctx.child(self, i);
            const Bar &B = L.bars[i];
            double x = (B.x0 + B.x1) / 2, y = B.y1 + p.f(P_ContainerOffset);
            if (!B.drawn)
                x = L.bars[i].x0 + L.width / 2, y = B.y0 + p.f(P_ContainerOffset);
            const OBCBox bx = ctx.box(k);
            if (p.i(P_ContainerSizeCompensation) != 0 && bx.valid)
                y += (bx.max[1] - bx.min[1]) / 2;
            if (p.b(P_CenterContainer) && bx.valid) {
                x -= (bx.min[0] + bx.max[0]) / 2;
                y -= (bx.min[1] + bx.max[1]) / 2;
            }
            ctx.setPosition(k, OBCVec3{x + p.f(P_ContainerOffsetX), y + p.f(P_ContainerOffsetY), p.f(P_ContainerOffsetZ)});
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.barchart", OBC_VERSION(1, 0, 0), "BarChart geometry (VisualDataTools bars from a data string)", BarChartGeometry)
