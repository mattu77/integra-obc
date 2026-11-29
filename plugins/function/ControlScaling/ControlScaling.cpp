// The ControlScaling template field (specs/plugins/c3.md PC3§6): on every `input` SET the input
// must be one complete decimal number (`abc`, "", `1 2 3`, `3,5` write nothing) [V]; with
// input_min = input_max nothing is written; else s = scale_min + t·(scale_max − scale_min),
// t = (x − input_min)/(input_max − input_min), single precision and not clamped (`30` → 30.000002
// with the default map) [V]. s goes to the axes with control_<axis> on, the others keep theirs.
// With stop_kframe k and a key named k in the container's scaling channel the key's VALUE is
// written instead of the live scaling [V]. Parameter changes apply nothing until the next SET.
#include "ControlScalingParams.h"
#include "../ControlHideInRange/ControlNumber.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlScaling;

namespace {

class ControlScaling
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlScaling.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlScaling::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index != P_input)
            return;
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        const obc::Params p = ctx.params();
        double x = 0;
        if (!obc::plugins::control3::decimal(p.str(P_input), &x))
            return; // not a number: nothing is written [V]
        const float lo = float(p.f(P_input_min)), hi = float(p.f(P_input_max));
        if (lo == hi)
            return;
        const float t = (float(x) - lo) / (hi - lo);
        const float s = float(p.f(P_scale_min)) + t * (float(p.f(P_scale_max)) - float(p.f(P_scale_min)));
        const bool on[3] = {p.b(P_control_x), p.b(P_control_y), p.b(P_control_z)};
        const std::string key = trim(p.str(P_stop_kframe));
        // The stop key of that name (PC3§6 [V]); without one the live scaling.
        std::string location = handleOf(ctx, n) + "*TRANSFORMATION*SCALING";
        std::string reply;
        if (!key.empty() && executeCommand(ctx, location + "*ANIMATION*KEY*$" + key + "*VALUE GET", &reply) && !isError(reply)) {
            location += "*ANIMATION*KEY*$" + key + "*VALUE";
        } else if (!executeCommand(ctx, location + " GET", &reply)) {
            // A draw-only host: the live scaling.
            OBCTransform tr = ctx.transform(n, OBC_TF_SCALING);
            double *axes[3] = {&tr.scaling.x, &tr.scaling.y, &tr.scaling.z};
            for (int k = 0; k < 3; ++k)
                if (on[k])
                    *axes[k] = s;
            ctx.setTransform(n, OBC_TF_SCALING, tr);
            return;
        }
        double current[3] = {1, 1, 1};
        std::string_view rest = reply;
        for (double &c : current)
            if (!nextNumber(rest, &c))
                break;
        std::string value;
        for (int k = 0; k < 3; ++k)
            value += (k ? " " : "") + general(on[k] ? double(s) : current[k], 9);
        executeCommand(ctx, location + " SET " + value);
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlscaling", OBC_VERSION(1, 0, 0), "ControlScaling (a template field for a normalised scaling)", ControlScaling)
