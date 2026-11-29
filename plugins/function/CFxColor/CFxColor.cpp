// CFxColor (specs/plugins/b4c.md PB4C§4): colours every active child of its container at draw
// time, ColorBegin → ColorEnd interpolated per component by f_i (the common timing model of
// PB4C§1), the alpha as the drawn opacity. Only children without a material of their own take the
// colour (the host calls the colour hook for the classic pipeline's material-less drawing alone,
// SKA§15); in V4 nothing changes [V] (PB4C-Q4). Nothing is stored (PB4C§0).
#include "CFxColorParams.h"

#include <ContainerFxKit.h>

using namespace obc::plugins::CFxColor;
namespace cfx = obc::cfx;

namespace {

class CFxColor
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFxColor.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxColor::params(); }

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
        const OBCColor a = p.color(P_ColorBegin), b = p.color(P_ColorEnd);
        for (size_t i = 0; i < kids.size(); ++i) {
            cfx::ChildFx &fx = m_fx.add(kids[i].node.h);
            fx.color = cfx::lerp(a, b, f[i]);
            fx.hasColor = true;
        }
        if (approx)
            ctx.approximate("CFxColor: Random order uses OBC's own permutation (PB4A-Q7)");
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

OBC_PLUGIN_MODULE("org.integra.obc.cfxcolor", OBC_VERSION(1, 0, 0), "CFX Color container effect (per-child colour at draw time)", CFxColor)
