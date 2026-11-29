// The Omo function plugin (specs/plugins/omo.md, POM§2), moved from the
// renderer (SKM§3.4): shows one child (or the first ones).
#include "OmoParams.h"

#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::Omo;

namespace {

class Omo
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Omo.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Omo::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || ctx.childCount(self) == 0)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const int n = int(ctx.childCount(self));
        const int k = std::clamp(int(p.i(P_vis_con)), 0, n - 1);
        const bool keep = p.f(P_keep_vis) != 0;
        for (int i = 0; i < n; ++i)
            ctx.setActive(ctx.child(self, uint32_t(i)), keep ? i <= k : i == k);
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.omo", OBC_VERSION(1, 0, 0), "Omo function (one visible child)", Omo)
