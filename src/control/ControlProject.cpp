#include "ControlProject.h"

#include "ControlLayout.h"

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

namespace obc::control {

namespace {
const char *const kKnownActionKeys[] = {"id", "name", "type", "colour", "delay", "shortcut", "tooltip", "channel", "data", "layout", "titleSize", "link"};
const char *const kLayoutKeys[] = {"col", "row", "cols", "rows"};
constexpr int kMaxCells = 64; // a block's width / height in cells

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString defaultColour(ActionType t)
{
    switch (t) {
    case ActionType::SceneLoader: return QStringLiteral("#2f6fb3");
    case ActionType::Director: return QStringLiteral("#3d8b5a");
    case ActionType::Command: return QStringLiteral("#6b5b95");
    case ActionType::Group: return QStringLiteral("#a06a2c");
    case ActionType::Visibility: return QStringLiteral("#3b7f8c");
    case ActionType::Transformation: return QStringLiteral("#7a6a2f");
    case ActionType::Text: return QStringLiteral("#8c4a6b");
    case ActionType::Image: return QStringLiteral("#4f6f2f");
    case ActionType::Alpha: return QStringLiteral("#5f5f8c");
    case ActionType::Omo: return QStringLiteral("#2f7a6a");
    case ActionType::Camera: return QStringLiteral("#6a4f2f");
    case ActionType::Template: return QStringLiteral("#2f4f8c");
    case ActionType::SceneOut: return QStringLiteral("#7a3d4f");
    case ActionType::Cleanup: return QStringLiteral("#8c3b2f");
    case ActionType::TlInit: return QStringLiteral("#2f6f8c");
    case ActionType::Unknown: break;
    }
    return QStringLiteral("#55585c");
}
} // namespace

QString typeWord(ActionType t)
{
    switch (t) {
    case ActionType::Command: return QStringLiteral("command");
    case ActionType::SceneLoader: return QStringLiteral("sceneLoader");
    case ActionType::Director: return QStringLiteral("director");
    case ActionType::Group: return QStringLiteral("group");
    case ActionType::Visibility: return QStringLiteral("visibility");
    case ActionType::Transformation: return QStringLiteral("transformation");
    case ActionType::Text: return QStringLiteral("text");
    case ActionType::Image: return QStringLiteral("image");
    case ActionType::Alpha: return QStringLiteral("alpha");
    case ActionType::Omo: return QStringLiteral("omo");
    case ActionType::Camera: return QStringLiteral("camera");
    case ActionType::Template: return QStringLiteral("template");
    case ActionType::SceneOut: return QStringLiteral("sceneOut");
    case ActionType::Cleanup: return QStringLiteral("cleanupRenderer");
    case ActionType::TlInit: return QStringLiteral("tlInit");
    case ActionType::Unknown: break;
    }
    return {};
}

QList<ActionType> actionTypes()
{
    return {ActionType::SceneLoader, ActionType::SceneOut, ActionType::Template, ActionType::Director,
            ActionType::Visibility, ActionType::Transformation, ActionType::Text, ActionType::Image,
            ActionType::Alpha, ActionType::Omo, ActionType::Camera, ActionType::Cleanup,
            ActionType::TlInit, ActionType::Command, ActionType::Group};
}

bool usesContainer(ActionType t)
{
    switch (t) {
    case ActionType::Visibility:
    case ActionType::Transformation:
    case ActionType::Text:
    case ActionType::Image:
    case ActionType::Alpha:
    case ActionType::Omo:
        return true;
    default:
        return false;
    }
}

ActionType typeFromWord(const QString &w)
{
    for (ActionType t : actionTypes())
        if (w == typeWord(t))
            return t;
    return ActionType::Unknown;
}

QString typeTitle(ActionType t)
{
    switch (t) {
    case ActionType::Command: return QStringLiteral("Command");
    case ActionType::SceneLoader: return QStringLiteral("Scene Loader");
    case ActionType::Director: return QStringLiteral("Director");
    case ActionType::Group: return QStringLiteral("Action Group");
    case ActionType::Visibility: return QStringLiteral("Visibility");
    case ActionType::Transformation: return QStringLiteral("Transformation");
    case ActionType::Text: return QStringLiteral("Text");
    case ActionType::Image: return QStringLiteral("Image");
    case ActionType::Alpha: return QStringLiteral("Alpha");
    case ActionType::Omo: return QStringLiteral("Omo");
    case ActionType::Camera: return QStringLiteral("Camera");
    case ActionType::Template: return QStringLiteral("Template");
    case ActionType::SceneOut: return QStringLiteral("Scene Out");
    case ActionType::Cleanup: return QStringLiteral("Cleanup Renderer");
    case ActionType::TlInit: return QStringLiteral("Initialize Transition Logic");
    case ActionType::Unknown: break;
    }
    return QStringLiteral("Unsupported");
}

QString verbName(Verb v)
{
    switch (v) {
    case Verb::Execute: return QStringLiteral("Execute");
    case Verb::Continue: return QStringLiteral("Continue");
    case Verb::Update: return QStringLiteral("Update");
    case Verb::Out: return QStringLiteral("Out");
    case Verb::Preview: return QStringLiteral("Preview");
    }
    return {};
}

QStringList layerWords()
{
    return {QStringLiteral("FRONT_LAYER"), QStringLiteral("MAIN_LAYER"), QStringLiteral("BACK_LAYER")};
}

QStringList directorOps()
{
    return {QStringLiteral("START"), QStringLiteral("CONTINUE"), QStringLiteral("STOP"), QStringLiteral("START REVERSE"),
            QStringLiteral("CONTINUE REVERSE"), QStringLiteral("GOTO"), QStringLiteral("SHOW")};
}

QStringList templateOps()
{
    return {QString(), QStringLiteral("START"), QStringLiteral("CONTINUE"), QStringLiteral("STOP"),
            QStringLiteral("START REVERSE"), QStringLiteral("CONTINUE REVERSE")};
}

// --- Action ------------------------------------------------------------------------------------

QString Action::str(const char *key, const QString &def) const
{
    const QJsonValue v = data.value(QLatin1String(key));
    return v.isString() ? v.toString() : def;
}

bool Action::flag(const char *key, bool def) const
{
    const QJsonValue v = data.value(QLatin1String(key));
    return v.isBool() ? v.toBool() : def;
}

double Action::number(const char *key, double def) const
{
    const QJsonValue v = data.value(QLatin1String(key));
    return v.isDouble() ? v.toDouble() : def;
}

Action Action::create(ActionType t, const QString &name)
{
    Action a;
    a.id = newId();
    a.type = typeWord(t);
    a.name = name.isEmpty() ? typeTitle(t) : name;
    a.colour = defaultColour(t);
    switch (t) {
    case ActionType::Command:
        a.setStr("commands", QString());
        break;
    case ActionType::SceneLoader:
        a.setStr("scene", QString());
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.setStr("mode", QStringLiteral("take"));
        a.setFlag("resetStage", false);
        break;
    case ActionType::Director:
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.setStr("director", QString());
        a.setStr("op", QStringLiteral("START"));
        break;
    case ActionType::Visibility:
        a.data.insert(QStringLiteral("container"), QJsonArray());
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.setStr("mode", QStringLiteral("on"));
        break;
    case ActionType::Transformation:
        a.data.insert(QStringLiteral("container"), QJsonArray());
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.data.insert(QStringLiteral("position"), QJsonArray{0, 0, 0});
        a.data.insert(QStringLiteral("rotation"), QJsonArray{0, 0, 0});
        a.data.insert(QStringLiteral("scaling"), QJsonArray{1, 1, 1});
        a.setFlag("usePosition", true);
        a.setFlag("useRotation", false);
        a.setFlag("useScaling", false);
        break;
    case ActionType::Text:
        a.data.insert(QStringLiteral("container"), QJsonArray());
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.setStr("text", QString());
        break;
    case ActionType::Image:
        a.data.insert(QStringLiteral("container"), QJsonArray());
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.setStr("image", QString());
        break;
    case ActionType::Alpha:
        a.data.insert(QStringLiteral("container"), QJsonArray());
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.setNumber("alpha", 100);
        break;
    case ActionType::Omo:
        a.data.insert(QStringLiteral("container"), QJsonArray());
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.setNumber("value", 0);
        break;
    case ActionType::Camera:
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.setNumber("camera", 1);
        break;
    case ActionType::Template:
        a.setStr("scene", QString());
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.data.insert(QStringLiteral("controlObject"), QJsonArray());
        a.data.insert(QStringLiteral("fields"), QJsonArray());
        a.data.insert(QStringLiteral("values"), QJsonObject());
        a.setFlag("loadScene", true);
        a.setStr("director", QString());
        a.setStr("execOp", QStringLiteral("START"));
        a.setStr("contOp", QStringLiteral("CONTINUE"));
        break;
    case ActionType::SceneOut:
        a.setStr("layer", QStringLiteral("MAIN_LAYER"));
        a.setFlag("allLayers", false);
        break;
    case ActionType::TlInit:
        a.setStr("scene", QString()); // the master scene (CT§12.2)
        break;
    case ActionType::Cleanup:
    case ActionType::Group:
    case ActionType::Unknown:
        break;
    }
    return a;
}

Action Action::duplicate() const
{
    Action a = *this;
    a.id = newId();
    a.link.clear();
    for (Action &c : a.children)
        c = c.duplicate();
    return a;
}

QJsonObject Action::toJson() const
{
    QJsonObject o = extra;
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("name"), name);
    o.insert(QStringLiteral("type"), type);
    o.insert(QStringLiteral("colour"), colour);
    o.insert(QStringLiteral("delay"), delayMs);
    o.insert(QStringLiteral("shortcut"), shortcut);
    o.insert(QStringLiteral("tooltip"), tooltip);
    o.insert(QStringLiteral("channel"), channel);
    if (!titleSize.isEmpty())
        o.insert(QStringLiteral("titleSize"), titleSize);
    if (!link.isEmpty())
        o.insert(QStringLiteral("link"), link);
    QJsonObject d = data;
    if (kind() == ActionType::Group) {
        QJsonArray kids;
        for (const Action &c : children)
            kids.append(c.toJson());
        d.insert(QStringLiteral("children"), kids);
    }
    o.insert(QStringLiteral("data"), d);
    if (placed) {
        QJsonObject l = layoutExtra;
        l.insert(QStringLiteral("col"), layout.col);
        l.insert(QStringLiteral("row"), layout.row);
        l.insert(QStringLiteral("cols"), layout.cols);
        l.insert(QStringLiteral("rows"), layout.rows);
        o.insert(QStringLiteral("layout"), l);
    }
    return o;
}

