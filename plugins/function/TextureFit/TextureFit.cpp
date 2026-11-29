// TextureFit (specs/plugins/b4h.md PB4H§6): CSS-like object fit of the texture in a Flexbox cell.
// In auto mode (texture_size_mode 0) the reference size is overwritten with the texture image's
// size on add and when the mode is set back to auto [V live]. Without a Flexbox (not in this engine,
// not in OBC yet) it has no effect [V]; the mapping models (Contains / Cover / Region of Interest)
// wait for the Flexbox layout [D]. The save-time normalisation of u_scale / u_shift (Contains, ROI)
// is not reproduced: OBC stores the set values (PB4H-Q4) [D]. The reference sizes refuse any value
// outside int32 (OBC_PF_INT32_STRICT, ABI 1.7) [V].
#include "TextureFitParams.h"

using namespace obc::plugins::TextureFit;

namespace {

class TextureFit
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TextureFit.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TextureFit::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        autoSize(ctx);
        return OBC_OK;
    }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_texture_size_mode)
            autoSize(ctx);
    }

private:
    void autoSize(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || ctx.params().i(P_texture_size_mode) != 0)
            return;
        OBCTextureState t;
        if (!ctx.textureState(self, &t) || !t.has_texture || t.width <= 0 || t.height <= 0)
            return;
        ctx.setParam(P_reference_texture_width, t.width);
        ctx.setParam(P_reference_texture_height, t.height);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.texturefit", OBC_VERSION(1, 0, 0), "TextureFit (texture fit reference size)", TextureFit)
