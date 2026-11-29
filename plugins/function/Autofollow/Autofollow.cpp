// The Autofollow function plugin (specs/plugins/autofollow.md, PAF§3, §4), moved
// from the renderer (SKM§3.4): places its container next to a reference
// container's box; the same reads in the same order as before (the gate).
#include "AutofollowParams.h"

#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::Autofollow;

namespace {

class Autofollow
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Autofollow.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Autofollow::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const bool skipHidden = p.f(P_ignoreDefOnHide) != 0;
        const int index = int(ctx.index(self));
        OBCNode ref{0};
        switch (int(p.i(P_WHICH_CONTAINER))) {
        case 0: // PREV
            for (int i = index - 1; i >= 0 && !ref.h; --i)
                if (!skipHidden || ctx.active(ctx.sibling(self, uint32_t(i))))
                    ref = ctx.sibling(self, uint32_t(i));
            break;
        case 1: // FIRST
            for (int i = 0; i < index && !ref.h; ++i)
                if (!skipHidden || ctx.active(ctx.sibling(self, uint32_t(i))))
                    ref = ctx.sibling(self, uint32_t(i));
            break;
        default: // OTHER
            ref = ctx.containerParam(P_REFER_CONTAINER);
            break;
        }
        if (!ref.h || ref.h == self.h)
            return OBC_OK;
        const double def = p.f(P_DEFAULT_DISTANCE), maxd = p.f(P_MAXIMUM_DISTANCE);
        double gap = def + p.f(P_PROGRESS) / 100.0 * (maxd - def);
        if (!ctx.active(ref) && p.f(P_ignoreDistOnRefHide) != 0)
            gap = 0;
        // Only the box sizes enter (times the container's own scaling; rotation ignored).
        const OBCBox rb = ctx.box(ref), sb = ctx.box(self);
        const OBCVec3 rs = ctx.scaling(ref), ss = ctx.scaling(self), rp = ctx.position(ref);
        OBCVec3 pos = ctx.position(self);
        static const int axes[6][2] = {{0, -1}, {1, -1}, {2, -1}, {0, 1}, {0, 2}, {1, 2}};
        const int *dir = axes[std::clamp(int(p.i(P_DIRECTION)), 0, 5)];
        static const uint32_t prev[] = {P_X_PREV_CENTER, P_Y_PREV_CENTER, P_Z_PREV_CENTER};
        static const uint32_t local[] = {P_X_LOCAL_CENTER, P_Y_LOCAL_CENTER, P_Z_LOCAL_CENTER};
        const bool negative = p.f(P_PLUSS) != 0;
        for (int a = 0; a < 2 && dir[a] >= 0; ++a) {
            const int k = dir[a];
            const double S = sizeOf(rb, k) * comp(rs, k), s = sizeOf(sb, k) * comp(ss, k);
            const double pp = int(p.i(prev[k])), l = int(p.i(local[k]));
            const double r = comp(rp, k);
            setComp(pos, k, negative ? r - S * pp / 2 - gap - s * (1 - l / 2) : r + S * (1 - pp / 2) + gap + s * l / 2);
        }
        ctx.setPosition(self, pos);
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.autofollow", OBC_VERSION(1, 0, 0), "Auto Follow function (places its container next to a reference)", Autofollow)
