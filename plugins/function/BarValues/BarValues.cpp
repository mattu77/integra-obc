// BarValues (Presenter; specs/plugins/b4n.md PB4N§10): the values of up to 25 bars, a render writer
// [V]. Bar i = the i-th descendant carrying a Bar plugin (depth-first; containers without Bar skipped,
// grandchildren count), i < NumBars: Bar value = Bar_Value__(i+1)·Scale·a_i with the animation fraction
// a_i = clamp(Bar_Anim − i, 0, 1); Bar BarMax = BarMax (Auto_Max: the maximum of the first NumBars
// values), Bar BarMin = BarMin; bars ≥ NumBars get value 0; the Bars then map (PB4N§9) and the values
// are stored in their blocks. Bar_Anim reads back clamped to [0, NumBars] at its SET (a later NumBars
// change leaves it; GET after the add 1) [V].
#include "BarValuesParams.h"
#include "../Bar/Presenter.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace obc::plugins::BarValues;

namespace {

class BarValues
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/BarValues.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::BarValues::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || m_writing || index != P_Bar_Anim)
            return;
        const obc::Params p = ctx.params();
        const double n = double(p.i(P_NumBars));
        if (p.f(P_Bar_Anim) > n) { // clamped to [0, NumBars] at the SET [V]
            m_writing = true;
            const std::string_view where = ctx.instanceLocation(ctx.instance());
            if (where.empty() || !obc::datakit::executeCommand(ctx, std::string(where) + "*Bar_Anim SET " + obc::vdt::num(n)))
                ctx.setParam(P_Bar_Anim, n);
            m_writing = false;
        }
    }
    void execute(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        const OBCNode self = ctx.self();
        if (!self.h)
            return;
        std::vector<obc::presenter::Hit> bars;
        obc::presenter::descendants(ctx, self, "Bar", bars);
        const long n = std::clamp<long>(p.i(P_NumBars), 1, 25);
        double max = p.f(P_BarMax);
        if (p.i(P_Auto_Max) == 1) {
            max = 0;
            for (long i = 0; i < n; ++i)
                max = i == 0 ? p.f(P_Bar_Value__1) : std::max(max, p.f(P_Bar_Value__1 + uint32_t(i)));
        }
        for (size_t i = 0; i < bars.size(); ++i) {
            if (obc::presenter::nearest(ctx, bars[i].node, {"BarValues", "BarValue"}).h != self.h)
                continue; // a nearer presenter drives it
            double v = 0;
            if (long(i) < n) {
                const double a = std::clamp(p.f(P_Bar_Anim) - double(i), 0.0, 1.0);
                v = p.f(P_Bar_Value__1 + uint32_t(i)) * p.f(P_Scale) * a;
            }
            obc::presenter::setNumber(ctx, bars[i].inst, "value", v);
            obc::presenter::setNumber(ctx, bars[i].inst, "BarMax", max);
            obc::presenter::setNumber(ctx, bars[i].inst, "BarMin", p.f(P_BarMin));
        }
    }

private:
    bool m_loaded = false;
    bool m_writing = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.barvalues", OBC_VERSION(1, 0, 0), "BarValues (Presenter: the values of up to 25 bars)", BarValues)
