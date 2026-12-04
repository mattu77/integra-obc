// OBC Plugin SDK: obc::from_chars, std::from_chars for float and double where the C++ library
// has it, and an equivalent elsewhere (Apple's libc++ up to macOS 15 has no
// floating-point from_chars). Same contract: no locale, no white space, no
// leading '+', no "0x" in hex format; ptr is one past the parsed text, value
// is left unchanged on errc::invalid_argument and errc::result_out_of_range.
// Integer types go straight to std::from_chars. Header-only, no Qt.
#pragma once

#include <charconv>
#include <system_error>
#include <type_traits>

#if defined(__APPLE__) && defined(_LIBCPP_VERSION)
#define OBC_CHARCONV_OWN_FLOAT 1
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <xlocale.h>
#endif

namespace obc {

template <typename T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
inline std::from_chars_result from_chars(const char *first, const char *last, T &value, int base = 10)
{
    return std::from_chars(first, last, value, base);
}

#ifndef OBC_CHARCONV_OWN_FLOAT

template <typename T, std::enable_if_t<std::is_floating_point_v<T>, int> = 0>
inline std::from_chars_result from_chars(const char *first, const char *last, T &value,
                                         std::chars_format fmt = std::chars_format::general)
{
    return std::from_chars(first, last, value, fmt);
}

#else

namespace charconv_detail {

inline bool isDigit(char c, bool hex)
{
    if (c >= '0' && c <= '9')
        return true;
    return hex && ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'));
}

inline bool matchWord(const char *p, const char *last, const char *word)
{
    for (; *word; ++p, ++word) {
        if (p == last)
            return false;
        char c = *p;
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
        if (c != *word)
            return false;
    }
    return true;
}

// The end of the longest subject sequence at `first` for `fmt`, or nullptr.
inline const char *scan(const char *first, const char *last, std::chars_format fmt, bool *special)
{
    const char *p = first;
    if (p != last && *p == '-')
        ++p;
    *special = false;
    if (matchWord(p, last, "inf")) {
        *special = true;
        return matchWord(p, last, "infinity") ? p + 8 : p + 3;
    }
    if (matchWord(p, last, "nan")) {
        *special = true;
        const char *q = p + 3;
        if (q != last && *q == '(') {
            const char *r = q + 1;
            while (r != last && (isDigit(*r, true) || *r == '_' || (*r >= 'g' && *r <= 'z') || (*r >= 'G' && *r <= 'Z')))
                ++r;
            if (r != last && *r == ')')
                return r + 1;
        }
        return q;
    }
    const bool hex = fmt == std::chars_format::hex;
    bool digits = false;
    while (p != last && isDigit(*p, hex)) {
        ++p;
        digits = true;
    }
    if (p != last && *p == '.') {
        const char *q = p + 1;
        bool fraction = false;
        while (q != last && isDigit(*q, hex)) {
            ++q;
            fraction = true;
        }
        if (digits || fraction) {
            p = q;
            digits = true;
        }
    }
    if (!digits)
        return nullptr;
    const bool allowExp = fmt != std::chars_format::fixed;
    const bool needExp = fmt == std::chars_format::scientific;
    const char e = hex ? 'p' : 'e';
    if (allowExp && p != last && (*p == e || *p == char(e - 'a' + 'A'))) {
        const char *q = p + 1;
        if (q != last && (*q == '+' || *q == '-'))
            ++q;
        if (q != last && isDigit(*q, false)) {
            while (q != last && isDigit(*q, false))
                ++q;
            return q;
        }
    }
    return needExp ? nullptr : p;
}

inline locale_t cLocale()
{
    static const locale_t loc = newlocale(LC_ALL_MASK, "C", nullptr);
    return loc;
}

} // namespace charconv_detail

template <typename T, std::enable_if_t<std::is_floating_point_v<T>, int> = 0>
inline std::from_chars_result from_chars(const char *first, const char *last, T &value,
                                         std::chars_format fmt = std::chars_format::general)
{
    bool special = false;
    const char *end = charconv_detail::scan(first, last, fmt, &special);
    if (!end)
        return {first, std::errc::invalid_argument};
    std::string text;
    if (fmt == std::chars_format::hex && !special) {
        const bool negative = *first == '-';
        text = negative ? "-0x" : "0x";
        text.append(first + (negative ? 1 : 0), end);
    } else {
        text.assign(first, end);
    }
    char *stop = nullptr;
    errno = 0;
    T v;
    if constexpr (std::is_same_v<T, float>)
        v = strtof_l(text.c_str(), &stop, charconv_detail::cLocale());
    else if constexpr (std::is_same_v<T, double>)
        v = strtod_l(text.c_str(), &stop, charconv_detail::cLocale());
    else
        v = strtold_l(text.c_str(), &stop, charconv_detail::cLocale());
    if (stop != text.c_str() + text.size())
        return {first, std::errc::invalid_argument};
    if (errno == ERANGE && (std::isinf(v) || v == T(0)))
        return {end, std::errc::result_out_of_range};
    value = v;
    return {end, std::errc()};
}

#endif

} // namespace obc
