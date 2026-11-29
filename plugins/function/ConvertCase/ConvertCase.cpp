// ConvertCase (PB4D§7): a live writer — every SET of `text` or `text_case` writes the text
// converted to upper / lower case into the container's text at once; a later direct GEOM*TEXT
// SET is left alone. Unicode simple case mapping (the original's byte-wise table loses the
// diacritics of ñ / Ñ, PB4D-Q6; deviation reported).
#include "ConvertCaseParams.h"
#include "TextToolsKit.h"

using namespace obc::plugins::ConvertCase;
namespace tt = obc::texttools;

namespace {

class ConvertCase
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ConvertCase.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ConvertCase::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index != P_text && index != P_text_case)
            return;
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self))
            return;
        const obc::Params p = ctx.params();
        ctx.setText(self, tt::convertCase(p.str(P_text), p.i(P_text_case) == 0));
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("ConvertCase in a V4 text: the original leaves the V4 text unchanged (PB4D§7), OBC writes it");
    }

    OBCResult execute(obc::Context &) { return OBC_OK; }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.convertcase", OBC_VERSION(1, 0, 0), "ConvertCase (its text upper- or lower-cased into the container text)", ConvertCase)
