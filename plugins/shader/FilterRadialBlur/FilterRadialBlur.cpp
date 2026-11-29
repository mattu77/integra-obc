// The FilterRadialBlur shader plugin (specs/plugins/b4g.md PB4G§2.2): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.2.
#include "FilterRadialBlurParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::FilterRadialBlur;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class FilterRadialBlur
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/FilterRadialBlur.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/FilterRadialBlur.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::FilterRadialBlur::params(); }

    // v[0] = (centre u, v, inner radius, scale) in texture units, v[1] = (taps, 0, 0, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        static const int taps[4] = {4, 8, 16, 32};
        put4(out.uniforms, 0.5 + p.f(P_CenterX) / 200, 0.5 + p.f(P_CenterY) / 200, p.f(P_InnerRange) / 200, p.f(P_Scale) / 100);
        put4(out.uniforms + 4, taps[std::clamp(int(p.i(P_Quality)), 0, 3)], 0, 0, 0);
        ctx.approximate("FilterRadialBlur: inferred maths (PB4G-Q2)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.filterradialblur", OBC_VERSION(1, 0, 0), "Radial blur shader (a texture blur toward a centre)", FilterRadialBlur)