Action Action::fromJson(const QJsonObject &o)
{
    Action a;
    a.extra = o;
    for (const char *k : kKnownActionKeys)
        a.extra.remove(QLatin1String(k));
    a.id = o.value(QStringLiteral("id")).toString();
    if (a.id.isEmpty())
        a.id = newId();
    a.name = o.value(QStringLiteral("name")).toString();
    a.type = o.value(QStringLiteral("type")).toString();
    a.colour = o.value(QStringLiteral("colour")).toString();
    a.delayMs = qMax(0, o.value(QStringLiteral("delay")).toInt());
    a.shortcut = o.value(QStringLiteral("shortcut")).toString();
    a.tooltip = o.value(QStringLiteral("tooltip")).toString();
    a.channel = o.value(QStringLiteral("channel")).toString();
    a.titleSize = o.value(QStringLiteral("titleSize")).toString();
    if (a.titleSize == QLatin1String("normal"))
        a.titleSize.clear();
    a.link = o.value(QStringLiteral("link")).toString();
    a.data = o.value(QStringLiteral("data")).toObject();
    const QJsonObject l = o.value(QStringLiteral("layout")).toObject();
    a.layoutExtra = l;
    for (const char *k : kLayoutKeys)
        a.layoutExtra.remove(QLatin1String(k));
    a.layout.cols = qBound(1, l.value(QStringLiteral("cols")).toInt(1), kMaxCells);
    a.layout.rows = qBound(1, l.value(QStringLiteral("rows")).toInt(1), kMaxCells);
    // A cell is col and row both given (not negative); else it is placed on load (migration).
    const QJsonValue col = l.value(QStringLiteral("col")), row = l.value(QStringLiteral("row"));
    if (col.isDouble() && row.isDouble() && col.toInt(-1) >= 0 && row.toInt(-1) >= 0) {
        a.placed = true;
        a.layout.col = col.toInt();
        a.layout.row = row.toInt();
    }
    if (a.kind() == ActionType::Group) {
        const QJsonArray kids = a.data.value(QStringLiteral("children")).toArray();
        a.data.remove(QStringLiteral("children"));
        for (const QJsonValue &k : kids)
            a.children.append(Action::fromJson(k.toObject()));
    }
    return a;
}

