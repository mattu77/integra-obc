// The ControlDatapool template field (specs/plugins/c4.md PC4C§2). Variable mode (`control` 0), on
// every `input` SET (the same value again too): with `scope` Global the value prefix + input +
// suffix (Image: `IMAGE*` in front unless it starts with it; every other type verbatim, Number
// unchecked and unclamped) is assigned to `dp_variable` (an element with an index) in the engine's
// field table — stored only when the field is registered, and only when this plugin's scene has a
// DataPool scene plugin (both by the host, PC4C§10) [V]. Local scope writes nothing visible; `copy`,
// `DPNodeType` change nothing with scalar fields [V]. Field Name mode (`control` 1): the input goes to
// the FieldName of the container's DataStructure (ControlObject's ON writes that location directly)
// [V for ON, I for a direct SET]. The input is stored without its end spaces (PC4C§1); a DataPool
// assignment does not change it; nothing is written at load or on another parameter's change [V].
#include "ControlDatapoolParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlDatapool;

namespace {

class ControlDatapool
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlDatapool.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlDatapool::params(); }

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
        if (p.i(P_control) == 1)
            fieldName(ctx, input);
        else if (p.i(P_scope) == 1)
            assign(ctx, p, input);
        m_busy = false;
    }

private:
    static void assign(obc::Context &ctx, const obc::Params &p, const std::string &input)
    {
        const std::string field = trim(p.str(P_dp_variable));
        if (field.empty())
            return;
        std::string value = std::string(p.str(P_prefix)) + input + std::string(p.str(P_suffix));
        if (p.i(P_action) == 2 && value.compare(0, 6, "IMAGE*") != 0)
            value = "IMAGE*" + value; // Image [V]
        ctx.setField(field, value);
    }
    static void fieldName(obc::Context &ctx, const std::string &input)
    {
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        if (executeCommand(ctx, handleOf(ctx, n) + "*FUNCTION*DataStructure*FieldName SET " + input))
            return;
        const OBCInstance ds = ctx.functionInstance(n, "DataStructure");
        const obc::Host &h = obc::Host::get();
        const int32_t k = ds.h ? h.params().param_index(h.scene().instance_class(ctx.raw(), ds), obc::str("FieldName")) : -1;
        if (k >= 0)
            ctx.setParamTextOf(ds, uint32_t(k), input);
    }

    bool m_loaded = false;
    bool m_busy = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controldatapool", OBC_VERSION(1, 0, 0), "ControlDatapool (a template field written to a DataPool field)", ControlDatapool)
