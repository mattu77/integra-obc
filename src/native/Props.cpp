#include "Props.h"

#include <algorithm>
#include <cmath>

namespace obc::native {

const Prop *findProp(const Prop *table, int count, const QString &path)
{
    for (int i = 0; i < count; ++i)
        if (path == QLatin1String(table[i].name))
            return &table[i];
    return nullptr;
}

std::optional<float> parseFloat(const QStringList &args, QString *reason)
{
    if (args.size() != 1) {
        *reason = why::arguments();
        return std::nullopt;
    }
    const auto v = fmt::number(args[0]);
    if (!v) {
        *reason = why::internal();
        return std::nullopt;
    }
    return float(*v);
}

std::optional<QList<float>> parseFloats(const QStringList &args, int n, QString *reason)
{
    if (args.size() != n) {
        *reason = why::arguments();
        return std::nullopt;
    }
    QList<float> out;
    for (const QString &a : args) {
        const auto v = fmt::number(a);
        if (!v) {
            *reason = why::internal();
            return std::nullopt;
        }
        out.append(float(*v));
    }
    return out;
}

std::optional<std::array<float, 4>> parseColor(const QStringList &args, QString *reason)
{
    if (args.size() < 3 || args.size() > 4) {
        *reason = why::arguments();
        return std::nullopt;
    }
    std::array<float, 4> c{0, 0, 0, 1};
    for (int i = 0; i < args.size(); ++i) {
        const auto v = fmt::number(args[i]);
        if (!v) {
            *reason = why::internal();
            return std::nullopt;
        }
        c[size_t(i)] = std::clamp(float(*v), 0.0f, 1.0f);
    }
    return c;
}

std::optional<std::array<float, 4>> parseByteColor(const QStringList &args, QString *reason)
{
    if (args.size() < 3 || args.size() > 4) {
        *reason = why::arguments();
        return std::nullopt;
    }
    std::array<float, 4> c{0, 0, 0, 0};
    for (int i = 0; i < args.size(); ++i) {
        const auto v = fmt::number(args[i]);
        if (!v) {
            *reason = why::internal();
            return std::nullopt;
        }
        // Whole numbers are bytes; a fraction is a 0..1 value (`1 0.5 0` → 1/255, 128/255, V:04).
        const double x = *v == std::trunc(*v) ? *v : *v * 255.0;
        const int b = std::clamp(int(std::lround(x)), 0, 255);
        c[size_t(i)] = float(b) / 255.0f;
    }
    return c;
}

QString formatColor(const std::array<float, 4> &c)
{
    return fmt::fixedList({c[0], c[1], c[2], c[3]});
}

std::optional<QString> parseValue(const Prop &p, ParsedCommand &c, QString *reason)
{
    const QStringList &a = c.args;
    switch (p.kind) {
    case Prop::Float: {
        const auto v = parseFloat(a, reason);
        if (!v)
            return std::nullopt;
        return fmt::shortFloat(float(std::clamp(double(*v), p.min, p.max)));
    }
    case Prop::Int: {
        const auto v = parseFloat(a, reason);
        if (!v)
            return std::nullopt;
        return QString::number(qint64(std::clamp(std::trunc(double(*v)), p.min, p.max)));
    }
    case Prop::Bool: {
        if (a.size() != 1) {
            *reason = why::arguments();
            return std::nullopt;
        }
        if (a[0].compare(QLatin1String("true"), Qt::CaseInsensitive) == 0)
            return QStringLiteral("1");
        const auto v = fmt::number(a[0]);
        if (!v) {
            *reason = why::internal();
            return std::nullopt;
        }
        return *v != 0 ? QStringLiteral("1") : QStringLiteral("0");
    }
    case Prop::Enum: {
        if (a.size() != 1) {
            *reason = why::arguments();
            return std::nullopt;
        }
        const QStringList names = QString::fromLatin1(p.enums).split(u' ', Qt::SkipEmptyParts);
        return names.contains(a[0]) ? a[0] : QStringLiteral("-1");
    }
    case Prop::String:
        return fmt::engineString(c.raw);
    case Prop::Raw:
        return c.raw;
    case Prop::Vec3: {
        const auto v = parseFloats(a, 3, reason);
        if (!v)
            return std::nullopt;
        return fmt::fixedList({(*v)[0], (*v)[1], (*v)[2]});
    }
    case Prop::Vec3Short: {
        const auto v = parseFloats(a, 3, reason);
        if (!v)
            return std::nullopt;
        return fmt::shortList(*v);
    }
    case Prop::Vec2Short: {
        const auto v = parseFloats(a, 2, reason);
        if (!v)
            return std::nullopt;
        return fmt::shortList(*v);
    }
    case Prop::Color4: {
        const auto col = parseColor(a, reason);
        if (!col)
            return std::nullopt;
        return formatColor(*col);
    }
    case Prop::Color3Short: {
        auto v = parseFloats(a, 3, reason);
        if (!v)
            return std::nullopt;
        for (float &x : *v) // FOG*COLOR: each component clamped [0, 1] (R4H§2)
            x = float(std::clamp(double(x), p.min, p.max));
        return fmt::shortList(*v);
    }
    case Prop::One: {
        const auto v = parseFloat(a, reason);
        if (!v)
            return std::nullopt;
        return *v == 1 ? QStringLiteral("1") : QStringLiteral("0");
    }
    case Prop::ByteColor: {
        const auto col = parseByteColor(a, reason);
        if (!col)
            return std::nullopt;
        return fmt::shortList({(*col)[0], (*col)[1], (*col)[2], (*col)[3]});
    }
    case Prop::Fixed4: {
        const auto v = parseFloats(a, 4, reason);
        if (!v)
            return std::nullopt;
        QStringList parts;
        for (float f : *v)
            parts << fmt::fixedN(f, 4);
        return parts.join(u' ');
    }
    case Prop::IntList: {
        QStringList out;
        for (const QString &t : a) {
            const auto v = fmt::number(t);
            if (!v) {
                *reason = why::internal();
                return std::nullopt;
            }
            if (int(*v) != 0)
                out << QString::number(int(*v));
        }
        if (out.isEmpty()) {
            *reason = why::arguments();
            return std::nullopt;
        }
        return out.join(u' ');
    }
    case Prop::Text:
        *reason = why::invalidCommand(QStringLiteral("SET"));
        return std::nullopt;
    }
    return std::nullopt;
}

Reply sideProperty(const Prop &p, QHash<QString, QString> &side, const QString &key, ParsedCommand &c, bool *changed)
{
    if (changed)
        *changed = false;
    if (c.verb == QLatin1String("GET"))
        return ok(side.value(key, QString::fromUtf8(p.def)));
    if (c.verb == QLatin1String("SET") && !p.readOnly) {
        QString reason;
        const auto v = parseValue(p, c, &reason);
        if (!v)
            return fail(reason);
        side.insert(key, *v);
        if (changed)
            *changed = true;
        return ok(p.setReply ? QString::fromLatin1(p.setReply) : QString());
    }
    if (c.verb == QLatin1String("SET_RELATIVE") && (p.kind == Prop::Float || p.kind == Prop::Int)) {
        QString reason;
        const auto d = parseFloat(c.args, &reason);
        if (!d)
            return fail(reason);
        const double cur = side.value(key, QString::fromUtf8(p.def)).toDouble();
        const double v = std::clamp(cur + *d, p.min, p.max);
        side.insert(key, p.kind == Prop::Int ? QString::number(qint64(v)) : fmt::shortFloat(float(v)));
        if (changed)
            *changed = true;
        return ok();
    }
    return fail(why::invalidCommand(c.verb));
}

quint32 parseLayerSet(const QStringList &args)
{
    quint32 bits = 0;
    for (const QString &t : args) {
        const auto v = fmt::number(t);
        if (!v)
            break;
        const qint64 n = qint64(std::trunc(*v));
        bits |= 1u << quint32(((n - 1) % 32 + 32) % 32);
        bool plain = false;
        t.trimmed().toLongLong(&plain);
        if (!plain)
            break;
    }
    return bits;
}

QString formatLayerSet(quint32 bits)
{
    QStringList out;
    for (int i = 0; i < 8; ++i)
        if (bits & (1u << i))
            out << QString::number(i + 1);
    return out.join(u' ');
}

} // namespace obc::native
