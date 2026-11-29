// TFxExplode (PB4A§2.4) [partly V, I]: position v_i·duration·f + (0, −gravity·(duration·f)²/10, 0)
// (linear in f and the gravity term [V]); v_i a random direction within opening_angle about
// +y turned by rotate_x / rotate_y, magnitude 0.28·force·(1 − force_spread/100·u); a random
// spin ∝ rotation_force·f (own generator, PB4A-Q7). Anchor Center / Center.
#include "TFxExplodeParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFxExplode;
namespace tfx = obc::textfx;

namespace {

class TFxExplode
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxExplode.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxExplode::params(); }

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
        constexpr double Pi = 3.14159265358979323846;
        const double duration = p.f(P_duration), open = p.f(P_opening_angle) * Pi / 180, force = p.f(P_force);
        const double spread = p.f(P_force_spread) / 100, gravity = p.f(P_gravity), spin = p.f(P_rotation_force);
        const double rx = p.f(P_rotate_x) * Pi / 180, ry = p.f(P_rotate_y) * Pi / 180;
        const bool rotate = p.b(P_use_rotation);
        const uint64_t seed = uint64_t(p.i(P_random_seed));
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_POSITION | OBC_CHARFX_ROTATION | OBC_CHARFX_ANCHOR | OBC_CHARFX_USED;
            fx.anchor = tfx::anchorCode(1, 1);
            fx.anchor_offset = tfx::anchorOffset(1, 1, chars[i].ink);
            if (f[i] >= 0) {
                const double polar = tfx::unitHash(seed, i, 1) * open / 2, azimuth = tfx::unitHash(seed, i, 2) * 2 * Pi;
                const double mag = 0.28 * force * (1 - spread * tfx::unitHash(seed, i, 3));
                double vx = std::sin(polar) * std::cos(azimuth) * mag, vy = std::cos(polar) * mag, vz = std::sin(polar) * std::sin(azimuth) * mag;
                const double y1 = vy * std::cos(rx) - vz * std::sin(rx), z1 = vy * std::sin(rx) + vz * std::cos(rx);
                const double x2 = vx * std::cos(ry) + z1 * std::sin(ry), z2 = -vx * std::sin(ry) + z1 * std::cos(ry);
                vx = x2;
                vy = y1;
                vz = z2;
                const double tt = duration * f[i];
                fx.position = {vx * tt, vy * tt - gravity * tt * tt / 10, vz * tt};
                if (rotate)
                    fx.rotation = {(2 * tfx::unitHash(seed, i, 4) - 1) * spin * 2 * f[i], (2 * tfx::unitHash(seed, i, 5) - 1) * spin * 2 * f[i],
                                   (2 * tfx::unitHash(seed, i, 6) - 1) * spin * 2 * f[i]};
            }
            fx.used = OBC_CHARUSE_TRANSFORM | (f[i] >= 0 && chars[i].outline ? uint32_t(OBC_CHARUSE_GLYPH) : 0u);
            fx.used_clear = OBC_CHARUSE_TRANSFORM | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        (void)approx;
        ctx.approximate("TFxExplode: the explode directions are OBC's own (PB4A-Q7)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxExplode in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxexplode", OBC_VERSION(1, 0, 0), "TFX Explode text effect (characters fly apart)", TFxExplode)
