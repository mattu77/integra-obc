// The ControlList template table (specs/plugins/c2.md PC2§2). A row is a ControlObject below the
// list's container (direct children and deeper ones, in tree order; a row's subtree belongs to
// the row) [V]; showing n rows = ACTIVE 1 on the first n row containers, 0 on the rest. The
// plugin keeps the structure: on a change of the row count (seen at `refresh`, which ControlObject
// presses before it uses the list, and at every parameter change) every row is shown again,
// exposed_count = the row count and, without custom_max_count, max_count too [V];
// custom_exposed_count shows exposed_count rows at once [V]. The LIST line, the table GET and
// the table SET are ControlObject's (PCT§4, PC2§6), with the same row rule.
#include "ControlListParams.h"

#include <DataKit.h>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::ControlList;

namespace {

// The row count each list (by its container's location) was last seen with. Kept outside the
// instance, which the interpreter's mirror may rebuild; a list first seen (a loaded scene)
// starts with its current rows, so loading does not show hidden rows again [I].
std::unordered_map<std::string, size_t> &knownRows()
{
    static std::unordered_map<std::string, size_t> map;
    return map;
}

void rows(obc::Context &ctx, OBCNode n, std::vector<OBCNode> &out)
{
    const uint32_t k = ctx.childCount(n);
    for (uint32_t c = 0; c < k; ++c) {
        const OBCNode child = ctx.child(n, c);
        if (ctx.functionInstance(child, "ControlObject").h)
            out.push_back(child); // its subtree is the row's
        else
            rows(ctx, child, out);
    }
}

class ControlList
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlList.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlList::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        if (const OBCNode n = ctx.self(); n.h)
            knownRows().try_emplace(handleOf(ctx, n), current(ctx).size());
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_refresh)
            scan(ctx);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || m_writing)
            return;
        scan(ctx);
        const obc::Params p = ctx.params();
        if ((index == P_custom_exposed_count || index == P_exposed_count) && p.b(P_custom_exposed_count))
            show(ctx, current(ctx), size_t(std::max<long>(p.i(P_exposed_count), 0)));
    }

private:
    std::vector<OBCNode> current(obc::Context &ctx) const
    {
        std::vector<OBCNode> out;
        if (const OBCNode n = ctx.self(); n.h)
            rows(ctx, n, out);
        return out;
    }
    static void show(obc::Context &ctx, const std::vector<OBCNode> &all, size_t n)
    {
        for (size_t k = 0; k < all.size(); ++k)
            if (!executeCommand(ctx, handleOf(ctx, all[k]) + "*ACTIVE SET " + (k < n ? "1" : "0")))
                ctx.setActive(all[k], k < n);
    }
    void write(obc::Context &ctx, const char *param, size_t value)
    {
        m_writing = true;
        executeCommand(ctx, handleOf(ctx, ctx.self()) + "*FUNCTION*ControlList*" + param + " SET " + std::to_string(value));
        m_writing = false;
    }
    // A change of the row count: every row shown, the counts written [V].
    void scan(obc::Context &ctx)
    {
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        const std::vector<OBCNode> all = current(ctx);
        auto [it, fresh] = knownRows().try_emplace(handleOf(ctx, n), size_t(-1));
        if (!fresh && it->second == all.size())
            return;
        it->second = all.size();
        show(ctx, all, all.size());
        write(ctx, "exposed_count", all.size());
        if (!ctx.params().b(P_custom_max_count))
            write(ctx, "max_count", all.size());
    }

    bool m_loaded = false;
    bool m_writing = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controllist", OBC_VERSION(1, 0, 0), "ControlList (a template table of rows)", ControlList)
