// The FilterBlendImage shader plugin (specs/plugins/b2-effects.md PB2E§5): an image blended
// over the drawing with one of 16 separable modes; formulas [I] (no frames, PB2-Q3). The image
// reference is resolved by the host as for ImageMask (C-S4). Classic (V3) only [I].
#include "FilterBlendImageParams.h"

#include <algorithm>
#include <string_view>

using namespace obc::plugins::FilterBlendImage;

namespace {

std::string_view trim(std::string_view s)
{
    auto space = [](unsigned char c) { return c == ' ' || (c >= 9 && c <= 13); };
    while (!s.empty() && space(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && space(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

class FilterBlendImage
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/FilterBlendImage.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3;
        s.stage = "stages/FilterBlendImage.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::FilterBlendImage::params(); }

    // v[0] = (position x, y, scale x, y) as fractions, v[1] = (mode, blend, multiply alpha, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        const std::string_view ref = trim(p.str(P_Image));
        if (ref.empty())
            return false;
        const uint32_t rev = p.block()->values[P_Image].s.rev;
        if (rev != m_resolvedRev) {
            m_image = ctx.resolveImage(ref);
            m_resolvedRev = rev;
        }
        if (!m_image.h) {
            ctx.approximate("FilterBlendImage image not resolved (C-S4)");
            return false;
        }
        const float rows[8] = {float(p.f(P_PositionX) / 100), float(p.f(P_PositionY) / 100), float(std::max(1e-6, p.f(P_ScaleX) / 100)),
                               float(std::max(1e-6, p.f(P_ScaleY) / 100)), float(p.i(P_Mode)), float(p.f(P_Blend) / 100),
                               p.b(P_MultiplyAlpha) ? 1.0f : 0.0f, 0};
        for (int k = 0; k < 8; ++k)
            out.uniforms[k] = rows[k];
        out.texture_count = 1;
        out.images[0] = m_image;
        out.samplers[0] = p.i(P_Wrap) == 1 ? OBC_SAMPLER_LINEAR_CLAMP : OBC_SAMPLER_LINEAR_REPEAT;
        ctx.approximate("FilterBlendImage: inferred blend formulas (PB2-Q3)");
        return true;
    }

private:
    mutable uint32_t m_resolvedRev = 0;
    mutable OBCImage m_image{0};
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.filterblendimage", OBC_VERSION(1, 0, 0), "Blend Image shader (an image blended over the drawing)", FilterBlendImage)
