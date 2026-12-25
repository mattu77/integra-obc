#include "TemplateFields.h"

#include "ActionCommands.h"

#include <QJsonArray>
#include <QRegularExpression>

namespace obc::control {

QJsonObject TemplateField::toJson() const
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("type"), type);
    if (!min.isEmpty())
        o.insert(QStringLiteral("min"), min);
    if (!max.isEmpty())
        o.insert(QStringLiteral("max"), max);
    if (maxchar >= 0)
        o.insert(QStringLiteral("maxchar"), maxchar);
    o.insert(QStringLiteral("description"), description);
    if (upper)
        o.insert(QStringLiteral("upper"), true);
    if (singleLine)
        o.insert(QStringLiteral("singleLine"), true);
    if (!target.isEmpty() && !property.isEmpty()) {
        o.insert(QStringLiteral("target"), QJsonArray::fromStringList(target));
        o.insert(QStringLiteral("property"), property);
    }
    return o;
}

TemplateField TemplateField::fromJson(const QJsonObject &o)
{
    TemplateField f;
    f.id = o.value(QStringLiteral("id")).toString();
    f.type = o.value(QStringLiteral("type")).toString();
    f.min = o.value(QStringLiteral("min")).toString();
    f.max = o.value(QStringLiteral("max")).toString();
    f.maxchar = o.value(QStringLiteral("maxchar")).toInt(-1);
    f.description = o.value(QStringLiteral("description")).toString();
    f.upper = o.value(QStringLiteral("upper")).toBool();
    f.singleLine = o.value(QStringLiteral("singleLine")).toBool();
    for (const QJsonValue &v : o.value(QStringLiteral("target")).toArray())
        f.target << v.toString();
    f.property = o.value(QStringLiteral("property")).toString();
    return f;
}

bool TemplateField::operator==(const TemplateField &o) const
{
    return id == o.id && type == o.type && min == o.min && max == o.max && maxchar == o.maxchar && description == o.description
        && upper == o.upper && singleLine == o.singleLine && target == o.target && property == o.property;
}

namespace {
// An aux column (PCT§2.3): `location=1/2`, `upper, single_line, location_id=#h, location=1/2`.
bool looksLikeAux(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("(^|, )(upper|single_line|location_id=|location=)"));
    return re.match(s).hasMatch();
}
} // namespace

bool parseFieldLine(const QString &line, TemplateField *out)
{
    QString l = line;
    while (l.endsWith(u'\r'))
        l.chop(1);
    // id:location:type:min:max:maxchar: then the description and an optional aux.
    QStringList cols;
    qsizetype from = 0;
    for (int i = 0; i < 6; ++i) {
        const qsizetype c = l.indexOf(u':', from);
        if (c < 0)
            return false;
        cols << l.mid(from, c - from);
        from = c + 1;
    }
    const QString rest = l.mid(from);
    TemplateField f;
    f.id = cols[0].trimmed();
    if (f.id.isEmpty())
        return false;
    f.location = cols[1];
    f.type = cols[2].trimmed();
    f.min = cols[3].trimmed();
    f.max = cols[4].trimmed();
    bool ok = false;
    const int mc = cols[5].trimmed().toInt(&ok);
    f.maxchar = ok ? mc : -1;
    // The description may hold a ':' itself; the aux is the part after the last ':'
    // only when it reads like one (no other plugin writes an aux, PCT§2.3).
    QString aux;
    f.description = rest;
    if (const qsizetype c = rest.lastIndexOf(u':'); c >= 0 && looksLikeAux(rest.mid(c + 1))) {
        f.description = rest.left(c);
        aux = rest.mid(c + 1);
    }
    for (const QString &part : aux.split(u',')) {
        const QString p = part.trimmed();
        if (p == QLatin1String("upper"))
            f.upper = true;
        else if (p == QLatin1String("single_line"))
            f.singleLine = true;
    }
    if (out)
        *out = f;
    return true;
}

QList<TemplateField> parseFieldList(const QString &result)
{
    QList<TemplateField> out;
    for (const QString &line : result.split(u'\n')) {
        if (line.trimmed().isEmpty())
            continue;
        TemplateField f;
        if (parseFieldLine(line, &f))
            out << f;
    }
    return out;
}

QList<TemplateField> templateFields(const Action &a)
{
    QList<TemplateField> out;
    for (const QJsonValue &v : a.data.value(QStringLiteral("fields")).toArray())
        if (v.isObject())
            if (TemplateField f = TemplateField::fromJson(v.toObject()); !f.id.isEmpty())
                out << f;
    return out;
}

void setTemplateFields(Action &a, const QList<TemplateField> &fields)
{
    QJsonArray arr;
    for (const TemplateField &f : fields)
        arr.append(f.toJson());
    a.data.insert(QStringLiteral("fields"), arr);
}

QHash<QString, QString> templateValues(const Action &a)
{
    QHash<QString, QString> out;
    const QJsonObject o = a.data.value(QStringLiteral("values")).toObject();
    for (auto it = o.begin(); it != o.end(); ++it)
        if (it.value().isString())
            out.insert(it.key(), it.value().toString());
        else if (it.value().isDouble())
            out.insert(it.key(), QString::number(it.value().toDouble(), 'g', 12));
    return out;
}

void setTemplateValue(Action &a, const QString &id, const QString &value)
{
    QJsonObject o = a.data.value(QStringLiteral("values")).toObject();
    o.insert(id, value);
    a.data.insert(QStringLiteral("values"), o);
}

QString unwrapFieldValue(const QString &reply)
{
    static const QRegularExpression re(QStringLiteral("^\\s*<fo:wrapper[^>]*>\\s*<!\\[CDATA\\[(.*)\\]\\]>\\s*</fo:wrapper>\\s*$"),
                                       QRegularExpression::DotMatchesEverythingOption);
    const auto m = re.match(reply);
    return m.hasMatch() ? m.captured(1) : reply;
}

QString controlObjectLocation(const QString &base, const QStringList &names)
{
    if (names.isEmpty())
        return {};
    return base + QStringLiteral("*TREE*") + containerPathText(names) + QStringLiteral("*FUNCTION*ControlObject");
}

QString fieldSetCommand(const QString &co, const QString &id, const QString &value)
{
    const QString base = co + QStringLiteral("*in SET ON ") + id + QStringLiteral(" SET");
    return value.isEmpty() ? base : base + u' ' + value;
}

} // namespace obc::control