// --- Tab, Project ------------------------------------------------------------------------------

QJsonObject Tab::toJson() const
{
    QJsonObject o = extra;
    o.insert(QStringLiteral("name"), name);
    QJsonArray list;
    for (const Action &a : actions)
        list.append(a.toJson());
    o.insert(QStringLiteral("actions"), list);
    return o;
}

Tab Tab::fromJson(const QJsonObject &o)
{
    Tab t;
    t.extra = o;
    t.extra.remove(QStringLiteral("name"));
    t.extra.remove(QStringLiteral("actions"));
    t.name = o.value(QStringLiteral("name")).toString();
    for (const QJsonValue &v : o.value(QStringLiteral("actions")).toArray())
        t.actions.append(Action::fromJson(v.toObject()));
    return t;
}

QByteArray Project::toJson() const
{
    QJsonObject o = extra;
    o.insert(QStringLiteral("format"), QLatin1String(kFormat));
    // A newer file keeps its version: what it holds beyond v1 was kept verbatim.
    o.insert(QStringLiteral("version"), qMax(fileVersion, kVersion));
    QJsonArray list;
    for (Tab t : tabs) {
        // Every action is written with its cell (one not placed yet gets the one the window would give it).
        layout::tidy(t.actions);
        layout::sortReading(t.actions);
        list.append(t.toJson());
    }
    o.insert(QStringLiteral("tabs"), list);
    if (!playlists.isEmpty()) {
        QJsonArray pl;
        for (const Playlist &x : playlists)
            pl.append(x.toJson());
        o.insert(QStringLiteral("playlists"), pl);
    }
    o.insert(QStringLiteral("settings"), settings);
    return QJsonDocument(o).toJson(QJsonDocument::Indented);
}

