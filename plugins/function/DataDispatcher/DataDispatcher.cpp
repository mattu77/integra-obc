// DataDispatcher (specs/plugins/b4k.md PB4K§8): a reader whose meaning is not known (PB4K-Q4; probably distributes `.dp` object members to
// the parameters of the same name). Values, `name value`, `name=value`, `{…}` and structure fields changed no
// geometry or function parameter, also on children [V]: stored, registered (relative inside a
// DataStructure, PB4K§9), inert.
#include "DataDispatcherParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataDispatcher;

namespace {

class DataDispatcher : public FieldReader<DataDispatcher>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataDispatcher.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataDispatcher::params(); }

    void apply(obc::Context &ctx, std::string_view)
    {
        if (!m_noted) { // once per instance: the effect is not modelled
            m_noted = true;
            ctx.approximate("DataDispatcher: the distribution of structure members is not modelled (PB4K-Q4)");
        }
    }

private:
    bool m_noted = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datadispatcher", OBC_VERSION(1, 0, 0), "DataDispatcher (distributes a data structure to parameters)", DataDispatcher)
