// CFxJitterAlpha (specs/plugins/b4c.md PB4C§7): the drawn opacity of every active child is
// alpha_max + (alpha_min − alpha_max)·f_i plus a random share of randomness % of the range,
// weighted by f_i (randomness 0: the plain interpolation [V]; the generator is OBC's own,
// PB4A-Q7 [I]). Nothing is stored (PB4C§0).
#include "CFxJitterAlphaParams.h"

#include <ContainerFxKit.h>

#include <algorithm>

using namespace obc::plugins::CFxJitterAlpha;
namespace cfx = obc::cfx;

namespace {

class CFxJitterAlpha
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFxJitterAlpha.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxJitterAlpha::params(); }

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
        const double lo = p.f(P_alpha_min), hi = p.f(P_alpha_max), r = p.f(P_randomness) / 100.0;
        // The random values change with every parameter change and are deterministic per seed [V].
        const uint64_t salt = p.revision();
        for (size_t i = 0; i < kids.size(); ++i) {
            const double u = r > 0 ? cfx::unitHash(uint64_t(t.seed), i, salt) : 0.0;
            const double a = hi + (lo - hi) * f[i] + u * r * (hi - lo) * f[i];
            cfx::ChildFx &fx = m_fx.add(kids[i].node.h);
            fx.alpha = std::clamp(a / 100.0, 0.0, 1.0);
            fx.hasAlpha = true;
        }
        if (r > 0 || approx)
            ctx.approximate("CFxJitterAlpha: own random generator (PB4A-Q7)");
        return OBC_OK;
    }

    void adjustAlpha(obc::Context &ctx, OBCNode owner, double &alpha) const
    {
        if (owner.h != ctx.self().h)
            m_fx.adjustAlpha(owner, alpha);
    }

private:
    cfx::ChildFxTable m_fx;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cfxjitteralpha", OBC_VERSION(1, 0, 0), "CFX Jitter Alpha container effect", CFxJitterAlpha)
