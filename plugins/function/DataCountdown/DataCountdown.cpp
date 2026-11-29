// DataCountdown (specs/plugins/b4i.md PB4I§4): the time left to the target (Target* in the host's
// local time) as the fields <VarPrefix>_DAYS, _HOURS, _MINS, _SECS, _TENTH_SECS, _SIGN (+1 future,
// −1 past [I]), _HOURS_TOTAL, _MINS_TOTAL, _SECS_TOTAL, all truncated [V]. The nine fields are
// registered at load (" ") and written only in the frame pass (DATA v2, ABI 1.8) [V]; they are
// visible with either VarScope [V]. LeadingZero pads hours, minutes and seconds to two digits,
// LeadingZeroMinsSecs minutes and seconds [V hours]. Not measured, implemented as documented [D]
// (PB4I-Q4): `actionOnTime` once when the target is reached, `actionOnTimeDiff` once when the time
// left reaches `timeDiff` seconds, `stopOnTime` holds the fields at zero past the target, the
// `now` button sets the target to now + targetOffset (offsetUnits).
#include "DataCountdownParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataCountdown;

namespace {

const char *const kFields[] = {"_DAYS", "_HOURS", "_MINS", "_SECS", "_TENTH_SECS", "_SIGN", "_HOURS_TOTAL", "_MINS_TOTAL", "_SECS_TOTAL"};

class DataCountdown
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataCountdown.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataCountdown::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        registerAll(ctx);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded)
            return;
        if (index == P_VarPrefix)
            registerAll(ctx);
        if (index >= P_TargetDay && index <= P_TargetSecond)
            m_reached = m_diffReached = false;
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index != P_now || !ctx.hasWallClock())
            return;
        const obc::Params p = ctx.params();
        static const double units[] = {3600, 60, 1};
        const int64_t t = ctx.wallClockNs() / 1000000000 + int64_t(std::llround(p.f(P_targetOffset) * units[std::clamp(p.i(P_offsetUnits), 0L, 2L)]));
        OBCLocalTime lt{};
        if (!ctx.localTime(t * 1000000000, "", &lt))
            return;
        ctx.setParam(P_TargetYear, lt.year);
        ctx.setParam(P_TargetMonth, lt.month);
        ctx.setParam(P_TargetDay, lt.day);
        ctx.setParam(P_TargetHour, lt.hour);
        ctx.setParam(P_TargetMinute, lt.minute);
        ctx.setParam(P_TargetSecond, lt.second);
    }

    OBCResult execute(obc::Context &ctx)
    {
        if (!ctx.hasWallClock())
            return OBC_OK;
        const obc::Params p = ctx.params();
        const int64_t wall = daysFromCivil(p.i(P_TargetYear), unsigned(p.i(P_TargetMonth)), unsigned(p.i(P_TargetDay))) * 86400
                           + p.i(P_TargetHour) * 3600 + p.i(P_TargetMinute) * 60 + p.i(P_TargetSecond);
        const int64_t nowMs = floorDiv(ctx.wallClockNs(), 1000000);
        int64_t left = localToUtc(ctx, wall) * 1000 - nowMs;
        if (!m_reached && left <= 0) {
            m_reached = true;
            runAction(ctx, p.str(P_actionOnTime));
        }
        if (!m_diffReached && left <= int64_t(p.i(P_timeDiff)) * 1000) {
            m_diffReached = true;
            runAction(ctx, p.str(P_actionOnTimeDiff));
        }
        if (left < 0 && p.b(P_stopOnTime))
            left = 0;
        const int64_t a = left < 0 ? -left : left;
        const bool all = p.b(P_LeadingZero), ms = all || p.b(P_LeadingZeroMinsSecs);
        const std::string values[] = {std::to_string(a / 86400000), two(a / 3600000 % 24, all), two(a / 60000 % 60, ms), two(a / 1000 % 60, ms),
                                      std::to_string(a / 100 % 10), left < 0 ? "-1" : "+1", std::to_string(a / 3600000),
                                      std::to_string(a / 60000), std::to_string(a / 1000)};
        const std::string prefix = trim(p.str(P_VarPrefix));
        std::string text;
        for (size_t i = 0; i < std::size(kFields); ++i)
            text += prefix + kFields[i] + "=" + values[i] + ";";
        ctx.assign(text);
        return OBC_OK;
    }

private:
    void registerAll(obc::Context &ctx)
    {
        const std::string prefix = trim(ctx.params().str(P_VarPrefix));
        for (const char *f : kFields)
            registerField(ctx, prefix + f);
    }

    bool m_loaded = false, m_reached = false, m_diffReached = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datacountdown", OBC_VERSION(1, 0, 0), "DataCountdown (time left to a target as data fields)", DataCountdown)
