// ClockRotation (PB4D§3): the angle of the local time on `rotationAxis` with the other two
// components zeroed: Seconds 90 − 6·s (Chrono continuous, Digital whole seconds), Minutes
// 90 − 6·(m + ⌊s⌋/60), Hours 90 − 30·(h + m/60); `reverse` = 270 + rate·t, never wrapped [V].
#include "ClockRotationParams.h"
#include "TextToolsKit.h"

using namespace obc::plugins::ClockRotation;
namespace tt = obc::texttools;

namespace {

class ClockRotation
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ClockRotation.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ClockRotation::params(); }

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
        const double angle = tt::clockRotationAngle(int(p.i(P_clockUnit)), int(p.i(P_motionType)), p.b(P_reverse), t);
        OBCVec3 r{0, 0, 0};
        switch (p.i(P_rotationAxis)) {
        case 0: r.x = angle; break;
        case 1: r.y = angle; break;
        default: r.z = angle; break;
        }
        ctx.setRotation(self, r);
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.clockrotation", OBC_VERSION(1, 0, 0), "24 H.M.S. clock rotation (seconds / minutes / hours on one axis)", ClockRotation)
