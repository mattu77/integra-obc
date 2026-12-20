// The ImageMask shader plugin (specs/plugins/shaders.md, PSH§3), moved from the
// renderer (SKM§3.5): an image as an alpha mask [I]. How a set image is
// referenced is open (C-S4): the host tries the value as an asset uuid.
#include "ImageMaskParams.h"

#include <obc/math.hpp>

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::ImageMask;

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

class ImageMask
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ImageMask.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // pixel-identical to no shader in 22 V4 frames [V]
        s.flags |= OBC_CLASS_STAGE_ALPHA; // the stage lowers alpha: drawn with the blended items (SKA§32)
        s.stage = "stages/ImageMask.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ImageMask::params(); }

    // Uniform rows: v[0] = (position x, y, scale x, y) as fractions, v[1] = (blend, invert,
    // alpha only, fit object), v[2] = (clamp, 0, 0, 0); texture 0 is the mask.
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        const std::string_view ref = trim(p.str(P_Image));
        if (ref.empty())
            return false;
        // The host's resolution is cached per value of the parameter (its revision).
        const uint32_t rev = p.block()->values[P_Image].s.rev;
        if (rev != m_resolvedRev) {
            m_image = ctx.resolveImage(ref);
            m_resolvedRev = rev;
        }
        const OBCImage img = m_image;
        if (!img.h) {
            ctx.approximate("ImageMask image not resolved (C-S4)");
            return false;
        }
        if (p.f(P_SoftMask) != 0)
            ctx.approximate("ImageMask soft mask ignored");
        if (int(p.i(P_MaskAspect)) == 1)
            ctx.approximate("ImageMask mask aspect ignored");
        put4(out.uniforms, p.f(P_PositionX) / 100, p.f(P_PositionY) / 100, std::max(1e-6, p.f(P_ScaleX) / 100), std::max(1e-6, p.f(P_ScaleY) / 100));
        put4(out.uniforms + 4, p.f(P_Blend) / 100, p.f(P_Invert) != 0 ? 1 : 0, p.f(P_AlphaOnly) != 0 ? 1 : 0, int(p.i(P_Fit)) == 1 ? 1 : 0);
        put4(out.uniforms + 8, int(p.i(P_Wrap)) == 1 ? 1 : 0, 0, 0, 0);
        out.texture_count = 1;
        out.images[0] = img;
        out.samplers[0] = int(p.i(P_Wrap)) == 1 ? OBC_SAMPLER_LINEAR_CLAMP : OBC_SAMPLER_LINEAR_REPEAT;
        return true;
    }

private:
    mutable uint32_t m_resolvedRev = 0; // 0: not resolved yet (string revisions start at 1)
    mutable OBCImage m_image{0};
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.imagemask", OBC_VERSION(1, 0, 0), "Image Mask shader (an image as an alpha mask)", ImageMask)
