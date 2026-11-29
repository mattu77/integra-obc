// The JacK clock / date string (specs/plugins/b2-tools.md PB2T§4, rules from the public
// documentation [D]); shared by the module and its unit test. No Qt, no platform calls.
#pragma once

#include <string>

namespace obc::jack {

struct Clock {
    int year = 2000, month = 1, day = 1; // month 1 … 12, day 1 … 31
    int hour = 0, minute = 0, second = 0;
};

struct Settings {
    int mode = 0;                                          // 0 time, 1 date
    int hrform = 2, minform = 2, secform = 0;              // off, on, lead zero
    int yrform = 1, monform = 1, dayform = 1;              // year: off, 2 digit, 4 digit
    int hrminsep = 2, minsecsep = 0, ampmsep = 0;          // off, blank, ':', '.', '/', '-'
    int firstsep = 3, secsep = 3;
    bool blink = true;
    int ap24mode = 1;                                      // 0 am/pm, 1 24 hours
    int ampmform = 0;                                      // 0 am/pm, 1 AM/PM
    int order = 3;                                         // Y-M-D, Y-D-M, M-D-Y, D-M-Y
    int hrcorr = 0, mincorr = 0, seccorr = 0, yrcorr = 0, moncorr = 0, daycorr = 0;
};

// The clock plus the corrections: seconds / minutes / hours carry into the date [D]; date
// corrections day → month → year (PB2T§4).
Clock corrected(Clock c, const Settings &s);
std::string format(const Clock &c, const Settings &s);

} // namespace obc::jack
