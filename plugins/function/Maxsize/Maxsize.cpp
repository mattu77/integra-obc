// The Maxsize function plugin (specs/plugins/maxsize.md, PMS§3), moved from the
// renderer (SKM§3.4): scales its container down to a maximum width or height.
#include "MaxsizeParams.h"

#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::Maxsize;

namespace {

class Maxsize
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Maxsize.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Maxsize::params(); }

    void onLoad(obc::Context &ctx) { m_lastScaleX = ctx.params().f(P_DEFAULT_SCALE_X); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        // The object-space box (the container's own scaling and rotation do not enter).
        const OBCBox b = ctx.box(self);
        const double w = sizeOf(b, 0), h = sizeOf(b, 1);
        const double dsx = p.f(P_DEFAULT_SCALE_X), dsy = p.f(P_DEFAULT_SCALE_Y);
        OBCVec3 s = ctx.scaling(self);
        const bool xMode = int(p.i(P_MAX_SIZE)) == 0;
        // A change of DEFAULT_SCALE_X also writes the axis the mode does not
        // control with its default scale: y = DEFAULT_SCALE_Y in x mode
        // (ms_user), x = DEFAULT_SCALE_X in y mode (ms_modey); a change of
        // DEFAULT_SCALE_Y alone writes nothing [V; the rule I, PL-Q4].
        if (dsx != m_lastScaleX) {
            if (xMode)
                s.y = dsy;
            else
                s.x = dsx;
        }
        m_lastScaleX = dsx;
        if (xMode) {
            const double wx = p.f(P_WIDTH_X);
            const double f = w > 0 ? std::min(1.0, wx / w) : 1.0;
            s.x = dsx * f;
            if (p.f(P_SCALEY) != 0)
                s.y = dsy * f;
        } else {
            const double hy = p.f(P_HEIGHT_Y);
            const double f = h > 0 ? std::min(1.0, hy / h) : 1.0;
            s.y = dsy * f;
            if (p.f(P_SCALEX) != 0)
                s.x = dsx * f;
        }
        ctx.setScaling(self, s);
        return OBC_OK;
    }

private:
    double m_lastScaleX = 1;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.maxsize", OBC_VERSION(1, 0, 0), "MaxSize function (scales its container to a maximum size)", Maxsize)
