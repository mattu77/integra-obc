// The DataKeyFrame2 reader (specs/plugins/datapool.md PDP§4) [D]: the keyframe named `Keyframe` of
// the target's animation gets the mapped value (dataMin/Max → valMin/Max, clampData), the
// components of `Format` (space separated); `RESET` asks for ResetKeyframe's value (not
// readable here: warned). Written as `ANIMATION*KEY*$<name>*VALUE[*X|Y|Z] SET v` through
// CMND.post_command (SK-Q21). Time parts and updateAll are not handled.
// DataKeyFrame2 is kept by the engine for compatibility; IsOther replaces it (PDP§4).
#include "DataKeyFrame2Params.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataKeyFrame2;

namespace {

class DataKeyFrame2 : public Reader<DataKeyFrame2>
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataKeyFrame2.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataKeyFrame2::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        static const int axes[7][3] = {{0, -1, -1}, {1, -1, -1}, {2, -1, -1}, {0, 1, -1}, {0, 2, -1}, {1, 2, -1}, {0, 1, 2}};
        static const char *const names[3] = {"X", "Y", "Z"};
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx);
        const std::string key = trim(p.str(P_Keyframe));
        if (!t.h || key.empty())
            return;
        if (trim(value) == "RESET") {
            ctx.warn("DataKeyFrame2: RESET needs the reset key's value (not readable)");
            return;
        }
        const long f = p.i(P_Format) >= 0 && p.i(P_Format) < 7 ? p.i(P_Format) : 0;
        std::string_view s = value;
        std::string all;
        int count = 0;
        for (int k = 0; k < 3 && axes[f][k] >= 0; ++k) {
            double v = 0;
            if (!nextNumber(s, &v))
                break;
            v = mapValue(v, p.f(P_dataMin), p.f(P_dataMax), p.f(P_valMin), p.f(P_valMax), p.b(P_clampData));
            if (f < 6)
                setProperty(ctx, t, "ANIMATION*KEY*$" + key + "*VALUE*" + names[axes[f][k]], fixed(v, 6));
            all += (all.empty() ? "" : " ") + fixed(v, 6);
            ++count;
        }
        if (f == 6 && count == 3)
            setProperty(ctx, t, "ANIMATION*KEY*$" + key + "*VALUE", all);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datakeyframe2", OBC_VERSION(1, 0, 0), "DataKeyFrame2 (a data field into a named keyframe)", DataKeyFrame2)
