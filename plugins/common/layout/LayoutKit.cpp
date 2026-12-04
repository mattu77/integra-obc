#include "LayoutKit.h"

#include <cctype>
#include <obc/charconv.hpp>

#include <charconv>
#include <cmath>
#include <cstring>

namespace obc::layout {

namespace {

// One code point from UTF-8 at s[i] (advances i).
char32_t decode(std::string_view s, size_t &i)
{
    const auto c = static_cast<unsigned char>(s[i]);
    const int extra = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    char32_t cp = extra == 0 ? c : extra == 1 ? (c & 0x1F) : extra == 2 ? (c & 0x0F) : (c & 0x07);
    for (int k = 1; k <= extra && i + size_t(k) < s.size(); ++k)
        cp = (cp << 6) | (static_cast<unsigned char>(s[i + size_t(k)]) & 0x3F);
    i += size_t(extra) + 1;
    return cp;
}

// QChar::isSpace: the Unicode separators, tab … carriage return, U+0085, U+00A0.
bool isSpace(char32_t c)
{
    return (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A)
        || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

} // namespace

std::string_view trimmed(std::string_view s)
{
    size_t begin = 0;
    while (begin < s.size()) {
        size_t next = begin;
        if (!isSpace(decode(s, next)))
            break;
        begin = next;
    }
    size_t end = begin;
    for (size_t i = begin; i < s.size();) {
        const char32_t c = decode(s, i);
        if (!isSpace(c))
            end = i;
    }
    return s.substr(begin, end - begin);
}

bool isBlank(std::string_view s)
{
    return trimmed(s).empty();
}

bool startsWithNoCase(std::string_view s, std::string_view prefix)
{
    if (s.size() < prefix.size())
        return false;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    return true;
}

bool toDouble(std::string_view s, double *out)
{
    s = trimmed(s);
    if (!s.empty() && s.front() == '+')
        s.remove_prefix(1);
    if (s.empty())
        return false;
    double v = 0;
    const auto r = obc::from_chars(s.data(), s.data() + s.size(), v, std::chars_format::general);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size())
        return false;
    *out = v;
    return true;
}

void appendNumber(std::string &out, double v, int precision)
{
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::general, precision);
    out.append(buf, size_t(r.ptr - buf));
}

void replaceAll(std::string &s, std::string_view what, std::string_view with)
{
    if (what.empty())
        return;
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + with.size()))
        s.replace(at, what.size(), with);
}

} // namespace obc::layout