bool Project::fromJson(const QByteArray &bytes, QString *error)
{
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &pe);
    if (!doc.isObject()) {
        if (error)
            *error = pe.error != QJsonParseError::NoError ? pe.errorString() : QStringLiteral("not a JSON object");
        return false;
    }
    const QJsonObject o = doc.object();
    if (o.value(QStringLiteral("format")).toString() != QLatin1String(kFormat)) {
        if (error)
            *error = QStringLiteral("not an OBC Control project");
        return false;
    }
    Project p;
    p.extra = o;
    for (const char *k : {"format", "version", "tabs", "settings", "playlists"})
        p.extra.remove(QLatin1String(k));
    for (const QJsonValue &v : o.value(QStringLiteral("playlists")).toArray())
        p.playlists.append(Playlist::fromJson(v.toObject()));
    p.fileVersion = o.value(QStringLiteral("version")).toInt(kVersion);
    for (const QJsonValue &v : o.value(QStringLiteral("tabs")).toArray())
        p.tabs.append(Tab::fromJson(v.toObject()));
    p.settings = o.value(QStringLiteral("settings")).toObject();
    // CT§9 layout: a file without cells (C1, C1.1) gets reading-order cells from its old order.
    for (Tab &t : p.tabs) {
        layout::tidy(t.actions);
        layout::sortReading(t.actions);
    }
    if (p.tabs.isEmpty())
        p.tabs.append(Tab{QStringLiteral("Actions"), {}, {}});
    // Notes C3b: copies that disagree take the first one's data; a lone copy is unlinked.
    links::normalise(p);
    *this = p;
    return true;
}

bool Project::save(const QString &path, QString *error) const
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(toJson()) < 0 || !f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

bool Project::load(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return fromJson(f.readAll(), error);
}

namespace {
template<typename A>
A *findIn(QList<Action> &list, const QString &id)
{
    for (Action &a : list) {
        if (a.id == id)
            return &a;
        if (A *c = findIn<A>(a.children, id))
            return c;
    }
    return nullptr;
}
} // namespace

Action *Project::find(const QString &id)
{
    for (Tab &t : tabs)
        if (Action *a = findIn<Action>(t.actions, id))
            return a;
    return nullptr;
}

const Action *Project::find(const QString &id) const
{
    return const_cast<Project *>(this)->find(id);
}

