#include "JackFormat.h"

#include <cstdio>

namespace obc::jack {

namespace {

bool leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
int daysIn(int y, int m)
{
    static const int d[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && leap(y) ? 29 : d[(m - 1 + 1200) % 12];
}

void addDays(Clock &c, int days)
{
    while (days > 0) {
        if (++c.day > daysIn(c.year, c.month)) {
            c.day = 1;
            if (++c.month > 12) {
                c.month = 1;
                ++c.year;
            }
        }
        --days;
    }
    while (days < 0) {
        if (--c.day < 1) {
            if (--c.month < 1) {
                c.month = 12;
                --c.year;
            }
            c.day = daysIn(c.year, c.month);
        }
        ++days;
    }
}

const char *separator(int s)
{
    static const char *const seps[6] = {"", " ", ":", ".", "/", "-"};
    return s >= 0 && s < 6 ? seps[s] : "";
}

// Integer text without padding / with two digits.
std::string num(int v, bool lead)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, lead ? "%02d" : "%d", v);
    return buf;
}

} // namespace

Clock corrected(Clock c, const Settings &s)
{
    long secs = long(c.hour) * 3600 + long(c.minute) * 60 + c.second + long(s.hrcorr) * 3600 + long(s.mincorr) * 60 + s.seccorr;
    int carry = 0;
    while (secs < 0) {
        secs += 86400;
        --carry;
    }
    while (secs >= 86400) {
        secs -= 86400;
        ++carry;
    }
    c.hour = int(secs / 3600);
    c.minute = int(secs / 60 % 60);
    c.second = int(secs % 60);
    addDays(c, carry + s.daycorr);
    int m = c.month - 1 + s.moncorr;
    c.year += (m >= 0 ? m / 12 : -((11 - m) / 12));
    c.month = (m % 12 + 12) % 12 + 1;
    if (c.day > daysIn(c.year, c.month))
        c.day = daysIn(c.year, c.month);
    c.year += s.yrcorr;
    return c;
}

std::string format(const Clock &c, const Settings &s)
{
    std::string out;
    if (s.mode == 0) {
        int h = c.hour;
        if (s.ap24mode == 0) {
            h %= 12;
            if (h == 0)
                h = 12;
        }
        if (s.hrform)
            out += num(h, s.hrform == 2);
        // Blink: the hour/minute separator is blank in odd seconds [D].
        std::string hm = separator(s.hrminsep);
        if (s.blink && (c.second % 2) && !hm.empty())
            hm = " ";
        out += hm;
        if (s.minform)
            out += num(c.minute, s.minform == 2);
        out += separator(s.minsecsep);
        if (s.secform)
            out += num(c.second, s.secform == 2);
        if (s.ap24mode == 0) {
            out += separator(s.ampmsep);
            const bool pm = c.hour >= 12;
            out += s.ampmform == 1 ? (pm ? "PM" : "AM") : (pm ? "pm" : "am");
        }
        return out;
    }
    const std::string y = s.yrform == 0 ? std::string() : (s.yrform == 1 ? num(((c.year % 100) + 100) % 100, true) : num(c.year, false));
    const std::string m = s.monform == 0 ? std::string() : num(c.month, s.monform == 2);
    const std::string d = s.dayform == 0 ? std::string() : num(c.day, s.dayform == 2);
    const std::string *parts[4][3] = {{&y, &m, &d}, {&y, &d, &m}, {&m, &d, &y}, {&d, &m, &y}};
    const int o = s.order >= 0 && s.order < 4 ? s.order : 3;
    // The date separator '.' is followed by a blank [D].
    auto sep = [](int k) { return std::string(separator(k)) + (k == 3 ? " " : ""); };
    out = *parts[o][0] + sep(s.firstsep) + *parts[o][1] + sep(s.secsep) + *parts[o][2];
    return out;
}

} // namespace obc::jack
