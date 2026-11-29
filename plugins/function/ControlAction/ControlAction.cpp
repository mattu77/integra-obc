// The ControlAction template field (specs/plugins/c4.md PC4C§4): on every `input` SET (direct or
// ControlObject `ON id SET v`; with on_value_change only when the value differs from the stored
// input) the `action` runs (ControlActionRun.h: Viz Command or ControlObject Command, split at ';',
// no substitution of the input) [V]. Changing action / action_method / description runs nothing,
// neither does a load [V]. The input is stored without its end spaces (the command line strips
// them, PC4C§1). A part that sets this plugin's input again is not run again (a per-instance
// re-entrancy guard, PC4C§11 [I]).
#include "ControlActionParams.h"
#include "ControlActionRun.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlAction;

namespace {

class ControlAction
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlAction.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlAction::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        m_last = trim(ctx.params().str(P_input));
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || m_busy || index != P_input)
            return;
        m_busy = true;
        const std::string raw(ctx.params().str(P_input));
        const std::string value = trim(raw);
        if (value != raw)
            ctx.setParamText(P_input, value);
        const bool same = value == m_last;
        m_last = value;
        const obc::Params p = ctx.params();
        if (!(p.b(P_on_value_change) && same))
            obc::plugins::ControlActionRun::run(ctx, p.str(P_action), p.i(P_action_method));
        m_busy = false;
    }

private:
    bool m_loaded = false;
    bool m_busy = false; // re-entrancy guard
    std::string m_last;  // the stored input before this SET (on_value_change)
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlaction", OBC_VERSION(1, 0, 0), "ControlAction (a template field that runs an action)", ControlAction)
