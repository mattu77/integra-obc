// DataStructure (specs/plugins/c4.md PC4C§3, §9; PDP§1): registers its FieldName as a structure
// field of the engine's field table (DATA v3, ABI 1.12): the field exists while the plugin does and
// reads as an empty structure (`S ={\n}` in DataOutput [V]); re-bound when FieldName changes.
// Distributing structure data to the container (`.dp` object types) is not modelled (PB4I-Q8,
// PC4C-Q1). The companion of ControlDPObject (named `DP_<n>_DataStructure`) and the location of
// ControlDatapool's Field Name mode.
// B4k (specs/plugins/b4k.md PB4K§9): every DataPool plugin in the container's subtree registers its
// field relative to the structure (`MS/a`, nested `MS/SS/b`); the host's field table does the scoping
// (LiveScene::dataScope) and prints the members (DataOutput `MS ={\n\tSS ={…}\n\ta= ;\n}`).
#include "DataStructureParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataStructure;

namespace {

class DataStructure
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataStructure.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataStructure::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        rebind(ctx);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (m_loaded && index == P_FieldName)
            rebind(ctx);
    }

private:
    void rebind(obc::Context &ctx)
    {
        const std::string field = trim(ctx.params().str(P_FieldName));
        if (field == m_field)
            return;
        if (!m_field.empty())
            ctx.unregisterField(m_field);
        m_field = field;
        if (!m_field.empty())
            ctx.registerField(m_field, OBC_DATA_STRUCTURE);
        if (ctx.params().b(P_UseConvTable))
            ctx.approximate("conversion tables (DP_ConvTable.csv) are not read");
    }

    bool m_loaded = false;
    std::string m_field;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datastructure", OBC_VERSION(1, 0, 0), "DataStructure (registers a DataPool structure field)", DataStructure)
