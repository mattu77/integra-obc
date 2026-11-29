// Cobra (specs/plugins/b4e.md PB4E§2): `replacebut` renames by search / replace in the scope
// (Same: the following siblings; Down: the direct children; Tree: the container and its subtree),
// matching at the Begin / End / first occurrence, case-sensitive; the index of the i-th matched
// container (tree order) is startindex ± i, filled into `#` or inserted after the replacement [V].
#include "CobraParams.h"

#include <ContainerToolsKit.h>

#include <vector>

using namespace obc::plugins::Cobra;
namespace ct = obc::ctools;

namespace {

class Cobra
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cobra.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cobra::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_search || index == P_replace) {
            const std::string_view v = ctx.params().str(index);
            const std::string cut = ct::cutCodePoints(v, 120);
            if (cut.size() != v.size())
                ctx.setParamText(index, cut);
        }
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        const OBCNode self = ctx.self();
        if (index != P_replacebut || !self.h)
            return;
        const obc::Params p = ctx.params();
        std::vector<OBCNode> scope;
        switch (p.i(P_level)) {
        case 1:
            for (uint32_t i = 0, n = ctx.childCount(self); i < n; ++i)
                scope.push_back(ctx.child(self, i));
            break;
        case 2:
            subtree(ctx, self, scope);
            break;
        default:
            for (uint32_t i = ctx.index(self) + 1, n = ctx.siblingCount(self); i < n; ++i)
                scope.push_back(ctx.sibling(self, i));
            break;
        }
        const std::string search(p.str(P_search)), replace(p.str(P_replace));
        const bool addIndex = p.b(P_index), reverse = p.b(P_reverse);
        const long start = p.i(P_startindex);
        const int posi = int(p.i(P_posi));
        long matched = 0;
        for (OBCNode n : scope) {
            const long idx = reverse ? start - matched : start + matched;
            if (auto renamed = ct::cobraRename(ctx.name(n), search, replace, posi, addIndex, idx)) {
                ctx.setName(n, *renamed);
                ++matched;
            }
        }
    }

private:
    static void subtree(const obc::Context &ctx, OBCNode n, std::vector<OBCNode> &out)
    {
        out.push_back(n);
        for (uint32_t i = 0, c = ctx.childCount(n); i < c; ++i)
            subtree(ctx, ctx.child(n, i), out);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cobra", OBC_VERSION(1, 0, 0), "Cobra (renames containers by search and replace)", Cobra)
