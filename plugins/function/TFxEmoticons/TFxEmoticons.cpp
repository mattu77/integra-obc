// TFxEmoticons (PB4D§10): every character's absolute pen position is written into the records
// (flag 0x68010, a line break 0x68000) with the characters of a token collapsed onto the token's
// first pen position and the rest of the line shifted so that the token advances by the
// prototype's box width (× capHeight / yMax with `Autoscale`) [V exact]; the token glyphs are
// hidden (alpha 0). A token with non-ASCII characters matches only with `UTF8` [V]. The
// prototypes themselves are not drawn at the token positions (no draw hook, SK-Q23);
// `PreCache_n` and `UPDATE_EMOTICONS` change nothing [V].
#include "TFxEmoticonsParams.h"
#include "TextToolsKit.h"

#include <vector>

using namespace obc::plugins::TFxEmoticons;
namespace tfx = obc::textfx;
namespace tt = obc::texttools;

namespace {

constexpr double DefaultCapHeight = 44.6375; // Arial's `A` in the probes (PB4A§2.2; 66.95624 / 1.5 of the r30x40 case)

class TFxEmoticons
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxEmoticons.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxEmoticons::params(); }

    void onButton(obc::Context &, uint32_t) {}

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self) || !ctx.hasCharFx())
            return OBC_OK;
        const obc::Params p = ctx.params();
        const bool utf8 = p.b(P_UTF8);
        std::vector<tt::Emoticon> tokens;
        for (int k = 0; k < 20; ++k) {
            const uint32_t slot = P_container_1 + 3 * uint32_t(k);
            const std::vector<uint32_t> code = tfx::codePoints(p.str(slot + 1));
            if (code.empty())
                continue;
            bool ascii = true;
            for (uint32_t c : code)
                ascii = ascii && c < 0x80;
            if (!ascii && !utf8)
                continue;
            OBCNode n = p.node(slot);
            if (!n.h)
                n = ctx.containerParam(slot);
            if (!n.h || n.h == self.h)
                continue;
            const OBCBox b = ctx.box(n);
            if (!b.valid)
                continue;
            tokens.push_back({code, b.max[0] - b.min[0], b.max[1]});
        }
        const std::vector<tfx::Char> chars = tfx::readChars(ctx, self);
        double cap = 0, tallest = 0;
        for (const tfx::Char &c : chars) {
            if (!c.outline)
                continue;
            tallest = std::max(tallest, c.ink.max[1]);
            if (c.code == 'A')
                cap = c.ink.max[1];
        }
        if (cap <= 0)
            cap = tallest > 0 ? tallest : DefaultCapHeight;
        const std::vector<tt::EmoticonChar> layout = tt::emoticonLayout(chars, tokens, p.b(P_Autoscale), cap);
        for (size_t i = 0; i < layout.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_POSITION | OBC_CHARFX_ALPHA_FG | OBC_CHARFX_ALPHA_BG | OBC_CHARFX_USED;
            fx.position = {layout[i].x, layout[i].y, 0};
            fx.alpha[0] = fx.alpha[1] = layout[i].hidden ? 0 : 100;
            fx.used = layout[i].used;
            fx.used_clear = OBC_CHARUSE_GLYPH | OBC_CHARUSE_TRANSFORM | OBC_CHARUSE_ABSOLUTE | OBC_CHARUSE_ALPHA_FG | OBC_CHARUSE_ALPHA_BG;
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        if (!tokens.empty())
            ctx.approximate("TFxEmoticons: the prototypes are not drawn at the token positions (no draw hook, SK-Q23)");
        if (p.b(P_Autoscale))
            ctx.approximate("TFxEmoticons: Autoscale uses the text's own cap height (44.638 for Arial, PB4D§10)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxemoticons", OBC_VERSION(1, 0, 0), "TFX Emote (containers drawn in place of text tokens)", TFxEmoticons)
