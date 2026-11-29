// DataKeyText (specs/plugins/b4j.md PB4J§15) [D]: keyboard text editing on air (click to focus, the
// focus / defocus / enter / change actions). Its descriptor has no reader block, but the block is
// stored in front of its own parameters (PB4J§17: declared hidden here). OBC stores everything,
// subscribes the (hidden) field like a reader and is otherwise inert (PB4J-Q5).
#include "DataKeyTextParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataKeyText;

namespace {

class DataKeyText : public FieldReader<DataKeyText>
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
        s.icon = "icons/DataKeyText.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataKeyText::params(); }

    void apply(obc::Context &, std::string_view) {} // keyboard editing and the actions: not built (PB4J-Q5)
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datakeytext", OBC_VERSION(1, 0, 0), "DataKeyText (keyboard text input)", DataKeyText)
