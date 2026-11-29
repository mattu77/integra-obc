// DataManipulate (specs/plugins/b4i.md PB4I§11) [D only]: interactive (on-air mouse) manipulation
// of the container written into data fields; not measurable through the command port. The
// parameters behave as measured (sweep [V]: FLOAT limits ±FLT_MAX, non-numeric keeps the value);
// the stored block is exactly the descriptor (no info / Magic, no trailing INFO entry, PB4I§1).
// OBC has no on-air interaction for it yet: loading reports an approximation (PB4I-Q8).
#include "DataManipulateParams.h"

#include <obc/plugin.hpp>

using namespace obc::plugins::DataManipulate;

namespace {

class DataManipulate
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataManipulate.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataManipulate::params(); }

    void onLoad(obc::Context &ctx) { ctx.approximate("DataManipulate: interactive manipulation is not implemented (PB4I-Q8)"); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datamanipulate", OBC_VERSION(1, 0, 0), "DataManipulate (interactive manipulation into data fields)", DataManipulate)
