// CFxJitterPos (specs/plugins/b4c.md PB4C§7): offsets every active child on the `use_axis` axes
// by a random amount within about ±0.25·range·f_i, zero for randomness 0 [V coarse]; lock_axis 0
// uses the per-axis ranges. OBC's own generator (PB4A-Q7 [I]); nothing is stored (PB4C§0).
#include "CFxJitterPosParams.h"

#include <ContainerFxKit.h>

#include <algorithm>

using namespace obc::plugins::CFxJitterPos;
namespace cfx = obc::cfx;

namespace {

class CFxJitterPos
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
        s.icon = "icons/CFxJitterPos.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxJitterPos::params(); }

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
        const auto &use = kAxes[std::clamp(int(p.i(P_use_axis)), 0, 6)];
        const bool lock = p.b(P_lock_axis);
        const double range[3] = {lock ? p.f(P_range) : p.f(P_range_x), lock ? p.f(P_range) : p.f(P_range_y), lock ? p.f(P_range) : p.f(P_range_z)};
        const double rnd[3] = {lock ? p.f(P_randomness) : p.f(P_randomness_x), lock ? p.f(P_randomness) : p.f(P_randomness_y),
                               lock ? p.f(P_randomness) : p.f(P_randomness_z)};
        const uint64_t salt = p.revision();
        bool any = false;
        for (size_t i = 0; i < kids.size(); ++i) {
            cfx::Vec3 d{0, 0, 0};
            double *dv[3] = {&d.x, &d.y, &d.z};
            for (int k = 0; k < 3; ++k) {
                if (!use[k] || rnd[k] <= 0 || range[k] == 0)
                    continue;
                // Within ±0.25·range (the measured spread, independent of the randomness amount > 0).
                const double u = cfx::unitHash(uint64_t(t.seed), i, salt, uint64_t(k)) - 0.5;
                *dv[k] = u * 0.5 * range[k] * f[i];
                any = true;
            }
            cfx::ChildFx &fx = m_fx.add(kids[i].node.h);
            fx.before = cfx::Mat4::translation(d);
            fx.hasBefore = true;
        }
        if (any || approx)
            ctx.approximate("CFxJitterPos: own random generator (PB4A-Q7)");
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

OBC_PLUGIN_MODULE("org.integra.obc.cfxjitterpos", OBC_VERSION(1, 0, 0), "CFX Jitter Position container effect", CFxJitterPos)
