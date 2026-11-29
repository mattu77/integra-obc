// DataKey (specs/plugins/b4j.md PB4J§15) [D]: keyboard input on air. Through the command port an
// assignment to its field changed nothing on the container and the field kept the value [V]; OBC
// stores the block, registers the field (a reader's subscription) and is otherwise inert (PB4J-Q5).
#include "DataKeyParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataKey;

namespace {

class DataKey : public FieldReader<DataKey>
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
        s.icon = "icons/DataKey.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataKey::params(); }

    void apply(obc::Context &, std::string_view) {} // keyboard focus / typing: not built (PB4J-Q5)
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datakey", OBC_VERSION(1, 0, 0), "DataKey (keyboard input into a data field)", DataKey)
