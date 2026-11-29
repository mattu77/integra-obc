// Corena (specs/plugins/b4e.md PB4E§4): `execute` renames the direct children in tree order:
// `name` + index (startindex ± i), `#` runs filled with the zero-padded index, spaces → `_` [V].
// The command's 120-character cut of `name` is applied on SET (PB4E§0).
#include "CorenaParams.h"

#include <ContainerToolsKit.h>

using namespace obc::plugins::Corena;
namespace ct = obc::ctools;

namespace {

class Corena
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Corena.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Corena::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_name) {
            const std::string_view v = ctx.params().str(P_name);
            const std::string cut = ct::cutCodePoints(v, 120);
            if (cut.size() != v.size())
                ctx.setParamText(P_name, cut);
        }
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        const OBCNode self = ctx.self();
        if (index != P_execute || !self.h)
            return;
        const obc::Params p = ctx.params();
        const std::string name(p.str(P_name));
        const bool addIndex = p.b(P_index), reverse = p.b(P_reverse);
        const long start = p.i(P_startindex);
        const uint32_t n = ctx.childCount(self);
        for (uint32_t i = 0; i < n; ++i) {
            const long idx = reverse ? start - long(i) : start + long(i);
            ctx.setName(ctx.child(self, i), ct::indexedName(name, idx, addIndex));
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.corena", OBC_VERSION(1, 0, 0), "Corena (renames the children with an index)", Corena)
