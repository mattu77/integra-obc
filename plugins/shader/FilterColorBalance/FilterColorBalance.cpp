// The FilterColorBalance shader plugin (specs/plugins/shaders.md, PSH§1),
// moved from the renderer (SKM§3.5): brightness, contrast about 0.5,
// saturation about the luminance, hue rotation [I]; the colour maths is the
// stage function stages/FilterColorBalance.glsl.
#include "FilterColorBalanceParams.h"

#include <obc/math.hpp>

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::FilterColorBalance;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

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

    // Uniform rows: v[0] = (brightness, contrast, saturation as fractions, hue in degrees).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        put4(out.uniforms, p.f(P_Brightness) / 100, p.f(P_Contrast) / 100, p.f(P_Saturation) / 100, p.f(P_Hue));
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.filtercolorbalance", OBC_VERSION(1, 0, 0), "Color Balance shader (a colour stage)", FilterColorBalance)
