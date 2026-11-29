// The Toggle function (specs/plugins/b2-tools.md PB2T§5): the Transition Logic layer object.
// It has no per-field effect: the stored tree (`<lay>,A` / `<lay>,B` with current / other) and
// the directors are the state [V], so rendering needs nothing. Its actions (object loading into
// the other side, switch / in / out / continue on the layer directors) need object loading and
// director control from a plugin (SK-Q14; later, with ControlObject trio_loadable, PCT§2.4):
// pressing them reports the instance as approximate.
#include "ToggleParams.h"

using namespace obc::plugins::Toggle;

namespace {

class Toggle
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Toggle.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Toggle::params(); }

    void onButton(obc::Context &ctx, uint32_t) { ctx.approximate("Toggle: Transition Logic actions are not available (SK-Q14)"); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.toggle", OBC_VERSION(1, 0, 0), "Toggle (Transition Logic layer object)", Toggle)
