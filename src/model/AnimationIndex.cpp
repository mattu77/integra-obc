#include "AnimationIndex.h"

#include <QRegularExpression>

namespace obc::anim {

QString AnimField::valueLocation() const
{
    return owner + u'*' + property;
}

QString normalizeChannelName(const QString &s)
{
    QString out = s.toLower();
    out.remove(u'_');
    return out;
}

FieldPlace placeOf(const AnimField &f)
{
    FieldPlace p;
    if (!f.valid())
        return p;
    if (!f.scene.isEmpty() && f.owner == f.scene) {
        p.actorClass = QStringLiteral("SCENE");
    } else if (!f.scene.isEmpty() && f.owner.startsWith(f.scene + QStringLiteral("*CAMERA"))) {
        p.actorClass = QStringLiteral("Rendercamera");
        p.actorName = QStringLiteral("Camera") + f.owner.mid(f.scene.size() + 7);
    } else if (!f.scene.isEmpty() && f.owner.startsWith(f.scene + QStringLiteral("*LIGHT"))
               && f.owner.size() > f.scene.size() + 6 && f.owner.at(f.scene.size() + 6).isDigit()) {
        p.actorClass = QStringLiteral("LIGHT");
        p.actorName = QStringLiteral("Light") + f.owner.mid(f.scene.size() + 6); // [I] seen "Light1"
    } else if (f.owner.startsWith(u'#')) {
        const qsizetype star = f.owner.indexOf(u'*');
        p.actorClass = QStringLiteral("CONTAINER");
        p.actorHandle = star < 0 ? f.owner : f.owner.left(star);
        const QString suffix = star < 0 ? QString() : f.owner.mid(star + 1);
        if (suffix.isEmpty() || suffix == QLatin1String("TRANSFORMATION") || suffix == QLatin1String("MATERIAL_DEFINITION")
            || suffix == QLatin1String("MATERIAL")) {
            // channels directly on the actor (A§4.5)
        } else if (suffix == QLatin1String("ALPHA") || suffix == QLatin1String("EXPERT")) {
            p.subKind = suffix;
        } else if (suffix == QLatin1String("GEOM")) {
            p.subKind = QStringLiteral("GEOM_PLUGIN");
        } else if (suffix == QLatin1String("LIGHT")) {
            p.subKind = QStringLiteral("LIGHT");
        } else if (suffix.startsWith(QLatin1String("FUNCTION*"))) {
            p.subKind = QStringLiteral("FUNCTION"); // [I] the sub-object row class is not known
            p.subName = suffix.mid(9);
        } else {
            return p;
        }
    } else {
        return p;
    }
    p.exact = f.plugin;
    const QString known = knownChannelName(f);
    p.channelName = known.isEmpty() ? f.property : known;
    p.ok = true;
    return p;
}

QString knownChannelName(const AnimField &f)
{
    if (f.plugin)
        return f.property;
    // Classic scene light: the colour channel is "Material" (A§4.3).
    if (!f.scene.isEmpty() && f.owner.startsWith(f.scene + QStringLiteral("*LIGHT")) && f.property == QLatin1String("COLOR"))
        return QStringLiteral("Material");
    static const QHash<QString, QString> table = {
        {QStringLiteral("POSITION"), QStringLiteral("Position")},
        {QStringLiteral("ROTATION"), QStringLiteral("Rotation")},
        {QStringLiteral("SCALING"), QStringLiteral("Scaling")},
        {QStringLiteral("ACTIVE"), QStringLiteral("Active")},
        {QStringLiteral("MATERIAL"), QStringLiteral("Material")},
        {QStringLiteral("ALPHA"), QStringLiteral("Alpha")},
        {QStringLiteral("WIREFRAME_WIDTH"), QStringLiteral("WireframeWidth")},
        {QStringLiteral("BASE_COLOR"), QStringLiteral("BaseColor")},
        {QStringLiteral("AMBIENT_COLOR"), QStringLiteral("AmbientColor")},
        {QStringLiteral("DIFFUSE_COLOR"), QStringLiteral("DiffuseColor")},
        {QStringLiteral("SPECULAR_COLOR"), QStringLiteral("SpecularColor")},
        {QStringLiteral("EMISSIVE_COLOR"), QStringLiteral("EmissiveColor")},
        {QStringLiteral("AMBIENT_INTENSITY"), QStringLiteral("Ambient_Intensity")},
        {QStringLiteral("DIFFUSE_INTENSITY"), QStringLiteral("Diffuse_Intensity")},
        {QStringLiteral("SPECULAR_INTENSITY"), QStringLiteral("Specular_Intensity")},
        {QStringLiteral("EMISSIVE_INTENSITY"), QStringLiteral("Emissive_Intensity")},
        {QStringLiteral("SHININESS"), QStringLiteral("Shininess")},
        {QStringLiteral("REFLECTIVITY"), QStringLiteral("Reflectivity")},
        {QStringLiteral("ANGLE_UV"), QStringLiteral("AngleUV")},
        {QStringLiteral("INTENSITY"), QStringLiteral("Intensity")},
        {QStringLiteral("RADIUS"), QStringLiteral("Radius")},
        {QStringLiteral("INNER_CONE_ANGLE"), QStringLiteral("InnerConeAngle")},
        {QStringLiteral("OUTER_CONE_ANGLE"), QStringLiteral("OuterConeAngle")},
        {QStringLiteral("COLOR"), QStringLiteral("Color")},
        {QStringLiteral("PAN"), QStringLiteral("Pan")},
        {QStringLiteral("TILT"), QStringLiteral("Tilt")},
        {QStringLiteral("TWIST"), QStringLiteral("Twist")},
        {QStringLiteral("ZOOM"), QStringLiteral("Zoom")},
        {QStringLiteral("CURRENT_CAMERA"), QStringLiteral("currentCamera")},
    };
    return table.value(f.property);
}

AnimationIndex::AnimationIndex(QObject *parent)
    : QObject(parent)
{
}

bool AnimationIndex::channelMatches(const Channel &c, const AnimField &f, const FieldPlace &p) const
{
    Q_UNUSED(f);
    if (c.actorClass != p.actorClass)
        return false;
    if (p.actorClass == QLatin1String("CONTAINER")) {
        if (c.actorHandle != p.actorHandle)
            return false;
    } else if (!p.actorName.isEmpty() && c.actorName.compare(p.actorName, Qt::CaseInsensitive) != 0) {
        return false;
    }
    if (p.subKind.isEmpty()) {
        if (!c.subClass.isEmpty())
            return false;
    } else if (p.subKind == QLatin1String("LIGHT")) {
        if (!c.subClass.endsWith(QLatin1String("Light")))
            return false;
    } else if (p.subKind == QLatin1String("FUNCTION")) {
        static const QStringList known = {QStringLiteral("ALPHA"), QStringLiteral("EXPERT"), QStringLiteral("GEOM_PLUGIN"), QStringLiteral("TEXTURE"), QStringLiteral("WINDOW_MASK")};
        if (c.subClass.isEmpty() || known.contains(c.subClass) || c.subClass.endsWith(QLatin1String("Light")))
            return false;
        if (c.subName != p.subName)
            return false;
    } else if (c.subClass != p.subKind) {
        return false;
    }
    if (p.exact)
        return c.name == p.channelName;
    return normalizeChannelName(c.name) == normalizeChannelName(p.channelName);
}

QStringList AnimationIndex::channelsFor(const AnimField &f) const
{
    QStringList out;
    if (!m_model)
        return out;
    const FieldPlace p = placeOf(f);
    if (!p.ok)
        return out;
    for (const QString &h : m_model->channelHandles()) {
        const Channel *c = m_model->channel(h);
        if (c && !c->isSub() && channelMatches(*c, f, p)) // a split channel's X Y Z are its own
            out << h;
    }
    return out;
}

QString AnimationIndex::channelIn(const AnimField &f, const QString &director) const
{
    if (!m_model || director.isEmpty())
        return {};
    for (const QString &h : channelsFor(f))
        if (const Channel *c = m_model->channel(h); c && c->director == director)
            return h;
    return {};
}

FieldStatus AnimationIndex::status(const AnimField &f) const
{
    return status(f, m_active, directorTime(m_active));
}

FieldStatus AnimationIndex::status(const AnimField &f, const QString &director, double directorStageTime) const
{
    FieldStatus s;
    if (!f.valid() || !placeOf(f).ok) {
        s.state = FieldState::NotAnimatable;
        return s;
    }
    if (!m_model)
        return s;
    const QStringList all = channelsFor(f);
    for (const QString &h : all) {
        const Channel *c = m_model->channel(h);
        if (!c)
            continue;
        if (c->director == director && s.channel.isEmpty())
            s.channel = h;
        else if (!s.otherDirectors.contains(c->director))
            s.otherDirectors << c->director;
    }
    if (s.channel.isEmpty()) {
        s.state = all.isEmpty() ? FieldState::NotAnimated : FieldState::AnimatedElsewhere;
        return s;
    }
    const Channel *c = m_model->channel(s.channel);
    s.localTime = directorStageTime - m_model->totalOffset(director) - m_model->actorOffset(c->actorHandle);
    s.state = FieldState::Animated;
    for (int i = 0; i < c->keys.size(); ++i) {
        if (sameTime(c->keys[i].data.time, s.localTime, m_rate)) {
            s.state = FieldState::Keyed;
            s.key = c->keys[i].handle;
            s.keyIndex = i;
            s.keyData = &c->keys[i];
            break;
        }
    }
    return s;
}

QList<double> AnimationIndex::keyTimes(const AnimField &f) const
{
    QList<double> out;
    if (!m_model)
        return out;
    const QString ch = channelIn(f, m_active);
    const Channel *c = m_model->channel(ch);
    if (!c)
        return out;
    const double off = m_model->totalOffset(m_active) + m_model->actorOffset(c->actorHandle);
    for (const Key &k : c->keys)
        out << k.data.time + off;
    return out;
}

} // namespace obc::anim
