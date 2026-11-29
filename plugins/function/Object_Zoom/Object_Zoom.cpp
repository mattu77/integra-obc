// Object_Zoom (specs/plugins/b4e.md PB4E§9): the container named `dest_name` moves from the
// origin towards T = camera + dest_dist·forward with q = 1 − (1 − counter/1000)⁴, takes the camera's
// rotation (× q [I]) and the scale (1 + (dest_size/100 − 1)·u)⁴; camera-space offsets add
// q·(hoffset·right + voffset·up) [V 25 cases]. Outside camera space the original's offsets are
// not linear (PB4E-Q4): OBC fades them out with (1 − u) and reports the instance approximate.
// A render writer: written in the function pass.
#include "Object_ZoomParams.h"

#include <ContainerToolsKit.h>

#include <string>

using namespace obc::plugins::Object_Zoom;
namespace ct = obc::ctools;

namespace {

class Object_Zoom
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Object_Zoom.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Object_Zoom::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        const OBCNode target = ctx.findByName(p.str(P_dest_name));
        if (!target.h)
            return OBC_OK;
        OBCCameraInfo cam;
        if (!ctx.camera(&cam)) {
            ctx.approximate("Object_Zoom: the host has no camera read (SCEN v4)");
            return OBC_OK;
        }
        auto v = [](const OBCVec3 &x) { return ct::Vec3{x.x, x.y, x.z}; };
        ct::ZoomInput in;
        in.counter = p.f(P_counter);
        in.destDist = p.f(P_dest_dist);
        in.destSize = p.f(P_dest_size);
        in.hoffset = p.f(P_path_hoffset);
        in.voffset = p.f(P_path_voffset);
        in.cameraSpace = p.b(P_use_camera_space);
        in.cameraPosition = v(cam.position);
        in.forward = v(cam.forward);
        in.right = v(cam.right);
        in.up = v(cam.up);
        in.cameraRotation = ct::cameraEuler(cam.pan, cam.tilt, cam.twist);
        const ct::ZoomResult r = ct::objectZoom(in);
        OBCTransform t{};
        t.struct_size = sizeof t;
        t.position = OBCVec3{r.position.x, r.position.y, r.position.z};
        t.rotation = OBCVec3{r.rotation.x, r.rotation.y, r.rotation.z};
        t.scaling = OBCVec3{r.scale, r.scale, r.scale};
        ctx.setTransform(target, OBC_TF_POSITION | OBC_TF_ROTATION | OBC_TF_SCALING, t);
        if (r.approximate)
            ctx.approximate("Object_Zoom: offsets outside camera space are approximate (PB4E-Q4)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.object_zoom", OBC_VERSION(1, 0, 0), "Object Zoom (zooms a container towards the camera)", Object_Zoom)
