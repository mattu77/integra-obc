// TFxWrite (specs/plugins/b4a.md PB4A§2.4): rewrites the stored text — the characters of
// `Text` whose weight f (common timing model, PB4A§2.3) is 1 are shown; the character in
// progress shows nothing (Pop), a counted symbol (Count: up from the space [I]), a random
// symbol of `selection` (Random, own generator, PB4A-Q7) or `cursor`; fill_with_space pads
// the rest. The written characters get the 0565 bit 0x10. Exact [V] for Pop / Count / Cursor / fill.
#include "TFxWriteParams.h"
#include "TextFxKit.h"

#include <string>
#include <vector>

using namespace obc::plugins::TFxWrite;
namespace tfx = obc::textfx;

namespace {

class TFxWrite
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TFxWrite.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TFxWrite::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self))
            return OBC_OK;
        const obc::Params p = ctx.params();
        const tfx::Timing t = tfx::timingFrom(p);
        tfx::Write w;
        w.text = std::string(p.str(P_Text));
        w.fillWithSpace = p.b(P_fill_with_space);
        w.effect = int(p.i(P_effect));
        w.effectSpeed = p.f(P_effect_speed);
        w.selection = int(p.i(P_selection));
        w.cursor = std::string(p.str(P_cursor));
        w.seed = t.seed;
        bool approx = false;
        const tfx::Written out = tfx::write(w, t, t.progress, &approx);
        if (ctx.text(self) != out.text)
            ctx.setText(self, out.text);
        if (ctx.hasCharFx())
            for (size_t i = 0; i < out.written.size(); ++i) {
                OBCCharFx fx = tfx::neutralFx();
                fx.fields = OBC_CHARFX_USED;
                fx.used = out.written[i] ? uint32_t(OBC_CHARUSE_GLYPH) : 0u;
                fx.used_clear = OBC_CHARUSE_GLYPH;
                ctx.setCharFx(self, uint32_t(i), fx);
            }
        if (approx)
            ctx.approximate("TFxWrite: random symbols / order are OBC's own (PB4A-Q7, Q8)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.tfxwrite", OBC_VERSION(1, 0, 0), "TFX Write text effect (types the text in)", TFxWrite)
