#include "TileFields.h"

#include <QJsonArray>

namespace obc::control {

namespace {
const char *const kAxes[3] = {"position", "rotation", "scaling"};
const char *const kUseKeys[3] = {"usePosition", "useRotation", "useScaling"};
const char *const kAxisTitles[3] = {"Position", "Rotation", "Scaling"};

QString num(double v)
{
    return QString::number(v, 'g', 12);
}

TemplateField field(const QString &id, const QString &type, const QString &description, const QString &min = {}, const QString &max = {})
{
    TemplateField f;
    f.id = id;
    f.type = type;
    f.description = description;
    f.min = min;
    f.max = max;
    return f;
}

int axisOf(const QString &id)
{
    for (int i = 0; i < 3; ++i)
        if (id == QLatin1String(kAxes[i]))
            return i;
    return -1;
}
} // namespace

bool hasValueFields(ActionType t)
{
    switch (t) {
    case ActionType::Text:
    case ActionType::Image:
    case ActionType::Alpha:
    case ActionType::Omo:
    case ActionType::Camera:
    case ActionType::Transformation:
    case ActionType::Template:
        return true;
    default:
        return false;
    }
}

QList<TemplateField> valueFields(const Action &a)
{
    switch (a.kind()) {
    case ActionType::Template:
        return templateFields(a);
    case ActionType::Text:
        return {field(QStringLiteral("text"), QStringLiteral("richtext"), QStringLiteral("Text"))};
    case ActionType::Image:
        return {field(QStringLiteral("image"), QStringLiteral("image"), QStringLiteral("Image"))};
    case ActionType::Alpha:
        return {field(QStringLiteral("alpha"), QStringLiteral("float"), QStringLiteral("Alpha"), QStringLiteral("0"), QStringLiteral("100"))};
    case ActionType::Omo:
        return {field(QStringLiteral("value"), QStringLiteral("integer"), QStringLiteral("Visible"), QStringLiteral("0"))};
    case ActionType::Camera:
        return {field(QStringLiteral("camera"), QStringLiteral("integer"), QStringLiteral("Camera"), QStringLiteral("1"), QStringLiteral("16"))};
    case ActionType::Transformation: {
        QList<TemplateField> out;
        for (int i = 0; i < 3; ++i)
            if (a.flag(kUseKeys[i], i == 0))
                out << field(QLatin1String(kAxes[i]), QStringLiteral("triplet"), QLatin1String(kAxisTitles[i]));
        return out;
    }
    default:
        return {};
    }
}

QList<TemplateField> tileFields(const Action &a)
{
    const QList<TemplateField> all = valueFields(a);
    const QJsonValue chosen = a.data.value(QStringLiteral("tileFields"));
    QList<TemplateField> out;
    if (!chosen.isArray()) {
        // The default: a template's first fields; the other types show nothing.
        if (a.kind() == ActionType::Template)
            for (const TemplateField &f : all)
                if (out.size() < kDefaultTileFields && !out.contains(f))
                    out << f;
        return out;
    }
    QStringList ids;
    for (const QJsonValue &v : chosen.toArray())
        ids << v.toString();
    QStringList seen;
    for (const TemplateField &f : all)
        if (ids.contains(f.id) && !seen.contains(f.id)) {
            seen << f.id;
            out << f;
        }
    return out;
}

bool showsOnTile(const Action &a, const QString &id)
{
    for (const TemplateField &f : tileFields(a))
        if (f.id == id)
            return true;
    return false;
}

void setShowOnTile(Action &a, const QString &id, bool on)
{
    // The default becomes explicit on the first change.
    QStringList ids;
    const QJsonValue chosen = a.data.value(QStringLiteral("tileFields"));
    if (chosen.isArray()) {
        for (const QJsonValue &v : chosen.toArray())
            ids << v.toString();
    } else {
        for (const TemplateField &f : tileFields(a))
            ids << f.id;
    }
    ids.removeAll(id);
    if (on)
        ids << id;
    // In the action's field order; ids of fields the action no longer lists are kept
    // (a Transformation axis switched off, a field a later Read fields brings back).
    QStringList ordered;
    for (const TemplateField &f : valueFields(a))
        if (ids.contains(f.id) && !ordered.contains(f.id))
            ordered << f.id;
    for (const QString &x : std::as_const(ids))
        if (!ordered.contains(x))
            ordered << x;
    a.data.insert(QStringLiteral("tileFields"), QJsonArray::fromStringList(ordered));
}

QString fieldLabel(const Action &a, const TemplateField &f)
{
    const QString l = a.data.value(QStringLiteral("labels")).toObject().value(f.id).toString();
    if (!l.isEmpty())
        return l;
    return f.description.isEmpty() ? f.id : f.description;
}

QString fieldValue(const Action &a, const QString &id)
{
    switch (a.kind()) {
    case ActionType::Template:
        return templateValues(a).value(id);
    case ActionType::Text:
    case ActionType::Image:
        return a.str(id.toLatin1().constData());
    case ActionType::Alpha:
        return num(a.number("alpha", 100));
    case ActionType::Omo:
        return num(a.number("value"));
    case ActionType::Camera:
        return num(a.number("camera", 1));
    case ActionType::Transformation: {
        const int i = axisOf(id);
        if (i < 0)
            return {};
        const QJsonArray arr = a.data.value(id).toArray();
        QStringList out;
        for (int k = 0; k < 3; ++k)
            out << num(k < arr.size() ? arr.at(k).toDouble() : (i == 2 ? 1.0 : 0.0));
        return out.join(u' ');
    }
    default:
        return {};
    }
}

void setFieldValue(Action &a, const QString &id, const QString &value)
{
    switch (a.kind()) {
    case ActionType::Template:
        setTemplateValue(a, id, value);
        break;
    case ActionType::Text:
        if (id == QLatin1String("text"))
            a.setStr("text", value);
        break;
    case ActionType::Image:
        if (id == QLatin1String("image"))
            a.setStr("image", value.trimmed());
        break;
    case ActionType::Alpha:
        if (id == QLatin1String("alpha"))
            a.setNumber("alpha", qBound(0.0, value.trimmed().toDouble(), 100.0));
        break;
    case ActionType::Omo:
        if (id == QLatin1String("value"))
            a.setNumber("value", qMax(0, int(value.trimmed().toDouble())));
        break;
    case ActionType::Camera:
        if (id == QLatin1String("camera"))
            a.setNumber("camera", qBound(1, int(value.trimmed().toDouble()), 16));
        break;
    case ActionType::Transformation: {
        const int i = axisOf(id);
        if (i < 0)
            break;
        const QStringList parts = value.split(u' ', Qt::SkipEmptyParts);
        QJsonArray arr;
        for (int k = 0; k < 3; ++k) {
            bool ok = false;
            const double v = k < parts.size() ? parts.at(k).toDouble(&ok) : 0;
            arr.append(ok ? v : (i == 2 ? 1.0 : 0.0));
        }
        a.data.insert(id, arr);
        break;
    }
    default:
        break;
    }
}

} // namespace obc::control
