// The ControlHideInRange template field (specs/plugins/c3.md PC3§3): on every `input` SET the
// input must be one complete decimal number (sign, digits, `.`, exponent; `4abc`, `3,9`, `0x4`, ""
// are rejected: ACTIVE keeps its value) [V]; in = input_min ≤ v ≤ input_max (inclusive; min > max:
// never in); ACTIVE = in for Show (visibility 1), !in for Hide [V]. `inf` / `nan` count as out of
// range (PC3-Q1 [I]). Changing visibility or the range applies nothing until the next input SET.
#include "ControlHideInRangeParams.h"
#include "ControlNumber.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlHideInRange;

namespace {

class ControlHideInRange
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlHideInRange.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlHideInRange::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index != P_input)
            return;
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        const obc::Params p = ctx.params();
        double v = 0;
        if (!obc::plugins::control3::decimal(p.str(P_input), &v) && !obc::plugins::control3::special(p.str(P_input), &v))
            return; // not a number: no change [V]
        const bool in = double(p.f(P_input_min)) <= v && v <= double(p.f(P_input_max));
        const bool show = p.i(P_visibility) == 1 ? in : !in;
        const char *active = show ? "1" : "0";
        if (!executeCommand(ctx, handleOf(ctx, n) + "*ACTIVE SET " + active))
            setProperty(ctx, n, "ACTIVE", active);
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlhideinrange", OBC_VERSION(1, 0, 0), "ControlHideInRange (shows or hides its container by an input range)", ControlHideInRange)
