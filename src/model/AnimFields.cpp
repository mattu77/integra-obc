#include "AnimFields.h"

namespace obc::anim {

AnimField fieldFor(const props::Target &t, const props::FieldDef &f)
{
    AnimField a;
    if (!f.animatable())
        return a;
    a.scene = t.scene;
    if (f.animOwner == QLatin1String("*"))
        a.owner = t.object;
    else if (f.animOwner.isEmpty())
        a.owner = t.container.isEmpty() ? t.object.section(u'*', 0, 0) : t.container;
    else
        a.owner = (t.container.isEmpty() ? t.object.section(u'*', 0, 0) : t.container) + u'*' + f.animOwner;
    a.property = f.animProperty;
    a.label = f.label;
    // The group label for vector fields ("Position X" → "Position").
    if (f.animComponents.size() > 1 && a.label.endsWith(QLatin1String(" X")))
        a.label.chop(2);
    return a;
}

QList<AnimField> fieldsFor(const props::Target &t, const QList<const props::FieldDef *> &defs)
{
    QList<AnimField> out;
    for (const props::FieldDef *d : defs) {
        if (!d)
            continue;
        const AnimField a = fieldFor(t, *d);
        if (a.valid() && !out.contains(a))
            out << a;
    }
    return out;
}

bool pluginParamAnimatable(plugin::ParamType t)
{
    using P = plugin::ParamType;
    return t == P::Float || t == P::SliderFloat || t == P::Int || t == P::Radio || t == P::Bool || t == P::Color;
}

AnimField pluginField(const QString &scene, const QString &instance, const QString &param, const QString &label)
{
    AnimField a;
    a.scene = scene;
    a.owner = instance;
    a.property = param;
    a.plugin = true;
    a.label = label;
    return a;
}

} // namespace obc::anim
