// The SoftMask shader plugin (specs/plugins/shaders.md, PSH§2), moved from the
// renderer (SKM§3.5): a straight soft edge in screen space [I]; the alpha
// maths is the stage function stages/SoftMask.glsl.
#include "SoftMaskParams.h"

#include <obc/math.hpp>

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::SoftMask;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class SoftMask
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/SoftMask.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // pixel-identical to no shader in 22 V4 frames [V]
        s.stage = "stages/SoftMask.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::SoftMask::params(); }

    // Uniform rows: v[0] = (centre x, centre y, direction x, direction y) in % of the frame,
    // v[1] = (progress, gradient width, blank, aspect) in %, v[2] = (invert, mirror, 0, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        if (!p.str(P_trackedObject).empty())
            ctx.approximate("SoftMask tracking ignored");
        const double r = obc::math::radians(p.f(P_Rotation)); // 0° = +x [?]
        put4(out.uniforms, p.f(P_CenterX), p.f(P_CenterY), std::cos(r), std::sin(r));
        put4(out.uniforms + 4, p.f(P_Progress), p.f(P_GradientWidth), p.f(P_Blank), p.f(P_KeepAspect) != 0 ? 16.0 / 9.0 : 1.0);
        put4(out.uniforms + 8, p.f(P_Invert) != 0 ? 1 : 0, p.f(P_MirrorGradient) != 0 ? 1 : 0, 0, 0);
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.softmask", OBC_VERSION(1, 0, 0), "SoftMask shader (a soft edge alpha stage)", SoftMask)
