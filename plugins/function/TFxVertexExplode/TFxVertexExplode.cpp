// TFxVertexExplode (PB4D§12): flag 0x200000 on every character with a timing weight f > 0, plus
// 0x8000 with `m_bUseRotation` [V]; the displacement model [D] like TFxExplode per glyph: each
// character moves by f·distance·(cos θ, sin θ) with θ = angle ± spread/2 (seeded), z by f·depth,
// the speed factor compounding along the text, and turns by f·rotation with UseRotation. The
// original splits every glyph into LevelX × LevelY pieces (not visible in its icon render,
// PB4D-Q12); OBC moves whole characters (approximate).
#include "TFxVertexExplodeParams.h"
#include "TextFxKit.h"

#include <cmath>
#include <vector>

using namespace obc::plugins::TFxVertexExplode;
namespace tfx = obc::textfx;

namespace {

constexpr double Pi = 3.14159265358979323846;

tfx::Timing timing(const obc::Params &p)
{
    tfx::Timing t;
    t.progress = p.f(P_progress);
    t.progressType = int(p.i(P_progress_type));
    t.direction = int(p.i(P_direction));
    t.interpolate = int(p.i(P_interpolate));
    t.effectRange = p.f(P_effect_range);
    t.waveCenter = p.f(P_wave_center_size);
    t.seed = int(p.i(P_random_seed_base));
    t.ignoreSpace = p.b(P_ignore_space);
    t.ignoreNewline = p.b(P_ignore_newline);
    t.textOrder = int(p.i(P_iTextOrder));
    t.leftToRight = int(p.i(P_text_dir_ltr));
    t.upToDown = int(p.i(P_text_dir_utd));
    return t;
}

class TFxVertexExplode
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxVertexExplode.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxVertexExplode::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self) || !ctx.hasCharFx())
            return OBC_OK;
        const obc::Params p = ctx.params();
        const std::vector<tfx::Char> chars = tfx::readChars(ctx, self);
        bool approx = false;
        const tfx::Timing t = timing(p);
        const std::vector<double> f = tfx::weights(t, chars, &approx);
        const double angle = p.f(P_m_fExplodeAngle), spread = p.f(P_m_fExplodeSpread);
        const double distance = p.f(P_m_explodeFactor), depth = p.f(P_m_fExplodeZ), speed = p.f(P_m_fSpeedFactor);
        const bool rotate = p.b(P_m_bUseRotation);
        const double rotZ = p.f(P_m_fRotationZ);
        int rank = 0;
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_POSITION | OBC_CHARFX_ROTATION | OBC_CHARFX_USED;
            fx.used_clear = OBC_CHARUSE_EFFECT | OBC_CHARUSE_TRANSFORM;
            if (f[i] <= 0 || !chars[i].outline) {
                ctx.setCharFx(self, uint32_t(i), fx);
                continue;
            }
            const double theta = (angle + (tfx::unitHash(uint64_t(t.seed), i, 1) - 0.5) * spread) * Pi / 180;
            const double d = f[i] * distance * std::pow(speed, double(rank++));
            fx.position = {d * std::cos(theta), d * std::sin(theta), f[i] * depth};
            fx.rotation = {0, 0, rotate ? f[i] * rotZ : 0};
            fx.used = OBC_CHARUSE_EFFECT | (rotate ? uint32_t(OBC_CHARUSE_TRANSFORM) : 0u);
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        ctx.approximate("TFxVertexExplode: whole characters move (the original explodes LevelX × LevelY pieces per glyph, PB4D-Q12)");
        if (approx)
            ctx.approximate("TFxVertexExplode: Random order / sorted text order (PB4A-Q7, Q8)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxvertexexplode", OBC_VERSION(1, 0, 0), "TFX Vertex Explode (glyph pieces flying apart)", TFxVertexExplode)
