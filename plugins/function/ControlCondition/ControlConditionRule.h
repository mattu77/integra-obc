// The ControlCondition rule (specs/plugins/c2.md PC2§3.3, §3.4), shared by the plugin (Viz
// Command actions) and ControlObject (ControlObject Command actions, which run only for an
// input that arrived through `ON <id> SET`).
#pragma once

#include <algorithm>
#include <obc/charconv.hpp>

#include <charconv>
#include <string>
#include <string_view>
#include <vector>

namespace obc::plugins::ControlCondition {

enum class Outcome { None, Action, Else };

// One complete decimal number: optional sign, digits with an optional point, an optional
// exponent ("5", "+5", "5.", ".5e1", "-0"); anything else (spaces, ",", "0x5", "") is not [V].
inline bool strictNumber(std::string_view s, double *out)
{
    size_t k = 0;
    if (k < s.size() && (s[k] == '+' || s[k] == '-'))
        ++k;
    size_t digits = 0;
    while (k < s.size() && s[k] >= '0' && s[k] <= '9')
        ++k, ++digits;
    if (k < s.size() && s[k] == '.') {
        ++k;
        while (k < s.size() && s[k] >= '0' && s[k] <= '9')
            ++k, ++digits;
    }
    if (digits == 0)
        return false;
    if (k < s.size() && (s[k] == 'e' || s[k] == 'E')) {
        ++k;
        if (k < s.size() && (s[k] == '+' || s[k] == '-'))
            ++k;
        size_t e = 0;
        while (k < s.size() && s[k] >= '0' && s[k] <= '9')
            ++k, ++e;
        if (e == 0)
            return false;
    }
    if (k != s.size())
        return false;
    const size_t from = s[0] == '+' ? 1 : 0; // validated above; from_chars is locale-free
    return obc::from_chars(s.data() + from, s.data() + s.size(), *out, std::chars_format::general).ec == std::errc();
}

// format 0 Number (condition 0 <, 1 >, 2 <=, 3 >=, 4 =), 1 Text (exact equality, the condition
// ignored) [V]. A rejected Number runs nothing; false runs the else action only with use_else.
inline Outcome evaluate(long format, long condition, std::string_view input, std::string_view arguments, bool useElse)
{
    bool hit = false;
    if (format == 1) {
        hit = input == arguments;
    } else {
        double a = 0, b = 0;
        if (!strictNumber(input, &a) || !strictNumber(arguments, &b))
            return Outcome::None;
        switch (condition) {
        case 0: hit = a < b; break;
        case 1: hit = a > b; break;
        case 2: hit = a <= b; break;
        case 3: hit = a >= b; break;
        default: hit = a == b; break;
        }
    }
    return hit ? Outcome::Action : (useElse ? Outcome::Else : Outcome::None);
}

// The commands of an action: split at ';', in order; empty ones dropped.
inline std::vector<std::string> commands(std::string_view action)
{
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= action.size()) {
        const size_t end = std::min(action.find(';', at), action.size());
        std::string c(action.substr(at, end - at));
        if (c.find_first_not_of(' ') != std::string::npos)
            out.push_back(c);
        at = end + 1;
    }
    return out;
}

} // namespace obc::plugins::ControlCondition
