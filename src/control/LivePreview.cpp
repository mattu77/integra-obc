#include "LivePreview.h"

#include "TlTemplate.h"

#include "TemplateFields.h"
#include "TileFields.h"

#include <QJsonArray>
#include <QTimer>

#include <memory>

namespace obc::control {

namespace {
const char *const kAxes[3] = {"position", "rotation", "scaling"};

QString layerFrom(const Action &a)
{
    return layerOf(a);
}

// `x y z` → [x, y, z] (missing / unreadable → `def`).
QJsonArray vector3(const QString &reply, double def)
{
    const QStringList parts = reply.split(u' ', Qt::SkipEmptyParts);
    QJsonArray arr;
    for (int k = 0; k < 3; ++k) {
        bool ok = false;
        const double v = k < parts.size() ? parts.at(k).toDouble(&ok) : def;
        arr.append(ok ? v : def);
    }
    return arr;
}

// The `<C>` of a container action ("" when it has none or cannot be addressed).
QString location(const Action &a)
{
    // Names that cannot be addressed (as commandsFor() refuses them).
    const QStringList names = containerNames(a);
    for (const QString &n : names)
        for (const QChar c : n)
            if (c.isSpace() || c == u'$' || c == u'*' || c == u'"')
                return {};
    return containerLocation(layerFrom(a), names);
}

// The scene a live edit expects on the layer ("" = do not check).
QString expectedScene(const Action &a)
{
    const QString s = scenePath(a.str("scene"));
    // A uuid or a handle cannot be compared with the layer's location path.
    if (s.isEmpty() || !s.startsWith(QLatin1String("SCENE*")) || s.contains(u'<'))
        return {};
    return s;
}

QString unquoted(const QString &s)
{
    QString t = s.trimmed();
    if (t.size() >= 2 && t.startsWith(u'"') && t.endsWith(u'"'))
        t = t.mid(1, t.size() - 2);
    return t;
}
} // namespace

bool isLiveType(ActionType t)
{
    switch (t) {
    case ActionType::Visibility:
    case ActionType::Transformation:
    case ActionType::Text:
    case ActionType::Image:
    case ActionType::Alpha:
    case ActionType::Omo:
    case ActionType::Camera:
    case ActionType::Template:
        return true;
    default:
        return false;
    }
}

Verb liveVerb(const Action &a)
{
    return a.kind() == ActionType::Visibility || a.kind() == ActionType::Camera ? Verb::Execute : Verb::Update;
}

QStringList liveCommands(const Action &a, QString *error)
{
    if (!isLiveType(a.kind())) {
        if (error)
            *error = QStringLiteral("not shown on the renderer");
        return {};
    }
    if (a.kind() == ActionType::Visibility && a.str("mode", QStringLiteral("on")) == QLatin1String("toggle")) {
        if (error)
            *error = QStringLiteral("Toggle is not shown while editing");
        return {};
    }
    return commandsFor(a, liveVerb(a), error);
}

QJsonObject liveValues(const Action &a)
{
    QJsonObject o;
    o.insert(QStringLiteral("target"), liveTarget(a));
    for (const char *k : {"mode", "text", "image", "alpha", "value", "camera", "position", "rotation", "scaling",
                          "usePosition", "useRotation", "useScaling", "values"})
        if (a.data.contains(QLatin1String(k)))
            o.insert(QLatin1String(k), a.data.value(QLatin1String(k)));
    if (a.kind() == ActionType::Template)
        o.insert(QStringLiteral("fields"), a.data.value(QStringLiteral("fields")));
    return o;
}

QString liveTarget(const Action &a)
{
    QStringList parts{a.type, layerFrom(a)};
    if (a.kind() == ActionType::Template)
        parts << scenePath(a.str("scene")) << containerPathText(containerNames(a, "controlObject"));
    else if (usesContainer(a.kind()))
        parts << scenePath(a.str("scene")) << containerPathText(containerNames(a));
    return parts.join(u'|');
}

QStringList sceneValueQuery(const Action &a)
{
    if (a.kind() == ActionType::Camera)
        return {QStringLiteral("RENDERER*") + layerFrom(a) + QStringLiteral("*CURRENT_CAMERA GET")};
    const QString c = location(a);
    if (c.isEmpty())
        return {};
    switch (a.kind()) {
    case ActionType::Visibility:
        return {c + QStringLiteral("*ACTIVE GET")};
    case ActionType::Transformation:
        return {c + QStringLiteral("*TRANSFORMATION*POSITION GET"), c + QStringLiteral("*TRANSFORMATION*ROTATION GET"),
                c + QStringLiteral("*TRANSFORMATION*SCALING GET")};
    case ActionType::Text:
        return {c + QStringLiteral("*GEOM*OBJECT_TYPE GET")};
    case ActionType::Image:
        return {c + QStringLiteral("*TEXTURE*IMAGE GET")};
    case ActionType::Alpha:
        return {c + QStringLiteral("*ALPHA*ALPHA GET")};
    case ActionType::Omo:
        return {c + QStringLiteral("*FUNCTION*Omo*vis_con GET")};
    default:
        return {};
    }
}

int sceneValueCount(const Action &a)
{
    const QStringList q = sceneValueQuery(a);
    return int(q.size()); // Text: one OBJECT_TYPE → one text GET
}

bool sceneValueReply(const Action &a, const QString &command, const QString &reply, QJsonObject *defaults, QStringList *next)
{
    const QString r = reply;
    switch (a.kind()) {
    case ActionType::Visibility:
        if (command.endsWith(QLatin1String("*ACTIVE GET"))) {
            defaults->insert(QStringLiteral("active"), r.trimmed() != QLatin1String("0"));
            return true;
        }
        break;
    case ActionType::Transformation:
        for (int i = 0; i < 3; ++i)
            if (command.endsWith(QStringLiteral("*TRANSFORMATION*%1 GET").arg(QString::fromLatin1(kAxes[i]).toUpper()))) {
                defaults->insert(QLatin1String(kAxes[i]), vector3(r, i == 2 ? 1 : 0));
                return true;
            }
        break;
    case ActionType::Text:
        if (command.endsWith(QLatin1String("*GEOM*OBJECT_TYPE GET"))) {
            const QString geom = command.chopped(int(qstrlen("*OBJECT_TYPE GET")));
            const QString type = r.trimmed();
            defaults->insert(QStringLiteral("textForm"), type == QLatin1String("FusionText") ? QStringLiteral("v4") : QStringLiteral("classic"));
            if (!type.isEmpty() && next)
                *next << geom + (type == QLatin1String("FusionText") ? QStringLiteral("*UTF8_TEXT GET") : QStringLiteral("*TEXT GET"));
            return type.isEmpty(); // no text geometry: nothing more to read
        }
        if (command.endsWith(QLatin1String("*GEOM*UTF8_TEXT GET"))) {
            defaults->insert(QStringLiteral("text"), r);
            return true;
        }
        if (command.endsWith(QLatin1String("*GEOM*TEXT GET"))) {
            // A classic text answers with a closing line break (X-24) that SET does not take.
            QString t = r;
            if (t.endsWith(u'\n'))
                t.chop(1);
            defaults->insert(QStringLiteral("text"), t);
            return true;
        }
        break;
    case ActionType::Image:
        if (command.endsWith(QLatin1String("*TEXTURE*IMAGE GET"))) {
            defaults->insert(QStringLiteral("image"), unquoted(r));
            return true;
        }
        break;
    case ActionType::Alpha:
        if (command.endsWith(QLatin1String("*ALPHA*ALPHA GET"))) {
            defaults->insert(QStringLiteral("alpha"), r.trimmed().toDouble());
            return true;
        }
        break;
    case ActionType::Omo:
        if (command.endsWith(QLatin1String("*FUNCTION*Omo*vis_con GET"))) {
            defaults->insert(QStringLiteral("value"), int(r.trimmed().toDouble()));
            return true;
        }
        break;
    case ActionType::Camera:
        if (command.endsWith(QLatin1String("*CURRENT_CAMERA GET"))) {
            defaults->insert(QStringLiteral("camera"), int(r.trimmed().toDouble()));
            return true;
        }
        break;
    default:
        break;
    }
    return false;
}

bool hasSceneDefaults(const Action &a)
{
    const QJsonObject d = a.data.value(QStringLiteral("sceneDefaults")).toObject();
    return !d.isEmpty() && d.value(QStringLiteral("target")).toString() == liveTarget(a);
}

bool applySceneDefaults(Action &a)
{
    if (!hasSceneDefaults(a))
        return false;
    const QJsonObject d = a.data.value(QStringLiteral("sceneDefaults")).toObject();
    switch (a.kind()) {
    case ActionType::Visibility:
        if (!d.contains(QStringLiteral("active")))
            return false;
        a.setStr("mode", d.value(QStringLiteral("active")).toBool() ? QStringLiteral("on") : QStringLiteral("off"));
        return true;
    case ActionType::Template: {
        const QJsonObject v = d.value(QStringLiteral("values")).toObject();
        QJsonObject values = a.data.value(QStringLiteral("values")).toObject();
        for (const TemplateField &f : templateFields(a))
            if (v.contains(f.id))
                values.insert(f.id, v.value(f.id));
        a.data.insert(QStringLiteral("values"), values);
        return true;
    }
    default:
        break;
    }
    bool any = false;
    for (const char *k : {"position", "rotation", "scaling", "text", "image", "alpha", "value", "camera"})
        if (d.contains(QLatin1String(k))) {
            a.data.insert(QLatin1String(k), d.value(QLatin1String(k)));
            any = true;
        }
    return any;
}

void setTemplateDefaults(Action &a, const QHash<QString, QString> &values)
{
    QJsonObject v;
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        v.insert(it.key(), it.value());
    a.data.insert(QStringLiteral("sceneDefaults"), QJsonObject{{QStringLiteral("target"), liveTarget(a)}, {QStringLiteral("values"), v}});
}

// --- LivePreview -------------------------------------------------------------------------------

LivePreview::LivePreview(EnginePool *pool, QObject *parent)
    : QObject(parent)
    , m_pool(pool)
{
}

void LivePreview::setEnabled(bool on)
{
    m_enabled = on;
    if (!on) {
        for (Pending &p : m_pending)
            delete p.timer;
        m_pending.clear();
    }
}

QString LivePreview::channel() const
{
    if (!m_pool)
        return {};
    const EngineSetup &s = m_pool->setup();
    if (const ChannelDef *p = s.preview())
        return p->name;
    if (const ChannelDef *p = s.program())
        return p->name;
    return {};
}

void LivePreview::edited(const Action &before, const Action &after)
{
    if (!m_enabled)
        return;
    walk(before, after);
}

void LivePreview::walk(const Action &before, const Action &after)
{
    if (after.kind() == ActionType::Group) {
        for (const Action &c : after.children) {
            const Action *old = nullptr;
            for (const Action &o : before.children)
                if (o.id == c.id)
                    old = &o;
            if (old)
                walk(*old, c);
        }
        return;
    }
    if (!isLiveType(after.kind()) || before.id != after.id || tl::isTlTemplate(after)) // CT§12.2: no live edits for TL
        return;
    if (liveTarget(before) != liveTarget(after)) {
        // A new container (layer, scene, type): read its values only; nothing changes yet.
        if (!hasSceneDefaults(after) && after.kind() != ActionType::Template)
            schedule(after, false);
        return;
    }
    if (liveValues(before) != liveValues(after))
        schedule(after, true);
}

void LivePreview::send(const Action &a)
{
    if (m_enabled && isLiveType(a.kind()) && !tl::isTlTemplate(a))
        schedule(a, true);
}

void LivePreview::schedule(const Action &a, bool send)
{
    Pending &p = m_pending[a.id];
    p.action = a;
    p.send = p.send || send;
    if (!p.timer) {
        p.timer = new QTimer(this);
        p.timer->setSingleShot(true);
        const QString id = a.id;
        connect(p.timer, &QTimer::timeout, this, [this, id] { fire(id); });
    }
    p.timer->start(m_delayMs);
}

void LivePreview::fire(const QString &id)
{
    if (!m_pending.contains(id))
        return;
    Pending p = m_pending.take(id);
    p.timer->deleteLater();
    if (!m_enabled || !m_pool)
        return;
    const Action a = p.action;
    const bool capture = !hasSceneDefaults(a) && a.kind() != ActionType::Template;
    QStringList commands;
    QString why;
    const QString expected = expectedScene(a);
    const QString layer = QStringLiteral("RENDERER*") + layerFrom(a);
    const QString check = layer + QStringLiteral(" GET_OBJECT_LOCATION_PATH");
    if (!expected.isEmpty())
        commands << check;
    const QStringList query = capture ? sceneValueQuery(a) : QStringList();
    commands << query;
    QStringList sends;
    if (p.send) {
        sends = liveCommands(a, &why);
        if (sends.isEmpty()) {
            emit status(id, why.isEmpty() ? QString() : QStringLiteral("Not shown on the renderer: %1").arg(why));
            if (query.isEmpty())
                return;
        }
    }
    commands << sends;
    if (commands.isEmpty() || (commands.size() == 1 && !expected.isEmpty()))
        return;
    const ChannelDef *ch = m_pool->setup().channel(channel());
    QList<EngineConnection *> targets;
    if (ch)
        for (const QString &eid : ch->engines) {
            const EngineDef *e = m_pool->setup().engine(eid);
            if (e && e->enabled)
                if (EngineConnection *c = m_pool->connection(eid))
                    targets << c;
        }
    if (targets.isEmpty()) {
        emit status(id, QStringLiteral("No renderer to show the edits on (set a Preview or Program channel)"));
        return;
    }
    const QString name = a.name + QStringLiteral(" (edit)");
    const Verb verb = liveVerb(a);
    const QString layerName = layerFrom(a).section(u'_', 0, 0).toLower();
    const QPointer<LivePreview> self(this);
    bool first = true;
    for (EngineConnection *c : std::as_const(targets)) {
        struct State
        {
            int remaining = 0;
            QJsonObject defaults;
            bool notOnLayer = false;
        };
        auto st = std::make_shared<State>();
        st->remaining = query.size();
        const QString engine = c->def().name;
        const bool report = first; // the first renderer's outcome is the editor's hint
        first = false;
        c->enqueue(
            commands,
            [self, name, engine](const QString &command, const QString &reply, bool error) {
                if (self)
                    emit self->logged(LogEntry{QDateTime::currentDateTime(), name, engine, command, reply, error, {}});
            },
            [self, st, a, id, report, layerName, engine](bool ok, const QString &error) {
                if (!self)
                    return;
                if (report && st->remaining == 0 && !st->defaults.isEmpty()) {
                    QJsonObject d = st->defaults;
                    d.insert(QStringLiteral("target"), liveTarget(a));
                    emit self->defaultsRead(id, d);
                }
                if (report) {
                    QString text;
                    if (st->notOnLayer)
                        text = QStringLiteral("The scene is not on the %1 layer of %2: load the scene to see edits.").arg(layerName, engine);
                    else if (!ok && error.contains(QLatin1String("at location <") + layerName.toUpper() + QLatin1String("_LAYER>")))
                        text = QStringLiteral("Nothing is on the %1 layer of %2: load the scene to see edits.").arg(layerName, engine);
                    else if (!ok)
                        text = QStringLiteral("%1: %2").arg(engine, error);
                    emit self->status(id, text);
                    emit self->done(id, ok);
                }
            },
            [st, a, verb, check, expected](const QString &command, const QString &reply, QStringList *next, QString *error) {
                if (command == check && !expected.isEmpty()) {
                    if (unquoted(reply) != expected) {
                        st->notOnLayer = true;
                        *error = QStringLiteral("the scene is not on the layer");
                    }
                    return;
                }
                if (st->remaining > 0) {
                    if (sceneValueReply(a, command, reply, &st->defaults, next))
                        --st->remaining;
                    return;
                }
                const FollowUp f = followUp(a, verb, command, reply);
                *next = f.commands;
                *error = f.error;
            });
    }
}

} // namespace obc::control
