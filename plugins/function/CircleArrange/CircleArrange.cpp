// The CircleArrange function plugin (specs/plugins/arrange.md, PAR§2), moved
// from the renderer (SKM§3.4): arranges the children on rings.
#include "CircleArrangeParams.h"

#include <vector>
#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::CircleArrange;

namespace {

class CircleArrange
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CircleArrange.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CircleArrange::params(); }

    // Scenes from files arrive "built" [I]; a fresh instance waits for Rebuild [V].
    void onLoad(obc::Context &) { m_built = true; }
    void onButton(obc::Context &, uint32_t index)
    {
        if (index == P_rebuild)
            m_built = true;
    }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !m_built)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const int total = int(ctx.childCount(self));
        const int nEl = std::max(1, int(p.i(P_n_of_el)));
        for (int i = 0; i < total; ++i)
            ctx.setActive(ctx.child(self, uint32_t(i)), i < nEl);
        const int items = std::min(nEl, total);
        if (items == 0)
            return OBC_OK;
        const int rows = std::clamp(int(p.i(P_n_of_row)), 1, items);
        const double inner = p.f(P_in_rad), outer = p.f(P_out_rad);
        const double start = p.f(P_start_angle), end = p.f(P_end_angle);
        const double span = end - start;
        const bool full = std::abs(span) >= 360 - 1e-9;
        const bool equal = int(p.i(P_distribution)) == 1;
        const bool orientate = p.f(P_orientate) != 0;

        // Rings from the outside in (Monospace: the first items on the outer
        // ring); Equal: counts proportional to the radius, the first items on
        // the inner ring, angles from the start upwards [V two rows; I more].
        std::vector<Ring> &rings = m_rings; // reused: no allocation once warm
        rings.clear();
        for (int r = 0; r < rows; ++r) {
            const double t = rows == 1 ? 0.0 : double(r) / (rows - 1);
            rings.push_back({rows == 1 ? inner : outer + (inner - outer) * t, 0});
        }
        if (equal && rows > 1) {
            std::reverse(rings.begin(), rings.end()); // inner first
            double sum = 0;
            for (const Ring &g : rings)
                sum += g.radius;
            int used = 0;
            for (int r = 0; r < rows; ++r) {
                rings[size_t(r)].count = r + 1 == rows ? items - used
                                                       : int(std::lround(sum > 0 ? items * rings[size_t(r)].radius / sum : double(items) / rows));
                rings[size_t(r)].count = std::clamp(rings[size_t(r)].count, 0, items - used);
                used += rings[size_t(r)].count;
            }
        } else {
            for (int r = 0; r < rows; ++r)
                rings[size_t(r)].count = items / rows + (r < items % rows ? 1 : 0);
        }
        int i = 0;
        for (const Ring &g : rings) {
            for (int j = 0; j < g.count; ++j, ++i) {
                double phi;
                if (equal && rows > 1)
                    phi = start + j * span / g.count;
                else if (full || g.count == 1)
                    phi = end - (j + 1) * span / g.count;
                else
                    phi = end - j * span / (g.count - 1);
                const OBCNode k = ctx.child(self, uint32_t(i));
                const double a = obc::math::radians(phi);
                ctx.setPosition(k, {g.radius * std::sin(a), g.radius * std::cos(a), 0});
                ctx.setRotation(k, {0, 0, orientate ? -phi : 0});
            }
        }
        if (rows > 2)
            ctx.approximate("CircleArrange with more than two rows (PL-Q5)");
        return OBC_OK;
    }

private:
    struct Ring {
        double radius;
        int count;
    };
    bool m_built = false;
    std::vector<Ring> m_rings;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.circlearrange", OBC_VERSION(1, 0, 0), "Circle Arrange function (children on rings)", CircleArrange)
