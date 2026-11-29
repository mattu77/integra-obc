// The ControlKeyframe template field (specs/plugins/control.md PCT§3.3): an `input` SET writes
// the VALUE of the animation key named `keyframe` among its container's (control_parent: the
// parent's) channels: the unclamped linear map input_min … input_max → value_min … value_max of
// the input's leading number (no number: 0) [V]; only scalar keys are driven (a Position key
// stays, PCT-Q4); a `key_time` SET moves that key's TIME (seconds) [V]; an unknown key name
// changes nothing [V]. Through the owning interpreter (`#c*ANIMATION*KEY*$<name>*VALUE SET`),
// in a draw-only host through CMND.post_command (SK-Q21).
#include "ControlKeyframeParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlKeyframe;

namespace {

class ControlKeyframe
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlKeyframe.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlKeyframe::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || (index != P_input && index != P_key_time))
            return;
        const obc::Params p = ctx.params();
        const std::string key = trim(p.str(P_keyframe));
        const OBCNode n = p.b(P_control_parent) ? ctx.parent(ctx.self()) : ctx.self();
        if (key.empty() || !n.h)
            return;
        if (index == P_key_time) {
            double t = 0;
            if (parseNumber(p.str(P_key_time), &t))
                executeCommand(ctx, handleOf(ctx, n) + "*ANIMATION*KEY*$" + key + "*TIME SET " + general(t, 9));
            return;
        }
        double v = 0;
        if (!parseNumber(p.str(P_input), &v))
            v = 0; // a non-number writes 0 [V]
        v = mapValue(v, p.f(P_input_min), p.f(P_input_max), p.f(P_value_min), p.f(P_value_max), false);
        const std::string location = handleOf(ctx, n) + "*ANIMATION*KEY*$" + key + "*VALUE";
        std::string current;
        if (executeCommand(ctx, location + " GET", &current)) {
            // A scalar key answers one number; an unknown key an error (both: nothing written).
            if (isError(current) || current.find(' ') != std::string::npos)
                return;
            executeCommand(ctx, location + " SET " + general(v, 9));
            return;
        }
        setProperty(ctx, n, "ANIMATION*KEY*$" + key + "*VALUE", fixed(v, 6));
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlkeyframe", OBC_VERSION(1, 0, 0), "ControlKeyframe (a template field for a named keyframe)", ControlKeyframe)
