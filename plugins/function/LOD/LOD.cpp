// LOD (specs/plugins/b4e.md PB4E§12): exactly one child (level) is active: the largest i < N with
// range_i ≤ D, level 0 below range0, none at or beyond range_N, with
// D = |camera − centre| · scale · scale_mgr · (zoom / ref_fovy) (centre: the container's origin, or
// the Manual point in object coordinates; the manager's scale and reference zoom from the scene's
// LODManager, 45 without one); `lock` shows `lock_cont` (none when out of range) [V 39 cases].
// A render writer: the children's active flags are written in the function pass.
#include "LODParams.h"

#include <ContainerToolsKit.h>

#include <cmath>

using namespace obc::plugins::LOD;
namespace ct = obc::ctools;

namespace {

class LOD
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/LOD.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::LOD::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        ct::LodInput in;
        in.children = int(ctx.childCount(self));
        in.lock = p.b(P_lock);
        in.lockCont = int(p.i(P_lock_cont));
        in.scale = p.f(P_scale);
        for (uint32_t i = P_range0; i <= P_range100; ++i)
            in.ranges.push_back(p.f(i));
        if (!in.lock) {
            OBCCameraInfo cam;
            if (!ctx.camera(&cam)) {
                ctx.approximate("LOD: the host has no camera read (SCEN v4)");
                return OBC_OK;
            }
            in.zoom = cam.fovy;
            // The centre in world space: the container's origin or the Manual point.
            OBCMat4 w{};
            const obc::Host &h = obc::Host::get();
            double c[3] = {0, 0, 0};
            if (p.i(P_center) == 1) {
                c[0] = p.f(P_center_x);
                c[1] = p.f(P_center_y);
                c[2] = p.f(P_center_z);
            }
            double world[3] = {c[0], c[1], c[2]};
            if (h.scene().world_matrix(ctx.raw(), self, &w) == OBC_OK)
                for (int r = 0; r < 3; ++r)
                    world[r] = w.m[r] * c[0] + w.m[4 + r] * c[1] + w.m[8 + r] * c[2] + w.m[12 + r];
            const double dx = cam.position.x - world[0], dy = cam.position.y - world[1], dz = cam.position.z - world[2];
            in.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            // The scene's LODManager (by parameter name; the defaults without one).
            const OBCInstance mgr = h.scene().scene_instance(ctx.raw(), obc::str("LODManager"));
            if (mgr.h) {
                const obc::Params q = ctx.paramsOf(mgr);
                const OBCClass cls = h.scene().instance_class(ctx.raw(), mgr);
                const int32_t iScale = h.params().param_index(cls, obc::str("scale")), iRef = h.params().param_index(cls, obc::str("ref_fovy"));
                if (q.valid() && iScale >= 0 && uint32_t(iScale) < q.count())
                    in.managerScale = q.f(uint32_t(iScale));
                if (q.valid() && iRef >= 0 && uint32_t(iRef) < q.count())
                    in.refFovy = q.f(uint32_t(iRef));
            }
        }
        const int level = ct::lodLevel(in);
        for (int i = 0; i < in.children; ++i)
            ctx.setActive(ctx.child(self, uint32_t(i)), i == level);
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.lod", OBC_VERSION(1, 0, 0), "Level of Detail (shows one child by the camera distance)", LOD)
