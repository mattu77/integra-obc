// The Cartoon shader plugin (specs/plugins/b4g.md PB4G§2.8): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.8.
#include "CartoonParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::Cartoon;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class Cartoon
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cartoon.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/Cartoon.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cartoon::params(); }

    // v[0] = (shades, edge width, silhouette width, 0), v[1] = silhouette colour, v[2] = surface high, v[3] = surface low.
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        put4(out.uniforms, double(std::clamp(int(p.i(P_Shades)), 0, 9) + 1), p.f(P_EdgeWidth) / 100, p.f(P_SiluetteWidth) / 100, 0);
        const OBCColor s = p.color(P_SiluetteColor), h = p.color(P_SurfaceHigh), l = p.color(P_SurfaceLow);
        put4(out.uniforms + 4, s.r, s.g, s.b, s.a);
        put4(out.uniforms + 8, h.r, h.g, h.b, h.a);
        put4(out.uniforms + 12, l.r, l.g, l.b, l.a);
        ctx.approximate("Cartoon: edges and silhouette inferred (PB4G§2.8)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cartoon", OBC_VERSION(1, 0, 0), "Cartoon shader (banded toon shading with a silhouette)", Cartoon)
