// The DataSwitch reader (specs/plugins/datapool.md PDP§4): the target's active flag.
// Default (1/0): "1" → active, anything else → inactive [V]; Show: active iff the value
// is `Value`; Hide: inactive iff it is [D].
#include "DataSwitchParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataSwitch;

namespace {

class DataSwitch : public Reader<DataSwitch>
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataSwitch.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataSwitch::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const std::string v = trim(value);
        bool on = false;
        switch (p.i(P_ValueRole)) {
        case 1: on = v == trim(p.str(P_Value)); break;
        case 2: on = v != trim(p.str(P_Value)); break;
        default: on = v == "1"; break;
        }
        const OBCNode t = target(ctx);
        if (t.h)
            ctx.setActive(t, on);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataswitch", OBC_VERSION(1, 0, 0), "DataSwitch (a data field into the active flag)", DataSwitch)
