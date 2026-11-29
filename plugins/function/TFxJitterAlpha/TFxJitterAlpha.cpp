// TFxJitterAlpha (PB4A§2.4) [I, approximate]: a random target between alpha_min and
// alpha_min + (alpha_max − alpha_min)·randomness/100 per character and progress value (own
// generator, PB4A-Q7), the alpha alpha_max + (target − alpha_max)·f on the chosen layers.
#include "TFxJitterAlphaParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFxJitterAlpha;
namespace tfx = obc::textfx;

namespace {

class TFxJitterAlpha
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxJitterAlpha.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxJitterAlpha::params(); }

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
        const double lo = p.f(P_alpha_min), hi = p.f(P_alpha_max), rnd = p.f(P_randomness);
        const uint64_t key = uint64_t(std::llround(t.progress * 1000));
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_ANCHOR | OBC_CHARFX_USED | OBC_CHARFX_ALPHA_FG | OBC_CHARFX_ALPHA_BG; // the other layer back to 0 [V]
            const double target = lo + tfx::unitHash(uint64_t(t.seed), i, key) * (hi - lo) * rnd / 100;
            const double a = f[i] >= 0 ? hi + (target - hi) * f[i] : hi;
            const double clamped = std::clamp(a, std::min(lo, hi), std::max(lo, hi));
            fx.alpha[0] = fg ? clamped : 0;
            fx.alpha[1] = bg ? clamped : 0;
            fx.used = (fg ? uint32_t(OBC_CHARUSE_ALPHA_FG) : 0u) | (bg ? uint32_t(OBC_CHARUSE_ALPHA_BG) : 0u) | (f[i] >= 0 && chars[i].outline ? uint32_t(OBC_CHARUSE_GLYPH) : 0u);
            fx.used_clear = OBC_CHARUSE_ALPHA_FG | OBC_CHARUSE_ALPHA_BG | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        (void)approx;
        ctx.approximate("TFxJitterAlpha: the jitter generator is OBC's own (PB4A-Q7)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxJitterAlpha in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxjitteralpha", OBC_VERSION(1, 0, 0), "TFX Jitter Alpha text effect (random per-character alpha)", TFxJitterAlpha)
