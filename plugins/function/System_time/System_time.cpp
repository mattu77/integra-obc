// System_time (PB4D§2): the wall clock of the host (ANIM v2, SKA§16) plus OFFSET seconds and
// HOFFSET hours, converted in the zone of `system_tz` (empty: the host's zone; the original sets
// the process-wide TZ, PB4D-Q1 — OBC converts per instance, never touching the process), shown
// with `tz`'s abbreviation / offset when given, formatted by the letters of §2 and written into
// the container's text every frame (a render writer).
#include "System_timeParams.h"
#include "TextToolsKit.h"

#include <string>

using namespace obc::plugins::System_time;
namespace tt = obc::texttools;

namespace {

class SystemTime
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/System_time.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::System_time::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self))
            return OBC_OK;
        if (!ctx.hasWallClock()) {
            ctx.warn("System_time: the host has no wall clock (ANIM 2)");
            return OBC_OK;
        }
        const obc::Params p = ctx.params();
        const int64_t shift = (int64_t(p.i(P_OFFSET)) + 3600 * int64_t(p.i(P_HOFFSET))) * 1000000000ll;
        const int64_t now = ctx.wallClockNs() + shift;
        OBCLocalTime lt{};
        std::string_view zone = p.str(P_system_tz);
        if (!ctx.localTime(now, zone, &lt)) {
            if (!zone.empty())
                ctx.warn("System_time: unknown time zone, the host's zone is used");
            if (!ctx.localTime(now, "", &lt))
                return OBC_OK;
        }
        tt::TimeFields f;
        f.year = lt.year;
        f.month = lt.month;
        f.day = lt.day;
        f.hour = lt.hour;
        f.minute = lt.minute;
        f.second = lt.second;
        f.weekday = lt.weekday;
        f.yearday = lt.yearday;
        f.utcOffset = lt.utc_offset;
        f.zone = lt.zone;
        // "Show Time Zone": the zone printed by Z / z (the conversion zone when empty) [I, PB4D-Q1].
        const std::string_view shown = p.str(P_tz);
        OBCLocalTime st{};
        if (!shown.empty() && ctx.localTime(now, shown, &st)) {
            f.utcOffset = st.utc_offset;
            f.zone = st.zone;
        }
        ctx.setText(self, tt::formatSystemTime(p.str(P_FORMAT), f, int(p.i(P_LANGUAGE)), p.b(P_lowercase)));
        if (!zone.empty() || !shown.empty())
            ctx.approximate("System_time: time zone per instance (the original sets the process-wide TZ, PB4D-Q1)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.system_time", OBC_VERSION(1, 0, 0), "System Time (the formatted wall clock as the container text)", SystemTime)
