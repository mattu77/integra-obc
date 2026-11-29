// The Parlament function (specs/plugins/b2-tools.md PB2T§3): seats on concentric arcs. Layout
// [V]: rows r = 0 … R−1 at ρ_r = in_rad + r·(out_rad − in_rad)/R; rows r ≥ 1 get
// floor(N·ρ_r/Σρ) seats, row 0 the rest; seat j of n at a = start + j·(end − start)/(n − 1)
// (n = 1: the middle [I]), position (ρ sin a, ρ cos a, 0), rotation (0, 0, −a); the seats sorted
// by angle, ties inner row first. On `rebuild` the module lays out the children it finds: the
// engine replaces all children by N copies of the container's geometry named 1 … N plus an empty
// `noname` and hides the container [V]; creating containers has no SDK path yet (SK-Q14), so
// OBC positions existing seats only and reports a missing count as approximate.
#include "ParlamentParams.h"
#include "ParlamentLayout.h"

#include <string>

using namespace obc::plugins::Parlament;

namespace {

class Parlament
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Parlament.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Parlament::params(); }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index != P_rebuild)
            return;
        const OBCNode self = ctx.self();
        if (!self.h)
            return;
        const obc::Params p = ctx.params();
        const std::vector<obc::parlament::Seat> seats = obc::parlament::layout(int(p.i(P_n_of_el)), int(p.i(P_n_of_row)), p.f(P_in_rad),
                                                                               p.f(P_out_rad), p.f(P_start_angle), p.f(P_end_angle));
        const uint32_t kids = ctx.childCount(self);
        uint32_t seat = 0;
        for (uint32_t i = 0; i < kids && seat < seats.size(); ++i) {
            const OBCNode k = ctx.child(self, i);
            if (ctx.name(k) == "noname")
                continue;
            OBCTransform t{};
            t.struct_size = sizeof t;
            t.position = {seats[seat].x, seats[seat].y, 0};
            t.rotation = {0, 0, seats[seat].rotation};
            ctx.setTransform(k, OBC_TF_POSITION | OBC_TF_ROTATION, t);
            ++seat;
        }
        if (seat < seats.size())
            ctx.approximate("Parlament: seats are not created (SK-Q14); existing children laid out");
        ctx.setActive(self, false); // the container itself is hidden after a rebuild [V]
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.parlament", OBC_VERSION(1, 0, 0), "Parlament (seats on concentric arcs)", Parlament)
