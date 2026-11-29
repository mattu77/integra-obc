// BoundingBox (specs/plugins/b4e.md PB4E§1): the six parameters replace the container's bounding
// box for every consumer at once (SCEN.set_box_override, ABI 1.5) — on load and on every SET,
// used as given (min > max allowed) [V]. `Set_to_Standard` copies the geometry's own box into the
// parameters [V].
#include "BoundingBoxParams.h"

using namespace obc::plugins::BoundingBox;

namespace {

class BoundingBox
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/BoundingBox.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::BoundingBox::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        apply(ctx);
        return OBC_OK;
    }
    void onParamChanged(obc::Context &ctx, uint32_t) { apply(ctx); }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        const OBCNode self = ctx.self();
        if (index != P_Set_to_Standard || !self.h)
            return;
        ctx.setBoxOverride(self, nullptr); // the geometry's own box
        const OBCBox g = ctx.geometryBox(self);
        if (g.valid)
            for (int k = 0; k < 3; ++k) {
                ctx.setParam(P_X_Left_Bottom_Back + uint32_t(k), g.min[k]);
                ctx.setParam(P_X_Right_Top_Front + uint32_t(k), g.max[k]);
            }
        apply(ctx);
    }

private:
    static void apply(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return;
        if (!ctx.hasToolServices()) {
            ctx.approximate("BoundingBox: the host has no bounding-box override (SCEN v4)");
            return;
        }
        const obc::Params p = ctx.params();
        OBCBox b{};
        for (int k = 0; k < 3; ++k) {
            b.min[k] = p.f(P_X_Left_Bottom_Back + uint32_t(k));
            b.max[k] = p.f(P_X_Right_Top_Front + uint32_t(k));
        }
        b.valid = 1;
        ctx.setBoxOverride(self, &b);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.boundingbox", OBC_VERSION(1, 0, 0), "Bounding Box (overrides the container bounding box)", BoundingBox)
