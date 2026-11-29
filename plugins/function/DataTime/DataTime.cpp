// DataTime (specs/plugins/b4i.md PB4I§5): the field value as a time, broken down into the fields
// <VarPrefix>_DAY, _HOUR, _MIN, _SEC, _WEEKDAY (Sunday 1), _MONTH, _YEAR, _DAYNAME, _MONTHNAME,
// _HOURNAME, _FHOUR (`%f` of h + m/60 + s/3600 in single precision: 22.696943), _MSEC, _RELDAY, _RELDAYNAME, _HOUR_SHORT, _AMPM [V].
// Input: Unix epoch (UTC) in `Res` units (Minutes, Seconds, MiliSeconds) or ISO 8601 text, plus
// `offset` × offsetField; the fields are the UTC breakdown with TZ As Is [V]. Written at
// assignment in mode On Input Field Change [V], visible with either VarScope [V]. RELDAY = whole
// days between the broken-down time read as host local time and today [I: fits the four measured
// values]; RELDAYNAME = ReplaceToday ("Today") for 0, ReplaceYesterday / ReplaceTomorrow
// ("Yesterday" / "Tomorrow") for ∓1 [I], else the day name.
// As documented, not measured [D]: TZ UTC->Local / Local->UTC (the host zone), ISO_TZ (Original:
// the text's own offset; Machine; UTC), LeadingZero (two-digit DAY HOUR MIN SEC MONTH
// HOUR_SHORT), DayNames / MonthNames / HourNames (entries separated by commas or white space),
// mode On Time Change (the host's time every render, DATA v2). inputIsLocalTime 1 reads the
// host's current local time and ignores the input, as measured [?, PB4I-Q5]. WeekDirector is not
// interpreted [?].
#include "DataTimeParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataTime;

namespace {

const char *const kFields[] = {"_DAY",     "_HOUR",      "_MIN",      "_SEC",  "_WEEKDAY", "_MONTH",      "_YEAR",       "_DAYNAME",
                               "_MONTHNAME", "_HOURNAME", "_FHOUR", "_MSEC", "_RELDAY", "_RELDAYNAME", "_HOUR_SHORT", "_AMPM"};

std::vector<std::string> names(std::string_view s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
            if (!cur.empty())
                out.push_back(std::move(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty())
        out.push_back(std::move(cur));
    return out;
}

// "YYYY-MM-DD[Thh:mm[:ss[.fff]]][Z|±hh[:mm]]" → the wall time in ms (as if UTC) and the offset.
bool parseIso(std::string_view s, int64_t *wallMs, std::optional<int> *offset)
{
    const std::string t = trim(s);
    auto num = [&](size_t at, size_t n, int *out) {
        if (at + n > t.size())
            return false;
        int v = 0;
        for (size_t i = at; i < at + n; ++i) {
            if (!std::isdigit(static_cast<unsigned char>(t[i])))
                return false;
            v = v * 10 + (t[i] - '0');
        }
        *out = v;
        return true;
    };
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, sec = 0, ms = 0;
    if (!num(0, 4, &y) || t.size() < 10 || t[4] != '-' || !num(5, 2, &mo) || t[7] != '-' || !num(8, 2, &d) || mo < 1 || mo > 12 || d < 1 || d > 31)
        return false;
    size_t i = 10;
    if (i < t.size() && (t[i] == 'T' || t[i] == ' ')) {
        if (!num(i + 1, 2, &h) || i + 3 >= t.size() || t[i + 3] != ':' || !num(i + 4, 2, &mi))
            return false;
        i += 6;
        if (i < t.size() && t[i] == ':') {
            if (!num(i + 1, 2, &sec))
                return false;
            i += 3;
            if (i < t.size() && (t[i] == '.' || t[i] == ',')) {
                size_t k = i + 1;
                int scale = 100;
                while (k < t.size() && std::isdigit(static_cast<unsigned char>(t[k]))) {
                    ms += (t[k] - '0') * scale;
                    scale /= 10;
                    ++k;
                }
                i = k;
            }
        }
    }
    offset->reset();
    if (i < t.size()) {
        if (t[i] == 'Z') {
            *offset = 0;
        } else if (t[i] == '+' || t[i] == '-') {
            int oh = 0, om = 0;
            if (!num(i + 1, 2, &oh))
                return false;
            const size_t m = i + 3 < t.size() && t[i + 3] == ':' ? i + 4 : i + 3;
            num(m, 2, &om);
            *offset = (t[i] == '-' ? -1 : 1) * (oh * 3600 + om * 60);
        }
    }
    *wallMs = (daysFromCivil(y, unsigned(mo), unsigned(d)) * 86400 + h * 3600 + mi * 60 + sec) * 1000 + ms;
    return true;
}

class DataTime : public FieldReader<DataTime>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = true;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataTime.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataTime::params(); }

