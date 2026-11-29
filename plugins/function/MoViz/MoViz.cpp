// MoViz (specs/plugins/b4h.md PB4H§3): a DirectShow clip player in the original. On add the texture
// image becomes a plugin image (16 × 16 without a clip, drawn black) and the quality LINEAR [V]; the
// container's own image is not saved (SCEN v5, never stored). OBC has no clip backend (Qt Multimedia
// is not a dependency): no clip is ever loaded, the buttons only log, Clear makes the texture opaque
// white [D]; the status fields stay as set. `ClipRate` is the hidden stored rate (1 = normal) [V/I].
#include "MoVizParams.h"

#include <vector>

using namespace obc::plugins::MoViz;

namespace {

class MoViz
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/MoViz.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::MoViz::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        image(ctx, 0, 0, 0, 255);
        return OBC_OK;
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_ButtonClear) {
            image(ctx, 255, 255, 255, 255);
            return;
        }
        if (index >= P_ButtonEject && index <= P_ButtonPlayFromStart)
            ctx.approximate("MoViz: no clip backend in OBC; nothing is loaded or played (PB4H§3) [D]");
    }

private:
    void image(obc::Context &ctx, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasTextureServices())
            return;
        std::vector<uint8_t> px(16 * 16 * 4);
        for (size_t i = 0; i < px.size(); i += 4)
            px[i] = r, px[i + 1] = g, px[i + 2] = b, px[i + 3] = a;
        OBCTextureOverride o{};
        o.struct_size = sizeof o;
        o.fields = OBC_TEX_IMAGE | OBC_TEX_QUALITY;
        o.width = 16;
        o.height = 16;
        o.pixels = px.data();
        o.stride = 16 * 4;
        o.quality = 2; // LINEAR
        ctx.setTextureOverride(self, &o);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.moviz", OBC_VERSION(1, 0, 0), "MoViz (clip player texture; no clip backend in OBC)", MoViz)
