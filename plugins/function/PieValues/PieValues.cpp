// PieValues (Presenter; specs/plugins/b4n.md PB4N§12): the values of up to 20 pie slices, a render
// writer [V]. Slices = the descendants carrying PieSlice, depth-first (a slice container without a
// geometry still counts and advances the angle). u_i = value_i·Scale·a_i, a_i = clamp(Slice − i, 0, 1);
// k = 360/(BarMax − BarMin) degrees per unit (not normalised by the sum); start_0 = MinVal·k, start_{i+1}
// = start_i + u_i·k, sweep_i = min(u_i·k, MaxVal·k − start_i). Written: the slice's Cylinder `rotation`
// = start_i, `angle` = sweep_i (the Cylinder clamps to [0, 360]); the PieSlice's hidden BarMin / BarMax
// (copied), value2 = u_i and value1 = the units before it (0 for slice 0 [V]; the others [I]); with the
// slice's Offset d its position d·(−sin θ, 0, cos θ), θ = start + sweep/2 (the cylinder lies in the xz
// plane); ControlText Integer / Float: the slice's first text child gets u_i (`%.0f` rounded half away
// / `%.2f`) at TextOfftse·(−sin θ, 0, cos θ); Formatted nothing [V]. The PieSlice ContFrom / ContTo
// mapping is open (PB4N-Q8): OBC adds ContFrom to the rotation [I].
#include "PieValuesParams.h"
#include "../Bar/Presenter.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::plugins::PieValues;

namespace {

constexpr double kPi = 3.14159265358979323846;

class PieValues
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/PieValues.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = "PieValues (Presenter): the values of up to 20 pie slices\n";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::PieValues::params(); }

    void execute(obc::Context &ctx)
    {
        namespace pr = obc::presenter;
        const obc::Params p = ctx.params();
        const OBCNode self = ctx.self();
        if (!self.h)
            return;
        std::vector<pr::Hit> slices;
        pr::descendants(ctx, self, "PieSlice", slices);
        const double range = p.f(P_BarMax) - p.f(P_BarMin);
        const double k = range != 0 ? 360.0 / range : 0.0;
        double start = p.f(P_MinVal) * k, units = 0;
        const double end = p.f(P_MaxVal) * k;
        for (size_t i = 0; i < slices.size(); ++i) {
            const pr::Hit &s = slices[i];
            const double a = std::clamp(p.f(P_Slice) - double(i), 0.0, 1.0);
            const double u = i < 20 ? p.f(P_value0 + uint32_t(i)) * p.f(P_Scale) * a : 0.0;
            const double sweep = std::max(0.0, std::min(u * k, end - start));
            const double from = pr::number(ctx, s.inst, "ContFrom", 0);
            const OBCGeometryInfo g = ctx.geometryInfo(s.node);
            if (g.source == OBC_GEOMETRY_PLUGIN && ctx.paramIndex(g.cls, "rotation") >= 0 && ctx.paramIndex(g.cls, "angle") >= 0) {
                ctx.setGeometryParam(s.node, "rotation", std::clamp(start + from, 0.0, 360.0));
                ctx.setGeometryParam(s.node, "angle", std::clamp(sweep, 0.0, 360.0)); // the Cylinder's range
            }
            pr::setNumber(ctx, s.inst, "BarMin", p.f(P_BarMin));
            pr::setNumber(ctx, s.inst, "BarMax", p.f(P_BarMax));
            pr::setNumber(ctx, s.inst, "value1", units);
            pr::setNumber(ctx, s.inst, "value2", u);
            const double theta = (start + sweep / 2) * kPi / 180.0;
            const double d = pr::number(ctx, s.inst, "Offset", 0);
            if (d != 0)
                ctx.setPosition(s.node, OBCVec3{-d * std::sin(theta), 0, d * std::cos(theta)});
            const long text = std::lround(pr::number(ctx, s.inst, "ControlText", 0));
            if (text == 1 || text == 2)
                for (uint32_t c = 0; c < ctx.childCount(s.node); ++c) {
                    const OBCNode t = ctx.child(s.node, c);
                    if (!ctx.hasText(t))
                        continue;
                    const std::string v = obc::datakit::fixedAway(u, text == 1 ? 0 : 2);
                    if (ctx.text(t) != v)
                        ctx.setText(t, v);
                    const double o = pr::number(ctx, s.inst, "TextOfftse", 0);
                    ctx.setPosition(t, OBCVec3{-o * std::sin(theta), 0, o * std::cos(theta)});
                    break;
                }
            start += u * k;
            units += u;
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.pievalues", OBC_VERSION(1, 0, 0), "PieValues (Presenter: the values of up to 20 pie slices)", PieValues)
