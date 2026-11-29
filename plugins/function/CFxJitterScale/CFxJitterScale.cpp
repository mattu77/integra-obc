// CFxJitterScale (specs/plugins/b4c.md PB4C§7): scales every active child on the `use_axis` axes
// by a random factor between min and max, weighted by f_i and `randomness` (r 0 → 1 exactly [V];
// r 1 at the defaults → 0.5 … 1.5 [V coarse]), about the anchor point of the child's box.
// OBC's own generator (PB4A-Q7 [I]); nothing is stored (PB4C§0).
#include "CFxJitterScaleParams.h"

#include <ContainerFxKit.h>

#include <algorithm>

using namespace obc::plugins::CFxJitterScale;
namespace cfx = obc::cfx;

namespace {

class CFxJitterScale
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
        s.icon = "icons/CFxJitterScale.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxJitterScale::params(); }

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
        const double lo[3] = {lock ? p.f(P_min) : p.f(P_min_x), lock ? p.f(P_min) : p.f(P_min_y), lock ? p.f(P_min) : p.f(P_min_z)};
        const double hi[3] = {lock ? p.f(P_max) : p.f(P_max_x), lock ? p.f(P_max) : p.f(P_max_y), lock ? p.f(P_max) : p.f(P_max_z)};
        const double rnd[3] = {lock ? p.f(P_randomness) : p.f(P_randomness_x), lock ? p.f(P_randomness) : p.f(P_randomness_y),
                               lock ? p.f(P_randomness) : p.f(P_randomness_z)};
        const uint64_t salt = p.revision();
        bool any = false;
        for (size_t i = 0; i < kids.size(); ++i) {
            cfx::Vec3 s{1, 1, 1};
            double *sv[3] = {&s.x, &s.y, &s.z};
            for (int k = 0; k < 3; ++k) {
                if (!use[k] || rnd[k] <= 0)
                    continue;
                // 1 + f·r·(lerp(min, max, u) − 1): r 0.2 → 1 ± 0.1, r 1 → min … max at the defaults.
                const double u = cfx::unitHash(uint64_t(t.seed), i, salt, uint64_t(k));
                *sv[k] = 1 + f[i] * rnd[k] * (lo[k] + (hi[k] - lo[k]) * u - 1);
                any = true;
            }
            cfx::ChildFx &fx = m_fx.add(kids[i].node.h);
            fx.after = cfx::aboutPivot(cfx::anchorPoint(h, v, kids[i].box), cfx::Mat4::scaling(s));
            fx.hasAfter = true;
        }
        if (any || approx)
            ctx.approximate("CFxJitterScale: own random generator (PB4A-Q7)");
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

OBC_PLUGIN_MODULE("org.integra.obc.cfxjitterscale", OBC_VERSION(1, 0, 0), "CFX Jitter Scale container effect", CFxJitterScale)
