// The ControlClock template field (specs/plugins/c3.md PC3§8): the field
// `<id>:#c*FUNCTION*ControlClock*input:clock::::<desc>:location=<index path>, generator=CLOCK<n>`
// (ControlObject); ON SET / GET reach `input`. The clock-editor command format of the control
// client is not known (PC3-Q2): the input is stored only [I]; expose_limit, expose_direction,
// action and refresh change nothing [V].
#include "ControlClockParams.h"

using namespace obc::plugins::ControlClock;

namespace {

class ControlClock
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlClock.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlClock::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlclock", OBC_VERSION(1, 0, 0), "ControlClock (a template field for a clock)", ControlClock)
