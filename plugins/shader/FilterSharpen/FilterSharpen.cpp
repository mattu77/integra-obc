// The FilterSharpen shader plugin (specs/plugins/b4g.md PB4G§2.3): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.3.
#include "FilterSharpenParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::FilterSharpen;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class FilterSharpen
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/FilterSharpen.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/FilterSharpen.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::FilterSharpen::params(); }

    // v[0] = (offset in texels, quality, scale, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        put4(out.uniforms, p.f(P_Range) / 100 * 0.5, double(p.i(P_Quality)), p.f(P_Scale) / 100, 0);
        ctx.approximate("FilterSharpen: inferred unsharp mask (PB4G-Q1)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.filtersharpen", OBC_VERSION(1, 0, 0), "Sharpen shader (an unsharp mask on the texture)", FilterSharpen)