const Action *Project::topLevelOf(const QString &id) const
{
    for (const Tab &t : tabs)
        for (const Action &a : t.actions)
            if (a.id == id || findIn<Action>(const_cast<Action &>(a).children, id))
                return &a;
    return nullptr;
}

const Action *Project::findByName(const QString &name) const
{
    for (const Tab &t : tabs)
        for (const Action &a : t.actions)
            if (a.name == name)
                return &a;
    return nullptr;
}

QList<const Action *> Project::allActions() const
{
    QList<const Action *> out;
    for (const Tab &t : tabs)
        for (const Action &a : t.actions)
            out.append(&a);
    return out;
}

// --- linked actions (notes C3b) ----------------------------------------------------------------

namespace links {

namespace {
const QLatin1String kTileFields("tileFields");

QJsonObject sharedData(const Action &a)
{
    QJsonObject d = a.data;
    d.remove(kTileFields);
    return d;
}

void collect(QList<Action> &list, QList<Action *> *out)
{
    for (Action &a : list) {
        out->append(&a);
        collect(a.children, out);
    }
}

QList<Action *> everyAction(Project &p)
{
    QList<Action *> out;
    for (Tab &t : p.tabs)
        collect(t.actions, &out);
    return out;
}

void collectConst(const Action &a, QHash<QString, const Action *> *out)
{
    out->insert(a.id, &a);
    for (const Action &c : a.children)
        collectConst(c, out);
}
} // namespace

bool canLink(const Action &a)
{
    return a.kind() != ActionType::Group;
}

void copyShared(Action &dst, const Action &src)
{
    dst.name = src.name;
    dst.type = src.type;
    dst.colour = src.colour;
    dst.delayMs = src.delayMs;
    dst.channel = src.channel;
    dst.tooltip = src.tooltip;
    QJsonObject d = sharedData(src);
    if (dst.data.contains(kTileFields))
        d.insert(kTileFields, dst.data.value(kTileFields));
    dst.data = d;
}

bool sameShared(const Action &a, const Action &b)
{
    return a.name == b.name && a.type == b.type && a.colour == b.colour && a.delayMs == b.delayMs && a.channel == b.channel
        && a.tooltip == b.tooltip && sharedData(a) == sharedData(b);
}

Action makeLinkedCopy(Action &original)
{
    if (original.link.isEmpty())
        original.link = newId();
    Action copy = original;
    copy.id = newId();
    copy.shortcut.clear(); // one key, one action
    copy.children.clear();
    return copy;
}

QList<Action *> others(Project &p, const QString &id)
{
    QList<Action *> out;
    const Action *self = p.find(id);
    if (!self || self->link.isEmpty())
        return out;
    const QString link = self->link;
    for (Action *a : everyAction(p))
        if (a->link == link && a->id != id)
            out << a;
    return out;
}

int otherCount(const Project &p, const QString &id)
{
    return int(others(const_cast<Project &>(p), id).size());
}

QStringList propagate(Project &p, const QString &id)
{
    QStringList changed;
    const Action *src = p.find(id);
    if (!src || src->link.isEmpty())
        return changed;
    const Action source = *src;
    for (Action *a : others(p, id))
        if (!sameShared(*a, source)) {
            copyShared(*a, source);
            changed << a->id;
        }
    return changed;
}

QStringList changedShared(const Action &before, const Action &after)
{
    QHash<QString, const Action *> old;
    collectConst(before, &old);
    QStringList out;
    QHash<QString, const Action *> now;
    collectConst(after, &now);
    for (auto it = now.begin(); it != now.end(); ++it) {
        const Action *b = old.value(it.key());
        if (!it.value()->link.isEmpty() && (!b || !sameShared(*b, *it.value())))
            out << it.key();
    }
    return out;
}

void unlink(Project &p, const QString &id)
{
    Action *a = p.find(id);
    if (!a || a->link.isEmpty())
        return;
    const QList<Action *> rest = others(p, id);
    a->link.clear();
    if (rest.size() == 1)
        rest.first()->link.clear();
}

bool normalise(Project &p)
{
    bool changed = false;
    QHash<QString, QList<Action *>> byLink;
    QStringList order;
    for (Action *a : everyAction(p)) {
        if (a->link.isEmpty())
            continue;
        if (!canLink(*a)) {
            a->link.clear();
            changed = true;
            continue;
        }
        if (!byLink.contains(a->link))
            order << a->link;
        byLink[a->link] << a;
    }
    for (const QString &link : std::as_const(order)) {
        const QList<Action *> copies = byLink.value(link);
        if (copies.size() < 2) {
            copies.first()->link.clear();
            changed = true;
            continue;
        }
        const Action first = *copies.first(); // the first in tab order wins
        for (int i = 1; i < copies.size(); ++i)
            if (!sameShared(*copies[i], first)) {
                copyShared(*copies[i], first);
                changed = true;
            }
    }
    return changed;
}

} // namespace links

