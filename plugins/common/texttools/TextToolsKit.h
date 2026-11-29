// The shared model of the B4d text and time tools (specs/plugins/b4d.md PB4D): the case
// mapping of ConvertCase (§7), System_time's format letters (§2), the clock angles of
// AnalogWatch / ClockRotation (§3), TextAutoScale's fit (§6), MarkText's matcher on a
// bounded Pike VM (§8, never backtracks: PB4D-Q8) with its highlight bars, and the token
// layout of TFxEmoticons (§10). Pure functions, no Qt; compiled into the modules and the
// B4d test.
#pragma once

#include <obc/plugin.h>

#include <TextFxKit.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace obc::texttools {

// --- ConvertCase (PB4D§7): Unicode simple case mapping of the Latin, Greek and Cyrillic blocks ---
uint32_t toUpper(uint32_t cp);
uint32_t toLower(uint32_t cp);
std::string convertCase(std::string_view utf8, bool upper);

// --- System_time (PB4D§2) -----------------------------------------------------------------------
struct TimeFields {
    int year = 1970, month = 1, day = 1;          // month / day 1-based
    int hour = 0, minute = 0, second = 0;
    int weekday = 4;                              // 0 Sunday
    int yearday = 0;                              // 0-based
    int utcOffset = 0;                            // seconds east of UTC (the shown zone)
    std::string zone;                             // abbreviation of the shown zone
};
enum Language { LangDefault = 0, LangEnglish = 1, LangGerman = 2, LangNorwegian = 3 };
// Every format letter of the descriptor replaced by its strftime conversion (§2 as measured: `D` = d,
// `l` = the month, `Z` = two letters, `%` + letter literal, a lone `%` → "####"); other characters
// copied. Day / month names by `language` (Default = English).
std::string formatSystemTime(std::string_view format, const TimeFields &t, int language, bool lowercase);

// --- AnalogWatch / ClockRotation (PB4D§3) ---------------------------------------------------------
struct ClockTime {
    int hour = 0, minute = 0;
    double second = 0; // with the fraction
};
// The z angle of an AnalogWatch hand (`mode` 0 Hour24, 1 Hour12, 2 Minute, 3 Second); false for Off.
bool analogWatchAngle(int mode, bool smooth, double offset, const ClockTime &t, double *angle);
// The angle of a ClockRotation hand (`unit` 0 Seconds, 1 Minutes, 2 Hours; `motion` 0 Digital, 1 Chrono).
double clockRotationAngle(int unit, int motion, bool reverse, const ClockTime &t);

// --- TextAutoScale (PB4D§6) -------------------------------------------------------------------------
struct Scale2 {
    double x = 1, y = 1;
};
// The stored x / y scaling for a text of w × h in a box of boxW × boxH: f = min(1, boxW/(w·dx), boxH/(h·dy)).
Scale2 autoScale(double w, double h, double dx, double dy, bool enabled, double boxW = 500, double boxH = 500);

// --- MarkText (PB4D§8) --------------------------------------------------------------------------------
enum Grammar { ECMA = 0, Basic = 1, Extended = 2, Awk = 3, Grep = 4, Egrep = 5 };
struct MarkOptions {
    bool multi = false;      // all occurrences
    bool regex = false;      // the pattern is a regular expression of `grammar`
    bool onlyGroup = true;   // regex: mark the capture groups only (no group → nothing) [V]
    int grammar = ECMA;
};
// Marks the characters (code points) of `text` matched by `pattern`: plain substring search or the
// bounded regex matcher. False for a pattern that does not compile (nothing marked).
bool markText(const std::vector<uint32_t> &text, const std::vector<uint32_t> &pattern, const MarkOptions &o, std::vector<bool> *marks);
// The highlight bars (§8): one per run of marked characters on a line, from the first pen position to
// the last pen end; a space splits a run unless `fillSpaces`.
struct Bar {
    double x0 = 0, x1 = 0, y = 0; // the baseline of the line
};
std::vector<Bar> markBars(const std::vector<textfx::Char> &chars, const std::vector<bool> &marks, bool fillSpaces);

// A regular expression on a Pike VM (Thompson NFA simulation, O(text · pattern), no backtracking):
// literals, `.`, bracket expressions with ranges and the POSIX classes, groups, alternation, the
// quantifiers * + ? {m[,n]}, anchors ^ $, escapes \d \w \s \D \W \S and escaped metacharacters. The
// POSIX grammars (Basic / Grep: \( \) \{ \} \| \+ \? are the operators; Extended / Egrep / Awk as
// ECMA). Back references are not supported (an error).
class Regex
{
public:
    bool compile(const std::vector<uint32_t> &pattern, int grammar);
    bool valid() const { return m_ok; }
    uint32_t groups() const { return m_groups; }
    // The leftmost match starting at or after `from`; captures[2k], [2k+1] = group k (0 = whole match),
    // −1 for an unset group.
    bool search(const std::vector<uint32_t> &text, size_t from, std::vector<long> *captures) const;

private:
    struct Inst {
        enum Op : uint8_t { Char, Any, Class, Split, Jmp, Save, AssertBegin, AssertEnd, Match };
        Op op = Char;
        uint32_t a = 0, b = 0; // Char: the code point; Split / Jmp: targets; Save: slot; Class: index
    };
    struct Class {
        std::vector<std::pair<uint32_t, uint32_t>> ranges;
        bool negated = false;
        bool contains(uint32_t cp) const;
    };
    std::vector<Inst> m_prog;
    std::vector<Class> m_classes;
    uint32_t m_groups = 0;
    bool m_ok = false;
};

// --- TFxEmoticons (PB4D§10) --------------------------------------------------------------------------
struct Emoticon {
    std::vector<uint32_t> token; // code points
    double width = 0;            // the prototype's box width (x max − x min)
    double yMax = 0;             // the prototype's box top
};
struct EmoticonChar {
    double x = 0, y = 0;
    bool hidden = false;   // a token glyph (the prototype is drawn in its place)
    uint32_t used = 0;     // 0x68010 / 0x68000
};
// The absolute positions of every character with the tokens collapsed onto their first pen position
// and the rest of the line shifted by the prototype's advance (`autoscale`: s = capHeight / yMax).
std::vector<EmoticonChar> emoticonLayout(const std::vector<textfx::Char> &chars, const std::vector<Emoticon> &tokens, bool autoscale, double capHeight);

} // namespace obc::texttools
