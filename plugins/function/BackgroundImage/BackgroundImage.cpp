// BackgroundImage (specs/plugins/b4h.md PB4H§10): a scene plugin drawing `image` stretched over the
// whole frame behind the scene [V] (SCEN v5 scene background: a quad just before the far plane,
// drawn first [I]); `key` lets the background contribute to the key signal [D/I: OBC passes the
// flag, the key output is not drawn from it yet].
#include "BackgroundImageParams.h"

using namespace obc::plugins::BackgroundImage;

namespace {

class BackgroundImage
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SCENE_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/BackgroundImage.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::BackgroundImage::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        apply(ctx);
        return OBC_OK;
    }

    void onParamChanged(obc::Context &ctx, uint32_t) { apply(ctx); }

private:
    void apply(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        ctx.setSceneBackground(p.str(P_image), p.b(P_key));
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.backgroundimage", OBC_VERSION(1, 0, 0), "Background (scene plugin: an image behind the scene)", BackgroundImage)
