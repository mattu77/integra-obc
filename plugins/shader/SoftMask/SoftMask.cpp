// The SoftMask shader plugin (specs/plugins/shaders.md, PSH§2): a straight soft
// edge fixed to the output frame, as measured in classic (V3) scenes [V]. The
// alpha maths is the stage function stages/SoftMask.glsl; this side resolves the
// centre (CenterX / CenterY, or the tracked container's projected origin, PSH§2.4).
#include "SoftMaskParams.h"

#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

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
        s.info = "This shader creates a soft mask in screen space.";
        s.icon = "icons/SoftMask.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // pixel-identical to no shader in 22 V4 frames [V]
        s.flags |= OBC_CLASS_STAGE_ALPHA; // the stage lowers alpha: drawn with the blended items (SKA§32)
        s.stage = "stages/SoftMask.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::SoftMask::params(); }

    // Uniform rows (PSH§2.2): v[0] = (centre x from the left, centre y from the TOP, as fractions of
    // the frame; direction cos θ, sin θ with y down), v[1] = (Progress, GradientWidth, Blank as
    // fractions of the frame width; 0), v[2] = (invert, mirror, 0, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        double cx = p.f(P_CenterX) / 100.0, cy = 1.0 - p.f(P_CenterY) / 100.0;
        // PSH§2.4: a visible tracked container's origin, projected, replaces the centre; a hidden
        // one gives the frame centre; an unresolved reference leaves CenterX / CenterY. A save
        // writes the centre in force.
        const OBCNode target = ctx.containerParam(P_trackedObject);
        if (target.h != 0) {
            cx = cy = 0.5;
            if (ctx.active(target)) {
                OBCMat4 m{};
                double xy[2] = {0.5, 0.5};
                if (ctx.worldMatrix(target, &m) == OBC_OK && ctx.framePosition(OBCVec3{m.m[12], m.m[13], m.m[14]}, xy)) {
                    cx = xy[0];
                    cy = xy[1];
                } else {
                    ctx.approximate("SoftMask: tracked container behind the camera, frame centre used");
                }
            }
            ctx.setSavedNumber(P_CenterX, cx * 100.0);
            ctx.setSavedNumber(P_CenterY, (1.0 - cy) * 100.0);
        } else {
            ctx.setSavedNumber(P_CenterX, 0, false);
            ctx.setSavedNumber(P_CenterY, 0, false);
        }
        // KeepAspect has no effect on a 16:9 frame [V]; what it changes elsewhere is not measured (SM-Q1).
        if (p.f(P_KeepAspect) == 0 && std::abs(ctx.frameAspect() - 16.0 / 9.0) > 1e-3)
            ctx.approximate("SoftMask: KeepAspect off on a frame that is not 16:9");
        // Rotation turns clockwise on screen and is periodic in 360 (PSH§2.2).
        const double r = obc::math::radians(std::fmod(p.f(P_Rotation), 360.0));
        put4(out.uniforms, cx, cy, std::cos(r), std::sin(r));
        put4(out.uniforms + 4, p.f(P_Progress) / 100.0, p.f(P_GradientWidth) / 100.0, p.f(P_Blank) / 100.0, 0);
        put4(out.uniforms + 8, p.f(P_Invert) != 0 ? 1 : 0, p.f(P_MirrorGradient) != 0 ? 1 : 0, 0, 0);
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.softmask", OBC_VERSION(1, 1, 0), "SoftMask shader (a soft edge alpha stage)", SoftMask)
