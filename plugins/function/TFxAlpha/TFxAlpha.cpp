// TFxAlpha (PB4A§2.4): alpha_begin + (alpha_end − alpha_begin)·f in percent on the foreground
// (m_iEffectWhat 0), background (1) or both layers (2). Exact [V]; only the foreground is drawn.
#include "TFxAlphaParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFxAlpha;
namespace tfx = obc::textfx;

namespace {

class TFxAlpha
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxAlpha.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxAlpha::params(); }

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
        const int what = int(p.i(P_m_iEffectWhat));
        const bool fg = what == 0 || what == 2, bg = what == 1 || what == 2;
        const double b = p.f(P_alpha_begin), e = p.f(P_alpha_end);
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_ANCHOR | OBC_CHARFX_USED | OBC_CHARFX_ALPHA_FG | OBC_CHARFX_ALPHA_BG; // the other layer back to 0 [V]
            const double a = f[i] >= 0 ? b + (e - b) * f[i] : 100;
            fx.alpha[0] = fg ? a : 0;
            fx.alpha[1] = bg ? a : 0;
            fx.used = (fg ? uint32_t(OBC_CHARUSE_ALPHA_FG) : 0u) | (bg ? uint32_t(OBC_CHARUSE_ALPHA_BG) : 0u) | (f[i] >= 0 && chars[i].outline ? uint32_t(OBC_CHARUSE_GLYPH) : 0u);
            fx.used_clear = OBC_CHARUSE_ALPHA_FG | OBC_CHARUSE_ALPHA_BG | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        if (approx)
            ctx.approximate("TFxAlpha: Random order / sorted text order (PB4A-Q7, Q8)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxAlpha in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxalpha", OBC_VERSION(1, 0, 0), "TFX Alpha text effect (per-character alpha)", TFxAlpha)
