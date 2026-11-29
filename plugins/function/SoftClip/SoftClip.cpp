// The SoftClip function (specs/plugins/b2-effects.md PB2E§3): an AVI clip as the container's
// texture. Media decoding is a core service in OBC (../output/), and a plugin-owned video
// texture has no SDK path yet (SK-Q18): the module keeps its parameters (stored, editable) and
// reports the instance as approximate; the container draws its stored texture.
#include "SoftClipParams.h"

using namespace obc::plugins::SoftClip;

namespace {

class SoftClip
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/SoftClip.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::SoftClip::params(); }

    void onLoad(obc::Context &ctx) { ctx.approximate("SoftClip: clip playback is not available (SK-Q18); the stored texture is drawn"); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.softclip", OBC_VERSION(1, 0, 0), "SoftClip (a video clip as texture; not played)", SoftClip)
