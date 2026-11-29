// AnalogWatch (PB4D§3): the container's z rotation follows the local time of day (x and y kept):
// Hour24 90 − 15·(h + m/60 + s/3600), Hour12 with h mod 12, Minute 90 − 6·m (smooth: + ⌊s⌋/60),
// Second 90 − 6·⌊s⌋, Off writes nothing; `offset` subtracted [V].
#include "AnalogWatchParams.h"
#include "TextToolsKit.h"

using namespace obc::plugins::AnalogWatch;
namespace tt = obc::texttools;

namespace {

class AnalogWatch
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/AnalogWatch.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::AnalogWatch::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasWallClock())
            return OBC_OK;
        const obc::Params p = ctx.params();
        OBCLocalTime lt{};
        if (!ctx.localTime(ctx.wallClockNs(), "", &lt))
            return OBC_OK;
        const tt::ClockTime t{lt.hour, lt.minute, lt.second + lt.nanosecond / 1e9};
        double angle = 0;
        if (!tt::analogWatchAngle(int(p.i(P_mode)), p.b(P_smooth), p.f(P_offset), t, &angle))
            return OBC_OK; // Off
        OBCVec3 r = ctx.rotation(self);
        r.z = angle;
        ctx.setRotation(self, r);
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.analogwatch", OBC_VERSION(1, 0, 0), "Analog watch hand (the container rotation follows the local time)", AnalogWatch)
