// DataClock (specs/plugins/b4i.md PB4I§7), a scene plugin: every render writes the host's local
// time into the DataPool fields HOURS, HOURS_SHORT, AMPM, MINS, SECS, MILISECS, DAY, DAY_NAME,
// WEEKDAY (Sunday 1), MONTH, MONTH_NAME, YEAR, COUNTER (seconds of the day, `%.3f`) and LOCAL_TIME
// (the Windows FILETIME of the local wall time, 100 ns ticks since 1601) [V]. The writes happen
// only in the frame pass (DATA v2, ABI 1.8): nothing without a render [V]. LeadingZeroAll pads
// the hours, minutes and seconds to two digits, LeadingZeroMinsSecs only the minutes and seconds
// [D: single-digit values not observed, PB4I-Q6].
#include "DataClockParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataClock;

namespace {

class DataClock
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SCENE_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataClock.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataClock::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        OBCLocalTime lt{};
        if (!ctx.hasWallClock() || !ctx.localTime(ctx.wallClockNs(), "", &lt))
            return OBC_OK;
        const obc::Params p = ctx.params();
        const bool all = p.b(P_LeadingZeroAll), minsSecs = all || p.b(P_LeadingZeroMinsSecs);
        const int ms = lt.nanosecond / 1000000;
        const int h12 = lt.hour % 12 == 0 ? 12 : lt.hour % 12;
        const int64_t daySecs = int64_t(lt.hour) * 3600 + lt.minute * 60 + lt.second;
        const int64_t wall = daysFromCivil(lt.year, unsigned(lt.month), unsigned(lt.day)) * 86400 + daySecs;
        std::string millis = std::to_string(ms);
        millis.insert(0, 3 - millis.size(), '0');
        std::string a;
        auto put = [&](const char *name, const std::string &v) { a += std::string(name) + "=" + v + ";"; };
        put("HOURS", two(lt.hour, all));
        put("HOURS_SHORT", two(h12, all));
        put("AMPM", lt.hour < 12 ? "AM" : "PM");
        put("MINS", two(lt.minute, minsSecs));
        put("SECS", two(lt.second, minsSecs));
        put("MILISECS", std::to_string(ms));
        put("DAY", std::to_string(lt.day));
        put("DAY_NAME", kDayNames[lt.weekday % 7]);
        put("WEEKDAY", std::to_string(lt.weekday + 1));
        put("MONTH", std::to_string(lt.month));
        put("MONTH_NAME", kMonthNames[(lt.month + 11) % 12]);
        put("YEAR", std::to_string(lt.year));
        put("COUNTER", std::to_string(daySecs) + "." + millis);
        put("LOCAL_TIME", std::to_string((wall + 11644473600ll) * 10000000ll + int64_t(ms) * 10000));
        ctx.assign(a);
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataclock", OBC_VERSION(1, 0, 0), "DataClock (the host clock as data fields)", DataClock)
