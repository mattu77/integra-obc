// GlobalMagnifierController (specs/plugins/b4e.md PB4E§14, [D]; descriptor and storage [V]): drives
// the engine's global magnifier at the container's position. OBC has no global magnifier yet: the
// parameters are kept and stored, nothing is drawn, and an active instance reports itself
// approximate.
#include "GlobalMagnifierControllerParams.h"

using namespace obc::plugins::GlobalMagnifierController;

namespace {

class GlobalMagnifierController
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/GlobalMagnifierController.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::GlobalMagnifierController::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        if (ctx.params().b(P_Active))
            ctx.approximate("GlobalMagnifierController: OBC has no global magnifier (nothing drawn, PB4E§14)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.globalmagnifiercontroller", OBC_VERSION(1, 0, 0), "Global Magnifier Controller (drives the global magnifier)",
                  GlobalMagnifierController)
