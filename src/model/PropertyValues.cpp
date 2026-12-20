#include "PropertyValues.h"

#include <QLocale>

#include <algorithm>

#include <cmath>

namespace obc::pv {

QString num(double v)
{
    if (!std::isfinite(v))
        v = 0;
    if (v == 0)
        return QStringLiteral("0"); // also for -0
    if (std::abs(v) < 1e15 && v == std::floor(v))
        return QString::number(qint64(v));
    return QString::number(v, 'g', 9); // QString::number is locale independent
}

std::optional<double> parseNumber(QStringView text)
{
    QStringView t = text.trimmed();
    if (t.isEmpty())
        return std::nullopt;
    bool ok = false;
    double v = QLocale::c().toDouble(t, &ok);
    if (!ok && t.endsWith(u'.')) {
        // "1.000000." as the original GUI sends it (scene-tree-commands.md §5.2).
        v = QLocale::c().toDouble(t.chopped(1), &ok);
    }
    if (!ok || !std::isfinite(v))
        return std::nullopt;
    return v;
}

std::optional<QList<double>> parseNumbers(QStringView text)
{
    QList<double> out;
    for (QStringView tok : text.split(u' ', Qt::SkipEmptyParts)) {
        tok = tok.trimmed();
        if (tok.isEmpty())
            continue;
        // Tabs / newlines inside the payload are separators too.
        for (QStringView part : tok.split(u'\n', Qt::SkipEmptyParts)) {
            const auto v = parseNumber(part);
            if (!v)
                return std::nullopt;
            out.append(*v);
        }
    }
    return out;
}

QString displayNumber(double v, bool isFloat)
{
    if (!std::isfinite(v))
        return QStringLiteral("-");
    if (!isFloat)
        return QString::number(qint64(std::llround(v)));
    QString s;
    if (std::abs(v) >= 1e12) {
        s = QString::number(v, 'g', 9);
    } else {
        // The renderer keeps single-precision floats: 7 significant digits first, so that
        // 60 read back as 60.000004 shows as 60.0.
        s = QString::number(QString::number(v, 'g', 7).toDouble(), 'f', 6);
        while (s.endsWith(u'0'))
            s.chop(1);
        if (s.endsWith(u'.'))
            s.append(u'0');
    }
    if (s == QLatin1String("-0.0"))
        s = QStringLiteral("0.0");
    return s;
}

namespace {

// Recursive-descent parser for the numeric-field expressions.
class Expr
{
public:
    explicit Expr(const QString &s) : m_s(s) {}

    std::optional<double> run()
    {
        auto v = sum();
        skip();
        if (!v || m_pos != m_s.size())
            return std::nullopt;
        return v;
    }

private:
    void skip()
    {
        while (m_pos < m_s.size() && m_s[m_pos].isSpace())
            ++m_pos;
    }
    bool eat(QChar c)
    {
        skip();
        if (m_pos < m_s.size() && m_s[m_pos] == c) {
            ++m_pos;
            return true;
        }
        return false;
    }
    std::optional<double> sum()
    {
        auto v = product();
        while (v) {
            if (eat(u'+')) {
                auto r = product();
                if (!r)
                    return std::nullopt;
                *v += *r;
            } else if (eat(u'-')) {
                auto r = product();
                if (!r)
                    return std::nullopt;
                *v -= *r;
            } else {
                break;
            }
        }
        return v;
    }
    std::optional<double> product()
    {
        auto v = unary();
        while (v) {
            if (eat(u'*')) {
                auto r = unary();
                if (!r)
                    return std::nullopt;
                *v *= *r;
            } else if (eat(u'/')) {
                auto r = unary();
                if (!r || *r == 0)
                    return std::nullopt;
                *v /= *r;
            } else {
                break;
            }
        }
        return v;
    }
    std::optional<double> unary()
    {
        if (eat(u'-')) {
            auto v = unary();
            if (v)
                *v = -*v;
            return v;
        }
        if (eat(u'+'))
            return unary();
        return atom();
    }
    std::optional<double> atom()
    {
        if (eat(u'(')) {
            auto v = sum();
            if (!v || !eat(u')'))
                return std::nullopt;
            return v;
        }
        skip();
        const qsizetype start = m_pos;
        while (m_pos < m_s.size()) {
            const QChar c = m_s[m_pos];
            if (c.isDigit() || c == u'.') {
                ++m_pos;
            } else if ((c == u'e' || c == u'E') && m_pos > start) {
                // exponent: 1e3, 2.5e-2
                ++m_pos;
                if (m_pos < m_s.size() && (m_s[m_pos] == u'-' || m_s[m_pos] == u'+'))
                    ++m_pos;
            } else {
                break;
            }
        }
        if (m_pos == start)
            return std::nullopt;
        return parseNumber(QStringView(m_s).mid(start, m_pos - start));
    }

