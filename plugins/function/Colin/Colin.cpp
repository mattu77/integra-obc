// Colin (specs/plugins/b4e.md PB4E§5): the container is lined up between `container1` (A) and
// `container2` (B): position A + f·d − voffs·n + (0, 0, zoffs) with d = B − A, f = (100 − hoffs)/200
// and n the left normal of d̂; 2D / 3D rotation along d with the readable-label rule; autoscale
// x = |d|·scaleval/100 / the container's box width [V 28 cases]. A render writer: written in the
// function pass (OBC has no live / stored split, PB4D§0).
#include "ColinParams.h"

#include <ContainerToolsKit.h>

using namespace obc::plugins::Colin;
namespace ct = obc::ctools;

namespace {

class Colin
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Colin.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Colin::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        const obc::Params p = ctx.params();
        const OBCNode a = ctx.containerParam(P_container1), b = ctx.containerParam(P_container2);
        if (!self.h || !a.h || !b.h)
            return OBC_OK; // only one container set: nothing written [V]
        ct::ColinInput in;
        const OBCVec3 pa = ctx.position(a), pb = ctx.position(b);
        in.a = {pa.x, pa.y, pa.z};
        in.b = {pb.x, pb.y, pb.z};
        in.hoffs = p.f(P_hoffs);
        in.voffs = p.f(P_voffs);
        in.zoffs = p.f(P_zoffs);
        in.rotalign = int(p.i(P_rotalign));
        in.autoorient = p.b(P_autoorient);
        in.autoscale = p.b(P_autoscale);
        in.scaleval = p.f(P_scaleval);
        if (in.autoscale) {
            const OBCBox box = ctx.geometryBox(self);
            in.targetWidth = box.valid ? box.max[0] - box.min[0] : 0;
        }
        const ct::ColinResult r = ct::colin(in);
        ctx.setPosition(self, OBCVec3{r.position.x, r.position.y, r.position.z});
        if (r.rotate)
            ctx.setRotation(self, OBCVec3{r.rotation.x, r.rotation.y, r.rotation.z});
        if (r.scale) {
            const OBCVec3 s = ctx.scaling(self);
            ctx.setScaling(self, OBCVec3{r.scaleX, s.y, s.z});
        }
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.colin", OBC_VERSION(1, 0, 0), "Colin (lines a container up between two containers)", Colin)
