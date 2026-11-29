// The ControlActionTable template field (specs/plugins/c4.md PC4C§5): on every `input` SET (gated by
// on_value_change as ControlAction) every row 1 … 10 whose `value_i` equals the input exactly
// (case-sensitive, also an empty value; the value as it arrived, before the end spaces are
// stripped: " a" matches no row `a` [V]) runs `action_i`, all matching rows in row order; without a
// matching row `default_action` runs; a matching row with an empty action still suppresses it [V].
// Actions as ControlAction (ControlActionRun.h); a part that sets this input again is not run again
// (PC4C§11 [I]).
#include "ControlActionTableParams.h"
#include "../ControlAction/ControlActionRun.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlActionTable;

namespace {

class ControlActionTable
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlActionTable.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlActionTable::params(); }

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
        if (!(p.b(P_on_value_change) && same)) {
            const long method = p.i(P_action_method);
            std::vector<std::string> actions;
            for (uint32_t row = 0; row < 10; ++row)
                if (p.str(P_value_1 + 2 * row) == raw)
                    actions.emplace_back(p.str(P_action_1 + 2 * row));
            if (actions.empty())
                actions.emplace_back(p.str(P_default_action));
            for (const std::string &a : actions)
                obc::plugins::ControlActionRun::run(ctx, a, method);
        }
        m_busy = false;
    }

private:
    bool m_loaded = false;
    bool m_busy = false; // re-entrancy guard
    std::string m_last;  // the stored input before this SET (on_value_change)
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlactiontable", OBC_VERSION(1, 0, 0), "ControlActionTable (a template field that runs the actions of the matching rows)",
                  ControlActionTable)
