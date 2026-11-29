// The ControlDataAction template field (specs/plugins/c4.md PC4C§6): on every `input` SET the
// DataAction of the same container is re-bound: its FieldName becomes prefix + input + postfix (its
// Action untouched, nothing executed by the SET itself; without a DataAction nothing happens) [V].
// The DataAction then reacts to assignments of the new field. The input is stored without its end
// spaces (PC4C§1).
#include "ControlDataActionParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlDataAction;

namespace {

class ControlDataAction
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlDataAction.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlDataAction::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || m_busy || index != P_input)
            return;
        m_busy = true;
        const std::string raw(ctx.params().str(P_input));
        const std::string input = trim(raw);
        if (input != raw)
            ctx.setParamText(P_input, input);
        const obc::Params p = ctx.params();
        const std::string field = std::string(p.str(P_prefix)) + input + std::string(p.str(P_postfix));
        const OBCNode n = ctx.self();
        if (n.h && !executeCommand(ctx, handleOf(ctx, n) + "*FUNCTION*DataAction*FieldName SET " + field)) {
            const OBCInstance da = ctx.functionInstance(n, "DataAction");
            const obc::Host &h = obc::Host::get();
            const int32_t k = da.h ? h.params().param_index(h.scene().instance_class(ctx.raw(), da), obc::str("FieldName")) : -1;
            if (k >= 0)
                ctx.setParamTextOf(da, uint32_t(k), field);
        }
        m_busy = false;
    }

private:
    bool m_loaded = false;
    bool m_busy = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controldataaction", OBC_VERSION(1, 0, 0), "ControlDataAction (a template field that re-binds the container's DataAction)",
                  ControlDataAction)
