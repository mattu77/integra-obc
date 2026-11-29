// The shared model of the B4d text and time tools (specs/plugins/b4d.md PB4D); see the header.
#include "TextToolsKit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>

namespace obc::texttools {

namespace tfx = obc::textfx;

// --- case mapping (PB4D§7; Unicode simple mappings of the common blocks) ---------------------------

uint32_t toUpper(uint32_t c)
{
    if (c >= 'a' && c <= 'z')
        return c - 32;
    if (c < 0x80)
        return c;
    if (c == 0xB5)
        return 0x39C; // µ → Μ
    if (c == 0xFF)
        return 0x178; // ÿ → Ÿ
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7)
        return c - 32; // Latin-1 (ß 0xDF has no single upper case)
    if (c >= 0x100 && c <= 0x17F) {
        // Latin Extended-A: pairs (even upper, odd lower) with the shifted runs 0x139–0x148 and 0x179–0x17E.
        if (c == 0x131)
            return 'I'; // dotless i
        if (c == 0x138 || c == 0x149 || c == 0x178)
            return c;
        if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E))
            return (c & 1) ? c : c - 1;
        return (c & 1) ? c - 1 : c;
    }
    if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2)
        return c - 32; // Greek
    if (c == 0x3C2)
        return 0x3A3; // final sigma
    if (c >= 0x430 && c <= 0x44F)
        return c - 32; // Cyrillic
    if (c >= 0x450 && c <= 0x45F)
        return c - 80;
    return c;
}

uint32_t toLower(uint32_t c)
{
    if (c >= 'A' && c <= 'Z')
        return c + 32;
    if (c < 0x80)
        return c;
    if (c == 0x178)
        return 0xFF;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7)
        return c + 32;
    if (c >= 0x100 && c <= 0x17F) {
        if (c == 0x130)
            return 'i';
        if (c == 0x138 || c == 0x149)
            return c;
        if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E))
            return (c & 1) ? c + 1 : c;
        return (c & 1) ? c : c + 1;
    }
    if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2)
        return c + 32;
    if (c >= 0x410 && c <= 0x42F)
        return c + 32;
    if (c >= 0x400 && c <= 0x40F)
        return c + 80;
    return c;
}

std::string convertCase(std::string_view utf8, bool upper)
{
    std::string out;
    out.reserve(utf8.size());
    for (uint32_t cp : tfx::codePoints(utf8))
        tfx::appendUtf8(out, upper ? toUpper(cp) : toLower(cp));
    return out;
}

// --- System_time (PB4D§2) ----------------------------------------------------------------------

