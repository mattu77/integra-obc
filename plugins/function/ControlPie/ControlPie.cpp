// ControlPie (specs/plugins/b4n.md PB4N§13): template fields for the pie slice values of the PieValues plugin of its container.
// The fields are ControlObject's: for f = start_field … end_field the line
// `<f as %02d>:#c*FUNCTION*PieValues*<parameter>:float:0:::<description>-<f − start + 1>` (fields beyond the
// plugin's parameters are still listed), with the max switch `<field_id>.max:…*BarMax:float:0:::…` plus
// the stray line `max::::::Pie Max/Total value:` (listed, not addressable) [V]. The ids do not contain
// field_id and collide between plugins (the first in tree order wins, PCT§2.2). No own behaviour.
#include "ControlPieParams.h"

using namespace obc::plugins::ControlPie;

namespace {

class ControlPie
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlPie.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlPie::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlpie", OBC_VERSION(1, 0, 0), "ControlPie (template fields for the pie slice values)", ControlPie)
