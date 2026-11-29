// Match_It (specs/plugins/b4e.md PB4E§8): adding the plugin resets the container's transformation
// to identity [V]; `initialize` puts it at the current camera's position with the camera's
// orientation as Euler angles and the pivot (0, 0, z_distance), so the object sits z_distance in
// front of the camera and turns about it; a later `z_distance` SET moves the pivot [V]. The
// original does not save the result (identity in the file, Initialize again after a load): OBC
// writes the live state only (never the document) and keeps nothing across a load [I].
#include "Match_ItParams.h"

#include <ContainerToolsKit.h>

using namespace obc::plugins::Match_It;
namespace ct = obc::ctools;

namespace {

class Match_It
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Match_It.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Match_It::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        OBCTransform t{};
        t.struct_size = sizeof t;
        t.scaling = OBCVec3{1, 1, 1};
        ctx.setTransform(self, OBC_TF_POSITION | OBC_TF_ROTATION | OBC_TF_SCALING | OBC_TF_CENTER, t);
        return OBC_OK;
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        const OBCNode self = ctx.self();
        if (index != P_initialize || !self.h)
            return;
        OBCCameraInfo cam;
        if (!ctx.camera(&cam)) {
            ctx.approximate("Match_It: the host has no camera read (SCEN v4)");
            return;
        }
        const ct::Vec3 r = ct::cameraEuler(cam.pan, cam.tilt, cam.twist);
        OBCTransform t{};
        t.struct_size = sizeof t;
        t.position = cam.position;
        t.rotation = OBCVec3{r.x, r.y, r.z};
        t.center = OBCVec3{0, 0, ctx.params().f(P_z_distance)};
        ctx.setTransform(self, OBC_TF_POSITION | OBC_TF_ROTATION | OBC_TF_CENTER, t);
        m_initialized = true;
    }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        const OBCNode self = ctx.self();
        if (index != P_z_distance || !m_initialized || !self.h)
            return;
        OBCTransform t{};
        t.struct_size = sizeof t;
        t.center = OBCVec3{0, 0, ctx.params().f(P_z_distance)};
        ctx.setTransform(self, OBC_TF_CENTER, t);
    }

private:
    bool m_initialized = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.match_it", OBC_VERSION(1, 0, 0), "Match It (places the container in front of the camera)", Match_It)
