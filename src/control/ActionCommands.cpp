#include "ActionCommands.h"

#include "TemplateFields.h"
#include "TlTemplate.h"

#include <QJsonArray>

namespace obc::control {

namespace {
QString layerFrom(const Action &a)
{
    const QString l = a.str("layer", QStringLiteral("MAIN_LAYER"));
    return layerWords().contains(l) ? l : QStringLiteral("MAIN_LAYER");
}

// `RENDERER*<L>*STAGE` or `RENDERER*<L>*STAGE*DIRECTOR*<name>` (PO-60, PO-61).
QString stageTarget(const Action &a)
{
    const QString base = QStringLiteral("RENDERER*%1*STAGE").arg(layerFrom(a));
    const QString dir = a.str("director").trimmed();
    return dir.isEmpty() ? base : base + QStringLiteral("*DIRECTOR*") + dir;
}

QString number(double v)
{
    return QString::number(v, 'g', 12);
}

// `x y z` of a JSON array of three numbers (missing ones: `def`).
QString vector3(const Action &a, const char *key, double def)
{
    const QJsonArray arr = a.data.value(QLatin1String(key)).toArray();
    QStringList out;
    for (int i = 0; i < 3; ++i)
        out << number(i < arr.size() && arr.at(i).isDouble() ? arr.at(i).toDouble() : def);
    return out.join(u' ');
}

// The `<C>` of a container action, or empty with `error` set.
QString containerOf(const Action &a, QString *error)
{
    const QStringList names = containerNames(a);
    if (names.isEmpty()) {
        *error = QStringLiteral("no container");
        return {};
    }
    for (const QString &n : names)
        for (const QChar c : n)
            if (c.isSpace() || c == u'$' || c == u'*' || c == u'"') {
                *error = QStringLiteral("the container name \"%1\" cannot be addressed").arg(n);
                return {};
            }
    return containerLocation(layerFrom(a), names);
}

// The stage target of a template's op: `RENDERER*<L>*STAGE[*DIRECTOR*<d>] <op>`.
QString templateOp(const Action &a, const char *key)
{
    const QString op = a.str(key);
    if (op.isEmpty() || !templateOps().contains(op))
        return {};
    return stageTarget(a) + u' ' + op;
}
} // namespace

QStringList containerNames(const Action &a, const char *key)
{
    QStringList out;
    for (const QJsonValue &v : a.data.value(QLatin1String(key)).toArray())
        if (const QString n = v.toString().trimmed(); !n.isEmpty())
            out << n;
    return out;
}

void setContainerNames(Action &a, const QStringList &names, const char *key)
{
    a.data.insert(QLatin1String(key), QJsonArray::fromStringList(names));
}

QString containerPathText(const QStringList &names)
{
    QString out;
    for (const QString &n : names)
        out += u'$' + n;
    return out;
}

QStringList parseContainerPath(const QString &typed)
{
    QString t = typed.trimmed();
    if (t.startsWith(QLatin1String("TREE*")))
        t = t.mid(5);
    QStringList out;
    QString cur;
    for (const QChar c : t) {
        if (c == u'$' || c == u'/' || c == u'*') {
            if (!cur.trimmed().isEmpty())
                out << cur.trimmed();
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.trimmed().isEmpty())
        out << cur.trimmed();
    return out;
}

QString containerLocation(const QString &layer, const QStringList &names)
{
    if (names.isEmpty())
        return {};
    const QString l = layerWords().contains(layer) ? layer : QStringLiteral("MAIN_LAYER");
    return QStringLiteral("RENDERER*") + l + QStringLiteral("*TREE*") + containerPathText(names);
}

QString imagePath(const QString &typed)
{
    QString s = typed.trimmed();
    if (s.isEmpty())
        return {};
    if (s.startsWith(u'<'))
        return s;
    if (s.startsWith(QLatin1String("IMAGE*")))
        s = s.mid(6);
    if (s.startsWith(u'<'))
        return QStringLiteral("IMAGE*") + s;
    while (s.startsWith(u'/'))
        s.remove(0, 1);
    return s.isEmpty() ? QString() : QStringLiteral("IMAGE*") + s;
}

QString quoteArg(const QString &arg)
{
    bool safe = !arg.isEmpty();
    for (const QChar c : arg)
        if (c.isSpace() || c == u'"' || c == u'{' || c == u'}' || c == u'\\' || c == u';') {
            safe = false;
            break;
        }
    if (safe)
        return arg;
    QString s = arg;
    s.replace(u'\\', QStringLiteral("\\\\"));
    s.replace(u'"', QStringLiteral("\\\""));
    return u'"' + s + u'"';
}

QString scenePath(const QString &typed)
{
    QString s = typed.trimmed();
    if (s.isEmpty())
        return {};
    if (s.startsWith(u'<') || s.startsWith(u'#'))
        return s;
    if (s.startsWith(QLatin1String("SCENE*")))
        s = s.mid(6);
    if (s.startsWith(u'<') || s.startsWith(u'#'))
        return QStringLiteral("SCENE*") + s;
    while (s.startsWith(u'/'))
        s.remove(0, 1);
    return s.isEmpty() ? QString() : QStringLiteral("SCENE*") + s;
}

QString layerOf(const Action &a)
{
    return layerFrom(a);
}

bool takesLayer(const Action &a, Verb v)
{
    if (v != Verb::Execute && v != Verb::Preview)
        return false;
    if (tl::isTlTemplate(a))
        return false; // CT§12.2: a TL layer, not the renderer layer
    return a.kind() == ActionType::SceneLoader || (a.kind() == ActionType::Template && a.flag("loadScene", true));
}

QStringList clearedLayers(const Action &a, Verb v)
{
    if (v == Verb::Preview)
        v = Verb::Execute;
    switch (a.kind()) {
    case ActionType::Template:
        if (tl::isTlTemplate(a))
            return {};
        return v == Verb::Out ? QStringList{layerFrom(a)} : QStringList();
    case ActionType::SceneLoader:
        return v == Verb::Out ? QStringList{layerFrom(a)} : QStringList();
    case ActionType::SceneOut:
        if (v != Verb::Execute)
            return {};
        return a.flag("allLayers") ? layerWords() : QStringList{layerFrom(a)};
    case ActionType::Cleanup:
        return v == Verb::Execute ? layerWords() : QStringList();
    default:
        return {};
    }
}

QStringList cleanupCommands()
{
    QStringList out;
    for (const QString &l : layerWords())
        out << QStringLiteral("RENDERER*") + l + QStringLiteral(" SET_OBJECT \"NULL\"");
    out << QStringLiteral("SCENE CLEANUP") << QStringLiteral("GEOM CLEANUP") << QStringLiteral("MATERIAL CLEANUP")
        << QStringLiteral("IMAGE CLEANUP") << QStringLiteral("FONT CLEANUP") << QStringLiteral("SCENE CACHE_CLEANUP");
    return out;
}

bool supports(const Action &a, Verb v)
{
    if (v == Verb::Preview)
        v = Verb::Execute;
    switch (a.kind()) {
    case ActionType::Command:
        return v == Verb::Execute;
    case ActionType::SceneLoader:
        return v == Verb::Execute || v == Verb::Continue || v == Verb::Out;
    case ActionType::Director:
        return v == Verb::Execute || v == Verb::Continue;
    case ActionType::Visibility:
        return v == Verb::Execute || (v == Verb::Continue && a.str("mode") == QLatin1String("dual"));
    case ActionType::Transformation:
    case ActionType::Text:
    case ActionType::Image:
    case ActionType::Alpha:
    case ActionType::Omo:
        return v == Verb::Execute || v == Verb::Update;
    case ActionType::Camera:
    case ActionType::SceneOut:
    case ActionType::Cleanup:
        return v == Verb::Execute;
    case ActionType::TlInit:
        return v == Verb::Execute;
    case ActionType::Template:
        if (tl::isTlTemplate(a)) // CT§12.2: Continue is Toggle's continue
            return v == Verb::Execute || v == Verb::Update || v == Verb::Out || v == Verb::Continue;
        return v == Verb::Execute || v == Verb::Update || v == Verb::Out
            || (v == Verb::Continue && !a.str("contOp", QStringLiteral("CONTINUE")).isEmpty());
    case ActionType::Group:
        for (const Action &c : a.children)
            if (supports(c, v))
                return true;
        return false;
    case ActionType::Unknown:
        break;
    }
    return false;
}

QStringList commandsFor(const Action &a, Verb v, QString *error)
{
    const auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return QStringList();
    };
    if (v == Verb::Preview)
        v = Verb::Execute;
    if (!supports(a, v) || a.kind() == ActionType::Group)
        return fail(QStringLiteral("%1 has no %2").arg(typeTitle(a.kind()), verbName(v)));
    const QString layer = QStringLiteral("RENDERER*") + layerFrom(a);
    if (tl::isTlTemplate(a) || a.kind() == ActionType::TlInit)
        return fail(QStringLiteral("Transition Logic runs per renderer (ControlExecutor)"));
    switch (a.kind()) {
    case ActionType::Command: {
        QStringList out;
        for (const QString &line : a.str("commands").split(u'\n')) {
            const QString t = line.trimmed();
            if (!t.isEmpty())
                out << t;
        }
        if (out.isEmpty())
            return fail(QStringLiteral("no command"));
        return out;
    }
    case ActionType::SceneLoader: {
        if (v == Verb::Continue)
            return {layer + QStringLiteral("*STAGE CONTINUE")};
        if (v == Verb::Out)
            return {layer + QStringLiteral(" SET_OBJECT \"NULL\"")};
        const QString scene = scenePath(a.str("scene"));
        if (scene.isEmpty())
            return fail(QStringLiteral("no scene"));
        QStringList out{layer + QStringLiteral(" SET_OBJECT ") + quoteArg(scene)};
        if (a.str("mode") == QLatin1String("load")) {
            out << layer + QStringLiteral("*STAGE SHOW 0");
        } else {
            if (a.flag("resetStage"))
                out << layer + QStringLiteral("*STAGE SHOW 0");
            out << layer + QStringLiteral("*STAGE START");
        }
        return out;
    }
    case ActionType::Director: {
        const QString target = stageTarget(a);
        if (v == Verb::Continue)
            return {target + QStringLiteral(" CONTINUE")};
        const QString op = a.str("op", QStringLiteral("START"));
        if (!directorOps().contains(op))
            return fail(QStringLiteral("unknown director operation %1").arg(op));
        if (op == QLatin1String("GOTO")) {
            const QString from = a.str("from").trimmed(), to = a.str("to").trimmed();
            if (from.isEmpty() || to.isEmpty())
                return fail(QStringLiteral("GOTO needs two stop points"));
            return {target + QStringLiteral(" GOTO ") + quoteArg(from) + u' ' + quoteArg(to)};
        }
        if (op == QLatin1String("SHOW"))
            return {target + QStringLiteral(" SHOW ") + number(a.number("time"))};
        return {target + u' ' + op};
    }
    case ActionType::Visibility:
    case ActionType::Transformation:
    case ActionType::Text:
    case ActionType::Image:
    case ActionType::Alpha:
    case ActionType::Omo: {
        QString why;
        const QString c = containerOf(a, &why);
        if (c.isEmpty())
            return fail(why);
        switch (a.kind()) {
        case ActionType::Visibility: {
            const QString mode = a.str("mode", QStringLiteral("on"));
            if (v == Verb::Continue || mode == QLatin1String("off"))
                return {c + QStringLiteral("*ACTIVE SET 0")};
            if (mode == QLatin1String("toggle"))
                return {c + QStringLiteral("*ACTIVE GET")}; // followUp() sends the SET
            return {c + QStringLiteral("*ACTIVE SET 1")};
        }
        case ActionType::Transformation: {
            QStringList out;
            if (a.flag("usePosition"))
                out << c + QStringLiteral("*TRANSFORMATION*POSITION SET ") + vector3(a, "position", 0);
            if (a.flag("useRotation"))
                out << c + QStringLiteral("*TRANSFORMATION*ROTATION SET ") + vector3(a, "rotation", 0);
            if (a.flag("useScaling"))
                out << c + QStringLiteral("*TRANSFORMATION*SCALING SET ") + vector3(a, "scaling", 1);
            if (out.isEmpty())
                return fail(QStringLiteral("no position, rotation or scaling enabled"));
            return out;
        }
        case ActionType::Text:
            return {c + QStringLiteral("*GEOM*OBJECT_TYPE GET")}; // followUp() picks the text form
        case ActionType::Image: {
            const QString img = imagePath(a.str("image"));
            if (img.isEmpty())
                return fail(QStringLiteral("no image"));
            return {c + QStringLiteral("*TEXTURE*IMAGE SET ") + quoteArg(img)};
        }
        case ActionType::Alpha:
            return {c + QStringLiteral("*ALPHA*ALPHA SET ") + number(qBound(0.0, a.number("alpha", 100), 100.0))};
        case ActionType::Omo:
            return {c + QStringLiteral("*FUNCTION*Omo*vis_con SET ") + QString::number(qMax(0, int(a.number("value"))))};
        default:
            break;
        }
        break;
    }
    case ActionType::Camera: {
        const int cam = int(a.number("camera", 1));
        if (cam < 1 || cam > 16)
            return fail(QStringLiteral("camera %1 is not 1 … 16").arg(cam));
        return {layer + QStringLiteral("*CURRENT_CAMERA SET ") + QString::number(cam)};
    }
    case ActionType::Template: {
        if (v == Verb::Out)
            return {layer + QStringLiteral(" SET_OBJECT \"NULL\"")};
        if (v == Verb::Continue) {
            const QString op = templateOp(a, "contOp");
            if (op.isEmpty())
                return fail(QStringLiteral("no Continue operation"));
            return {op};
        }
        QStringList out;
        const bool load = a.flag("loadScene", true);
        if (v == Verb::Execute && load) {
            const QString scene = scenePath(a.str("scene"));
            if (scene.isEmpty())
                return fail(QStringLiteral("no scene"));
            out << layer + QStringLiteral(" SET_OBJECT ") + quoteArg(scene);
        }
        const QList<TemplateField> fields = templateFields(a);
        const QHash<QString, QString> values = templateValues(a);
        const QString co = controlObjectLocation(layer, containerNames(a, "controlObject"));
        bool any = false;
        for (const TemplateField &f : fields) {
            if (!values.contains(f.id))
                continue;
            if (co.isEmpty())
                return fail(QStringLiteral("no ControlObject container (Read fields)"));
            out << fieldSetCommand(co, f.id, values.value(f.id)) << co + QStringLiteral("*error GET");
            any = true;
        }
        if (v == Verb::Update) {
            if (!any)
                return fail(QStringLiteral("no field values"));
            return out;
        }
        if (const QString op = templateOp(a, "execOp"); !op.isEmpty())
            out << op;
        if (out.isEmpty())
            return fail(QStringLiteral("nothing to send (no scene to load, no values, no operation)"));
        return out;
    }
    case ActionType::SceneOut: {
        QStringList out;
        for (const QString &l : a.flag("allLayers") ? layerWords() : QStringList{layerFrom(a)})
            out << QStringLiteral("RENDERER*") + l + QStringLiteral(" SET_OBJECT \"NULL\"");
        return out;
    }
    case ActionType::Cleanup:
        return cleanupCommands();
    case ActionType::TlInit:
    case ActionType::Group:
    case ActionType::Unknown:
        break;
    }
    return fail(QStringLiteral("unsupported action type"));
}

FollowUp followUp(const Action &a, Verb v, const QString &command, const QString &reply)
{
    FollowUp f;
    if (v == Verb::Preview)
        v = Verb::Execute;
    switch (a.kind()) {
    case ActionType::Visibility:
        if (command.endsWith(QLatin1String("*ACTIVE GET"))) {
            const QString base = command.chopped(4); // "<C>*ACTIVE"
            const QString now = reply.trimmed();
            if (now == QLatin1String("0") || now == QLatin1String("1"))
                f.commands << base + QStringLiteral(" SET ") + (now == QLatin1String("1") ? u'0' : u'1');
            else
                f.error = QStringLiteral("unexpected visibility \"%1\"").arg(now);
        }
        break;
    case ActionType::Text:
        if (command.endsWith(QLatin1String("*GEOM*OBJECT_TYPE GET"))) {
            const QString geom = command.chopped(int(qstrlen("*OBJECT_TYPE GET")));
            const QString type = reply.trimmed();
            if (type.isEmpty()) {
                f.error = QStringLiteral("the container has no text");
                break;
            }
            const QString text = a.str("text");
            // X-20 / X-24: everything after `SET ` is the text, verbatim (quotes kept).
            const QString target = type == QLatin1String("FusionText") ? QStringLiteral("*UTF8_TEXT SET") : QStringLiteral("*TEXT SET");
            f.commands << geom + target + (text.isEmpty() ? QString() : u' ' + text);
        }
        break;
    case ActionType::Template:
        if (command.endsWith(QLatin1String("*FUNCTION*ControlObject*error GET")) && !reply.trimmed().isEmpty())
            f.error = reply.trimmed();
        break;
    default:
        break;
    }
    return f;
}

QString summary(const Action &a)
{
    const QString title = typeTitle(a.kind());
    const auto withPath = [&](const QString &extra = {}) {
        const QString path = containerPathText(containerNames(a));
        QString s = title;
        if (!extra.isEmpty())
            s += QStringLiteral(" · ") + extra;
        return path.isEmpty() ? s : s + QStringLiteral(" · ") + path;
    };
    switch (a.kind()) {
    case ActionType::Visibility: {
        const QString m = a.str("mode", QStringLiteral("on"));
        return withPath(m == QLatin1String("off") ? QStringLiteral("Off") : m == QLatin1String("toggle") ? QStringLiteral("Toggle")
                        : m == QLatin1String("dual")  ? QStringLiteral("On / Off") : QStringLiteral("On"));
    }
    case ActionType::Transformation:
    case ActionType::Text:
    case ActionType::Image:
    case ActionType::Alpha:
    case ActionType::Omo:
        return withPath();
    case ActionType::Camera:
        return QStringLiteral("Camera %1").arg(int(a.number("camera", 1)));
    case ActionType::SceneOut:
        return a.flag("allLayers") ? QStringLiteral("Out · all layers")
                                   : QStringLiteral("Out · %1 layer").arg(layerFrom(a).section(u'_', 0, 0).toLower());
    case ActionType::Cleanup:
        return QStringLiteral("Cleanup · all layers, memory");
    case ActionType::TlInit: {
        const QString name = scenePath(a.str("scene")).section(u'/', -1).section(u'*', -1);
        return name.isEmpty() ? QStringLiteral("TL · initialize") : QStringLiteral("TL · initialize · ") + name;
    }
    case ActionType::Template: {
        if (tl::isTlTemplate(a))
            return tl::summary(tl::info(a));
        const QString scene = scenePath(a.str("scene"));
        const QString name = scene.section(u'/', -1).section(u'*', -1);
        return name.isEmpty() ? title : title + QStringLiteral(" · ") + name;
    }
    default:
        return title;
    }
}

QString actionIconName(ActionType t)
{
    switch (t) {
    case ActionType::SceneLoader: return QStringLiteral("scene");
    case ActionType::Director: return QStringLiteral("stage");
    case ActionType::Command: return QStringLiteral("script");
    case ActionType::Group: return QStringLiteral("group");
    case ActionType::Visibility: return QStringLiteral("eye");
    case ActionType::Transformation: return QStringLiteral("axes");
    case ActionType::Text: return QStringLiteral("text");
    case ActionType::Image: return QStringLiteral("texture");
    case ActionType::Alpha: return QStringLiteral("alpha");
    case ActionType::Omo: return QStringLiteral("function");
    case ActionType::Camera: return QStringLiteral("camera");
    case ActionType::Template: return QStringLiteral("sliders");
    case ActionType::SceneOut: return QStringLiteral("close-scene");
    case ActionType::Cleanup: return QStringLiteral("cleanup");
    case ActionType::TlInit: return QStringLiteral("tl-init");
    case ActionType::Unknown: break;
    }
    return QStringLiteral("properties");
}

QString directorOpIconName(const QString &op)
{
    if (op == QLatin1String("STOP"))
        return QStringLiteral("stop");
    if (op == QLatin1String("CONTINUE"))
        return QStringLiteral("continue");
    if (op == QLatin1String("START REVERSE"))
        return QStringLiteral("play-reverse");
    if (op == QLatin1String("CONTINUE REVERSE"))
        return QStringLiteral("reverse");
    if (op == QLatin1String("GOTO"))
        return QStringLiteral("goto");
    if (op == QLatin1String("SHOW"))
        return QStringLiteral("show-time");
    return QStringLiteral("play"); // START
}

} // namespace obc::control
