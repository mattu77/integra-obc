// TFxJitterPos (PB4A§2.4) [I, approximate]: random offsets within ±0.15·range·randomness on
// the chosen axes (lock: range / randomness for all), per character and progress value (own
// generator, PB4A-Q7), weighted by f.
#include "TFxJitterPosParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFxJitterPos;
namespace tfx = obc::textfx;

namespace {

class TFxJitterPos
{
public:
    static constexpr bool kAxes[7][3] = {{true, false, false}, {false, true, false}, {false, false, true}, {true, true, false},
                                         {true, false, true},  {false, true, true}, {true, true, true}};
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxJitterPos.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxJitterPos::params(); }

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
        const auto &use = kAxes[std::clamp(int(p.i(P_use_axis)), 0, 6)];
        const bool lock = p.b(P_lock_axis);
        const double range[3] = {lock ? p.f(P_range) : p.f(P_range_x), lock ? p.f(P_range) : p.f(P_range_y), lock ? p.f(P_range) : p.f(P_range_z)};
        const double rnd[3] = {lock ? p.f(P_randomness) : p.f(P_randomness_x), lock ? p.f(P_randomness) : p.f(P_randomness_y),
                               lock ? p.f(P_randomness) : p.f(P_randomness_z)};
        const uint64_t key = uint64_t(std::llround(t.progress * 1000));
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_POSITION | OBC_CHARFX_ANCHOR | OBC_CHARFX_USED;
            double o[3] = {0, 0, 0};
            if (f[i] >= 0)
                for (int k = 0; k < 3; ++k)
                    if (use[k])
                        o[k] = (2 * tfx::unitHash(uint64_t(t.seed), i, key, uint64_t(k)) - 1) * 0.15 * range[k] * rnd[k] * f[i];
            fx.position = {o[0], o[1], o[2]};
            fx.used = OBC_CHARUSE_TRANSFORM | (f[i] >= 0 && chars[i].outline ? uint32_t(OBC_CHARUSE_GLYPH) : 0u);
            fx.used_clear = OBC_CHARUSE_TRANSFORM | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        (void)approx;
        ctx.approximate("TFxJitterPos: the jitter generator is OBC's own (PB4A-Q7)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxJitterPos in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxjitterpos", OBC_VERSION(1, 0, 0), "TFX Jitter Position text effect (random per-character offset)", TFxJitterPos)
