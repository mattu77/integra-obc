// RotationsOrder (specs/plugins/b4e.md PB4E§7): every SET writes the container's own rotation
// order (XYZ, ZYX, ZXY, YXZ; set_transform with OBC_TF_ROTATION_ORDER, ABI 1.5); adding it does not
// change the order [V].
#include "RotationsOrderParams.h"

using namespace obc::plugins::RotationsOrder;

namespace {

class RotationsOrder
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/RotationsOrder.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::RotationsOrder::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        const OBCNode self = ctx.self();
        if (index != P_rotOrder || !self.h)
            return;
        if (!ctx.hasToolServices()) {
            ctx.approximate("RotationsOrder: the host cannot write the rotation order (ABI 1.5)");
            return;
        }
        // The radio's items are the host's first four orders (0 XYZ, 1 ZYX, 2 ZXY, 3 YXZ).
        ctx.setRotationOrder(self, uint32_t(ctx.params().i(P_rotOrder)));
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.rotationsorder", OBC_VERSION(1, 0, 0), "Rotations Order (sets the container rotation order)", RotationsOrder)
