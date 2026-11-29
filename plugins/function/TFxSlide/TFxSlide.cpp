// TFxSlide (PB4A§2.4): every character moves away from its place by
// (xDistance, yDistance, zDistance)·f. Exact [V]; ShowDirection is draw-only in the editor [D].
#include "TFxSlideParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFxSlide;
namespace tfx = obc::textfx;

namespace {

class TFxSlide
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxSlide.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxSlide::params(); }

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
        const double d[3] = {p.f(P_xDistance), p.f(P_yDistance), p.f(P_zDistance)};
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_POSITION | OBC_CHARFX_ANCHOR | OBC_CHARFX_USED;
            const double w = f[i] >= 0 ? f[i] : 0;
            fx.position = {d[0] * w, d[1] * w, d[2] * w};
            fx.used = OBC_CHARUSE_TRANSFORM | (f[i] >= 0 && chars[i].outline ? uint32_t(OBC_CHARUSE_GLYPH) : 0u);
            fx.used_clear = OBC_CHARUSE_TRANSFORM | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        if (approx)
            ctx.approximate("TFxSlide: Random order / sorted text order (PB4A-Q7, Q8)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxSlide in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxslide", OBC_VERSION(1, 0, 0), "TFX Slide text effect (per-character offset)", TFxSlide)
