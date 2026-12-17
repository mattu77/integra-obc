// The FilterColorBalance shader plugin (specs/plugins/shaders.md, PSH§1), as measured in classic
// (V3) scenes [V]: the container's texture sample goes through contrast about 0.5 → hue rotation
// about the grey axis → saturation about the luminance → brightness, and the lit / material colour
// multiplies the result. This side builds the matrix; the stage (stages/FilterColorBalance.glsl,
// a texel hook) applies it.
#include "FilterColorBalanceParams.h"

#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::plugins::FilterColorBalance;

namespace {

class FilterColorBalance
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/FilterColorBalance.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // pixel-identical to no shader in 22 V4 frames [V]
        s.stage = "stages/FilterColorBalance.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::FilterColorBalance::params(); }

    // PSH§1.2: M = B · Sat(S) · R(θ) · C and the translation t = B · (1 − C) / 2 on every channel
    // (R and Sat leave grey unchanged). Uniform rows v[0] … v[2] = (M row, t) in Mode 0 and
    // (M column, 0) in Mode 1 (PSH§1.3: the matrix transposed, the translation dropped).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        const double B = p.f(P_Brightness) / 100.0, C = p.f(P_Contrast) / 100.0, S = p.f(P_Saturation) / 100.0;
        const double theta = obc::math::radians(p.f(P_Hue));
        const double w[3] = {0.3086, 0.6094, 0.0820}; // the luminance weights [V]
        // R(θ): rotation about (1, 1, 1); 120° takes (r, g, b) to (b, r, g).
        const double c = std::cos(theta), s = std::sin(theta);
        const double d = c + (1.0 - c) / 3.0, plus = (1.0 - c) / 3.0 + s / std::sqrt(3.0), minus = (1.0 - c) / 3.0 - s / std::sqrt(3.0);
        const double R[3][3] = {{d, minus, plus}, {plus, d, minus}, {minus, plus, d}};
        double M[3][3];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                // Sat(S) = S · I + (1 − S) · [w; w; w], applied to the rotated colour.
                const double lum = w[0] * R[0][j] + w[1] * R[1][j] + w[2] * R[2][j];
                M[i][j] = B * C * (S * R[i][j] + (1.0 - S) * lum);
            }
        const bool transposed = p.f(P_Mode) >= 0.5;
        const double t = transposed ? 0.0 : B * (1.0 - C) / 2.0;
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j)
                out.uniforms[4 * i + j] = float(transposed ? M[j][i] : M[i][j]);
            out.uniforms[4 * i + 3] = float(t);
        }
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.filtercolorbalance", OBC_VERSION(1, 1, 0), "Color Balance shader (a texel stage)", FilterColorBalance)
