// The FilterSepia shader plugin (specs/plugins/b2-effects.md PB2E§4): a sepia / duotone colour
// stage, maths [I] (no frames, PL-Q1, PB2-Q3); like the B1 shaders it acts in classic (V3)
// scenes only [I: the B1 shaders had no effect in V4]. Approximate.
#include "FilterSepiaParams.h"

using namespace obc::plugins::FilterSepia;

namespace {

class FilterSepia
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/FilterSepia.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3;
        s.stage = "stages/FilterSepia.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::FilterSepia::params(); }

    // v[0] = (desaturation, tone) as fractions, v[1] = light, v[2] = dark (straight RGBA).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        const OBCColor l = p.color(P_LightColor), d = p.color(P_DarkColor);
        const float rows[12] = {float(p.f(P_Desaturation) / 100), float(p.f(P_Tone) / 100), 0, 0, l.r, l.g, l.b, l.a, d.r, d.g, d.b, d.a};
        for (int k = 0; k < 12; ++k)
            out.uniforms[k] = rows[k];
        ctx.approximate("FilterSepia: inferred colour maths (PB2-Q3)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.filtersepia", OBC_VERSION(1, 0, 0), "Sepia shader (a duotone colour stage)", FilterSepia)
