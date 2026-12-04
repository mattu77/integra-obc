// The number grammars of the C3 Control plugins (specs/plugins/c3.md PC3§3, §4, §6), locale-free:
// a complete decimal number (HideInRange, Scaling) and a complete C strtod number with hex and
// inf / nan (SignContainer). The whole string must be the number ("4abc", "1 2", "3,5" are none).
#pragma once

#include <obc/charconv.hpp>

#include <charconv>
#include <limits>
#include <string>
#include <string_view>

namespace obc::plugins::control3 {

inline bool digit(char c) { return c >= '0' && c <= '9'; }
inline bool hexDigit(char c) { return digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
inline char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }

// `[+-]? inf | infinity | nan` (any case): strtod's special words.
inline bool special(std::string_view s, double *v)
{
    bool negative = false;
    if (!s.empty() && (s[0] == '+' || s[0] == '-')) {
        negative = s[0] == '-';
        s.remove_prefix(1);
    }
    std::string w;
    for (char c : s)
        w += lower(c);
    if (w == "inf" || w == "infinity") {
        *v = negative ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
        return true;
    }
    if (w == "nan") {
        *v = std::numeric_limits<double>::quiet_NaN();
        return true;
    }
    return false;
}

// `[+-]? (d+ [. d*] | . d+) ([eE] [+-]? d+)?`, all of s.
inline bool decimal(std::string_view s, double *v)
{
    size_t k = 0;
    bool negative = false;
    if (k < s.size() && (s[k] == '+' || s[k] == '-'))
        negative = s[k++] == '-';
    const size_t from = k;
    size_t digits = 0;
    while (k < s.size() && digit(s[k]))
        ++k, ++digits;
    if (k < s.size() && s[k] == '.') {
        ++k;
        while (k < s.size() && digit(s[k]))
            ++k, ++digits;
    }
    if (digits == 0)
        return false;
    if (k < s.size() && (s[k] == 'e' || s[k] == 'E')) {
        ++k;
        if (k < s.size() && (s[k] == '+' || s[k] == '-'))
            ++k;
        size_t e = 0;
        while (k < s.size() && digit(s[k]))
            ++k, ++e;
        if (e == 0)
            return false;
    }
    if (k != s.size())
        return false;
    double x = 0;
    const auto r = obc::from_chars(s.data() + from, s.data() + s.size(), x, std::chars_format::general);
    if (r.ec != std::errc() && r.ec != std::errc::result_out_of_range)
        return false;
    *v = negative ? -x : x;
    return true;
}

// A complete C strtod number: decimal, hex (`0x1`, `-0x5`, `0x1.8p1`) or inf / nan.
inline bool cNumber(std::string_view s, double *v)
{
    if (decimal(s, v) || special(s, v))
        return true;
    size_t k = 0;
    bool negative = false;
    if (k < s.size() && (s[k] == '+' || s[k] == '-'))
        negative = s[k++] == '-';
    if (s.size() < k + 2 || s[k] != '0' || lower(s[k + 1]) != 'x')
        return false;
    k += 2;
    const size_t from = k;
    size_t digits = 0;
    while (k < s.size() && hexDigit(s[k]))
        ++k, ++digits;
    if (k < s.size() && s[k] == '.') {
        ++k;
        while (k < s.size() && hexDigit(s[k]))
            ++k, ++digits;
    }
    if (digits == 0)
        return false;
    if (k < s.size() && lower(s[k]) == 'p') {
        ++k;
        if (k < s.size() && (s[k] == '+' || s[k] == '-'))
            ++k;
        size_t e = 0;
        while (k < s.size() && digit(s[k]))
            ++k, ++e;
        if (e == 0)
            return false;
    }
    if (k != s.size())
        return false;
    double x = 0;
    const auto r = obc::from_chars(s.data() + from, s.data() + s.size(), x, std::chars_format::hex);
    if (r.ec != std::errc() && r.ec != std::errc::result_out_of_range)
        return false;
    *v = negative ? -x : x;
    return true;
}

} // namespace obc::plugins::control3
