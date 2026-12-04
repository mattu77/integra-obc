// TFXPlusPlus (PB4A§2.4) [D, approximate]: per-character scale, rotation and alpha from the
// "t v t v …" curves at the character's weight f (scale 1 + (scale_max − 1)·(2v − 1), rotation
// rotation_max·(2v − 1), alpha v), colour white; positions along the path are not modelled
// (one vector only, PB4A-Q6). Alpha is written in percent (the original writes a fraction,
// PB4A-Q6) so that the text stays visible.
#include "TFXPlusPlusParams.h"
#include "TextFxKit.h"

#include <obc/charconv.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFXPlusPlus;
namespace tfx = obc::textfx;

namespace {

class TFXPlusPlus
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFXPlusPlus.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFXPlusPlus::params(); }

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
        auto curve = [&](uint32_t index, double x) {
            // Piecewise linear through the (t, v) pairs.
            std::vector<double> v;
            const std::string_view s = p.str(index);
            size_t k = 0;
            while (k < s.size()) {
                while (k < s.size() && s[k] == ' ')
                    ++k;
                size_t e = k;
                while (e < s.size() && s[e] != ' ')
                    ++e;
                if (e > k) {
                    // Not strtod: it reads the process locale's decimal point.
                    const size_t b = s[k] == '+' ? k + 1 : k;
                    double x = 0;
                    obc::from_chars(s.data() + b, s.data() + e, x);
                    v.push_back(x);
                }
                k = e;
            }
            if (v.size() < 2)
                return 0.5;
            if (x <= v[0] || v.size() < 4)
                return v[1];
            for (size_t j = 2; j + 1 < v.size(); j += 2)
                if (x <= v[j]) {
                    const double t0 = v[j - 2], t1 = v[j];
                    return t1 > t0 ? v[j - 1] + (v[j + 1] - v[j - 1]) * (x - t0) / (t1 - t0) : v[j + 1];
                }
            return v[v.size() - 1];
        };
        const bool scaleOn = p.i(P_EnableScale) != 0, rotOn = p.i(P_EnableRotation) != 0, alphaOn = p.i(P_EnableAlpha) != 0;
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_SCALE | OBC_CHARFX_ROTATION | OBC_CHARFX_ANCHOR | OBC_CHARFX_USED | OBC_CHARFX_COLOR_FG | OBC_CHARFX_COLOR_BG
                      | OBC_CHARFX_ALPHA_FG | OBC_CHARFX_ALPHA_BG;
            const double w = f[i] >= 0 ? f[i] : 0;
            if (scaleOn)
                fx.scale = {1 + (p.f(P_scale_max_x) - 1) * (2 * curve(P_scale_x_curve, w) - 1), 1 + (p.f(P_scale_max_y) - 1) * (2 * curve(P_scale_y_curve, w) - 1),
                            1 + (p.f(P_scale_max_z) - 1) * (2 * curve(P_scale_z_curve, w) - 1)};
            if (rotOn)
                fx.rotation = {p.f(P_rotation_max_x) * (2 * curve(P_rotation_x_curve, w) - 1), p.f(P_rotation_max_y) * (2 * curve(P_rotation_y_curve, w) - 1),
                               p.f(P_rotation_max_z) * (2 * curve(P_rotation_z_curve, w) - 1)};
            fx.color[0] = fx.color[1] = 0xFFFFFFFFu;
            fx.alpha[0] = fx.alpha[1] = alphaOn ? std::clamp(curve(P_alpha_curve, w), 0.0, 1.0) * 100 : 100;
            fx.used = 0x1E8010u;
            fx.used_clear = 0x1E8010u;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        (void)approx;
        ctx.approximate("TFXPlusPlus: curves and path positions not modelled exactly (PB4A-Q6)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFXPlusPlus in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxplusplus", OBC_VERSION(1, 0, 0), "TFX++ text effect (per-character curves)", TFXPlusPlus)
