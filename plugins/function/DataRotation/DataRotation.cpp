// The DataRotation reader (specs/plugins/datapool.md PDP§4): the rotation components of
// `Format` (default Z) from the value(s), space separated for several axes [D], each
// through the map of PDP§3 (dataMin/Max → rotMin/Max, clamp) [V Z]; incremental adds
// to the current rotation [D].
#include "DataRotationParams.h"

#include <DataKit.h>

#include <algorithm>

using namespace obc::datakit;
using namespace obc::plugins::DataRotation;

namespace {

class DataRotation : public Reader<DataRotation>
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataRotation.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataRotation::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        static const int axes[7][3] = {{0, -1, -1}, {1, -1, -1}, {2, -1, -1}, {0, 1, -1}, {0, 2, -1}, {1, 2, -1}, {0, 1, 2}};
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx);
        if (!t.h)
            return;
        const long format = std::clamp(p.i(P_Format), 0L, 6L);
        OBCTransform tr = ctx.transform(t, OBC_TF_ROTATION);
        double *r[3] = {&tr.rotation.x, &tr.rotation.y, &tr.rotation.z};
        std::string_view s = value;
        bool any = false;
        for (int k = 0; k < 3 && axes[format][k] >= 0; ++k) {
            double v = 0;
            if (!nextNumber(s, &v))
                break;
            const double a = mapValue(v, p.f(P_dataMin), p.f(P_dataMax), p.f(P_rotMin), p.f(P_rotMax), p.b(P_clamp));
            double &dst = *r[axes[format][k]];
            dst = p.b(P_incremental) ? dst + a : a;
            any = true;
        }
        if (any)
            ctx.setTransform(t, OBC_TF_ROTATION, tr);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datarotation", OBC_VERSION(1, 0, 0), "DataRotation (a data field into the rotation)", DataRotation)
