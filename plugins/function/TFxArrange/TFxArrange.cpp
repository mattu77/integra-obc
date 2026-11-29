// TFxArrange (specs/plugins/b4a.md PB4A§2.4): the characters on a circle (or a wave) as absolute
// origins with an alignment rotation; Circle relative exact [V], Absolute from the vectors [I],
// Wave, scale, damping, justify and the extra x rotation approximate (PB4A-Q8).
#include "TFxArrangeParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::plugins::TFxArrange;
namespace tfx = obc::textfx;

namespace {

class TFxArrange
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxArrange.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxArrange::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self) || !ctx.hasCharFx())
            return OBC_OK;
        const obc::Params p = ctx.params();
        tfx::Arrange a;
        a.offset = p.f(P_offset);
        a.scale = p.f(P_scale);
        a.shape = int(p.i(P_shape));
        a.diameter = p.f(P_diameter);
        a.waveLength = p.f(P_wave_length);
        a.waveWidth = p.f(P_wave_width);
        a.waveHeight = p.f(P_wave_height);
        a.shift = p.f(P_shift);
        a.damping = p.f(P_damping);
        a.positioning = int(p.i(P_positioning));
        a.direction = int(p.i(P_direction));
        a.rotation = p.f(P_rotation);
        a.align = p.b(P_align);
        a.justify = p.b(P_justify);
        bool approx = false;
        const std::vector<OBCCharFx> fx = tfx::arrange(a, tfx::readChars(ctx, self), &approx);
        for (size_t i = 0; i < fx.size(); ++i) {
            OBCCharFx f = fx[i];
            f.used_clear = OBC_CHARUSE_TRANSFORM | OBC_CHARUSE_ABSOLUTE | OBC_CHARUSE_GLYPH;
            ctx.setCharFx(self, uint32_t(i), f);
        }
        if (approx)
            ctx.approximate("TFxArrange: wave / scale / damping / justify / rotation inferred (PB4A-Q8)");
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("TFxArrange in a V4 text: the V3 model at draw time (PB4A-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxarrange", OBC_VERSION(1, 0, 0), "TFX Arrange text effect (characters on a circle or wave)", TFxArrange)
