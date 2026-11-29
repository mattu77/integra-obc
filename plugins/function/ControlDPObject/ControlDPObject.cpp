// The ControlDPObject template field (specs/plugins/c4.md PC4C§3). Adding it also adds a DataStructure
// to its container (the native interpreter does, as for the ControlObject a field needs). At the
// first `input` SET (not at a type / description / tableName SET) that DataStructure's empty
// FieldName becomes `DP_<n>_DataStructure` [V]; n counts the companions named in this process (the
// engine's numbers fit the DataStructure creation index, PC4C-Q4 [I]); a deleted DataStructure is not
// re-added [V]. COPY / LINK / VALUES had no observable DataPool effect with scalar fields and no `.dp`
// object types (PC4C-Q1): the input is stored only. Stored without its end spaces (PC4C§1).
#include "ControlDPObjectParams.h"

#include <DataKit.h>

#include <atomic>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlDPObject;

namespace {

std::atomic<int> g_named{0}; // companions named so far in this process

class ControlDPObject
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlDPObject.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlDPObject::params(); }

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
        nameCompanion(ctx);
        m_busy = false;
    }

private:
    // The companion's FieldName, named once (an empty one is named; a named one stays).
    static void nameCompanion(obc::Context &ctx)
    {
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        const std::string location = handleOf(ctx, n) + "*FUNCTION*DataStructure*FieldName";
        std::string current;
        if (executeCommand(ctx, location + " GET", &current)) {
            if (!isError(current) && trim(current).empty())
                executeCommand(ctx, location + " SET DP_" + std::to_string(++g_named) + "_DataStructure");
            return;
        }
        const OBCInstance ds = ctx.functionInstance(n, "DataStructure");
        const obc::Host &h = obc::Host::get();
        const int32_t k = ds.h ? h.params().param_index(h.scene().instance_class(ctx.raw(), ds), obc::str("FieldName")) : -1;
        if (k >= 0 && trim(ctx.paramsOf(ds).str(uint32_t(k))).empty())
            ctx.setParamTextOf(ds, uint32_t(k), "DP_" + std::to_string(++g_named) + "_DataStructure");
    }

    bool m_loaded = false;
    bool m_busy = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controldpobject", OBC_VERSION(1, 0, 0), "ControlDPObject (a template field for a DataPool object, with its DataStructure)",
                  ControlDPObject)
