// The Grid function plugin (specs/plugins/arrange.md, PAR§1), moved from the
// renderer (SKM§3.4): arranges the children in rows and columns.
#include "GridParams.h"

#include <vector>
#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::Grid;

namespace {

class Grid
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Grid.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Grid::params(); }

    // Children beyond the grid that are hidden in the file were hidden by the plugin [I].
    void onLoad(obc::Context &ctx)
    {
        m_hidden.clear();
        const OBCNode self = ctx.self();
        if (!self.h)
            return;
        const obc::Params p = ctx.params();
        const int cells = std::max(1, int(p.i(P_num_row))) * std::max(1, int(p.i(P_num_col)));
        const int count = int(ctx.childCount(self));
        for (int i = cells; i < count; ++i)
            if (!ctx.active(ctx.child(self, uint32_t(i))))
                m_hidden.push_back(ctx.child(self, uint32_t(i)).h);
    }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const int R = std::max(1, int(p.i(P_num_row))), C = std::max(1, int(p.i(P_num_col)));
        const double ro = p.f(P_row_offset), co = p.f(P_col_offset);
        const int corner = int(p.i(P_startCorner));
        // Children beyond the R·C cells are hidden, and shown again when the grid
        // grows; a child hidden by the user stays hidden and keeps its cell [V
        // grid_default, grid_r2_c2, grid_k3_hidden].
        const int count = int(ctx.childCount(self));
        for (int i = 0; i < count; ++i) {
            const OBCNode k = ctx.child(self, uint32_t(i));
            if (i >= R * C && ctx.active(k)) {
                ctx.setActive(k, false);
                if (!hidden(k.h))
                    m_hidden.push_back(k.h);
            } else if (i < R * C && hidden(k.h)) {
                ctx.setActive(k, true);
                m_hidden.erase(std::find(m_hidden.begin(), m_hidden.end(), k.h));
            }
        }
        // The first R·C + 1 children move; the extra one lands on row R [V].
        const int n = std::min<int>(count, R * C + 1);
        for (int i = 0; i < n; ++i) {
            const OBCNode k = ctx.child(self, uint32_t(i));
            const int r = i / C, c = i % C;
            const bool right = corner == 1 || corner == 3, bottom = corner == 2 || corner == 3;
            OBCVec3 pos = ctx.position(k);
            pos.x = (right ? C - 1 - c : c) * co;
            pos.y = -(bottom ? R - 1 - r : r) * ro;
            ctx.setPosition(k, pos);
        }
        return OBC_OK;
    }

private:
    bool hidden(uint64_t h) const { return std::find(m_hidden.begin(), m_hidden.end(), h) != m_hidden.end(); }
    std::vector<uint64_t> m_hidden; // the children the plugin hid
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.grid", OBC_VERSION(1, 0, 0), "Grid Arrange function (children in rows and columns)", Grid)
