#include "Format.h"

#include <QtGlobal>

#include <charconv>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <locale.h>
#include <limits>
#include <string>

namespace obc::vs {

namespace {

// The NaN this CPU's arithmetic makes (0/0, sqrt(-1)): x86 sets its sign (the "indefinite"),
// ARM leaves it clear. Made at run time, not folded by the compiler.
double machineNaN()
{
    static const double nan = [] {
        volatile double zero = 0.0;
        return zero / zero;
    }();
    return nan;
}

// The C runtime of the engine prints NaN as "-nan(ind)" (the x86 indefinite,
// sign set) or "nan", infinities as "inf" / "-inf" (VL§5.3). The engine runs on x86:
// a NaN with the sign of this CPU's own arithmetic NaN is the indefinite, the other
// sign (a negated one) is "nan", on ARM as on x86.
bool special(double d, QByteArray *out)
{
    if (std::isnan(d)) {
        *out = std::signbit(d) == std::signbit(machineNaN()) ? QByteArrayLiteral("-nan(ind)") : QByteArrayLiteral("nan");
        return true;
    }
    if (std::isinf(d)) {
        *out = d < 0 ? QByteArrayLiteral("-inf") : QByteArrayLiteral("inf");
        return true;
    }
    return false;
}

// printf in the "C" locale whatever the process locale is (the editor runs
// with the user's locale, which may use ',' as the decimal separator).
#ifdef _WIN32
struct CLocale {
    CLocale()
        : perThread(_configthreadlocale(_ENABLE_PER_THREAD_LOCALE))
        , old(setlocale(LC_NUMERIC, nullptr))
    {
        setlocale(LC_NUMERIC, "C");
    }
    ~CLocale()
    {
        setlocale(LC_NUMERIC, old.c_str());
        _configthreadlocale(perThread);
    }
    int perThread;
    std::string old;
};
#else
struct CLocale {
    CLocale()
    {
        static locale_t c = newlocale(LC_NUMERIC_MASK, "C", locale_t(nullptr));
        old = uselocale(c);
    }
    ~CLocale() { uselocale(old); }
    locale_t old;
};
#endif

bool plain(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '+' || c == '-';
}

} // namespace

double indefinite()
{
    return machineNaN();
}

QByteArray cformat(const char *fmt, double d)
{
    QByteArray s;
    if (special(d, &s))
        return s;
    char buf[512];
    CLocale c;
    const int n = std::snprintf(buf, sizeof buf, fmt, d);
    return QByteArray(buf, qBound(0, n, int(sizeof buf) - 1));
}

QByteArray cformat(const char *fmt, int width, int prec, double d)
{
    QByteArray s;
    if (special(d, &s)) {
        if (s.size() < width)
            s.prepend(QByteArray(width - s.size(), ' '));
        return s;
    }
    char buf[512];
    CLocale c;
    const int n = std::snprintf(buf, sizeof buf, fmt, qBound(0, width, 400), qBound(0, prec, 100), d);
    return QByteArray(buf, qBound(0, n, int(sizeof buf) - 1));
}

namespace {

// printf("%.<p>g" / "%.<p>f") of a finite double in the C locale without the
// locale switch: std::to_chars with a precision is specified as printf's
// conversion and is correctly rounded like glibc's and MSVC's.
QByteArray toChars(double d, std::chars_format f, int precision)
{
    QByteArray s;
    if (special(d, &s))
        return s;
    char buf[512];
    const auto r = std::to_chars(buf, buf + sizeof buf, d, f, precision);
    if (r.ec != std::errc())
        return cformat(f == std::chars_format::fixed ? "%.4f" : "%.18g", d);
    return QByteArray(buf, r.ptr - buf);
}

} // namespace

QByteArray g18(double d)
{
    return toChars(d, std::chars_format::general, 18);
}

QByteArray fcstr(double d)
{
    return toChars(d, std::chars_format::general, 18);
}

QByteArray fcat(double d)
{
    return toChars(d, std::chars_format::fixed, 4);
}

QByteArray fcstr(const Value &v)
{
    switch (v.kind()) {
    case VK::Int:
        return QByteArray::number(v.i());
    case VK::Double:
        return fcstr(v.d());
    case VK::Bool:
        return v.b() ? "1" : "0";
    case VK::String:
        return v.str();
    case VK::Vertex:
        return g18(v.v()[0]) + '_' + g18(v.v()[1]) + '_' + g18(v.v()[2]);
    case VK::Color: {
        const auto &c = v.color();
        return fcstr(c[0]) + '_' + fcstr(c[1]) + '_' + fcstr(c[2]) + '_' + fcstr(c[3]);
    }
    case VK::Matrix: {
        // The 16 elements in storage order, each followed by `_` (VL§5.3 [V m01_bbox a5]).
        QByteArray out;
        for (double x : v.matrix())
            out += g18(x) + '_';
        return out;
    }
    case VK::Object:
        return QByteArray::number(v.obj().handle);
    case VK::Ref:
        return fcstr(*v.ref());
    default:
        return {};
    }
}

QByteArray fcat(const Value &v)
{
    switch (v.kind()) {
    case VK::Int:
        return QByteArray::number(v.i());
    case VK::Double:
        return fcat(v.d());
    case VK::Bool:
        return v.b() ? "true" : "false";
    case VK::String:
        return v.str();
    case VK::Vertex:
        return '(' + g18(v.v()[0]) + ", " + g18(v.v()[1]) + ", " + g18(v.v()[2]) + ')';
    case VK::Ref:
        return fcat(*v.ref());
    default:
        return {};
    }
}

QByteArray mapString(const Value &v)
{
    return fcstr(v);
}

QByteArray mapSerialize(const Value &v)
{
    const QByteArray s = fcstr(v);
    if (v.kind() != VK::String)
        return s;
    QByteArray out;
    out.reserve(s.size());
    static const char hex[] = "0123456789ABCDEF";
    for (char c : s) {
        if (plain(c)) {
            out += c;
        } else {
            out += '$';
            out += hex[(uchar(c) >> 4) & 15];
            out += hex[uchar(c) & 15];
        }
    }
    return out;
}

QByteArray mapUnescape(const QByteArray &s)
{
    QByteArray out;
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s[i] == '$' && i + 2 < s.size() && std::isxdigit(uchar(s[i + 1])) && std::isxdigit(uchar(s[i + 2]))) {
            out += char(QByteArray::fromHex(s.mid(i + 1, 2)).at(0));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

qint32 cAtoi(const QByteArray &s)
{
    qsizetype i = 0;
    while (i < s.size() && (s[i] == ' ' || (s[i] >= '\t' && s[i] <= '\r')))
        ++i;
    bool neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
        neg = s[i++] == '-';
    qint64 v = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        v = v * 10 + (s[i++] - '0');
        if (v > (qint64(1) << 40))
            v = qint64(1) << 40; // keep growing digits from overflowing; the result wraps below
    }
    return qint32(quint32(neg ? -v : v));
}

double cStrtod(const QByteArray &s, bool *parsed)
{
    // The "C" locale: '.' is the only decimal separator, a prefix is parsed.
    const QByteArray z = s; // NUL-terminated copy
    char *end = nullptr;
#ifdef _WIN32
    static const _locale_t c = _create_locale(LC_NUMERIC, "C");
    const double d = _strtod_l(z.constData(), &end, c);
#else
    static locale_t c = newlocale(LC_NUMERIC_MASK, "C", locale_t(nullptr));
    const double d = strtod_l(z.constData(), &end, c);
#endif
    if (parsed)
        *parsed = end != z.constData();
    return d;
}

qint32 truncToInt(double d)
{
    if (std::isnan(d) || d >= 2147483648.0 || d <= -2147483649.0)
        return std::numeric_limits<qint32>::min();
    return qint32(d);
}

} // namespace obc::vs
