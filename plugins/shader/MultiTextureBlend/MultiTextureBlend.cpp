// The MultiTextureBlend shader plugin (specs/plugins/b4g.md PB4G§2.12, render/multitexture.md MTX§6.1): a
// classic shader stage, V3 scenes only (accepted in V4 scenes with no effect, as measured, PB4G§0), that
// blends texture units 1 and 2 of the drawing (stage template 4).
#include "MultiTextureBlendParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::MultiTextureBlend;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class MultiTextureBlend
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/MultiTextureBlend.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/MultiTextureBlend.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::MultiTextureBlend::params(); }

    // v[0] = (blend, 0, 0, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        put4(out.uniforms, std::clamp(p.f(P_fBlend), 0.0, 100.0) / 100, 0, 0, 0);
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.multitextureblend", OBC_VERSION(1, 0, 0), "Multi-texture blend shader (two texture units mixed)", MultiTextureBlend)