Project Project::createDefault()
{
    Project p;
    p.tabs.append(Tab{QStringLiteral("Actions"), {}, {}});
    return p;
}

// --- Playlists (CT§13) -------------------------------------------------------------------------

Action Page::action() const
{
    Action a = Action::create(ActionType::Template, title());
    a.id = id;
    a.data = data;
    a.channel = channel;
    return a;
}

QString Page::title() const
{
    if (description.isEmpty())
        return number;
    return number.isEmpty() ? description : number + u' ' + description;
}

QJsonObject Page::toJson() const
{
    QJsonObject o = extra;
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("number"), number);
    o.insert(QStringLiteral("description"), description);
    o.insert(QStringLiteral("channel"), channel);
    if (!group.isEmpty())
        o.insert(QStringLiteral("group"), group);
    if (duration > 0)
        o.insert(QStringLiteral("duration"), duration);
    o.insert(QStringLiteral("data"), data);
    return o;
}

Page Page::fromJson(const QJsonObject &o)
{
    Page p;
    p.extra = o;
    for (const char *k : {"id", "number", "description", "channel", "group", "duration", "data"})
        p.extra.remove(QLatin1String(k));
    p.group = o.value(QStringLiteral("group")).toString();
    p.duration = qMax(0.0, o.value(QStringLiteral("duration")).toDouble());
    p.id = o.value(QStringLiteral("id")).toString();
    if (p.id.isEmpty())
        p.id = newId();
    p.number = o.value(QStringLiteral("number")).toString();
    p.description = o.value(QStringLiteral("description")).toString();
    p.channel = o.value(QStringLiteral("channel")).toString();
    p.data = o.value(QStringLiteral("data")).toObject();
    return p;
}

QJsonObject PageGroup::toJson() const
{
    QJsonObject o = extra;
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("name"), name);
    o.insert(QStringLiteral("collapsed"), collapsed);
    return o;
}

PageGroup PageGroup::fromJson(const QJsonObject &o)
{
    PageGroup g;
    g.extra = o;
    for (const char *k : {"id", "name", "collapsed"})
        g.extra.remove(QLatin1String(k));
    g.id = o.value(QStringLiteral("id")).toString();
    if (g.id.isEmpty())
        g.id = newId();
    g.name = o.value(QStringLiteral("name")).toString();
    g.collapsed = o.value(QStringLiteral("collapsed")).toBool();
    return g;
}

int Playlist::groupIndex(const QString &groupId) const
{
    for (int i = 0; i < groups.size(); ++i)
        if (groups[i].id == groupId)
            return i;
    return -1;
}

PageGroup *Playlist::group(const QString &groupId)
{
    const int i = groupIndex(groupId);
    return i < 0 ? nullptr : &groups[i];
}

const PageGroup *Playlist::group(const QString &groupId) const
{
    const int i = groupIndex(groupId);
    return i < 0 ? nullptr : &groups[i];
}

const PageGroup *Playlist::findGroup(const QString &key) const
{
    if (const PageGroup *g = group(key))
        return g;
    for (const PageGroup &g : groups)
        if (g.name == key)
            return &g;
    return nullptr;
}

int Playlist::indexOf(const QString &pageId) const
{
    for (int i = 0; i < pages.size(); ++i)
        if (pages[i].id == pageId)
            return i;
    return -1;
}

Page *Playlist::page(const QString &pageId)
{
    const int i = indexOf(pageId);
    return i < 0 ? nullptr : &pages[i];
}

const Page *Playlist::page(const QString &pageId) const
{
    const int i = indexOf(pageId);
    return i < 0 ? nullptr : &pages[i];
}

const Page *Playlist::findPage(const QString &key) const
{
    if (const Page *p = page(key))
        return p;
    for (const Page &p : pages)
        if (p.number == key)
            return &p;
    return nullptr;
}

