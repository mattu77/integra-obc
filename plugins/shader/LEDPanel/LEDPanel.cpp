// The LEDPanel shader plugin (specs/plugins/b4g.md PB4G§2.14): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.14.
#include "LEDPanelParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::LEDPanel;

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

class LEDPanel
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/LEDPanel.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.stage = "stages/LEDPanel.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::LEDPanel::params(); }

    // v[0] = (cells u, v, dot radius, luminance steps), v[1] = (luminance boost, colour boost, burnt-out fraction, noise), v[2] = background.
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        const std::string_view ref = trim(p.str(P_Noise));
        const uint32_t rev = p.block()->values[P_Noise].s.rev;
        if (rev != m_resolvedRev) {
            m_image = ref.empty() ? OBCImage{0} : ctx.resolveImage(ref);
            m_resolvedRev = rev;
        }
        const double pixel = std::max<double>(1, double(p.i(P_PixelSize)));
        put4(out.uniforms, std::max(1.0, 2 * double(p.i(P_BillboardSizeX)) / pixel), std::max(1.0, 2 * double(p.i(P_BillboardSizeY)) / pixel),
             p.f(P_PixelRadius), double(p.i(P_LuminanceSteps)));
        put4(out.uniforms + 4, p.f(P_LuminanceBoost) / 100, p.f(P_ColorBoost) / 100, p.f(P_BurntOutPercent) / 100, m_image.h ? 1 : 0);
        const OBCColor b = p.color(P_BackgroundColor);
        put4(out.uniforms + 8, b.r, b.g, b.b, b.a);
        if (m_image.h) {
            out.texture_count = 1;
            out.images[0] = m_image;
            out.samplers[0] = p.i(P_Wrap) == 1 ? OBC_SAMPLER_NEAREST_CLAMP : OBC_SAMPLER_NEAREST_REPEAT;
        }
        ctx.approximate("LEDPanel: inferred cell maths (PB4G-Q8)");
        return true;
    }

private:
    mutable uint32_t m_resolvedRev = ~0u;
    mutable OBCImage m_image{0};
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.ledpanel", OBC_VERSION(1, 0, 0), "LED panel shader (the texture as a dot matrix)", LEDPanel)
