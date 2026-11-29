// CFxScale (specs/plugins/b4c.md PB4C§2): scales every active child of its container at draw
// time on the `use_axis` axes by begin + (end − begin)·f_i (f_i from the common timing model of
// PB4C§1, the TextFX model with children instead of characters), about the anchor point of the
// child's own object-space box, the other axes 1. Nothing is stored (PB4C§0) [V exact].
#include "CFxScaleParams.h"

#include <ContainerFxKit.h>

#include <algorithm>

using namespace obc::plugins::CFxScale;
namespace cfx = obc::cfx;

namespace {

class CFxScale
{
public:
    static constexpr bool kAxes[7][3] = {{true, false, false}, {false, true, false}, {false, false, true}, {true, true, false},
                                         {true, false, true},  {false, true, true}, {true, true, true}};
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFxScale.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxScale::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index) { cfx::clampProgress(ctx, index); }

    OBCResult execute(obc::Context &ctx)
    {
        m_fx.clear();
        const obc::Params p = ctx.params();
        const cfx::Timing t = cfx::timingFrom(p);
        const std::vector<cfx::Child> kids = cfx::children(ctx, ctx.self(), t.order, t.orderDirection);
        if (kids.empty())
            return OBC_OK;
        bool approx = false;
        const std::vector<double> f = cfx::weights(t, kids.size(), &approx);
        const int h = int(p.i(P_anchor_h)), v = int(p.i(P_anchor_v));
        const auto &use = kAxes[std::clamp(int(p.i(P_use_axis)), 0, 6)];
        const bool lock = p.b(P_lock_axis);
        const double b[3] = {lock ? p.f(P_begin) : p.f(P_begin_x), lock ? p.f(P_begin) : p.f(P_begin_y), lock ? p.f(P_begin) : p.f(P_begin_z)};
        const double e[3] = {lock ? p.f(P_end) : p.f(P_end_x), lock ? p.f(P_end) : p.f(P_end_y), lock ? p.f(P_end) : p.f(P_end_z)};
        for (size_t i = 0; i < kids.size(); ++i) {
            cfx::Vec3 s{1, 1, 1};
            double *sv[3] = {&s.x, &s.y, &s.z};
            for (int k = 0; k < 3; ++k)
                if (use[k])
                    *sv[k] = b[k] + (e[k] - b[k]) * f[i];
            cfx::ChildFx &fx = m_fx.add(kids[i].node.h);
            fx.after = cfx::aboutPivot(cfx::anchorPoint(h, v, kids[i].box), cfx::Mat4::scaling(s));
            fx.hasAfter = true;
        }
        if (approx)
            ctx.approximate("CFxScale: Random order uses OBC's own permutation (PB4A-Q7)");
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

OBC_PLUGIN_MODULE("org.integra.obc.cfxscale", OBC_VERSION(1, 0, 0), "CFX Scale container effect (per-child scale at draw time)", CFxScale)
