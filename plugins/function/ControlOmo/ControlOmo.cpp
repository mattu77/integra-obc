// The ControlOmo template field (specs/plugins/c3.md PC3§7.1): no behaviour of its own. Its
// field (ControlObject) is the Omo plugin of the same container: LIST
// `<id>:#c*FUNCTION*Omo*vis_con:integer:<omo_min>:<omo_max>::<desc>`, ON SET / GET forwarded there
// verbatim (no clamping to omo_min / omo_max) [V]. omo_min / omo_max are clamped to 0 … 1000 by
// their descriptor ranges.
#include "ControlOmoParams.h"

using namespace obc::plugins::ControlOmo;

namespace {

class ControlOmo
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlOmo.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlOmo::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlomo", OBC_VERSION(1, 0, 0), "ControlOmo (a template field for the Omo of its container)", ControlOmo)