namespace {

const char *const kDaysEn[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
const char *const kDaysDe[7] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
const char *const kDaysNo[7] = {"søndag", "mandag", "tirsdag", "onsdag", "torsdag", "fredag", "lørdag"};
const char *const kMonthsEn[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
const char *const kMonthsDe[12] = {"Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober", "November", "Dezember"};
const char *const kMonthsNo[12] = {"januar", "februar", "mars", "april", "mai", "juni", "juli", "august", "september", "oktober", "november", "desember"};

std::string abbreviate(const std::string &name)
{
    // The first three characters (code points).
    std::string out;
    int n = 0;
    for (uint32_t cp : tfx::codePoints(name)) {
        if (n++ == 3)
            break;
        tfx::appendUtf8(out, cp);
    }
    return out;
}

std::string two(int v)
{
    char b[16];
    std::snprintf(b, sizeof b, "%02d", v);
    return b;
}

} // namespace

std::string formatSystemTime(std::string_view format, const TimeFields &t, int language, bool lowercase)
{
    const char *const *days = language == LangGerman ? kDaysDe : language == LangNorwegian ? kDaysNo : kDaysEn;
    const char *const *months = language == LangGerman ? kMonthsDe : language == LangNorwegian ? kMonthsNo : kMonthsEn;
    const int wd = std::clamp(t.weekday, 0, 6), mo = std::clamp(t.month, 1, 12);
    std::string out;
    const std::vector<uint32_t> cps = tfx::codePoints(format);
    auto num = [](const char *fmt, int v) {
        char b[32];
        std::snprintf(b, sizeof b, fmt, v);
        return std::string(b);
    };
    const std::string hms = two(t.hour) + ':' + two(t.minute) + ':' + two(t.second);
    const std::string dmy = two(t.day) + '.' + two(mo) + '.' + num("%d", t.year);
    for (size_t i = 0; i < cps.size(); ++i) {
        const uint32_t c = cps[i];
        if (c == '%') {
            // `%` followed by a letter prints itself (`%H:%M:%S` → `%H:%M:%S`); a lone `%` prints `####` [V].
            if (i + 1 < cps.size() && ((cps[i + 1] >= 'A' && cps[i + 1] <= 'Z') || (cps[i + 1] >= 'a' && cps[i + 1] <= 'z'))) {
                out += '%';
                tfx::appendUtf8(out, cps[++i]);
            } else {
                out += "####";
            }
            continue;
        }
        switch (c) {
        case 'a': out += abbreviate(days[wd]) + (language == LangDefault || language == LangEnglish ? "" : "."); break;
        case 'A': out += days[wd]; break;
        case 'b': out += abbreviate(months[mo - 1]); break;
        case 'B': out += months[mo - 1]; break;
        case 'c': out += dmy + ' ' + hms; break;
        case 'd':
        case 'D': out += two(t.day); break; // `D` printed the day [V, PB4D-Q2]
        case 'H': out += two(t.hour); break;
        case 'I': out += two(t.hour % 12 == 0 ? 12 : t.hour % 12); break;
        case 'j': out += num("%03d", t.yearday + 1); break;
        case 'l': out += two(mo); break; // measured: the month [V, PB4D-Q2]
        case 'm': out += two(mo); break;
        case 'M': out += two(t.minute); break;
        case 'p': out += t.hour < 12 ? "AM" : "PM"; break;
        case 'S': out += two(t.second); break;
        case 'U': out += two((t.yearday + 7 - wd) / 7); break;
        case 'w': out += num("%d", wd); break;
        case 'W': out += two((t.yearday + 7 - (wd + 6) % 7) / 7); break;
        case 'x': out += dmy; break;
        case 'X': out += hms; break;
        case 'y': out += two(((t.year % 100) + 100) % 100); break;
        case 'Y': out += num("%d", t.year); break;
        case 'z': {
            const int o = std::abs(t.utcOffset);
            out += (t.utcOffset < 0 ? '-' : '+') + two(o / 3600) + two((o % 3600) / 60);
            break;
        }
        case 'Z': out += t.zone.substr(0, 2); break; // two letters as measured [V, PB4D-Q2]
        default: tfx::appendUtf8(out, c); break;
        }
    }
    if (lowercase)
        out = convertCase(out, false);
    return out;
}

// --- clocks (PB4D§3) --------------------------------------------------------------------------

bool analogWatchAngle(int mode, bool smooth, double offset, const ClockTime &t, double *angle)
{
    const double s = std::floor(t.second);
    const double h = double(t.hour), m = double(t.minute);
    double a = 0;
    switch (mode) {
    case 0: a = 90 - 15 * (h + m / 60 + s / 3600); break;                        // Hour24, always smooth
    case 1: a = 90 - 30 * (std::fmod(h, 12.0) + m / 60 + s / 3600); break;         // Hour12
    case 2: a = 90 - 6 * (smooth ? m + s / 60 : m); break;                        // Minute
    case 3: a = 90 - 6 * s; break;                                                // Second: whole seconds in either mode [V, PB4D-Q3]
    default: return false;                                                        // Off
    }
    *angle = a - offset;
    return true;
}

double clockRotationAngle(int unit, int motion, bool reverse, const ClockTime &t)
{
    const double s = std::floor(t.second);
    const double h = double(t.hour), m = double(t.minute);
    double rate = 6, v = 0;
    switch (unit) {
    case 1: v = m + s / 60; break;              // Minutes (both motion types)
    case 2: v = h + m / 60; rate = 30; break;   // Hours (both)
    default: v = motion == 1 ? t.second : s; break; // Seconds: Chrono continuous, Digital whole
    }
    return reverse ? 270 + rate * v : 90 - rate * v;
}

// --- TextAutoScale (PB4D§6) ----------------------------------------------------------------------

Scale2 autoScale(double w, double h, double dx, double dy, bool enabled, double boxW, double boxH)
{
    if (!enabled)
        return {1, 1};
    double f = 1;
    if (w > 0 && dx > 0)
        f = std::min(f, boxW / (w * dx));
    if (h > 0 && dy > 0)
        f = std::min(f, boxH / (h * dy));
    return {dx * f, dy * f};
}

// --- the regex (PB4D§8) ------------------------------------------------------------------------

namespace {

struct Node {
    enum Kind { Empty, Char, Any, Class, Concat, Alt, Repeat, Group, Begin, End } kind = Empty;
    uint32_t value = 0;      // Char: the code point; Class: the class index; Group: the group number
    int min = 0, max = 0;    // Repeat (max −1: unbounded)
    std::unique_ptr<Node> a, b;
};

class Parser
{
public:
    Parser(const std::vector<uint32_t> &p, int grammar) : m_p(p), m_posix(grammar == Basic || grammar == Grep) {}
    std::unique_ptr<Node> parse(uint32_t *groups, bool *ok)
    {
        m_ok = true;
        auto n = alternation();
        if (m_i != m_p.size())
            m_ok = false; // an unmatched ')'
        *groups = m_groups;
        *ok = m_ok;
        return n;
    }
    std::vector<std::vector<std::pair<uint32_t, uint32_t>>> classes;
    std::vector<bool> negated;

private:
    bool at(uint32_t c) const { return m_i < m_p.size() && m_p[m_i] == c; }
    bool atEscaped(uint32_t c) const { return m_i + 1 < m_p.size() && m_p[m_i] == '\\' && m_p[m_i + 1] == c; }
    // Operators by grammar: POSIX basic writes \( \) \| \{ \} \+ \?.
    bool opOpen() const { return m_posix ? atEscaped('(') : at('('); }
    bool opClose() const { return m_posix ? atEscaped(')') : at(')'); }
    bool opAlt() const { return m_posix ? atEscaped('|') : at('|'); }
    bool opBraceOpen() const { return m_posix ? atEscaped('{') : at('{'); }
    bool opPlus() const { return m_posix ? atEscaped('+') : at('+'); }
    bool opQuest() const { return m_posix ? atEscaped('?') : at('?'); }
    size_t opLen() const { return m_posix ? 2 : 1; }

    std::unique_ptr<Node> make(Node::Kind k)
    {
        auto n = std::make_unique<Node>();
        n->kind = k;
        return n;
    }
    std::unique_ptr<Node> alternation()
    {
        auto left = concatenation();
        while (m_ok && opAlt()) {
            m_i += opLen();
            auto n = make(Node::Alt);
            n->a = std::move(left);
            n->b = concatenation();
            left = std::move(n);
        }
        return left;
    }
    std::unique_ptr<Node> concatenation()
    {
        std::unique_ptr<Node> left;
        while (m_ok && m_i < m_p.size() && !opAlt() && !opClose()) {
            auto r = repetition();
            if (!r)
                break;
            if (!left) {
                left = std::move(r);
            } else {
                auto n = make(Node::Concat);
                n->a = std::move(left);
                n->b = std::move(r);
                left = std::move(n);
            }
        }
        return left ? std::move(left) : make(Node::Empty);
    }
    std::unique_ptr<Node> repetition()
    {
        auto a = atom();
        if (!a)
            return nullptr;
        while (m_ok && m_i < m_p.size()) {
            int mn = 0, mx = -1;
            if (at('*')) {
                ++m_i;
            } else if (opPlus()) {
                m_i += opLen();
                mn = 1;
            } else if (opQuest()) {
                m_i += opLen();
                mx = 1;
            } else if (opBraceOpen()) {
                const size_t save = m_i;
                m_i += opLen();
                if (!interval(&mn, &mx)) {
                    if (m_posix) {
                        m_ok = false;
                        return nullptr;
                    }
                    m_i = save; // ECMA: a literal '{'
                    break;
                }
            } else {
                break;
            }
            if (a->kind == Node::Begin || a->kind == Node::End) {
                m_ok = false;
                return nullptr;
            }
            auto n = make(Node::Repeat);
            n->min = mn;
            n->max = mx;
            n->a = std::move(a);
            a = std::move(n);
            if (!m_posix && at('?'))
                ++m_i; // a lazy quantifier: the same language, the same marked characters for a leftmost search
        }
        return a;
    }
    bool interval(int *mn, int *mx)
    {
        auto number = [&](int *out) {
            if (m_i >= m_p.size() || m_p[m_i] < '0' || m_p[m_i] > '9')
                return false;
            long v = 0;
            while (m_i < m_p.size() && m_p[m_i] >= '0' && m_p[m_i] <= '9') {
                v = v * 10 + long(m_p[m_i++] - '0');
                if (v > 1000)
                    return false;
            }
            *out = int(v);
            return true;
        };
        if (!number(mn))
            return false;
        *mx = *mn;
        if (at(',')) {
            ++m_i;
            *mx = -1;
            if (m_i < m_p.size() && m_p[m_i] >= '0' && m_p[m_i] <= '9' && !number(mx))
                return false;
        }
        const bool close = m_posix ? atEscaped('}') : at('}');
        if (!close)
            return false;
        m_i += opLen();
        return *mx < 0 || *mx >= *mn;
    }
    std::unique_ptr<Node> charClassNode(std::vector<std::pair<uint32_t, uint32_t>> ranges, bool neg)
    {
        classes.push_back(std::move(ranges));
        negated.push_back(neg);
        auto n = make(Node::Class);
        n->value = uint32_t(classes.size() - 1);
        return n;
    }
    bool escapeClass(uint32_t e, std::vector<std::pair<uint32_t, uint32_t>> *r, bool *neg)
    {
        switch (e) {
        case 'd': *r = {{'0', '9'}}; *neg = false; return true;
        case 'D': *r = {{'0', '9'}}; *neg = true; return true;
        case 'w': *r = {{'0', '9'}, {'A', 'Z'}, {'a', 'z'}, {'_', '_'}}; *neg = false; return true;
        case 'W': *r = {{'0', '9'}, {'A', 'Z'}, {'a', 'z'}, {'_', '_'}}; *neg = true; return true;
        case 's': *r = {{' ', ' '}, {'\t', '\r'}}; *neg = false; return true;
        case 'S': *r = {{' ', ' '}, {'\t', '\r'}}; *neg = true; return true;
        default: return false;
        }
    }
    std::unique_ptr<Node> atom()
    {
        if (m_i >= m_p.size())
            return nullptr;
        if (opOpen()) {
            m_i += opLen();
            const uint32_t g = ++m_groups;
            auto inner = alternation();
            if (!opClose()) {
                m_ok = false;
                return nullptr;
            }
            m_i += opLen();
            auto n = make(Node::Group);
            n->value = g;
            n->a = std::move(inner);
            return n;
        }
        if (opClose() || opAlt())
            return nullptr;
        const uint32_t c = m_p[m_i++];
        if (c == '.')
            return make(Node::Any);
        if (c == '^')
            return make(Node::Begin);
        if (c == '$')
            return make(Node::End);
        if (c == '[')
            return bracket();
        if (!m_posix && (c == '*' || c == '+' || c == '?' || c == ')')) {
            m_ok = false; // nothing to repeat / unmatched
            return nullptr;
        }
        if (c == '*' && m_posix) {
            // A leading '*' is literal in basic grammars.
            auto n = make(Node::Char);
            n->value = '*';
            return n;
        }
        if (c == '\\') {
            if (m_i >= m_p.size()) {
                m_ok = false;
                return nullptr;
            }
            const uint32_t e = m_p[m_i++];
            std::vector<std::pair<uint32_t, uint32_t>> r;
            bool neg = false;
            if (escapeClass(e, &r, &neg))
                return charClassNode(std::move(r), neg);
            if (e >= '1' && e <= '9') {
                m_ok = false; // back references are not supported (bounded matcher)
                return nullptr;
            }
            auto n = make(Node::Char);
            switch (e) {
            case 'n': n->value = '\n'; break;
            case 't': n->value = '\t'; break;
            case 'r': n->value = '\r'; break;
            case 'f': n->value = '\f'; break;
            case 'v': n->value = '\v'; break;
            default: n->value = e; break;
            }
            return n;
        }
        auto n = make(Node::Char);
        n->value = c;
        return n;
    }
    std::unique_ptr<Node> bracket()
    {
        std::vector<std::pair<uint32_t, uint32_t>> ranges;
        bool neg = false;
        if (at('^')) {
            neg = true;
            ++m_i;
        }
        bool first = true;
        while (m_i < m_p.size()) {
            uint32_t c = m_p[m_i];
            if (c == ']' && !first) {
                ++m_i;
                return charClassNode(std::move(ranges), neg);
            }
            first = false;
            if (c == '[' && m_i + 1 < m_p.size() && m_p[m_i + 1] == ':') {
                // [:alpha:] and friends
                size_t j = m_i + 2;
                std::string name;
                while (j < m_p.size() && m_p[j] != ':')
                    name += char(m_p[j++] & 0x7f);
                if (j + 1 < m_p.size() && m_p[j + 1] == ']') {
                    m_i = j + 2;
                    if (name == "alpha") ranges.insert(ranges.end(), {{'A', 'Z'}, {'a', 'z'}});
                    else if (name == "digit") ranges.push_back({'0', '9'});
                    else if (name == "alnum") ranges.insert(ranges.end(), {{'0', '9'}, {'A', 'Z'}, {'a', 'z'}});
                    else if (name == "upper") ranges.push_back({'A', 'Z'});
                    else if (name == "lower") ranges.push_back({'a', 'z'});
                    else if (name == "space") ranges.insert(ranges.end(), {{' ', ' '}, {'\t', '\r'}});
                    else if (name == "punct") ranges.insert(ranges.end(), {{'!', '/'}, {':', '@'}, {'[', '`'}, {'{', '~'}});
                    else if (name == "blank") ranges.insert(ranges.end(), {{' ', ' '}, {'\t', '\t'}});
                    else if (name == "xdigit") ranges.insert(ranges.end(), {{'0', '9'}, {'A', 'F'}, {'a', 'f'}});
                    else { m_ok = false; return nullptr; }
                    continue;
                }
            }
            ++m_i;
            if (c == '\\' && !m_posix && m_i < m_p.size()) {
                const uint32_t e = m_p[m_i++];
                std::vector<std::pair<uint32_t, uint32_t>> r;
                bool n2 = false;
                if (escapeClass(e, &r, &n2) && !n2) {
                    ranges.insert(ranges.end(), r.begin(), r.end());
                    continue;
                }
                c = e == 'n' ? '\n' : e == 't' ? '\t' : e;
            }
            uint32_t hi = c;
            if (m_i + 1 < m_p.size() && m_p[m_i] == '-' && m_p[m_i + 1] != ']') {
                hi = m_p[m_i + 1];
                m_i += 2;
                if (hi < c) {
                    m_ok = false;
                    return nullptr;
                }
            }
            ranges.push_back({c, hi});
        }
        m_ok = false; // no closing ']'
        return nullptr;
    }

    const std::vector<uint32_t> &m_p;
    bool m_posix = false;
    size_t m_i = 0;
    uint32_t m_groups = 0;
    bool m_ok = true;
};

constexpr size_t kMaxProgram = 20000;

} // namespace

bool Regex::Class::contains(uint32_t cp) const
{
    bool in = false;
    for (const auto &r : ranges)
        if (cp >= r.first && cp <= r.second) {
            in = true;
            break;
        }
    return in != negated;
}

bool Regex::compile(const std::vector<uint32_t> &pattern, int grammar)
{
    m_prog.clear();
    m_classes.clear();
    m_groups = 0;
    m_ok = false;
    Parser parser(pattern, grammar);
    bool ok = false;
    std::unique_ptr<Node> root = parser.parse(&m_groups, &ok);
    if (!ok || !root)
        return false;
    for (size_t i = 0; i < parser.classes.size(); ++i)
        m_classes.push_back({parser.classes[i], parser.negated[i]});

    // Thompson construction into the program; Split prefers `a` (leftmost-first priorities).
    bool overflow = false;
    auto emit = [&](Inst::Op op, uint32_t a = 0, uint32_t b = 0) {
        if (m_prog.size() >= kMaxProgram)
            overflow = true;
        else
            m_prog.push_back({op, a, b});
        return uint32_t(m_prog.size() - 1);
    };
    std::function<void(const Node &)> gen = [&](const Node &n) {
        if (overflow)
            return;
        switch (n.kind) {
        case Node::Empty: break;
        case Node::Char: emit(Inst::Char, n.value); break;
        case Node::Any: emit(Inst::Any); break;
        case Node::Class: emit(Inst::Class, n.value); break;
        case Node::Begin: emit(Inst::AssertBegin); break;
        case Node::End: emit(Inst::AssertEnd); break;
        case Node::Concat:
            gen(*n.a);
            gen(*n.b);
            break;
        case Node::Group:
            emit(Inst::Save, 2 * n.value);
            gen(*n.a);
            emit(Inst::Save, 2 * n.value + 1);
            break;
        case Node::Alt: {
            const uint32_t split = emit(Inst::Split);
            gen(*n.a);
            const uint32_t jmp = emit(Inst::Jmp);
            if (overflow)
                return;
            m_prog[split].a = split + 1;
            m_prog[split].b = uint32_t(m_prog.size());
            gen(*n.b);
            if (overflow)
                return;
            m_prog[jmp].a = uint32_t(m_prog.size());
            break;
        }
        case Node::Repeat: {
            for (int i = 0; i < n.min && !overflow; ++i)
                gen(*n.a);
            if (n.max < 0) {
                // a*: L1: Split L2 L3; L2: a; Jmp L1; L3
                const uint32_t split = emit(Inst::Split);
                gen(*n.a);
                emit(Inst::Jmp, split);
                if (overflow)
                    return;
                m_prog[split].a = split + 1;
                m_prog[split].b = uint32_t(m_prog.size());
            } else {
                // a{,k}: k nested optionals
                std::vector<uint32_t> splits;
                for (int i = n.min; i < n.max && !overflow; ++i) {
                    splits.push_back(emit(Inst::Split));
                    gen(*n.a);
                }
                if (overflow)
                    return;
                for (uint32_t s : splits) {
                    m_prog[s].a = s + 1;
                    m_prog[s].b = uint32_t(m_prog.size());
                }
            }
            break;
        }
        }
    };
    gen(*root);
    emit(Inst::Match);
    if (overflow)
        return false;
    m_ok = true;
    return true;
}

bool Regex::search(const std::vector<uint32_t> &text, size_t from, std::vector<long> *captures) const
{
    if (!m_ok)
        return false;
    const size_t slots = 2 * (size_t(m_groups) + 1);
    struct Thread {
        uint32_t pc;
        std::vector<long> caps;
    };
    std::vector<Thread> clist, nlist;
    std::vector<uint32_t> mark(m_prog.size(), ~0u); // the step a pc was added in
    bool matched = false;
    std::vector<long> best;

    // Follows the empty transitions from pc (recursion bounded by the program size through `mark`).
    std::function<void(std::vector<Thread> &, uint32_t, std::vector<long> &, size_t, uint32_t)> add =
        [&](std::vector<Thread> &list, uint32_t pc, std::vector<long> &caps, size_t pos, uint32_t step) {
            if (pc >= m_prog.size() || mark[pc] == step)
                return;
            mark[pc] = step;
            const Inst &in = m_prog[pc];
            switch (in.op) {
            case Inst::Jmp: add(list, in.a, caps, pos, step); return;
            case Inst::Split:
                add(list, in.a, caps, pos, step);
                add(list, in.b, caps, pos, step);
                return;
            case Inst::Save: {
                const long old = caps[in.a];
                caps[in.a] = long(pos);
                add(list, pc + 1, caps, pos, step);
                caps[in.a] = old;
                return;
            }
            case Inst::AssertBegin:
                if (pos == 0)
                    add(list, pc + 1, caps, pos, step);
                return;
            case Inst::AssertEnd:
                if (pos == text.size())
                    add(list, pc + 1, caps, pos, step);
                return;
            default: list.push_back({pc, caps}); return;
            }
        };

    uint32_t step = 0;
    for (size_t pos = from; pos <= text.size(); ++pos) {
        ++step;
        if (!matched) {
            std::vector<long> caps(slots, -1);
            caps[0] = long(pos);
            add(clist, 0, caps, pos, step);
        }
        if (clist.empty())
            break;
        ++step;
        nlist.clear();
        for (size_t t = 0; t < clist.size(); ++t) {
            Thread &th = clist[t];
            const Inst &in = m_prog[th.pc];
            if (in.op == Inst::Match) {
                th.caps[1] = long(pos);
                best = th.caps;
                matched = true;
                break; // lower-priority threads are cut
            }
            if (pos >= text.size())
                continue;
            const uint32_t c = text[pos];
            bool ok = false;
            if (in.op == Inst::Char)
                ok = c == in.a;
            else if (in.op == Inst::Any)
                ok = c != '\n';
            else if (in.op == Inst::Class)
                ok = m_classes[in.a].contains(c);
            if (ok)
                add(nlist, th.pc + 1, th.caps, pos + 1, step);
        }
        std::swap(clist, nlist);
    }
    if (matched && captures)
        *captures = best;
    return matched;
}

// --- MarkText ---------------------------------------------------------------------------------

bool markText(const std::vector<uint32_t> &text, const std::vector<uint32_t> &pattern, const MarkOptions &o, std::vector<bool> *marks)
{
    marks->assign(text.size(), false);
    if (pattern.empty())
        return true;
    if (!o.regex) {
        // Plain: the first occurrence, or every non-overlapping one; case-sensitive [V].
        size_t pos = 0;
        while (pos + pattern.size() <= text.size()) {
            const auto it = std::search(text.begin() + long(pos), text.end(), pattern.begin(), pattern.end());
            if (it == text.end())
                break;
            const size_t s = size_t(it - text.begin());
            for (size_t i = s; i < s + pattern.size(); ++i)
                (*marks)[i] = true;
            if (!o.multi)
                break;
            pos = s + pattern.size();
        }
        return true;
    }
    Regex re;
    if (!re.compile(pattern, o.grammar))
        return false;
    size_t pos = 0;
    std::vector<long> caps;
    while (pos <= text.size() && re.search(text, pos, &caps)) {
        const long s = caps[0], e = caps[1];
        if (o.onlyGroup) {
            for (uint32_t g = 1; g <= re.groups(); ++g) {
                const long gs = caps[2 * g], ge = caps[2 * g + 1];
                if (gs < 0 || ge < gs)
                    continue;
                for (long i = gs; i < ge; ++i)
                    (*marks)[size_t(i)] = true;
            }
        } else {
            for (long i = s; i < e; ++i)
                (*marks)[size_t(i)] = true;
        }
        if (!o.multi)
            break;
        pos = size_t(std::max(e, s + 1));
    }
    return true;
}

std::vector<Bar> markBars(const std::vector<tfx::Char> &chars, const std::vector<bool> &marks, bool fillSpaces)
{
    std::vector<Bar> bars;
    bool open = false;
    Bar cur;
    double lastY = 0;
    for (size_t i = 0; i < chars.size() && i < marks.size(); ++i) {
        const tfx::Char &c = chars[i];
        const bool lineBreak = c.code == '\n' || c.code == '\r';
        const bool gap = lineBreak || (c.code == ' ' && !fillSpaces) || (open && c.y != lastY);
        if (!marks[i] || gap) {
            if (open) {
                bars.push_back(cur);
                open = false;
            }
            if (!marks[i] || lineBreak)
                continue;
            if (c.code == ' ' && !fillSpaces)
                continue;
        }
        if (!open) {
            cur = Bar{c.x, c.x + c.advance, c.y};
            open = true;
        } else {
            cur.x1 = c.x + c.advance;
        }
        lastY = c.y;
    }
    if (open)
        bars.push_back(cur);
    return bars;
}

// --- TFxEmoticons (PB4D§10) ---------------------------------------------------------------------

std::vector<EmoticonChar> emoticonLayout(const std::vector<tfx::Char> &chars, const std::vector<Emoticon> &tokens, bool autoscale, double capHeight)
{
    std::vector<EmoticonChar> out(chars.size());
    double shift = 0;
    size_t i = 0;
    while (i < chars.size()) {
        const tfx::Char &c = chars[i];
        if (c.code == '\n' || c.code == '\r') {
            out[i] = {c.x + shift, c.y, false, 0x68000u}; // the break record carries the shifted pen [V two_lines]
            shift = 0; // every line starts at its own pen position
            ++i;
            continue;
        }
        // The first token (in slot order) whose code points start here.
        const Emoticon *tok = nullptr;
        for (const Emoticon &t : tokens) {
            if (t.token.empty() || i + t.token.size() > chars.size())
                continue;
            bool same = true;
            for (size_t k = 0; k < t.token.size() && same; ++k)
                same = chars[i + k].code == t.token[k] && chars[i + k].code != '\n';
            if (same) {
                tok = &t;
                break;
            }
        }
        if (!tok) {
            out[i] = {c.x + shift, c.y, false, 0x68000u | (c.outline ? 0x10u : 0u)};
            ++i;
            continue;
        }
        const double s = autoscale && tok->yMax > 0 ? capHeight / tok->yMax : 1.0;
        const double x0 = c.x + shift;
        double natural = 0;
        for (size_t k = 0; k < tok->token.size(); ++k) {
            out[i + k] = {x0, c.y, true, 0x68000u | (chars[i + k].outline ? 0x10u : 0u)};
            natural += chars[i + k].advance;
        }
        if (i + tok->token.size() < chars.size() && chars[i + tok->token.size()].y == c.y)
            natural = chars[i + tok->token.size()].x - c.x; // the pen distance to the next character (kerning included)
        shift += s * tok->width - natural;
        i += tok->token.size();
    }
    return out;
}

} // namespace obc::texttools
