// The AnisotropicLight shader plugin (specs/plugins/b4g.md PB4G§2.11): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.11.
#include "AnisotropicLightParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::AnisotropicLight;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class AnisotropicLight
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/AnisotropicLight.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/AnisotropicLight.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::AnisotropicLight::params(); }

    // no rows.
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        (void)p;
        put4(out.uniforms, 0, 0, 0, 0); // no parameters: every property comes from the material
        ctx.approximate("AnisotropicLight: inferred Heidrich-Seidel specular (PB4G§2.11)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.anisotropiclight", OBC_VERSION(1, 0, 0), "Anisotropic lighting shader (a brushed specular band)", AnisotropicLight)
