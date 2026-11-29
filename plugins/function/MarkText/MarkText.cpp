// MarkText (PB4D§8): the characters matched by `m_textBox` (plain substring, or a regular
// expression of `m_iGrammar` on the kit's bounded Pike VM — the original hangs on Grep `l\+o`,
// PB4D-Q8) get the mark bits of the per-character record: 0x4 front, 0x8 shadow, 0xC both, None
// nothing; first or all occurrences; with `m_iOnlyGroup` only the capture groups (no group → no
// mark) [V]. `m_iCase` had no effect in the original [V, PB4D-Q7] and has none here. The highlight
// bars (§8 geometry, kit markBars) are computed but not drawn: a container function has no draw
// hook for extra geometry (SK-Q23).
#include "MarkTextParams.h"
#include "TextToolsKit.h"

#include <vector>

using namespace obc::plugins::MarkText;
namespace tfx = obc::textfx;
namespace tt = obc::texttools;

namespace {

class MarkText
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/MarkText.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::MarkText::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self) || !ctx.hasCharFx())
            return OBC_OK;
        const obc::Params p = ctx.params();
        const std::vector<tfx::Char> chars = tfx::readChars(ctx, self);
        std::vector<uint32_t> text;
        text.reserve(chars.size());
        for (const tfx::Char &c : chars)
            text.push_back(c.code);
        tt::MarkOptions o;
        o.multi = p.b(P_m_iMulti);
        o.regex = p.b(P_m_iRegex);
        o.onlyGroup = p.b(P_m_iOnlyGroup);
        o.grammar = int(p.i(P_m_iGrammar));
        std::vector<bool> marks;
        if (!tt::markText(text, tfx::codePoints(p.str(P_m_textBox)), o, &marks))
            ctx.warn("MarkText: the regular expression does not compile (nothing marked)");
        uint32_t bits = 0;
        switch (p.i(P_m_iFgOrBg)) {
        case 0: bits = OBC_CHARUSE_MARK_FG; break;
        case 1: bits = OBC_CHARUSE_MARK_BG; break;
        case 2: bits = OBC_CHARUSE_MARK_FG | OBC_CHARUSE_MARK_BG; break;
        default: break;
        }
        bool any = false;
        for (size_t i = 0; i < chars.size(); ++i) {
            OBCCharFx fx = tfx::neutralFx();
            fx.fields = OBC_CHARFX_USED;
            fx.used_clear = OBC_CHARUSE_MARK_FG | OBC_CHARUSE_MARK_BG;
            fx.used = marks[i] ? bits : 0;
            any = any || (marks[i] && bits);
            ctx.setCharFx(self, uint32_t(i), fx);
        }
        if (any) {
            m_bars = tt::markBars(chars, marks, p.b(P_m_iSpace));
            ctx.approximate("MarkText: the highlight bar is not drawn (no draw hook for extra geometry, SK-Q23)");
        } else {
            m_bars.clear();
        }
        if (p.b(P_m_iCase))
            ctx.approximate("MarkText: Case Insensitive has no effect, as measured (PB4D-Q7)");
        return OBC_OK;
    }

private:
    std::vector<tt::Bar> m_bars; // the bars of the last frame (§8), for a renderer hook to come
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.marktext", OBC_VERSION(1, 0, 0), "Mark Text (highlights the matches of a text or a regular expression)", MarkText)
