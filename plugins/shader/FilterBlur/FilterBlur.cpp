// The FilterBlur shader plugin (specs/plugins/b4g.md PB4G§2.1): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.1.
#include "FilterBlurParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::FilterBlur;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class FilterBlur
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/FilterBlur.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/FilterBlur.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::FilterBlur::params(); }

    // v[0] = (offset in texels, quality, 0, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        put4(out.uniforms, p.f(P_Range) / 100 * 0.5, double(p.i(P_Quality)), 0, 0);
        ctx.approximate("FilterBlur: inferred kernel (PB4G-Q1)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.filterblur", OBC_VERSION(1, 0, 0), "Blur shader (a texture blur)", FilterBlur)
