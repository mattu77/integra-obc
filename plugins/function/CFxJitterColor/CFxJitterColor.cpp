// CFxJitterColor (specs/plugins/b4c.md PB4C§7): CFxColor with a random mix: every material-less
// child is drawn ColorBegin → ColorEnd at f_i shifted by a random share of randomness % (0: the
// plain interpolation [V]; 100: per-child colours between begin and end [V]; OBC's own
// generator, PB4A-Q7 [I]). Nothing is stored (PB4C§0).
#include "CFxJitterColorParams.h"

#include <ContainerFxKit.h>

#include <algorithm>

using namespace obc::plugins::CFxJitterColor;
namespace cfx = obc::cfx;

namespace {

class CFxJitterColor
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFxJitterColor.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxJitterColor::params(); }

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
        const double r = p.f(P_randomness) / 100.0;
        const OBCColor a = p.color(P_ColorBegin), b = p.color(P_ColorEnd);
        const uint64_t salt = p.revision();
        for (size_t i = 0; i < kids.size(); ++i) {
            const double u = r > 0 ? cfx::unitHash(uint64_t(t.seed), i, salt) - 0.5 : 0.0;
            const double g = std::clamp(f[i] + u * r * f[i] * 2, 0.0, 1.0);
            cfx::ChildFx &fx = m_fx.add(kids[i].node.h);
            fx.color = cfx::lerp(a, b, g);
            fx.hasColor = true;
        }
        if (r > 0 || approx)
            ctx.approximate("CFxJitterColor: own random generator (PB4A-Q7)");
        return OBC_OK;
    }

    void adjustColor(obc::Context &ctx, OBCNode owner, OBCColor &color) const
    {
        if (owner.h != ctx.self().h)
            m_fx.adjustColor(owner, color);
    }

private:
    cfx::ChildFxTable m_fx;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cfxjittercolor", OBC_VERSION(1, 0, 0), "CFX Jitter Color container effect", CFxJitterColor)
