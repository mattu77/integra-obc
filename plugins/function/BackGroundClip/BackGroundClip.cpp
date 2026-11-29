// BackGroundClip (specs/plugins/b4h.md PB4H§12): a scene plugin playing an image sequence as the
// frame background in the original. OBC has no sequence loader: nothing is drawn (as without a file,
// [V]) and the buttons only log [D]. The 24 hidden parameters are stored in the measured order.
#include "BackGroundClipParams.h"

using namespace obc::plugins::BackGroundClip;

namespace {

class BackGroundClip
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SCENE_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/BackGroundClip.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::BackGroundClip::params(); }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_play || index == P_stop || index == P_init)
            ctx.approximate("BackGroundClip: no image-sequence loader in OBC; nothing is loaded or played (PB4H§12) [D]");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.backgroundclip", OBC_VERSION(1, 0, 0), "Background clip (scene plugin; no sequence loader in OBC)", BackGroundClip)
