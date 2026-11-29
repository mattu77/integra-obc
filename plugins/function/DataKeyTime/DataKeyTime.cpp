// DataKeyTime (specs/plugins/b4j.md PB4J§14): the keyframe named `Keyframe` among the target's channels
// (`#t*ANIMATION*KEY*$<name>`: the first of that name in any channel; the `Director` and `Channel`
// names are ignored, as measured) gets TIME = the mapped value (dataTimeMin/Max → valTimeMin/Max in
// single precision, clamp after the map) in frames at 50 fps (timeFormat 0) or in seconds (1) [V].
// KeyType Key Frame: that time; Stop/Pause: whole frames ≥ 0 (1.5 → 1 frame = 0.02 s, −5 → 0) [V, the
// meaning of a pause key D]; Action / Pause Length: nothing [V] (PB4J-Q4). An unknown key, an empty
// name or a value that is not a number → nothing [V].
#include "DataKeyTimeParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataKeyTime;

namespace {

constexpr double kFieldRate = 50.0; // frames per second of the measured engine (PAL fields)

class DataKeyTime : public FieldReader<DataKeyTime>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataKeyTime.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataKeyTime::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const long type = p.i(P_KeyType);
        const std::string key = trim(p.str(P_Keyframe));
        double x = 0;
        const OBCNode t = target(ctx, P_IsOther);
        if (type > 1 || key.empty() || !t.h || !scanNumber(value, &x))
            return;
        const float v = mapSingle(x, p.f(P_dataTimeMin), p.f(P_dataTimeMax), p.f(P_valTimeMin), p.f(P_valTimeMax), p.b(P_clamp));
        const bool seconds = p.i(P_timeFormat) == 1;
        std::string time;
        if (type == 1) { // Stop/Pause: whole frames, not negative
            const double frames = std::max(0.0, std::floor(seconds ? double(v) * kFieldRate : double(v)));
            time = general(double(float(frames / kFieldRate)), 17);
        } else {
            time = seconds ? floatText(v) : general(double(v) / kFieldRate, 15);
        }
        command(ctx, t, "ANIMATION*KEY*$" + key + "*TIME", "SET " + time);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datakeytime", OBC_VERSION(1, 0, 0), "DataKeyTime (a data field moves a keyframe)", DataKeyTime)
