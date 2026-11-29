// DataAction (specs/plugins/c4.md PC4C§6; PDP): a reader of FieldName that runs its Action on every
// assignment of the field (with ValChangeNotify only on a changed value; `ignore` mutes it): `$(F)`
// is replaced by the value of field F, the `;`-separated items are DataPool assignments, an item
// starting with `0 ` a command (DataKit runAction, as DataCondition's actions, PB4I§16) [V for the
// assignment form: `C44_DO=$(C44_DJ);` wrote DJ's value]. ControlDataAction re-binds it.
// B4k (specs/plugins/b4k.md PB4K§3): the shared action runner (DataKit runFieldAction) — the special
// variables, trimmed items and values, `0 ` commands executed synchronously, other numeric prefixes
// ignored, and a re-entrancy guard.
#include "DataActionParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataAction;

namespace {

class DataAction : public FieldReader<DataAction>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false; // a parameter change runs nothing

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataAction.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataAction::params(); }

    void apply(obc::Context &, std::string_view) {} // replaced by onData (the field name is needed)

    OBCResult onData(obc::Context &ctx, std::string_view field, std::string_view value, uint32_t flags)
    {
        const obc::Params p = ctx.params();
        if (p.b(P_ValChangeNotify) && !(flags & OBC_DATA_CHANGED))
            return OBC_OK;
        if (!p.b(P_ignore))
            runFieldAction(ctx, p.str(P_Action), field, value);
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataaction", OBC_VERSION(1, 0, 0), "DataAction (runs an action on every assignment of a data field)", DataAction)
