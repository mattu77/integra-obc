// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
#include "TlTemplate.h"

#include "ActionCommands.h"
#include "SceneQueries.h"
#include "TemplateFields.h"

#include <QJsonArray>

namespace obc::control::tl {

namespace {
const QString kTreeEx = QStringLiteral("RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1");
} // namespace

QStringList Info::stateNames() const
{
    QStringList out;
    for (const Event &e : events)
        if (e.isStop() && !out.contains(e.name))
            out << e.name;
    return out;
}

QJsonObject Info::toJson() const
{
    QJsonObject o = extra;
    o.insert(QStringLiteral("on"), on);
    o.insert(QStringLiteral("layer"), layer);
    o.insert(QStringLiteral("state"), state);
    o.insert(QStringLiteral("background"), background);
    o.insert(QStringLiteral("master"), master);
    o.insert(QStringLiteral("cancelContinues"), cancelContinues);
    o.insert(QStringLiteral("layers"), QJsonArray::fromStringList(layers));
    QJsonArray ev;
    for (const Event &e : events)
        ev.append(QJsonObject{{QStringLiteral("name"), e.name}, {QStringLiteral("type"), e.type}, {QStringLiteral("time"), e.time}});
    o.insert(QStringLiteral("events"), ev);
    return o;
}

Info Info::fromJson(const QJsonObject &o)
{
    Info i;
    i.extra = o;
    for (const char *k : {"on", "layer", "state", "background", "master", "cancelContinues", "layers", "events"})
        i.extra.remove(QLatin1String(k));
    i.on = o.value(QStringLiteral("on")).toBool();
    i.layer = o.value(QStringLiteral("layer")).toString();
    i.state = o.value(QStringLiteral("state")).toString();
    i.background = o.value(QStringLiteral("background")).toString();
    i.master = o.value(QStringLiteral("master")).toString();
    i.cancelContinues = o.value(QStringLiteral("cancelContinues")).toBool();
    for (const QJsonValue &v : o.value(QStringLiteral("layers")).toArray())
        i.layers << v.toString();
    for (const QJsonValue &v : o.value(QStringLiteral("events")).toArray()) {
        const QJsonObject e = v.toObject();
        i.events << Event{e.value(QStringLiteral("name")).toString(), e.value(QStringLiteral("type")).toString(),
                          e.value(QStringLiteral("time")).toDouble()};
    }
    return i;
}

Info info(const Action &a)
{
    return Info::fromJson(a.data.value(QStringLiteral("tl")).toObject());
}

void setInfo(Action &a, const Info &i)
{
    a.data.insert(QStringLiteral("tl"), i.toJson());
}

void clearInfo(Action &a)
{
    a.data.remove(QStringLiteral("tl"));
}

bool isTlTemplate(const Action &a)
{
    return a.kind() == ActionType::Template && a.data.value(QStringLiteral("tl")).toObject().value(QStringLiteral("on")).toBool();
}

QString masterPath(const QString &objectScene, const QString &background, QString *error)
{
    QString s = objectScene.trimmed();
    if (s.startsWith(QLatin1String("SCENE*")))
        s = s.mid(6);
    while (s.startsWith(u'/'))
        s.remove(0, 1);
    if (s.isEmpty() || s.startsWith(u'<') || s.startsWith(u'#') || !s.contains(u'/')) {
        if (error)
            *error = QStringLiteral("Transition Logic needs the object scene by its path (folder/name) to find its master");
        return {};
    }
    const QString bg = background.trimmed().isEmpty() ? QStringLiteral("default") : background.trimmed();
    return s.section(u'/', 0, -2) + u'/' + bg;
}

QString objectLocation(const QString &scene)
{
    QString s = scene.trimmed();
    if (s.startsWith(QLatin1String("SCENE*")))
        s = s.mid(6);
    if (s.startsWith(u'<'))
        return QStringLiteral("SCENE*") + s;
    while (s.startsWith(u'/'))
        s.remove(0, 1);
    return QStringLiteral("SCENE*/") + s;
}

QString toggleLocation(const QString &layer)
{
    return QStringLiteral("RENDERER*MAIN_LAYER*TREE*$") + layer + QStringLiteral("*FUNCTION*Toggle");
}

QString directorLocation(const QString &layer)
{
    return QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$") + layer;
}

bool canAnimate(const QList<Event> &events, const QString &from, const QString &to)
{
    if (from == to)
        return false;
    for (qsizetype i = 0; i + 1 < events.size(); ++i) {
        const QString &a = events[i].name, &b = events[i + 1].name;
        if ((a == from && b == to) || (a == to && b == from))
            return true;
    }
    return false;
}

QStringList problems(const Info &i)
{
    QStringList out;
    if (!i.on)
        return out;
    if (i.layer.isEmpty())
        out << QStringLiteral("The ControlObject names no layer");
    if (i.state.isEmpty())
        out << QStringLiteral("The ControlObject names no state");
    if (!out.isEmpty())
        return out;
    if (!i.layers.isEmpty() && !i.layers.contains(i.layer)) {
        out << QStringLiteral("The master has no layer \"%1\" (layers: %2)").arg(i.layer, i.layers.join(QStringLiteral(", ")));
        return out;
    }
    if (i.events.isEmpty())
        return out;
    const QStringList states = i.stateNames();
    if (i.state == kOut)
        out << QStringLiteral("The state \"O\" is the out state; an object cannot be taken to it");
    else if (!states.contains(i.state))
        out << QStringLiteral("The layer director \"%1\" has no stop \"%2\" (states: %3)").arg(i.layer, i.state, states.join(QStringLiteral(", ")));
    else {
        if (!states.contains(kOut))
            out << QStringLiteral("The layer director \"%1\" has no out state \"O\"").arg(i.layer);
        else if (!canAnimate(i.events, kOut, i.state))
            out << QStringLiteral("\"O\" and \"%1\" are not neighbours on the layer director: the first take cannot animate").arg(i.state);
    }
    return out;
}

QString summary(const Info &i)
{
    return QStringLiteral("TL · %1 · %2").arg(i.layer.isEmpty() ? QStringLiteral("?") : i.layer, i.state.isEmpty() ? QStringLiteral("?") : i.state);
}

QStringList masterCommands(const QString &master)
{
    return {QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT ") + quoteArg(scenePath(master)), kTreeEx};
}

bool hasFieldSets(const Action &a)
{
    const QHash<QString, QString> values = templateValues(a);
    for (const TemplateField &f : templateFields(a))
        if (values.contains(f.id) && !f.target.isEmpty() && !f.property.isEmpty())
            return true;
    return false;
}

QStringList animateCommands(const QString &layer, const QString &from, const QString &to)
{
    if (from == to)
        return {directorLocation(layer) + QStringLiteral(" SHOW $") + to, toggleLocation(layer) + QStringLiteral("*switch INVOKE")};
    return {directorLocation(layer) + QStringLiteral(" GOTO_TRIO $%1 $%2").arg(from, to)};
}

QStringList takeCommands(const Action &a, const QString &from)
{
    const Info i = info(a);
    QStringList out{toggleLocation(i.layer) + QStringLiteral("*object SET ") + objectLocation(a.str("scene"))};
    if (hasFieldSets(a))
        out << kTreeEx;
    out << animateCommands(i.layer, from, i.state);
    return out;
}

QStringList outCommands(const QString &layer, const QString &from)
{
    // TL§3.2: the empty object first, else the previous one comes back at O.
    return QStringList{toggleLocation(layer) + QStringLiteral("*object SET ")} + animateCommands(layer, from, kOut);
}

QStringList continueCommands(const QString &layer)
{
    return {toggleLocation(layer) + QStringLiteral("*continue INVOKE")};
}

QStringList updateCommands(const Action &a, QString *error)
{
    if (!hasFieldSets(a)) {
        if (error)
            *error = QStringLiteral("no field values");
        return {};
    }
    return {kTreeEx};
}

QString treeRead()
{
    return kTreeEx;
}

QStringList resetCommands(const QString &treeReply, QStringList *layers)
{
    QStringList out;
    for (const TreeNode &t : parseTree(treeReply))
        if (t.functions.contains(QLatin1String("Toggle"))) {
            out << t.handle + QStringLiteral("*FUNCTION*Toggle*reset INVOKE") << directorLocation(t.name) + QStringLiteral(" SHOW $O");
            if (layers)
                *layers << t.name;
        }
    return out;
}

QString sideHandle(const QString &treeReply, const QString &layer, const QString &side)
{
    const QList<TreeNode> nodes = parseTree(treeReply);
    const TreeNode *toggle = nullptr;
    for (const TreeNode &t : nodes)
        if (t.name == layer && t.functions.contains(QLatin1String("Toggle"))) {
            toggle = &t;
            break;
        }
    if (!toggle)
        for (const TreeNode &t : nodes)
            if (t.name == layer) {
                toggle = &t;
                break;
            }
    if (!toggle)
        return {};
    const QString prefix = toggle->path + u'/';
    for (const TreeNode &t : nodes)
        if (t.path.startsWith(prefix) && t.depth == toggle->depth + 2 && t.name == side)
            return t.handle;
    return {};
}

QString copyTreeRead(const QString &side)
{
    return side + QStringLiteral("*SUBSCENE*TREE GET");
}

QStringList fieldSets(const Action &a, const QString &copyTreeReply, QString *error)
{
    const QList<TreeNode> nodes = parseTree(copyTreeReply);
    const QHash<QString, QString> values = templateValues(a);
    QStringList out;
    for (const TemplateField &f : templateFields(a)) {
        if (!values.contains(f.id) || f.target.isEmpty() || f.property.isEmpty())
            continue;
        QString handle;
        for (const TreeNode &t : nodes)
            if (t.names == f.target) {
                handle = t.handle;
                break;
            }
        if (handle.isEmpty()) {
            if (error)
                *error = QStringLiteral("the loaded object has no container %1 for the field %2").arg(containerPathText(f.target), f.id);
            return {};
        }
        const QString v = values.value(f.id);
        out << handle + u'*' + f.property + QStringLiteral(" SET") + (v.isEmpty() ? QString() : u' ' + v);
    }
    return out;
}

void Steps::step(const QString &command, const QString &reply, QStringList *next, QString *error)
{
    if (command == kTreeEx) {
        if (resetPending) {
            resetPending = false;
            *next = resetCommands(reply, &layersFound);
            if (!layer.isEmpty() && !layersFound.contains(layer))
                *error = QStringLiteral("the master has no Transition Logic layer \"%1\"").arg(layer);
            return;
        }
        const QString h = sideHandle(reply, layer, side);
        if (h.isEmpty()) {
            *error = QStringLiteral("layer \"%1\" has no \"%2\" object").arg(layer, side);
            return;
        }
        *next = {copyTreeRead(h)};
        return;
    }
    if (command.endsWith(QLatin1String("*SUBSCENE*TREE GET")))
        *next = fieldSets(action, reply, error);
}

} // namespace obc::control::tl
