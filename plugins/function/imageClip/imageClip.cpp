// imageClip (specs/plugins/b4h.md PB4H§11): an image-sequence player in the original. OBC has no
// sequence loader: no clip is ever loaded and the buttons only log [D]. Measured without a clip
// [V]: `animPos` / `m_fAnimPos` read back 0 whatever is set (the range ends at the image count);
// SET `bTimeMode` 1 or `m_iBlendImages` 1 deletes the container's texture (drawn white, not saved
// with the scene) — OBC removes the drawn texture for the rest of the session (SCEN v5) [I: the
// file keeps it]. The 28 hidden parameters are stored in the measured order.
#include "imageClipParams.h"

using namespace obc::plugins::imageClip;

namespace {

class imageClip
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/imageClip.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::imageClip::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        if (p.b(P_bTimeMode) || p.b(P_m_iBlendImages))
            removeTexture(ctx);
        return OBC_OK;
    }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        const obc::Params p = ctx.params();
        if ((index == P_animPos || index == P_m_fAnimPos) && p.f(index) != 0)
            ctx.setParam(index, 0); // no clip: the position range is empty [V]
        else if ((index == P_bTimeMode || index == P_m_iBlendImages) && p.b(index))
            removeTexture(ctx);
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_play || index == P_stop || index == P_init)
            ctx.approximate("imageClip: no image-sequence loader in OBC; nothing is loaded or played (PB4H§11) [D]");
    }

private:
    void removeTexture(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasTextureServices())
            return;
        OBCTextureOverride o{};
        o.struct_size = sizeof o;
        o.fields = OBC_TEX_REMOVED;
        o.removed = 1;
        ctx.setTextureOverride(self, &o);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.imageclip", OBC_VERSION(1, 0, 0), "Image Clip (image-sequence texture; no sequence loader in OBC)", imageClip)
