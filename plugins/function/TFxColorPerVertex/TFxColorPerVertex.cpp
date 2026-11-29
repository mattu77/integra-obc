// TFxColorPerVertex (PB4D§11): flag 0x200000 on every taking-part character (also at progress 0 [V]);
// the colour model [D] — a gradient between the corner colours along `geomColorDir` across the
// reference box (Global: the text, Local: the character), biased by `geomColorLevel`, weighted by
// f from white — sampled per character at the glyph centre (the original colours per vertex and
// only texture text, PB4D-Q11; approximate).
#include "TFxColorPerVertexParams.h"
#include "TextFxKit.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::plugins::TFxColorPerVertex;
namespace tfx = obc::textfx;

namespace {

tfx::Timing timing(const obc::Params &p)
{
    // The common block with the hidden `right_to_left` between ignore_newline and iTextOrder (PB4D§0).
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

struct Box2 {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool valid = false;
    void add(double x, double y)
    {
        if (!valid) {
            x0 = x1 = x;
            y0 = y1 = y;
            valid = true;
        } else {
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
        }
    }
};

uint32_t mix(uint32_t a, uint32_t b, double f) { return tfx::lerpColor(a, b, std::clamp(f, 0.0, 1.0)); }

class TFxColorPerVertex
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxColorPerVertex.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxColorPerVertex::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self) || !ctx.hasCharFx())
            return OBC_OK;
        const obc::Params p = ctx.params();
        const std::vector<tfx::Char> chars = tfx::readChars(ctx, self);
        bool approx = false;
        const std::vector<double> f = tfx::weights(timing(p), chars, &approx);
        Box2 global;
        for (const tfx::Char &c : chars)
            if (c.outline) {
                global.add(c.x + c.ink.min[0], c.y + c.ink.min[1]);
                global.add(c.x + c.ink.max[0], c.y + c.ink.max[1]);
            }
        const uint32_t tl = tfx::packColor(p.color(P_m_iColorTopLeft)), bl = tfx::packColor(p.color(P_m_iColorBottomLeft));
        const uint32_t tr = tfx::packColor(p.color(P_m_iColorTopRight)), br = tfx::packColor(p.color(P_m_iColorBottomRight));
        const int dir = int(p.i(P_geomColorDir));
        const bool local = p.i(P_geomColorBbox) == 1;
        const double level = p.f(P_geomColorLevel);
        const bool useAlpha = p.b(P_geomColorUseAlpha);
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_USED | OBC_CHARFX_COLOR_FG | OBC_CHARFX_COLOR_BG;
            fx.used_clear = OBC_CHARUSE_EFFECT;
            if (f[i] < 0 || !chars[i].outline) {
                fx.color[0] = fx.color[1] = 0;
                ctx.setCharFx(self, uint32_t(i), fx);
                continue;
            }
            fx.used = OBC_CHARUSE_EFFECT;
            Box2 ref = global;
            if (local) {
                ref = Box2{};
                ref.add(chars[i].x + chars[i].ink.min[0], chars[i].y + chars[i].ink.min[1]);
                ref.add(chars[i].x + chars[i].ink.max[0], chars[i].y + chars[i].ink.max[1]);
            }
            const double cx = chars[i].x + (chars[i].ink.min[0] + chars[i].ink.max[0]) / 2;
            const double cy = chars[i].y + (chars[i].ink.min[1] + chars[i].ink.max[1]) / 2;
            const double w = ref.x1 - ref.x0, h = ref.y1 - ref.y0;
            const double u = w > 0 ? (cx - ref.x0) / w : 0.5; // 0 left … 1 right
            const double v = h > 0 ? (ref.y1 - cy) / h : 0.5; // 0 top … 1 bottom
            auto bias = [level](double t) { return std::pow(std::clamp(t, 0.0, 1.0), level); };
            uint32_t c = tl;
            switch (dir) {
            case 0: c = mix(tl, bl, bias(v)); break;
            case 1: c = mix(tr, br, bias(v)); break;
            case 2: c = mix(tl, tr, bias(u)); break;
            case 3: c = mix(bl, br, bias(u)); break;
            case 4: c = mix(tl, br, bias((u + v) / 2)); break;
            case 5: c = mix(tr, bl, bias((1 - u + v) / 2)); break;
            default: c = mix(mix(tl, tr, bias(u)), mix(bl, br, bias(u)), bias(v)); break; // 4 Corners
            }
            c = tfx::lerpColor(0xFFFFFFFFu, c, f[i]);
            if (!useAlpha)
                c |= 0xFFu;
            fx.color[0] = fx.color[1] = c; // the alpha byte is drawn through the effect bit (SKA§16; the record keeps 0x200000 only [V])
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        ctx.approximate("TFxColorPerVertex: gradient sampled per character (the original colours per vertex, texture text only, PB4D-Q11)");
        if (approx)
            ctx.approximate("TFxColorPerVertex: Random order / sorted text order (PB4A-Q7, Q8)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxcolorpervertex", OBC_VERSION(1, 0, 0), "TFX Vertex Color (a colour gradient over the text)", TFxColorPerVertex)
