// TransitionLayers (display name "TransitionLayer", specs/plugins/b4m.md PB4M§13): the Trio
// transition-logic helper naming the two layer containers a transition runs between [D]. Setting
// both changed nothing stored (active, alpha, position) and both were drawn [V]: OBC stores the two
// CONTAINER parameters and is inert.
#include "TransitionLayersParams.h"

using namespace obc::plugins::TransitionLayers;

namespace {

class TransitionLayers
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TransitionLayers.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TransitionLayers::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.transitionlayers", OBC_VERSION(1, 0, 0), "TransitionLayers (the two layer containers of a Trio transition; inert)", TransitionLayers)
