// TFxRotate (PB4A§2.4): begin + (end − begin)·f degrees about X, Y or Z at the anchor
// (default Y, −90 → 0, Center / Center). Exact [V].
#include "TFxRotateParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFxRotate;
namespace tfx = obc::textfx;

namespace {

class TFxRotate
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxRotate.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxRotate::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self) || !ctx.hasCharFx())
            return OBC_OK;
        const obc::Params p = ctx.params();
        const std::vector<tfx::Char> chars = tfx::readChars(ctx, self);
        const tfx::Timing t = tfx::timingFrom(p);
        bool approx = false;
        const std::vector<double> f = tfx::weights(t, chars, &approx);
        const int h = int(p.i(P_anchor_h)), v = int(p.i(P_anchor_v));
        const int axis = std::clamp(int(p.i(P_use_axis)), 0, 2);
        const double b = p.f(P_begin), e = p.f(P_end);
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_ROTATION | OBC_CHARFX_ANCHOR | OBC_CHARFX_USED;
            fx.anchor = tfx::anchorCode(h, v);
            fx.anchor_offset = tfx::anchorOffset(h, v, chars[i].ink);
            const double r = f[i] >= 0 ? b + (e - b) * f[i] : 0;
            fx.rotation = {axis == 0 ? r : 0, axis == 1 ? r : 0, axis == 2 ? r : 0};
            fx.used = OBC_CHARUSE_TRANSFORM | (f[i] >= 0 && chars[i].outline ? uint32_t(OBC_CHARUSE_GLYPH) : 0u);
            fx.used_clear = OBC_CHARUSE_TRANSFORM | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        if (approx)
            ctx.approximate("TFxRotate: Random order / sorted text order (PB4A-Q7, Q8)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxRotate in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxrotate", OBC_VERSION(1, 0, 0), "TFX Rotate text effect (per-character rotation)", TFxRotate)
