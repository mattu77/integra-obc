// The Emboss shader plugin (specs/plugins/b4g.md PB4G§2.5): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.5.
#include "EmbossParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::Emboss;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class Emboss
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Emboss.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/Emboss.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Emboss::params(); }

    // v[0] = (direction s, t in texels, strength, on).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        static const double dir[5][2] = {{0, 0}, {1, -1}, {-1, -1}, {1, 1}, {-1, 1}}; // None, SE, SW, NE, NW (t up)
        const int k = std::clamp(int(p.i(P_uDirection)), 0, 4);
        put4(out.uniforms, dir[k][0], dir[k][1], p.f(P_emboss) / 50, k == 0 ? 0 : 1);
        ctx.approximate("Emboss: inferred relief (PB4G§2.5)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.emboss", OBC_VERSION(1, 0, 0), "Emboss shader (a relief from the texture)", Emboss)
