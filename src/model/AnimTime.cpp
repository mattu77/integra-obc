#include "AnimTime.h"

#include "PropertyValues.h"

#include <QRegularExpression>

#include <cmath>

namespace obc::anim {

FieldRate FieldRate::fromVideoOutput(const QString &config)
{
    FieldRate r;
    // <lines><I|P|PSF>_<rate x 100>[_…]
    static const QRegularExpression re(QStringLiteral(R"(^\s*(\d+)(I|P|PSF)_(\d+))"),
                                       QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = re.match(config);
    if (!m.hasMatch())
        return r;
    const double rate = m.captured(3).toDouble() / 100.0; // 5000 -> 50, 5994 -> 59.94 [I]
    if (rate <= 0)
        return r;
    r.known = true;
    r.interlaced = m.captured(2).compare(QLatin1String("I"), Qt::CaseInsensitive) == 0;
    r.fieldsPerSecond = rate;
    r.framesPerSecond = r.interlaced ? rate / 2.0 : rate; // progressive: fields = frames [I]
    return r;
}

ParsedTime engineTimecode(const QString &argIn, const FieldRate &rate)
{
    const QString s = argIn.trimmed();
    ParsedTime out;
    if (s.isEmpty())
        return out;
    const QChar c0 = s.at(0);
    // f<n> / F<n>: n fields (1/50 s at 50i). f-10 is invalid.
    if (c0 == u'f' || c0 == u'F') {
        static const QRegularExpression digits(QStringLiteral(R"(^\d+$)"));
        const QString rest = s.mid(1);
        if (!digits.match(rest).hasMatch())
            return out;
        out.seconds = rest.toDouble() / rate.fieldsPerSecond;
        out.valid = true;
        return out;
    }
    // T<hh>:<mm>:<ss>.<ms>: clock time. T00:00:02:00 and T1.5 are invalid.
    if (c0 == u'T') {
        static const QRegularExpression clock(QStringLiteral(R"(^(\d+):(\d+):(\d+(?:\.\d+)?)$)"));
        const QRegularExpressionMatch m = clock.match(s.mid(1));
        if (!m.hasMatch())
            return out;
        out.seconds = m.captured(1).toDouble() * 3600 + m.captured(2).toDouble() * 60 + m.captured(3).toDouble();
        out.valid = true;
        return out;
    }
    // hh:mm:ss:ff (ff = frames); any other colon form (1:00) is invalid.
    if (s.contains(u':')) {
        static const QRegularExpression tc(QStringLiteral(R"(^(\d+):(\d+):(\d+):(\d+)$)"));
        const QRegularExpressionMatch m = tc.match(s);
        if (!m.hasMatch())
            return out;
        out.seconds = m.captured(1).toDouble() * 3600 + m.captured(2).toDouble() * 60 + m.captured(3).toDouble()
                      + m.captured(4).toDouble() / rate.framesPerSecond;
        out.valid = true;
        return out;
    }
    // <number>[s|f|F|,…]: seconds; "25F" and "50f" are seconds too; a comma truncates.
    static const QRegularExpression number(QStringLiteral(R"(^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)"));
    const QRegularExpressionMatch m = number.match(s);
    if (!m.hasMatch())
        return out; // s2, S1.5, named, -f10
    const QString rest = s.mid(m.capturedLength());
    const bool okRest = rest.isEmpty() || rest == QLatin1String("s") || rest == QLatin1String("S")
                        || rest == QLatin1String("f") || rest == QLatin1String("F") || rest.startsWith(u',');
    if (!okRest)
        return out;
    bool ok = false;
    const double v = m.captured(0).toDouble(&ok);
    if (!ok || !std::isfinite(v))
        return out;
    out.seconds = v;
    out.valid = true;
    return out;
}

QString wireTime(double seconds)
{
    if (!std::isfinite(seconds) || std::abs(seconds) < 1e-12)
        return QStringLiteral("0");
    QString s = QString::number(seconds, 'f', 9);
    // Trim trailing zeros, keep at least one digit after a '.'.
    if (s.contains(u'.')) {
        while (s.endsWith(u'0'))
            s.chop(1);
        if (s.endsWith(u'.'))
            s.chop(1);
    }
    if (s == QLatin1String("-0"))
        return QStringLiteral("0");
    return s;
}

QString wireFields(qint64 fields)
{
    return QStringLiteral("f%1").arg(std::max<qint64>(0, fields));
}

qint64 toFields(double seconds, const FieldRate &rate)
{
    return qint64(std::llround(seconds * rate.fieldsPerSecond));
}

double fromFields(qint64 fields, const FieldRate &rate)
{
    return double(fields) / rate.fieldsPerSecond;
}

double snapToField(double seconds, const FieldRate &rate)
{
    return fromFields(toFields(seconds, rate), rate);
}

bool sameTime(double a, double b, const FieldRate &rate)
{
    return std::abs(a - b) < rate.halfField();
}

QString formatTime(double seconds, TimeUnit unit, const FieldRate &rate, int decimals)
{
    switch (unit) {
    case TimeUnit::Seconds:
        return QString::number(seconds, 'f', decimals);
    case TimeUnit::Frames:
        return QStringLiteral("F %1").arg(std::llround(seconds * rate.framesPerSecond));
    case TimeUnit::Fields:
        return QStringLiteral("f %1").arg(std::llround(seconds * rate.fieldsPerSecond));
    }
    return {};
}

QString formatTimecode(double seconds, const FieldRate &rate)
{
    const double fps = rate.framesPerSecond > 0 ? rate.framesPerSecond : 25.0;
    qint64 frames = std::llround(std::max(0.0, seconds) * fps);
    const qint64 fpsI = std::max<qint64>(1, std::llround(fps));
    const qint64 ff = frames % fpsI;
    qint64 total = frames / fpsI;
    const qint64 ss = total % 60;
    total /= 60;
    const qint64 mm = total % 60;
    const qint64 hh = total / 60;
    return QStringLiteral("%1:%2:%3:%4")
        .arg(hh, 2, 10, QLatin1Char('0'))
        .arg(mm, 2, 10, QLatin1Char('0'))
        .arg(ss, 2, 10, QLatin1Char('0'))
        .arg(ff, 2, 10, QLatin1Char('0'));
}

std::optional<double> parseUserTime(const QString &textIn, TimeUnit unit, const FieldRate &rate)
{
    QString t = textIn.trimmed();
    if (t.isEmpty())
        return std::nullopt;
    if (t.contains(u':')) {
        const ParsedTime p = engineTimecode(t, rate);
        return p.valid ? std::optional<double>(p.seconds) : std::nullopt;
    }
    TimeUnit u = unit;
    if (t.startsWith(u'f')) {
        u = TimeUnit::Fields;
        t = t.mid(1).trimmed();
    } else if (t.startsWith(u'F')) {
        u = TimeUnit::Frames;
        t = t.mid(1).trimmed();
    } else if (t.endsWith(u's')) {
        u = TimeUnit::Seconds;
        t.chop(1);
    }
    const std::optional<double> v = pv::evalExpression(t);
    if (!v)
        return std::nullopt;
    switch (u) {
    case TimeUnit::Seconds:
        return *v;
    case TimeUnit::Frames:
        return *v / rate.framesPerSecond;
    case TimeUnit::Fields:
        return *v / rate.fieldsPerSecond;
    }
    return std::nullopt;
}

} // namespace obc::anim
