// The Justifier function plugin (specs/plugins/arrange.md, PAR§3), moved from
// the renderer (SKM§3.4): aligns its container's box to anchors.
#include "JustifierParams.h"

#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::Justifier;

namespace {

class Justifier
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Justifier.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Justifier::params(); }

    // The rotation order is read unrecorded, as the earlier direct member read was;
    // it changes only when the container is re-read (then on_load runs again).
    void onLoad(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (self.h)
            m_rotationOrder = int(ctx.transform(self, OBC_TF_ROTATION_ORDER).rotation_order);
    }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        OBCBox b = ctx.box(self);
        if (!b.valid)
            return OBC_OK;
        const OBCVec3 rot = ctx.rotation(self);
        const bool rotated = rot.x != 0 || rot.y != 0 || rot.z != 0;
        if (p.f(P_edges) != 0 && rotated) {
            // The axis-aligned box of the rotated object box [V].
            OBCBox r{};
            bool any = false;
            const obc::math::Mat4 m = obc::math::rotationMatrix({rot.x, rot.y, rot.z}, obc::math::RotationOrder(std::clamp(m_rotationOrder, 0, 5)));
            for (int i = 0; i < 8; ++i) {
                const obc::math::Vec3 q = m.mapPoint({i & 1 ? b.max[0] : b.min[0], i & 2 ? b.max[1] : b.min[1], i & 4 ? b.max[2] : b.min[2]});
                const double c[3] = {q.x, q.y, q.z};
                for (int k = 0; k < 3; ++k) {
                    if (!any || c[k] < r.min[k])
                        r.min[k] = c[k];
                    if (!any || c[k] > r.max[k])
                        r.max[k] = c[k];
                }
                any = true;
            }
            r.valid = 1;
            b = r;
        } else if (rotated) {
            ctx.approximate("Justifier on a rotated container without rotated edges (PL-Q5)");
        }
        OBCVec3 pos = ctx.position(self);
        static const uint32_t mode[] = {P_aox, P_aoy, P_aoz};
        static const uint32_t anchor[] = {P_xan, P_yan, P_zan};
        bool any = false;
        for (int k = 0; k < 3; ++k) {
            const int m = int(p.i(mode[k]));
            if (m == 0)
                continue;
            const double a = p.f(anchor[k]);
            const double lo = b.min[k], hi = b.max[k];
            // x items: Left (min) / Right (max); y and z reverse: item 1 = the max edge [V].
            const bool minEdge = k == 0 ? m == 1 : m == 2;
            const bool maxEdge = k == 0 ? m == 2 : m == 1;
            setComp(pos, k, minEdge ? a - lo : (maxEdge ? a - hi : a - (lo + hi) / 2));
            any = true;
        }
        // The shift (xsh …) had no effect in the probes [V]: not applied.
        if (any)
            ctx.setPosition(self, pos);
        return OBC_OK;
    }

private:
    int m_rotationOrder = 0;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.justifier", OBC_VERSION(1, 0, 0), "Justifier function (aligns its container to anchors)", Justifier)
