// The FrameMask shader plugin (specs/plugins/b4g.md PB4G§2.6): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); measured shape.
#include "FrameMaskParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::FrameMask;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class FrameMask
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/FrameMask.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.flags |= OBC_CLASS_STAGE_ALPHA; // the stage lowers alpha: drawn with the blended items (SKA§32)
        s.stage = "stages/FrameMask.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::FrameMask::params(); }

    // v[0] = (left edge, gradient, right edge, gradient), v[1] = (top, gradient, bottom, gradient) in %, v[2] = (box aspect w/h, 0: the full frame).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        put4(out.uniforms, p.f(P_LeftEdge), p.f(P_LeftGradient), p.f(P_RightEdge), p.f(P_RightGradient));
        put4(out.uniforms + 4, p.f(P_TopEdge), p.f(P_TopGradient), p.f(P_BottomEdge), p.f(P_BottomGradient));
        // Off and 16:9: the full frame (16:9 = Off on a 16:9 output [I]); 4:3 the centred pillar box [V];
        // Custom the centred box of aspect AspectRatio (w/h) [I].
        const int mode = std::clamp(int(p.i(P_AspectRatioMode)), 0, 3);
        const double aspect = mode == 3 ? 4.0 / 3.0 : mode == 2 ? 16.0 / 9.0 : mode == 1 ? p.f(P_AspectRatio) : 0;
        put4(out.uniforms + 8, mode == 2 ? 0 : aspect, 0, 0, 0);
        if (mode == 1)
            ctx.approximate("FrameMask: Custom aspect box inferred");
        if (!p.str(P_TrackedObject).empty())
            ctx.approximate("FrameMask: tracked object not followed");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.framemask", OBC_VERSION(1, 0, 0), "Frame mask shader (soft screen-space frame edges)", FrameMask)
