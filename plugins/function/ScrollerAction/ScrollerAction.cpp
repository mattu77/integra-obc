// ScrollerAction (specs/plugins/b4m.md PB4M§11): on a Scroller element (PB2G§3), when the element
// comes fully inside the scroll region, ANIMATE plays director ON_INSIDE_DIRECTOR from tag FROM to
// TO, and DELAY frames later the second action runs [D]. It needs a running Scroller feed (SK-Q14 /
// SK-Q19), which OBC does not run: the parameters are stored and read back exactly (PB4M§1) and the
// plugin is inert (on a plain container nothing stored changed [V]), reported approximate once.
#include "ScrollerActionParams.h"

using namespace obc::plugins::ScrollerAction;

namespace {

class ScrollerAction
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ScrollerAction.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ScrollerAction::params(); }
    void onLoad(obc::Context &ctx) { ctx.approximate("ScrollerAction: the Scroller element actions are not run (PB4M§11)"); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.scrolleraction", OBC_VERSION(1, 0, 0), "ScrollerAction (director actions of a Scroller element; inert)", ScrollerAction)
