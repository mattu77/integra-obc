// DataWPosition (specs/plugins/b4k.md PB4K§8): a world (map) position reader [D]; on a plain container (no map) `10 20`, `10 20 30`,
// `0 0`, `abc` changed no position / rotation / scaling [V]: stored, registered, inert (PB4K-Q6).
#include "DataWPositionParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataWPosition;

namespace {

class DataWPosition : public FieldReader<DataWPosition>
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
        s.icon = "icons/DataWPosition.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataWPosition::params(); }

    void apply(obc::Context &ctx, std::string_view)
    {
        if (!m_noted) { // once per instance: the effect is not modelled
            m_noted = true;
            ctx.approximate("DataWPosition: map (world) positions are not modelled (PB4K-Q6)");
        }
    }

private:
    bool m_noted = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datawposition", OBC_VERSION(1, 0, 0), "DataWPosition (a data field to a world position)", DataWPosition)
