// The LightingShader shader plugin (specs/plugins/b4g.md PB4G§2.10): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.10.
#include "LightingShaderParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::LightingShader;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class LightingShader
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/LightingShader.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/LightingShader.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::LightingShader::params(); }

    // v[0] = (specular type, 0, 0, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        put4(out.uniforms, double(std::clamp(int(p.i(P_specular_type)), 0, 3)), 0, 0, 0);
        ctx.approximate("LightingShader: inferred specular models (PB4G§2.10)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.lightingshader", OBC_VERSION(1, 0, 0), "Per-pixel lighting shader (the classic lighting per fragment)", LightingShader)
