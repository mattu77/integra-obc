// The DropShadow shader plugin (specs/plugins/b4g.md PB4G§2.4): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.4.
#include "DropShadowParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::DropShadow;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class DropShadow
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DropShadow.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/DropShadow.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DropShadow::params(); }

    // v[0] = (offset s, t, threshold, soft), v[1] = (soft width, 0, 0, 0), v[2] = shadow colour.
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        const double a = p.f(P_ShadowDirection) * 3.14159265358979323846 / 180, d = p.f(P_ShadowDistance) / 100;
        put4(out.uniforms, d * std::cos(a), -d * std::sin(a), p.f(P_ShadowThreshold) / 100, p.b(P_SoftShadow) ? 1 : 0);
        put4(out.uniforms + 4, 0.5 * p.f(P_SoftDistance), 0, 0, 0);
        const OBCColor c = p.color(P_ShadowColor);
        put4(out.uniforms + 8, c.r, c.g, c.b, c.a);
        ctx.approximate("DropShadow: inferred model, no frame (PB4G-Q3)");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dropshadow", OBC_VERSION(1, 0, 0), "Drop shadow shader (a 2D shadow of the texture alpha)", DropShadow)
