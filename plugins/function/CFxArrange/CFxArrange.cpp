// CFxArrange (specs/plugins/b4c.md PB4C§5): places the active children of its container on a
// circle or a wave in the container's space at draw time (no common timing block). With x_i the
// child's stored x, Δ_i = x_i − x_0, R = diameter/2: circle Relative θ_i = (Δ_i·scale/100)/R +
// 2π·offset/100, the child at (R·sin θ, R·cos θ, 0) [V exact]; Absolute θ_i = 2π·Δ_i/L + offset
// with L ≈ Δ_last + bbos_offset·w [I]; `align` turns the child by −(θ + bbos_offset·w/(2R)) about
// (x_min, y centre) of its box [I]; Counterclockwise mirrors x and turns the child over (back face)
// [V]; `rotation` turns the set about the x axis [V]. Wave: x' = Δ·scale/100 + 2πR·offset/100 on the
// x axis, the alignment angle from the wave's slope [I] (PB4C-Q5). orientation / shift / damping /
// justify change nothing [V]. Nothing is stored (PB4C§0).
#include "CFxArrangeParams.h"

#include <ContainerFxKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::plugins::CFxArrange;
namespace cfx = obc::cfx;

namespace {

constexpr double Pi = 3.14159265358979323846;

class CFxArrange
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFxArrange.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxArrange::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        m_fx.clear();
        const obc::Params p = ctx.params();
        const std::vector<cfx::Child> kids = cfx::children(ctx, ctx.self(), 0, 0); // tree order [V]
        if (kids.empty())
            return OBC_OK;
        const double R = std::max(p.f(P_diameter), 0.1) / 2, scale = p.f(P_scale) / 100.0, off = 2 * Pi * p.f(P_offset) / 100.0;
        const bool wave = p.i(P_shape) == 1, absolute = p.i(P_positioning) == 1, ccw = p.i(P_direction) == 1, align = p.b(P_align);
        const double bbos = p.f(P_bbos_offset), rotation = p.f(P_rotation);
        const double x0 = kids.front().position.x;
        auto width = [](const cfx::Child &c) { return c.box.valid ? c.box.max[0] - c.box.min[0] : 0.0; };
        const double lastDelta = kids.back().position.x - x0;
        const double L = std::max(1e-9, lastDelta + bbos * width(kids.back()));
        const double waveLength = std::max(p.f(P_wave_length), 1.0), waveHeight = p.f(P_wave_height);
        bool approx = false;
        const cfx::Mat4 tilt = cfx::Mat4::rotationX(rotation);
        for (size_t i = 0; i < kids.size(); ++i) {
            const cfx::Child &c = kids[i];
            const double delta = c.position.x - x0, w = width(c);
            cfx::Vec3 P{0, 0, 0};
            double phi = 0; // the alignment angle (degrees, about z)
            if (!wave) {
                const double theta = absolute ? 2 * Pi * delta / L + off : (delta * scale) / R + off;
                P = {R * std::sin(theta), R * std::cos(theta), 0};
                phi = -obc::math::degrees(theta + bbos * w / (2 * R));
                approx = approx || absolute;
            } else {
                const double x = delta * scale + 2 * Pi * R * p.f(P_offset) / 100.0;
                P = {x, 0, 0};
                phi = obc::math::degrees(std::atan(2 * Pi * waveHeight / waveLength * std::cos(2 * Pi * x / waveLength)));
                approx = true;
            }
            if (ccw) {
                P.x = -P.x;
                approx = true;
            }
            cfx::ChildFx &fx = m_fx.add(c.node.h);
            fx.before = tilt * cfx::Mat4::translation({P.x - c.position.x, P.y - c.position.y, P.z - c.position.z});
            fx.hasBefore = true;
            cfx::Mat4 after = cfx::Mat4::identity();
            bool hasAfter = false;
            if (align) {
                const cfx::Vec3 pivot{c.box.valid ? c.box.min[0] : 0.0, c.box.valid ? (c.box.min[1] + c.box.max[1]) / 2 : 0.0, 0};
                after = cfx::aboutPivot(pivot, cfx::Mat4::rotationZ(phi));
                hasAfter = true;
            }
            if (ccw) {
                // Mirrored in x and turned over about x (the back face shows), as TFxArrange (PB4A§2.4).
                const cfx::Vec3 centre = cfx::anchorPoint(1, 1, c.box);
                after = after * cfx::aboutPivot(centre, cfx::Mat4::rotationX(180) * cfx::Mat4::rotationZ(180));
                hasAfter = true;
            }
            fx.after = after;
            fx.hasAfter = hasAfter;
        }
        if (approx)
            ctx.approximate("CFxArrange: absolute spacing / wave / counterclockwise model inferred (PB4C-Q5)");
        return OBC_OK;
    }

    void adjustMatrix(obc::Context &ctx, OBCNode owner, OBCMat4 &local) const
    {
        if (owner.h != ctx.self().h)
            m_fx.adjustMatrix(owner, local);
    }

private:
    cfx::ChildFxTable m_fx;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cfxarrange", OBC_VERSION(1, 0, 0), "CFX Arrange container effect (children on a circle or wave)", CFxArrange)
