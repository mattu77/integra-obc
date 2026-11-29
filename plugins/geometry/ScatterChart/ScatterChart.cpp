// The ScatterChart geometry (specs/plugins/b4m.md PB4M§3, §10): no geometry of its own; a render
// writer (§10 [V]) that places copies of the `Container` template as children of the chart
// container, named `<template>_1 … _N` (the template itself stays where it is and is drawn): copy
// i at (x_i, y_i, 0) with x_i = DataX_i (SpecifyXValues, the default) or i·Width / (N − 1), then the
// X Fit (scale, AutoScale [0, max] → [Start, Stop]); y_i = DataY_i after the Y Fit (missing y = 0);
// HAlignment Center / Right subtract x_max / 2 / x_max; DataZPosition z = DataZ_i; DataZSizeX / Y /
// Z scale that axis by DataZ_i / max DataZ; TotalLength b with AnimateScaling XYZ scales the copy by
// clamp01(N·b/100 − i) (Y: the y scale only) [V]. FitWidth with Width W puts x at W/4 + x·W/4 /
// x_max [V one case; rule I]. CenterContainer changed nothing [V]. Copies beyond N are removed [I].
// UseChildContainer without a template (the original dropped the chart's children from the save,
// PB4M-Q9), AnimatePosition, RelativeLength / ConstSpeed and the animations are not modelled.
#include "ScatterChartParams.h"

#include <ChartKit.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace obc::geomkit;
using namespace obc::charts;
using namespace obc::plugins::ScatterChart;

namespace {

const FitIndex FitX{P_DataXFit, P_DataXScale, P_DataXOffset, P_DataXAutoScale, P_DataXDetectLimits, P_DataXStart, P_DataXStop};
const FitIndex FitY{P_DataYFit, P_DataYScale, P_DataYOffset, P_DataYAutoScale, P_DataYDetectLimits, P_DataYStart, P_DataYStop};
const FitIndex FitZ{P_DataZFit, P_DataZScale, P_DataZOffset, P_DataZAutoScale, P_DataZDetectLimits, P_DataZStart, P_DataZStop};

class ScatterChartGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ScatterChart.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ScatterChart::params(); }
    static OBCResult build(const obc::Params &, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        m.finish();
        return OBC_OK;
    }

    void onLoad(obc::Context &ctx) { writers(ctx); }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_AnimationProgress)
            return;
        writers(ctx);
    }

private:
    static void writers(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        const OBCNode self = ctx.self();
        const OBCNode tpl = ctx.containerParam(P_Container);
        if (!self.h || !tpl.h) {
            if (self.h && p.b(P_UseChildContainer))
                ctx.approximate("ScatterChart: UseChildContainer without a template is not modelled (PB4M-Q9)");
            return;
        }
        if (!ctx.hasTreeEdits())
            return;
        XY xy = xyPoints(p, P_DataX, P_DataY, P_DataDelim, P_NumberFormat, P_DecimalPoint, p.b(P_SpecifyXValues), FitX, FitY, p.f(P_Width), false);
        std::vector<Pt> &pts = xy.points;
        const size_t n = pts.size();
        double xmax = 0;
        for (const Pt &q : pts)
            xmax = std::max(xmax, q.x);
        if (p.b(P_FitWidth) && xmax > 0) {
            const double W = p.f(P_Width);
            for (Pt &q : pts)
                q.x = W / 4 + q.x * (W / 4) / xmax;
            xmax = W / 2;
        }
        const double shift = alignShift(int(p.i(P_HAlignment)), xmax);
        const bool custom = p.i(P_NumberFormat) == 1;
        const std::vector<double> z = applyFit(parseData(p.str(P_DataZ), p.str(P_DataDelim), custom, p.str(P_DecimalPoint)), fitOf(p, FitZ));
        double zmax = 0;
        for (double v : z)
            zmax = std::max(zmax, v);
        const std::string base(ctx.name(tpl));
        const double b = std::max(0.0, p.f(P_TotalLength));
        const int animScale = int(p.i(P_AnimateScaling));
        auto childNamed = [&](const std::string &name) {
            const uint32_t k = ctx.childCount(self);
            for (uint32_t i = 0; i < k; ++i)
                if (ctx.name(ctx.child(self, i)) == name)
                    return ctx.child(self, i);
            return OBCNode{0};
        };
        for (size_t i = 0; i < n; ++i) {
            const std::string name = base + "_" + std::to_string(i + 1);
            OBCNode c = childNamed(name);
            if (!c.h) {
                c = ctx.copyNode(tpl, self, ctx.childCount(self));
                if (!c.h)
                    return;
                ctx.setName(c, name);
            }
            ctx.setActive(c, true);
            const double zi = i < z.size() ? z[i] : 0.0;
            ctx.setPosition(c, OBCVec3{pts[i].x + shift, pts[i].y, p.b(P_DataZPosition) ? zi : 0.0});
            OBCVec3 s{1, 1, 1};
            const double zs = zmax > 0 ? zi / zmax : 0.0;
            if (p.b(P_DataZSizeX))
                s.x = zs;
            if (p.b(P_DataZSizeY))
                s.y = zs;
            if (p.b(P_DataZSizeZ))
                s.z = zs;
            const double f = std::clamp(double(n) * b / 100 - double(i), 0.0, 1.0);
            if (animScale == 1)
                s = {s.x * f, s.y * f, s.z * f};
            else if (animScale == 2)
                s.y *= f;
            ctx.setScaling(c, s);
        }
        // Copies beyond the data are removed [I].
        for (size_t i = n + 1;; ++i) {
            const OBCNode c = childNamed(base + "_" + std::to_string(i));
            if (!c.h)
                break;
            ctx.removeNode(c);
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.scatterchart", OBC_VERSION(1, 0, 0), "ScatterChart geometry (copies of a template at the data points)", ScatterChartGeometry)
