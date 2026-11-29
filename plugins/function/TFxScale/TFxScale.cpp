// TFxScale (specs/plugins/b4a.md PB4A§2.4): the scale of every character on the chosen
// axes, begin + (end − begin)·f with f from the common timing model (PB4A§2.3), about the
// anchor (anchor_h / anchor_v of the glyph's ink box); the other axes 1. Exact [V].
#include "TFxScaleParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace obc::plugins::TFxScale;
namespace tfx = obc::textfx;

namespace {

class TFxScale
{
public:
    static constexpr bool kAxes[7][3] = {{true, false, false}, {false, true, false}, {false, false, true}, {true, true, false},
                                         {true, false, true},  {false, true, true}, {true, true, true}};
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxScale.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxScale::params(); }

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
        const auto &use = kAxes[std::clamp(int(p.i(P_use_axis)), 0, 6)];
        const bool lock = p.b(P_lock_axis);
        const double b[3] = {lock ? p.f(P_begin) : p.f(P_begin_x), lock ? p.f(P_begin) : p.f(P_begin_y), lock ? p.f(P_begin) : p.f(P_begin_z)};
        const double e[3] = {lock ? p.f(P_end) : p.f(P_end_x), lock ? p.f(P_end) : p.f(P_end_y), lock ? p.f(P_end) : p.f(P_end_z)};
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_SCALE | OBC_CHARFX_ANCHOR | OBC_CHARFX_USED;
            fx.anchor = tfx::anchorCode(h, v);
            fx.anchor_offset = tfx::anchorOffset(h, v, chars[i].ink);
            double s[3] = {1, 1, 1};
            if (f[i] >= 0)
                for (int k = 0; k < 3; ++k)
                    if (use[k])
                        s[k] = b[k] + (e[k] - b[k]) * f[i];
            fx.scale = {s[0], s[1], s[2]};
            fx.used = OBC_CHARUSE_TRANSFORM | (f[i] >= 0 && chars[i].outline ? uint32_t(OBC_CHARUSE_GLYPH) : 0u);
            fx.used_clear = OBC_CHARUSE_TRANSFORM | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        if (approx)
            ctx.approximate("TFxScale: Random order / sorted text order (PB4A-Q7, Q8)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxScale in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxscale", OBC_VERSION(1, 0, 0), "TFX Scale text effect (per-character scale)", TFxScale)
