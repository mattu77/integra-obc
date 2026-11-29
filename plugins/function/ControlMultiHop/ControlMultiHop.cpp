// The ControlMultiHop template field (specs/plugins/c4.md PC4C§7): it binds a HopsManager's XML
// property to the ControlObject. No HopsManager exists (the plugin is not installed in the measured
// engine, PC4C-Q3): the field has no LIST line and ControlObject answers its `ON id GET` with "" and
// accepts `ON id SET v` silently [V]; `XML` and `refresh` are stored only.
#include "ControlMultiHopParams.h"

using namespace obc::plugins::ControlMultiHop;

namespace {

class ControlMultiHop
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlMultiHop.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlMultiHop::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlmultihop", OBC_VERSION(1, 0, 0), "ControlMultiHop (a template field for a HopsManager's XML)", ControlMultiHop)
