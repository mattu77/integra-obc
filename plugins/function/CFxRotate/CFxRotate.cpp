// CFxRotate (specs/plugins/b4c.md PB4C§3): rotates every active child of its container at draw
// time about the chosen axis by begin + (end − begin)·f_i degrees (right-handed; the common timing
// model of PB4C§1), the pivot the anchor point of the child's own object-space box. Nothing is
// stored (PB4C§0) [V exact for z; x / y rotations measured through the perspective only].
#include "CFxRotateParams.h"

#include <ContainerFxKit.h>

#include <algorithm>

using namespace obc::plugins::CFxRotate;
namespace cfx = obc::cfx;

namespace {

class CFxRotate
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFxRotate.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxRotate::params(); }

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
        const int h = int(p.i(P_anchor_h)), v = int(p.i(P_anchor_v)), axis = std::clamp(int(p.i(P_use_axis)), 0, 2);
        const double b = p.f(P_begin), e = p.f(P_end);
        for (size_t i = 0; i < kids.size(); ++i) {
            const double a = b + (e - b) * f[i];
            const cfx::Mat4 r = axis == 0 ? cfx::Mat4::rotationX(a) : axis == 1 ? cfx::Mat4::rotationY(a) : cfx::Mat4::rotationZ(a);
            cfx::ChildFx &fx = m_fx.add(kids[i].node.h);
            fx.after = cfx::aboutPivot(cfx::anchorPoint(h, v, kids[i].box), r);
            fx.hasAfter = true;
        }
        if (approx)
            ctx.approximate("CFxRotate: Random order uses OBC's own permutation (PB4A-Q7)");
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

OBC_PLUGIN_MODULE("org.integra.obc.cfxrotate", OBC_VERSION(1, 0, 0), "CFX Rotate container effect (per-child rotation at draw time)", CFxRotate)
