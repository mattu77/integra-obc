#include "Format.h"

#include "codec/AssetId.h"

#include <obc/charconv.hpp>

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace obc::native::fmt {

namespace {

// Significant digits of the shortest round-trip form.
template<typename T> int shortestDigits(T v)
{
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::scientific);
    const char *end = res.ptr;
    int digits = 0;
    for (const char *p = buf; p < end && *p != 'e'; ++p)
        if (*p >= '0' && *p <= '9')
            ++digits;
    return digits;
}

// printf's %g and %f without the C library locale (the UI locale may use a
// comma; the engine's text never does, P§1.1).
QString printG(double v, int precision)
{
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::general, precision);
    return QString::fromLatin1(buf, res.ptr - buf);
}

} // namespace

QString shortFloat(float v)
{
    if (v == 0)
        return std::signbit(v) ? QStringLiteral("-0") : QStringLiteral("0");
    return printG(double(v), std::max(6, shortestDigits(v)));
}

QString plainFloat(float v)
{
    if (v == 0)
        return std::signbit(v) ? QStringLiteral("-0") : QStringLiteral("0");
    const int digits = std::max(shortestDigits(v), int(std::floor(std::log10(std::fabs(double(v))))) + 1);
    return printG(double(v), std::max(1, digits));
}

QString shortDouble(double v)
{
    if (v == 0)
        return std::signbit(v) ? QStringLiteral("-0") : QStringLiteral("0");
    return printG(v, std::max(6, shortestDigits(v)));
}

QString fixed(double v)
{
    return fixedN(v, 6);
}

QString fixedN(double v, int decimals)
{
    char buf[400];
    auto res = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, decimals);
    return QString::fromLatin1(buf, res.ptr - buf);
}

QString fixed3(const float v[3])
{
    return fixed(v[0]) + u' ' + fixed(v[1]) + u' ' + fixed(v[2]);
}

QString fixedList(const QList<double> &v)
{
    QStringList parts;
    for (double d : v)
        parts << fixed(d);
    return parts.join(u' ');
}

QString shortList(const QList<float> &v)
{
    QStringList parts;
    for (float f : v)
        parts << shortFloat(f);
    return parts.join(u' ');
}

std::optional<double> number(const QString &token)
{
    const QByteArray b = token.trimmed().toLatin1();
    if (b.isEmpty())
        return std::nullopt;
    const char *s = b.constData();
    const char *end = s + b.size();
    if (*s == '+')
        ++s;
    double v = 0;
    const auto res = obc::from_chars(s, end, v);
    if (res.ec != std::errc() || res.ptr == s)
        return std::nullopt;
    return v;
}

std::optional<QList<double>> numbers(const QStringList &tokens)
{
    QList<double> out;
    for (const QString &t : tokens) {
        const auto v = number(t);
        if (!v)
            return std::nullopt;
        out.append(*v);
    }
    return out;
}

QStringList arguments(const QString &args)
{
    QStringList out;
    qsizetype i = 0;
    const qsizetype n = args.size();
    while (i < n) {
        while (i < n && args[i].isSpace())
            ++i;
        if (i >= n)
            break;
        if (args[i] == u'"') {
            QString v;
            ++i;
            while (i < n && args[i] != u'"') {
                if (args[i] == u'\\' && i + 1 < n && args[i + 1] == u'"') {
                    v += u'"';
                    i += 2;
                    continue;
                }
                v += args[i++];
            }
            ++i; // closing quote
            out << v;
        } else {
            const qsizetype s = i;
            while (i < n && !args[i].isSpace())
                ++i;
            out << args.mid(s, i - s);
        }
    }
    return out;
}

QString engineString(const QString &raw)
{
    const QString t = raw.trimmed();
    if (t.size() >= 2 && t.startsWith(u'"') && t.endsWith(u'"'))
        return t.mid(1, t.size() - 2);
    return t;
}

std::optional<QString> containerName(const QString &raw)
{
    QString n = engineString(raw);
    if (n.contains(u'"') || n.contains(u'%') || n.contains(u'$'))
        return std::nullopt; // `%`, `$` refused (the name stays, PC4C p3 [V])
    for (QChar &c : n)
        if (c == u' ' || c == u'{' || c == u'}' || c == u'\t')
            c = u'_';
    return n;
}

QString engineUuid(const QString &text)
{
    bool ok = false;
    const codec::AssetId id = codec::AssetId::parse(text.trimmed(), &ok);
    if (!ok)
        return {};
    return id.toEngineString(true);
}

double time(const QString &tokenIn, double fieldRate)
{
    const QString t = tokenIn.trimmed();
    if (t.isEmpty())
        return 0;
    if (t[0] == u'f' || t[0] == u'F') {
        bool ok = false;
        const double n = t.mid(1).toDouble(&ok);
        if (!ok || n < 0 || t.mid(1).startsWith(u'-'))
            return 0;
        return fieldRate > 0 ? n / fieldRate : 0;
    }
    if (t.startsWith(u'T')) {
        // T<hh>:<mm>:<ss>.<ms>
        const QStringList p = t.mid(1).split(u':');
        if (p.size() != 3)
            return 0;
        bool a = false, b = false, c = false;
        const double h = p[0].toDouble(&a), m = p[1].toDouble(&b), s = p[2].toDouble(&c);
        if (!a || !b || !c || !p[2].contains(u'.'))
            return 0;
        return h * 3600 + m * 60 + s;
    }
    if (t.count(u':') == 3) {
        const QStringList p = t.split(u':');
        bool ok = true;
        double v[4];
        for (int i = 0; i < 4; ++i) {
            bool k = false;
            v[i] = p[i].toDouble(&k);
            ok = ok && k;
        }
        if (!ok)
            return 0;
        const double frames = fieldRate / 2; // frames per second of an interlaced format (A§1.2)
        return v[0] * 3600 + v[1] * 60 + v[2] + (frames > 0 ? v[3] / frames : 0);
    }
    if (t.contains(u':'))
        return 0;
    QString num = t;
    if (num.endsWith(u's') || num.endsWith(u'f') || num.endsWith(u'F'))
        num.chop(1);
    if (num.isEmpty() || !(num[0].isDigit() || num[0] == u'-' || num[0] == u'+' || num[0] == u'.'))
        return 0;
    const auto v = number(num);
    return v ? *v : 0;
}

} // namespace obc::native::fmt
