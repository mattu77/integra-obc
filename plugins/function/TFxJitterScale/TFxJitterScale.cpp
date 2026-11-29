// TFxJitterScale (PB4A§2.4) [I, approximate]: a random scale 1 ± 1.5·randomness·(max − min)
// within [min, max] on the chosen axes per character and progress value (own generator,
// PB4A-Q7), weighted by f, about the anchor.
#include "TFxJitterScaleParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFxJitterScale;
namespace tfx = obc::textfx;

namespace {

class TFxJitterScale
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
        s.icon = "icons/TFxJitterScale.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxJitterScale::params(); }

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
        const int h = int(p.i(P_anchor_h)), v = int(p.i(P_anchor_v));
        const auto &use = kAxes[std::clamp(int(p.i(P_use_axis)), 0, 6)];
        const bool lock = p.b(P_lock_axis);
        const double lo[3] = {lock ? p.f(P_min) : p.f(P_min_x), lock ? p.f(P_min) : p.f(P_min_y), lock ? p.f(P_min) : p.f(P_min_z)};
        const double hi[3] = {lock ? p.f(P_max) : p.f(P_max_x), lock ? p.f(P_max) : p.f(P_max_y), lock ? p.f(P_max) : p.f(P_max_z)};
        const double rnd[3] = {lock ? p.f(P_randomness) : p.f(P_randomness_x), lock ? p.f(P_randomness) : p.f(P_randomness_y),
                               lock ? p.f(P_randomness) : p.f(P_randomness_z)};
        const uint64_t key = uint64_t(std::llround(t.progress * 1000));
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_SCALE | OBC_CHARFX_ANCHOR | OBC_CHARFX_USED;
            fx.anchor = tfx::anchorCode(h, v);
            fx.anchor_offset = tfx::anchorOffset(h, v, chars[i].ink);
            double s[3] = {1, 1, 1};
            if (f[i] >= 0)
                for (int k = 0; k < 3; ++k)
                    if (use[k]) {
                        const double u = 2 * tfx::unitHash(uint64_t(t.seed), i, key, uint64_t(k) + 7) - 1;
                        const double target = std::clamp(1 + u * 1.5 * rnd[k] * (hi[k] - lo[k]), std::min(lo[k], hi[k]), std::max(lo[k], hi[k]));
                        s[k] = 1 + (target - 1) * f[i];
                    }
            fx.scale = {s[0], s[1], s[2]};
            fx.used = OBC_CHARUSE_TRANSFORM | (f[i] >= 0 && chars[i].outline ? uint32_t(OBC_CHARUSE_GLYPH) : 0u);
            fx.used_clear = OBC_CHARUSE_TRANSFORM | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        (void)approx;
        ctx.approximate("TFxJitterScale: the jitter generator is OBC's own (PB4A-Q7)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxJitterScale in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxjitterscale", OBC_VERSION(1, 0, 0), "TFX Jitter Scale text effect (random per-character scale)", TFxJitterScale)
