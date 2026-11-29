// TFxColor (PB4A§2.4): the per-byte lerp of m_iColorBegin → m_iColorEnd (RGBA, truncated)
// on both layers, the alpha A/255·100. Exact [V].
#include "TFxColorParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFxColor;
namespace tfx = obc::textfx;

namespace {

class TFxColor
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxColor.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxColor::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self) || !ctx.hasCharFx())
            return OBC_OK;
        const obc::Params p = ctx.params();
        const std::vector<tfx::Char> chars = tfx::readChars(ctx, self);
        const tfx::Timing t = tfx::timingFrom(p);
        bool approx = false;
        const std::vector<double> f = tfx::weights(t, chars, &approx);
        const uint32_t cb = tfx::packColor(p.color(P_m_iColorBegin)), ce = tfx::packColor(p.color(P_m_iColorEnd));
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_ANCHOR | OBC_CHARFX_USED | OBC_CHARFX_COLOR_FG | OBC_CHARFX_COLOR_BG | OBC_CHARFX_ALPHA_FG | OBC_CHARFX_ALPHA_BG;
            const uint32_t c = tfx::lerpColor(cb, ce, f[i] >= 0 ? f[i] : 0);
            fx.color[0] = fx.color[1] = c;
            fx.alpha[0] = fx.alpha[1] = double(c & 0xff) / 255.0 * 100.0;
            fx.used = OBC_CHARUSE_COLOR_FG | OBC_CHARUSE_COLOR_BG | OBC_CHARUSE_ALPHA_FG | OBC_CHARUSE_ALPHA_BG | (f[i] >= 0 && chars[i].outline ? uint32_t(OBC_CHARUSE_GLYPH) : 0u);
            fx.used_clear = OBC_CHARUSE_COLOR_FG | OBC_CHARUSE_COLOR_BG | OBC_CHARUSE_ALPHA_FG | OBC_CHARUSE_ALPHA_BG | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        if (approx)
            ctx.approximate("TFxColor: Random order / sorted text order (PB4A-Q7, Q8)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxColor in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxcolor", OBC_VERSION(1, 0, 0), "TFX Color text effect (per-character colour)", TFxColor)
