// ImageLink (specs/plugins/b4h.md PB4H§7): every linked container (slots 1 … 10, independent) that
// has a classic texture draws the image of the plugin's own container — not its matrix [V]; a
// container without a texture is skipped (none is created) [V]. The original copies on `doitnow`
// (live) and in every save-time render (the stored targets follow the source); OBC links the
// drawn image in every pass and on `doitnow` (SCEN v5, no live / stored split, PB4D§0). The link
// stays after a slot is cleared, as the copied image does [I]. `initalize` (sic) does nothing [V].
#include "ImageLinkParams.h"

using namespace obc::plugins::ImageLink;

namespace {

class ImageLink
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ImageLink.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ImageLink::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        link(ctx);
        return OBC_OK;
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_doitnow)
            link(ctx);
    }

private:
    void link(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasTextureServices())
            return;
        for (uint32_t i = P_container_1; i <= P_container_10; ++i) {
            const OBCNode t = ctx.containerParam(i);
            if (!t.h || t.h == self.h)
                continue;
            OBCTextureState s;
            if (!ctx.textureState(t, &s) || !s.has_texture)
                continue;
            OBCTextureOverride o{};
            o.struct_size = sizeof o;
            o.fields = OBC_TEX_IMAGE_OF;
            o.image_of = self;
            ctx.setTextureOverride(t, &o);
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.imagelink", OBC_VERSION(1, 0, 0), "Imagelink (links the texture image to other containers)", ImageLink)