QJsonObject Playlist::toJson() const
{
    QJsonObject o = extra;
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("name"), name);
    o.insert(QStringLiteral("cursor"), cursor);
    o.insert(QStringLiteral("advance"), advance);
    QJsonArray list;
    for (const Page &p : pages)
        list.append(p.toJson());
    o.insert(QStringLiteral("pages"), list);
    if (!groups.isEmpty() || o.contains(QStringLiteral("groups"))) {
        QJsonArray gl;
        for (const PageGroup &g : groups)
            gl.append(g.toJson());
        o.insert(QStringLiteral("groups"), gl);
    }
    QJsonObject sort = sortExtra;
    sort.insert(QStringLiteral("column"), sortColumn);
    sort.insert(QStringLiteral("descending"), sortDescending);
    o.insert(QStringLiteral("sort"), sort);
    QJsonObject car = carouselExtra;
    car.insert(QStringLiteral("duration"), carouselDuration);
    car.insert(QStringLiteral("loop"), carouselLoop);
    o.insert(QStringLiteral("carousel"), car);
    return o;
}

Playlist Playlist::fromJson(const QJsonObject &o)
{
    Playlist p;
    p.extra = o;
    for (const char *k : {"id", "name", "cursor", "advance", "pages", "groups", "sort", "carousel"})
        p.extra.remove(QLatin1String(k));
    for (const QJsonValue &v : o.value(QStringLiteral("groups")).toArray())
        p.groups.append(PageGroup::fromJson(v.toObject()));
    p.sortExtra = o.value(QStringLiteral("sort")).toObject();
    p.sortColumn = p.sortExtra.take(QStringLiteral("column")).toString();
    p.sortDescending = p.sortExtra.take(QStringLiteral("descending")).toBool();
    p.carouselExtra = o.value(QStringLiteral("carousel")).toObject();
    const double dur = p.carouselExtra.take(QStringLiteral("duration")).toDouble(5.0);
    p.carouselDuration = dur > 0 ? dur : 5.0;
    p.carouselLoop = p.carouselExtra.take(QStringLiteral("loop")).toBool(true);
    p.id = o.value(QStringLiteral("id")).toString();
    if (p.id.isEmpty())
        p.id = newId();
    p.name = o.value(QStringLiteral("name")).toString();
    p.cursor = o.value(QStringLiteral("cursor")).toString();
    p.advance = o.value(QStringLiteral("advance")).toBool(true);
    for (const QJsonValue &v : o.value(QStringLiteral("pages")).toArray())
        p.pages.append(Page::fromJson(v.toObject()));
    // A page of an unknown group is ungrouped; a group's pages are made consecutive (CT§13.1a).
    for (Page &pg : p.pages)
        if (!pg.group.isEmpty() && p.groupIndex(pg.group) < 0)
            pg.group.clear();
    {
        QList<Page> ordered;
        QSet<QString> done;
        for (const Page &pg : std::as_const(p.pages)) {
            if (pg.group.isEmpty()) {
                ordered << pg;
            } else if (!done.contains(pg.group)) {
                done.insert(pg.group);
                for (const Page &q : std::as_const(p.pages))
                    if (q.group == pg.group)
                        ordered << q;
            }
        }
        p.pages = ordered;
    }
    if (!p.cursor.isEmpty() && p.indexOf(p.cursor) < 0)
        p.cursor = p.pages.isEmpty() ? QString() : p.pages.first().id;
    return p;
}

Playlist *Project::playlist(const QString &key)
{
    return const_cast<Playlist *>(std::as_const(*this).playlist(key));
}

const Playlist *Project::playlist(const QString &key) const
{
    for (const Playlist &p : playlists)
        if (p.id == key)
            return &p;
    for (const Playlist &p : playlists)
        if (p.name == key)
            return &p;
    return nullptr;
}

Page *Project::findPage(const QString &pageId, Playlist **owner)
{
    for (Playlist &pl : playlists)
        if (Page *p = pl.page(pageId)) {
            if (owner)
                *owner = &pl;
            return p;
        }
    return nullptr;
}

const Page *Project::findPage(const QString &pageId) const
{
    for (const Playlist &pl : playlists)
        if (const Page *p = pl.page(pageId))
            return p;
    return nullptr;
}

} // namespace obc::control