    void loaded(obc::Context &ctx) { registerAll(ctx); }
    void changed(obc::Context &ctx, uint32_t index)
    {
        if (index == P_VarPrefix)
            registerAll(ctx);
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        const std::string prefix = trim(ctx.params().str(P_VarPrefix));
        if (index == P_Init)
            registerAll(ctx);
        else if (index == P_Reset)
            for (const char *f : kFields)
                ctx.setField(prefix + f, " ");
    }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        if (p.i(P_UpdateMode) == 1 || !ctx.hasWallClock())
            return; // continuous: the frame pass
        write(ctx, p, value);
    }

    OBCResult execute(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        if (p.i(P_UpdateMode) == 1 && ctx.hasWallClock())
            write(ctx, p, {}, true);
        return OBC_OK;
    }

private:
    void registerAll(obc::Context &ctx)
    {
        const std::string prefix = trim(ctx.params().str(P_VarPrefix));
        for (const char *f : kFields)
            registerField(ctx, prefix + f);
    }

    void write(obc::Context &ctx, const obc::Params &p, std::string_view value, bool now = false)
    {
        const int64_t nowMs = floorDiv(ctx.wallClockNs(), 1000000);
        int64_t wall = 0; // the broken-down time in ms, as if UTC
        if (now || p.b(P_inputIsLocalTime)) {
            wall = nowMs + int64_t(localOffset(ctx, floorDiv(nowMs, 1000))) * 1000;
        } else {
            int64_t utc = 0;
            std::optional<int> isoOffset;
            const long res = p.i(P_Res);
            if (res == 3) {
                if (!parseIso(value, &utc, &isoOffset))
                    return;
                if (isoOffset)
                    utc -= int64_t(*isoOffset) * 1000;
                else
                    utc = localToUtc(ctx, floorDiv(utc, 1000)) * 1000 + utc % 1000; // no zone: local time [I]
            } else {
                static const double factor[] = {60000.0, 1000.0, 1.0};
                utc = int64_t(std::trunc(leadingNumber(value) * factor[std::clamp(res, 0L, 2L)]));
            }
            static const int64_t unit[] = {86400000, 3600000, 60000, 1000, 1};
            utc += int64_t(p.i(P_offset)) * unit[std::clamp(p.i(P_offsetField), 0L, 4L)];
            const int64_t local = int64_t(localOffset(ctx, floorDiv(utc, 1000))) * 1000;
            if (res == 3) {
                const long z = p.i(P_ISO_TZ);
                wall = z == 1 ? utc + local : z == 2 ? utc : utc + int64_t(isoOffset.value_or(0)) * 1000;
            } else {
                const long tz = p.i(P_TZ);
                wall = tz == 1 ? utc + local : tz == 2 ? utc - local : utc;
            }
        }
        const int64_t days = floorDiv(wall, 86400000), msOfDay = wall - days * 86400000;
        int64_t y = 0;
        unsigned mo = 1, d = 1;
        civilFromDays(days, &y, &mo, &d);
        const int h = int(msOfDay / 3600000), mi = int(msOfDay / 60000 % 60), sec = int(msOfDay / 1000 % 60), ms = int(msOfDay % 1000);
        const int weekday = int(((days + 4) % 7 + 7) % 7); // 0 Sunday; 1970-01-01 was a Thursday
        const bool lz = p.b(P_LeadingZero);
        const std::vector<std::string> dayNames = names(p.str(P_DayNames)), monthNames = names(p.str(P_MonthNames)), hourNames = names(p.str(P_HourNames));
        const std::string dayName = size_t(weekday) < dayNames.size() ? dayNames[size_t(weekday)] : kDayNames[weekday];
        const std::string monthName = mo - 1 < monthNames.size() ? monthNames[mo - 1] : kMonthNames[mo - 1];
        const std::string hourName = size_t(h) < hourNames.size() ? hourNames[size_t(h)] : std::to_string(h);
        const int64_t relday = floorDiv(localToUtc(ctx, floorDiv(wall, 1000)), 86400) - floorDiv(floorDiv(nowMs, 1000), 86400);
        auto replaced = [&](uint32_t param, const char *def) {
            const std::string r(p.str(param));
            return r.empty() ? std::string(def) : r;
        };
        const std::string reldayName = relday == 0    ? replaced(P_ReplaceToday, "Today")
                                     : relday == -1 ? replaced(P_ReplaceYesterday, "Yesterday")
                                     : relday == 1  ? replaced(P_ReplaceTomorrow, "Tomorrow")
                                                    : dayName;
        const int h12 = h % 12 == 0 ? 12 : h % 12;
        const std::string values[] = {two(d, lz),     two(h, lz),        two(mi, lz),      two(sec, lz),
                                      std::to_string(weekday + 1), two(mo, lz), std::to_string(y), dayName,
                                      monthName,      hourName,          fixed(double(float(h) + float(mi) / 60.0f + float(sec) / 3600.0f), 6), std::to_string(ms),
                                      std::to_string(relday), reldayName, two(h12, lz), h < 12 ? "AM" : "PM"};
        const std::string prefix = trim(p.str(P_VarPrefix));
        std::string text;
        for (size_t i = 0; i < std::size(kFields); ++i) {
            std::string v = values[i];
            for (char &c : v)
                if (c == ';')
                    c = ' ';
            text += prefix + kFields[i] + "=" + v + ";";
        }
        ctx.assign(text);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datatime", OBC_VERSION(1, 0, 0), "DataTime (a time value broken down into data fields)", DataTime)
