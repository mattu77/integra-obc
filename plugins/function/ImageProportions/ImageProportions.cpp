// ImageProportions (specs/plugins/b4h.md PB4H§5): aspect-correct mapping of the container's classic
// texture. The original writes texture mapping VERTEX, position 0 0 and the scaling of the model
// (fill F, contain C, stretch k, F·(1 − s) + C·s; exact for the 70 measured cases) in its save-time
// render; OBC writes the same as the drawn texture in every pass (no live / stored split, PB4D§0),
// sampled clamp-to-border with BorderColor (alpha honoured) [I]. The container aspect is the
// geometry box's (container scaling not counted, PB4H-Q3 [I]). AutoConvertRGBA and Refresh have no
// effect of their own [V].
#include "ImageProportionsParams.h"

#include <TextureKit.h>

using namespace obc::plugins::ImageProportions;
namespace tk = obc::texkit;

namespace {

class ImageProportions
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ImageProportions.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ImageProportions::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasTextureServices())
            return OBC_OK;
        OBCTextureState t;
        if (!ctx.textureState(self, &t) || !t.has_texture || t.width <= 0 || t.height <= 0)
            return OBC_OK;
        const OBCBox box = ctx.geometryBox(self);
        if (!box.valid)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const std::array<double, 2> s = tk::imageProportions(t.width, t.height, box.max[0] - box.min[0], box.max[1] - box.min[1],
                                                             p.f(P_ShowEntireImage), p.f(P_AllowStretch));
        OBCTextureOverride o{};
        o.struct_size = sizeof o;
        o.fields = OBC_TEX_MAPPING | OBC_TEX_BORDER;
        o.mapping = 2; // VERTEX
        o.scaling[0] = s[0];
        o.scaling[1] = s[1];
        o.border = p.color(P_BorderColor);
        ctx.setTextureOverride(self, &o);
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.imageproportions", OBC_VERSION(1, 0, 0), "ImageProp (aspect-correct texture mapping)", ImageProportions)
