// The SimpleBumpMap shader plugin (specs/plugins/b4g.md PB4G§2.7): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.7.
#include "SimpleBumpMapParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::SimpleBumpMap;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

// QString::trimmed() for the image reference (ASCII and Latin-1 white space).
std::string_view trim(std::string_view s)
{
    auto space = [](unsigned char c) { return c == ' ' || (c >= 9 && c <= 13); };
    while (!s.empty() && space(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && space(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

class SimpleBumpMap
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/SimpleBumpMap.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/SimpleBumpMap.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::SimpleBumpMap::params(); }

    // v[0] = (pos u, v, scale u, v), v[1] = (toggle x, y, tangent space, light index); texture 0 = the normal map.
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        const std::string_view ref = trim(p.str(P_NormalMap));
        const uint32_t rev = p.block()->values[P_NormalMap].s.rev;
        if (rev != m_resolvedRev) {
            m_image = ref.empty() ? OBCImage{0} : ctx.resolveImage(ref);
            m_resolvedRev = rev;
        }
        put4(out.uniforms, p.f(P_PosX) / 100, p.f(P_PosY) / 100, p.f(P_ScaleX) / 100, p.f(P_ScaleY) / 100);
        put4(out.uniforms + 4, p.b(P_ToggleX) ? 1 : 0, p.b(P_ToggleY) ? 1 : 0, 0, double(p.i(P_LightSource) - 1));
        if (m_image.h) {
            out.texture_count = 1;
            out.images[0] = m_image;
            out.samplers[0] = p.i(P_Wrap) == 1 ? OBC_SAMPLER_LINEAR_CLAMP : OBC_SAMPLER_LINEAR_REPEAT;
        } else if (!ref.empty()) {
            ctx.approximate("SimpleBumpMap normal map not resolved (C-S4)");
        }
        if (p.b(P_ParallaxMapping))
            ctx.approximate("SimpleBumpMap: parallax mapping not drawn (PB4G-Q5)");
        ctx.approximate("SimpleBumpMap: inferred lighting model (PB4G-Q5)");
        return true;
    }

private:
    mutable uint32_t m_resolvedRev = ~0u;
    mutable OBCImage m_image{0};
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.simplebumpmap", OBC_VERSION(1, 0, 0), "Simple bump map shader (per-pixel lighting with a normal map)", SimpleBumpMap)
