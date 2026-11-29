// TextParam (PB4D§5): with `useKerning` the tracking / leading / word spacing are pushed into the
// classic text's GEOM*KERNING / LINE_SPACING / WORD_SPACING on every change (a live writer; off:
// kept, not pushed; back on: all three pushed). The drop shadow is written into every character's
// record each frame: flags 0x60 with the record (direction, distance, z offset) while on, the
// shadow layer colour (flag 0x400) when `Color` is not white; both stay in the record when turned
// off, as measured. `softShadowLevel` is a draw-time blur the renderer does not draw (PB4D-Q4).
#include "TextParamParams.h"
#include "TextFxKit.h"

using namespace obc::plugins::TextParam;
namespace tfx = obc::textfx;

namespace {

class TextParam
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TextParam.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TextParam::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index != P_useKerning && index != P_kerning && index != P_lineSpacing && index != P_wordSpacing)
            return;
        const OBCNode self = ctx.self();
        const obc::Params p = ctx.params();
        if (!self.h || !ctx.hasText(self) || !p.b(P_useKerning))
            return;
        ctx.setGeometryParam(self, "KERNING", p.f(P_kerning));
        ctx.setGeometryParam(self, "LINE_SPACING", p.f(P_lineSpacing));
        ctx.setGeometryParam(self, "WORD_SPACING", p.f(P_wordSpacing));
    }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self) || !ctx.hasCharFx())
            return OBC_OK;
        const obc::Params p = ctx.params();
        const bool shadow = p.b(P_useDropShadow);
        const OBCColor col = p.color(P_Color);
        const bool coloured = !(col.r == 1 && col.g == 1 && col.b == 1 && col.a == 1);
        const uint32_t count = ctx.charCount(self);
        for (uint32_t i = 0; i < count; ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_USED;
            fx.used_clear = OBC_CHARUSE_SHADOW;
            fx.used = 0;
            if (shadow) {
                fx.fields |= OBC_CHARFX_SHADOW;
                fx.shadow = {p.f(P_direction), p.f(P_distance), p.f(P_zOffset)};
                fx.used |= OBC_CHARUSE_SHADOW;
            }
            if (coloured) {
                fx.fields |= OBC_CHARFX_COLOR_BG;
                fx.color[1] = tfx::packColor(col);
                fx.used |= OBC_CHARUSE_BG_LAYER_COLOR;
            }
            ctx.setCharFx(self, i, fx);
        }
        if (shadow)
            ctx.approximate("TextParam: the drop shadow is stored in the records, not drawn (PB4D-Q4)");
        if (p.i(P_softShadowLevel) > 0)
            ctx.approximate("TextParam: soft shadow levels are a draw-time blur the renderer does not draw (PB4D-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.textparam", OBC_VERSION(1, 0, 0), "Text Param (tracking, leading, word spacing and drop shadow of a classic text)", TextParam)
