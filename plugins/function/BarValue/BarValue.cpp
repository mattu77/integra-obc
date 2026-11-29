// BarValue (Presenter; specs/plugins/b4n.md PB4N§11): one value for every Bar of the subtree (a render
// writer): each Bar (grandchildren included) gets `value` and `BarMax` (stored) and maps them [V]. The
// five triggers (Up / Down crossing of threshold<k> running command<k>) never fired in the measurement
// (PB4N-Q7) and `effectCounters` (the Counter plugins of the subtree) is [D]: both inert, reported
// approximate. Hidden stored pad0 … pad4 (PB4N§15).
#include "BarValueParams.h"
#include "../Bar/Presenter.h"

#include <vector>

using namespace obc::plugins::BarValue;

namespace {

class BarValue
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/BarValue.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::BarValue::params(); }

    void onLoad(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        for (uint32_t k = 0; k < 5; ++k)
            if (p.i(P_TriggerType0 + 4 * k) != 0) {
                ctx.approximate("BarValue: the threshold triggers are not run (PB4N-Q7)");
                break;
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
        for (const obc::presenter::Hit &b : bars) {
            if (obc::presenter::nearest(ctx, b.node, {"BarValues", "BarValue"}).h != self.h)
                continue;
            obc::presenter::setNumber(ctx, b.inst, "value", p.f(P_value));
            obc::presenter::setNumber(ctx, b.inst, "BarMax", p.f(P_BarMax));
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.barvalue", OBC_VERSION(1, 0, 0), "BarValue (Presenter: one value for the bars below)", BarValue)
