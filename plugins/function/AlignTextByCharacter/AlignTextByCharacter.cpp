// AlignTextByCharacter (PB4D§9, [D] / [I]): V4 text only — every line holding the token is shifted
// so that the first token's origin lies on x = 0 of the text; lines without it keep their layout.
// A draw-time offset through the per-character records (nothing stored, as measured). Classic
// text is left alone (PB4D-Q10).
#include "AlignTextByCharacterParams.h"
#include "TextFxKit.h"

#include <vector>

using namespace obc::plugins::AlignTextByCharacter;
namespace tfx = obc::textfx;

namespace {

class AlignTextByCharacter
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/AlignTextByCharacter.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::AlignTextByCharacter::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self) || !ctx.hasCharFx())
            return OBC_OK;
        if (ctx.renderEngine() != OBC_ENGINE_V4) {
            ctx.approximate("AlignTextByCharacter: V4 text only (classic text unsupported, PB4D-Q10)");
            return OBC_OK;
        }
        const obc::Params p = ctx.params();
        const std::vector<uint32_t> token = tfx::codePoints(p.str(P_TOKEN));
        const std::vector<tfx::Char> chars = tfx::readChars(ctx, self);
        // Line starts, the first token occurrence per line.
        size_t lineStart = 0;
        for (size_t i = 0; i <= chars.size(); ++i) {
            if (i < chars.size() && chars[i].code != '\n')
                continue;
            double shift = 0;
            bool found = false;
            if (!token.empty())
                for (size_t k = lineStart; k + token.size() <= i && !found; ++k) {
                    bool same = true;
                    for (size_t j = 0; j < token.size() && same; ++j)
                        same = chars[k + j].code == token[j];
                    if (same) {
                        shift = -chars[k].x;
                        found = true;
                    }
                }
            for (size_t k = lineStart; k <= i && k < chars.size(); ++k) {
                OBCCharFx fx = tfx::neutralFx();
                fx.fields = OBC_CHARFX_POSITION | OBC_CHARFX_USED;
                fx.position = {found ? shift : 0.0, 0, 0};
                fx.used_clear = OBC_CHARUSE_TRANSFORM;
                fx.used = found ? uint32_t(OBC_CHARUSE_TRANSFORM) : 0u;
                ctx.setCharFx(self, uint32_t(k), fx);
            }
            lineStart = i + 1;
        }
        ctx.approximate("AlignTextByCharacter: inferred model (the guide's description only, PB4D§9)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.aligntextbycharacter", OBC_VERSION(1, 0, 0), "Align Character (V4 text lines aligned on a token)", AlignTextByCharacter)
