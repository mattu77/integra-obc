// The ControlCondition template field (specs/plugins/c2.md PC2§3): `input` is the value
// (ControlObject `ON id SET v` writes it). On every input SET (the same value again fires
// again) and on every other parameter change the condition is evaluated (PC2§3.3) and, with
// action_method Viz Command, the action (true) or the else action (false, use_else_action) runs:
// split at ';', each command sent to the owning interpreter as is, a leading "0 " stripped;
// answers and errors are dropped [V]. ControlObject Command actions run in ControlObject, only
// for an input that arrived through it (PC2§3.4, ControlConditionRule.h). Self-triggering
// actions stop silently below a nesting depth of 8 [I].
#include "ControlConditionParams.h"
#include "ControlConditionRule.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlCondition;

namespace {

thread_local int g_depth = 0; // nested evaluations (an action that SETs a condition again)

class ControlCondition
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlCondition.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlCondition::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t)
    {
        const obc::Params p = ctx.params();
        if (!m_loaded || p.i(P_action_method) != 0 || g_depth >= 8)
            return;
        const Outcome o = evaluate(p.i(P_format), p.i(P_condition), p.str(P_input), p.str(P_arguments), p.b(P_use_else_action));
        if (o == Outcome::None)
            return;
        const std::string action(o == Outcome::Action ? p.str(P_action) : p.str(P_else_action));
        ++g_depth;
        for (std::string c : commands(action)) {
            if (c.compare(0, 2, "0 ") == 0)
                c.erase(0, 2); // the guide's prefix form [V]
            executeCommand(ctx, c);
        }
        --g_depth;
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlcondition", OBC_VERSION(1, 0, 0), "ControlCondition (a template field that runs commands on a condition)",
                  ControlCondition)
