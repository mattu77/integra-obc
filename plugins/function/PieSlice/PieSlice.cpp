// PieSlice (Presenter; specs/plugins/b4n.md PB4N§12): one slice of a PieValues pie; PieValues writes
// its Cylinder `rotation` / `angle`, position, text child and the hidden stored BarMin / BarMax /
// value1 / value2 (render written, PB4N§15). Alone (no PieValues above it) the render sets the Cylinder
// angle 0 and its rotation ContFrom (two cases measured: alone → angle 0; with `Initialize` and ContFrom
// 10 → rotation 10, angle 0; the ContFrom / ContTo mapping is open, PB4N-Q8 [I]).
#include "PieSliceParams.h"
#include "../Bar/Presenter.h"

#include <algorithm>

using namespace obc::plugins::PieSlice;

namespace {

class PieSlice
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/PieSlice.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = "PieSlice (Presenter): one slice of a PieValues pie\n";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::PieSlice::params(); }

    // The render writer of a lone slice.
    void execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || obc::presenter::nearest(ctx, self, {"PieValues"}).h)
            return;
        const OBCGeometryInfo g = ctx.geometryInfo(self);
        if (g.source != OBC_GEOMETRY_PLUGIN || ctx.paramIndex(g.cls, "rotation") < 0 || ctx.paramIndex(g.cls, "angle") < 0)
            return;
        const obc::Params q = ctx.geometryParams(self);
        const double from = std::clamp(ctx.params().f(P_ContFrom), 0.0, 360.0);
        if (q.valid() && q.f(uint32_t(ctx.paramIndex(g.cls, "rotation"))) != from)
            ctx.setGeometryParam(self, "rotation", from);
        if (q.valid() && q.f(uint32_t(ctx.paramIndex(g.cls, "angle"))) != 0)
            ctx.setGeometryParam(self, "angle", 0);
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index != P_Initialize)
            return;
        const OBCNode self = ctx.self();
        if (!self.h || obc::presenter::nearest(ctx, self, {"PieValues"}).h)
            return;
        const OBCGeometryInfo g = ctx.geometryInfo(self);
        if (g.source != OBC_GEOMETRY_PLUGIN || ctx.paramIndex(g.cls, "rotation") < 0)
            return;
        const obc::vdt::Target t = obc::vdt::targetOf(ctx, self);
        obc::vdt::write(ctx, t, "GEOM*rotation", obc::vdt::num(ctx.params().f(P_ContFrom)));
        obc::vdt::write(ctx, t, "GEOM*angle", "0");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.pieslice", OBC_VERSION(1, 0, 0), "PieSlice (Presenter: one slice of a pie)", PieSlice)