    QString m_s;
    qsizetype m_pos = 0;
};

double clamp01(double v)
{
    if (!std::isfinite(v))
        return 0;
    return std::clamp(v, 0.0, 1.0);
}

} // namespace

std::optional<double> evalExpression(const QString &textIn)
{
    QString text = textIn.trimmed();
    text.replace(u',', u'.');
    if (text.isEmpty())
        return std::nullopt;
    auto v = Expr(text).run();
    if (v && !std::isfinite(*v))
        return std::nullopt;
    return v;
}

bool Rgba::operator==(const Rgba &o) const
{
    auto eq = [](double a, double b) { return std::abs(a - b) < 1e-6; };
    return eq(r, o.r) && eq(g, o.g) && eq(b, o.b) && eq(a, o.a);
}

QString engineColorArgs(const Rgba &c, bool withAlpha)
{
    auto f = [](double v) { return num(std::round(clamp01(v) * 1e6) / 1e6); };
    QString s = f(c.r) + u' ' + f(c.g) + u' ' + f(c.b);
    if (withAlpha)
        s += u' ' + f(c.a);
    return s;
}

QString byteColorArgs(const Rgba &c)
{
    auto b = [](double v) { return QString::number(qint64(std::lround(clamp01(v) * 255.0))); };
    return b(c.r) + u' ' + b(c.g) + u' ' + b(c.b) + u' ' + b(c.a);
}

std::optional<Rgba> parseColor(QStringView text)
{
    const auto n = parseNumbers(text);
    if (!n || n->size() < 3)
        return std::nullopt;
    Rgba c;
    c.r = n->at(0);
    c.g = n->at(1);
    c.b = n->at(2);
    c.a = n->size() >= 4 ? n->at(3) : 1.0;
    return c;
}

Rgba fromPacked(quint64 packed)
{
    const quint32 p = quint32(packed & 0xffffffffu);
    Rgba c;
    c.a = double((p >> 24) & 0xff) / 255.0;
    c.r = double((p >> 16) & 0xff) / 255.0;
    c.g = double((p >> 8) & 0xff) / 255.0;
    c.b = double(p & 0xff) / 255.0;
    return c;
}

int enumIndex(const EnumItems &items, const QString &name)
{
    for (int i = 0; i < items.size(); ++i)
        if (items[i].name == name)
            return i;
    return -1;
}

EnumItems readableEnum(const QStringList &names)
{
    EnumItems out;
    for (const QString &n : names) {
        QStringList words = n.split(u'_', Qt::SkipEmptyParts);
        for (QString &w : words)
            w = w.left(1).toUpper() + w.mid(1).toLower();
        out.append({n, words.join(u' ')});
    }
    return out;
}

QString rawStringSet(const QString &location, const QString &valueIn)
{
    QString value = valueIn;
    value.remove(QChar(0));
    if (value.isEmpty())
        return location + QStringLiteral(" SET");
    return location + QStringLiteral(" SET ") + value;
}

QString engineStringSet(const QString &location, const QString &valueIn)
{
    QString value = valueIn;
    value.remove(QChar(0));
    value.remove(u'"');
    value.replace(u'\n', u' ');
    return location + QStringLiteral(" SET \"") + value + u'"';
}

QString rawStringFromReply(const QString &payload, bool stripOneNewline)
{
    if (stripOneNewline && payload.endsWith(u'\n'))
        return payload.chopped(1);
    return payload;
}

int labelIndentSpaces(const QString &label)
{
    int n = 0;
    while (n < label.size() && label[n] == u' ')
        ++n;
    return n;
}

QString labelText(const QString &label)
{
    return label.trimmed();
}

} // namespace obc::pv
