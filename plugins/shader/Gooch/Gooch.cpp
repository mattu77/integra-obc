// The Gooch shader plugin (specs/plugins/b4g.md PB4G§2.9): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.9.
#include "GoochParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::Gooch;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class Gooch
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Gooch.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/Gooch.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Gooch::params(); }

    // v[0] = surface, v[1] = cool, v[2] = warm, v[3] = (highlight exponent, highlight alpha, texture alpha, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        const OBCColor s = p.color(P_surface), c = p.color(P_cool), w = p.color(P_warm);
        put4(out.uniforms, s.r, s.g, s.b, s.a);
        put4(out.uniforms + 4, c.r, c.g, c.b, c.a);
        put4(out.uniforms + 8, w.r, w.g, w.b, w.a);
        put4(out.uniforms + 12, p.f(P_Highlight), p.f(P_HighlightAlpha) / 100, p.f(P_TextureAlpha) / 100, 0);
        ctx.approximate("Gooch: inferred standard Gooch weights (PB4G-Q6)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.gooch", OBC_VERSION(1, 0, 0), "Gooch shader (cool-to-warm shading)", Gooch)
