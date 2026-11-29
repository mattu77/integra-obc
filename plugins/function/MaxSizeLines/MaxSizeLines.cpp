// The MaxSizeLines function plugin (specs/plugins/b2-tools.md PB2T§1): the
// multi-line Maxsize. One factor f = min(1, max width / widest child) scales
// every child (each line is a child container) [V, 10 cases]; inactive
// children are skipped [I].
#include "MaxSizeLinesParams.h"

#include <LayoutKit.h>

#include <algorithm>

using namespace obc::layout;
using namespace obc::plugins::MaxSizeLines;

namespace {

class MaxSizeLines
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/MaxSizeLines.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::MaxSizeLines::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const uint32_t n = ctx.childCount(self);
        double widest = 0;
        for (uint32_t i = 0; i < n; ++i) {
            const OBCNode k = ctx.child(self, i);
            if (ctx.active(k))
                widest = std::max(widest, sizeOf(ctx.box(k), 0)); // object space: its own scaling does not enter
        }
        const double maxWidth = p.f(P_m_fMaxWidth);
        const double f = widest > 0 ? std::min(1.0, maxWidth / widest) : 1.0;
        const double sx = p.f(P_m_fDefaultXscale) * f;
        const double sy = p.b(P_m_iScaleY) ? p.f(P_m_fDefualtYScale) * f : p.f(P_m_fDefualtYScale);
        for (uint32_t i = 0; i < n; ++i) {
            const OBCNode k = ctx.child(self, i);
            if (!ctx.active(k))
                continue;
            OBCVec3 s = ctx.scaling(k);
            s.x = sx;
            s.y = sy;
            ctx.setScaling(k, s);
        }
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.maxsizelines", OBC_VERSION(1, 0, 0), "MaxSizeLines function (scales every line to a common maximum width)", MaxSizeLines)
