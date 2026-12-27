#include "TreeCommands.h"

#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"

#include <QPointer>

#include <QRegularExpression>

namespace obc {

QString treePosWord(TreePos p)
{
    switch (p) {
    case TreePos::Top:
        return QStringLiteral("TOP");
    case TreePos::Bottom:
        return QStringLiteral("BOTTOM");
    case TreePos::Right:
        return QStringLiteral("RIGHT");
    case TreePos::Left:
        return QStringLiteral("LEFT");
    }
    return QStringLiteral("TOP");
}

PropertySource PropertySource::fromId(const QString &id, const QString &displayName)
{
    PropertySource s;
    s.id = id;
    s.displayName = displayName;
    if (id.startsWith(QLatin1String("BUILT_IN*GEOM*")))
        s.kind = Kind::Geometry;
    else if (id.startsWith(QLatin1String("BUILT_IN*FUNCTION*")))
        s.kind = Kind::Function;
    else if (id.startsWith(QLatin1String("BUILT_IN*SHADER*")) && id.size() > 16)
        s.kind = Kind::Shader;
    else if (id.startsWith(QLatin1String("BUILT_IN*RENDERER_SHADER*")) && id.size() > 25)
        s.kind = Kind::RendererShader;
    else if (id.startsWith(QLatin1String("MATERIAL_DEFINITION*")))
        s.kind = Kind::MaterialDefinition;
    // (an Image channel too: its drop is refused with a status text, image-channels.md IC§5)
    else if (QRegularExpression(QStringLiteral("^BUILT_IN\\*IMAGE\\*(LIVE|CLIP|GFX|IMAGECHANNEL)([1-9]|[12][0-9]|3[0-2])$")).match(id).hasMatch())
        s.kind = Kind::MediaAsset;
    else if (!id.isEmpty() && !id.contains(u'*'))
        s.kind = Kind::BuiltIn;
    return s;
}

QString PropertySource::undoLabel() const
{
    QString name;
    switch (kind) {
    case Kind::Geometry:
    case Kind::Function:
    case Kind::Shader: // [I]: the pattern of the geometry and function plugins (the GUI's label was not captured)
    case Kind::RendererShader:
        name = id.section(u'*', -1);
        break;
    case Kind::MaterialDefinition: {
        QString n = id.section(u'*', -1);
        if (n.startsWith(QLatin1String("RenderSystemMaterial")))
            n = n.mid(20);
        name = n + QStringLiteral(" Material");
        break;
    }
    case Kind::BuiltIn: {
        QStringList words = id.split(u'_', Qt::SkipEmptyParts);
        for (QString &w : words)
            w = w.left(1).toUpper() + w.mid(1).toLower();
        name = words.join(u' ');
        break;
    }
    case Kind::MediaAsset:
        name = QStringLiteral("Media Asset");
        break;
    case Kind::Unsupported:
        name = displayName.isEmpty() ? id : displayName;
        break;
    }
    return QStringLiteral("Add ") + name;
}

UndoStackState UndoStackState::parse(const QString &payload)
{
    UndoStackState s;
    const QList<ReplyValue> v = ReplyParser::parse(payload);
    if (v.isEmpty())
        return s;
    s.position = v.first().toInt();
    for (qsizetype i = 1; i < v.size(); ++i)
        s.labels.append(v[i].toString());
    s.position = qBound(0, s.position, int(s.labels.size()));
    return s;
}

UndoStateInfo UndoStateInfo::parse(const QString &payload)
{
    UndoStateInfo s;
    const QList<ReplyValue> v = ReplyParser::parse(payload);
    s.canUndo = v.value(0).toInt() != 0;
    s.canRedo = v.value(1).toInt() != 0;
    s.undoText = v.value(2).toString();
    s.redoText = v.value(3).toString();
    return s;
}

QStringList undoReplyClasses(const QString &payload)
{
    QStringList out;
    for (const ReplyValue &g : ReplyParser::parse(payload))
        if (g.isList() && !g.items.isEmpty())
            out << g.items.first().toString();
    return out;
}

namespace cmd {

QString loc(int handle)
{
    return QStringLiteral("#%1").arg(handle);
}

QString beginTree(const QString &label)
{
    return QStringLiteral("@UNDOREDO BEGIN_TREE_OPERATION ") + ReplyParser::quote(label);
}

QString endTree()
{
    return QStringLiteral("@UNDOREDO END_TREE_OPERATION");
}

QString rememberStart(const QStringList &locations, const QString &label)
{
    // Locations, then two spaces, then "&<" and the unquoted label (§3.1).
    return QStringLiteral("@UNDOREDO REMEMBER_START ") + locations.join(u' ') + QStringLiteral("  &<") + label;
}

QString rememberEnd()
{
    return QStringLiteral("@UNDOREDO REMEMBER_END");
}

QString stackGet()
{
    return QStringLiteral("@UNDOREDO*STACK GET");
}

QString undo()
{
    return QStringLiteral("@UNDOREDO UNDO");
}

QString redo()
{
    return QStringLiteral("@UNDOREDO REDO");
}

QString stackGoto(int position)
{
    return QStringLiteral("@UNDOREDO*STACK GOTO %1").arg(position);
}

QString stateGet()
{
    return QStringLiteral("@UNDOREDO*STATE GET");
}

QString objectTypeGet(int handle)
{
    return loc(handle) + QStringLiteral("*OBJECT_TYPE GET");
}

QString instancePush(const QString &instance)
{
    return QStringLiteral("@UNDOREDO*INSTANCE PUSH ") + instance;
}

QString instancePop(const QString &instance)
{
    return QStringLiteral("@UNDOREDO*INSTANCE POP ") + instance;
}

QString treeGetEx(const QString &scene)
{
    return scene + QStringLiteral("*TREE GET_EX 1 1 0 1");
}

QString dataEx(int handle)
{
    return loc(handle) + QStringLiteral("*DATA_EX GET 1");
}

QString shaderGet(int handle)
{
    return loc(handle) + QStringLiteral("*SHADER GET");
}

QString shaderClassOf(const QString &reply)
{
    const QString t = reply.trimmed();
    const qsizetype at = t.indexOf(QLatin1String("*SHADER*"));
    return t.startsWith(u'#') && at > 0 ? t.mid(at + 8) : QString();
}

QString editedObjectsGet(const QString &scene)
{
    return scene + QStringLiteral("*EDITED_OBJECTS GET");
}

QString editedObjectGet(const QString &scene)
{
    return scene + QStringLiteral("*EDITED_OBJECT GET");
}

QString treeCreate(const QString &scene, TreePos pos, int target)
{
    QString c = scene + QStringLiteral("*TREE CREATE ") + treePosWord(pos);
    if (target > 0)
        c += u' ' + loc(target);
    return c;
}

namespace {
QString treeTriple(const QString &scene, const char *verb, int src, int dst, TreePos pos)
{
    return QStringLiteral("%1*TREE %2 %3 %4 %5")
        .arg(scene, QLatin1String(verb), loc(src), loc(dst), treePosWord(pos));
}
} // namespace

QString treeMove(const QString &scene, int src, int dst, TreePos pos)
{
    return treeTriple(scene, "MOVE", src, dst, pos);
}

QString treeCopy(const QString &scene, int src, int dst, TreePos pos)
{
    return treeTriple(scene, "COPY", src, dst, pos);
}

QString treeAccumMove(const QString &scene, int src, int dst, TreePos pos)
{
    return treeTriple(scene, "ACCUM_TRANS_MOVE", src, dst, pos);
}

QString deleteContainers(const QString &scene, const QList<int> &handles)
{
    QString list;
    for (int h : handles)
        list += loc(h) + u' ';
    return scene + QStringLiteral("*TREE DELETE_CONTAINERS \"") + list + u'"';
}

QString group(const QString &scene, const QList<int> &handles)
{
    QStringList l;
    for (int h : handles)
        l << loc(h);
    return scene + QStringLiteral("*TREE GROUP ") + l.join(u' ');
}

QString ungroup(const QString &scene, int handle)
{
    return scene + QStringLiteral("*TREE UNGROUP  ") + loc(handle);
}

QString merge(int handle, bool actionsAndEvents, bool newDirector)
{
    return loc(handle) + QStringLiteral("*GEOM MERGE %1 %2").arg(actionsAndEvents ? 1 : 0).arg(newDirector ? 1 : 0);
}

QString split(int handle, bool toExistingDirectors)
{
    return loc(handle) + QStringLiteral("*GEOM SPLIT %1").arg(toExistingDirectors ? 1 : 0);
}

QString geometrySave(const QString &objectId, const QString &path)
{
    return QStringLiteral("GEOM SAVE_TO_DATABASE \"%1\" \"%2\"").arg(objectId, path);
}

QString treeOpenAll(const QString &scene)
{
    return scene + QStringLiteral("*TREE OPEN");
}

QString treeCollapseAll(const QString &scene)
{
    return scene + QStringLiteral("*TREE COLLAPSE");
}

QString openSet(int handle, bool open)
{
    return loc(handle) + QStringLiteral("*OPEN SET ") + (open ? u'1' : u'0');
}

QString sanitizeName(const QString &name)
{
    QString out;
    out.reserve(name.size());
    static const QString forbidden = QStringLiteral("$/\\@*?%\"{}");
    for (QChar c : name) {
        if (forbidden.contains(c) || c.category() == QChar::Other_Control)
            continue;
        out.append(c);
    }
    return out.trimmed();
}

QString nameSet(int handle, const QString &name)
{
    return loc(handle) + QStringLiteral("*NAME SET ") + ReplyParser::quote(sanitizeName(name));
}

QString activeSet(int handle, bool on)
{
    return loc(handle) + QStringLiteral("*ACTIVE SET ") + (on ? u'1' : u'0');
}

QString lockSet(int handle, bool on)
{
    return loc(handle) + QStringLiteral("*LOCK SET ") + (on ? u'1' : u'0');
}

QStringList addProperty(int handle, const PropertySource &src)
{
    const QString c = loc(handle);
    switch (src.kind) {
    case PropertySource::Kind::Geometry:
        return {c + QStringLiteral("*GEOM SET ") + src.id};
    case PropertySource::Kind::Function:
        return {c + QStringLiteral("*FUNCTION SET ") + src.id};
    case PropertySource::Kind::Shader:
        // One shader per container: a second SET replaces the first (PSH§2.5, P-05 [V]).
        return {c + QStringLiteral("*SHADER SET ") + src.id};
    case PropertySource::Kind::RendererShader:
        // A material definition holding the instance (SKA§34.4; particles.md §5.3 [V]).
        return {c + QStringLiteral("*RENDERER_SHADER_PLUGIN SET ") + src.id};
    case PropertySource::Kind::MaterialDefinition:
        return {c + QStringLiteral("*MATERIAL_DEFINITION CREATE ") + src.id.section(u'*', 1)};
    case PropertySource::Kind::BuiltIn:
        // The V4 slot plugins refuse `SET X*X` and take CREATE (R4H§8–10).
        if (src.id == QLatin1String("GLOBAL_ILLUM_SETTINGS") || src.id == QLatin1String("LIGHT_LAYER_PLUGIN")
            || src.id == QLatin1String("MASKING_PLUGIN") || src.id == QLatin1String("TEXTURE_SLOT_PLUGIN")
            || src.id == QLatin1String("INSTANCING_PLUGIN") || src.id == QLatin1String("INSTANCING_PRODUCER_PLUGIN")
            || src.id == QLatin1String("VIRTUAL_WINDOW")) // B4f slot built-ins (PB4F§0)
            return {c + u'*' + src.id + QStringLiteral(" CREATE ")};
        // `LIGHT SET LIGHT*LIGHT` is an invalid location; a V4 light is created
        // with its class (property-commands.md §8.2). The class the original
        // uses for a plain "Light" drop is unknown (M4-G5): DirectionalLight.
        if (src.id == QLatin1String("LIGHT"))
            return {c + QStringLiteral("*LIGHT CREATE DirectionalLight")};
        // The classic material is created, not set (P-10, property-commands.md
        // §6 [V]); `MATERIAL SET MATERIAL*MATERIAL` names no asset and does nothing.
        if (src.id == QLatin1String("MATERIAL"))
            return {c + QStringLiteral("*MATERIAL CREATE")};
        return {QStringLiteral("%1*%2 SET %2*%2").arg(c, src.id)};
    case PropertySource::Kind::MediaAsset:
        // The render engine decides the form (SceneSession::dropMediaAsset); the classic one here.
        return {c + QStringLiteral("*IMAGE SET ") + src.id};
    case PropertySource::Kind::Unsupported:
        break;
    }
    return {};
}

QString deleteProperty(int handle, const QString &propertyPath)
{
    return loc(handle) + u'*' + propertyPath + QStringLiteral(" DELETE");
}

QString copyProperty(int dst, int src, const QString &propertyPath)
{
    return QStringLiteral("%1*%3 SET %2*%3").arg(loc(dst), loc(src), propertyPath);
}

QString editedObjectsSet(const QString &scene, const QList<int> &handles)
{
    QString arg;
    if (handles.isEmpty()) {
        arg = QStringLiteral("{}");
    } else if (handles.size() == 1) {
        arg = loc(handles.first());
    } else {
        QStringList l;
        for (int h : handles)
            l << loc(h);
        arg = u'"' + l.join(u' ') + u'"';
    }
    return scene + QStringLiteral("*EDITED_OBJECTS SET ") + arg;
}

QString editCamera(const QString &scene, int camera)
{
    return QStringLiteral("%1*EDITED_OBJECTS SET %1*CAMERA%2").arg(scene).arg(camera);
}

QString currentCameraGet(const QString &scene)
{
    return scene + QStringLiteral("*CURRENT_CAMERA GET");
}

QStringList imageMaterial(int handle, const QString &uuid)
{
    const QString c = loc(handle);
    QStringList out{c + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"),
                    c + QStringLiteral("*MATERIAL_DEFINITION*COLOR SET ") + uuid,
                    c + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0")};
    // A GFX channel: the GUI switches the slot's mip filter off (gfx-channels.md GFX§6, LI§2.1).
    if (uuid.startsWith(QLatin1String("BUILT_IN*IMAGE*GFX")))
        out << c + QStringLiteral("*MATERIAL_DEFINITION*COLOR*FILTER_MIP SET NONE");
    return out;
}

QString classicImage(int handle, const QString &uuid)
{
    return loc(handle) + QStringLiteral("*IMAGE SET ") + uuid;
}

bool isImageAssignment(const QString &command)
{
    static const QRegularExpression re(QStringLiteral(
        R"(\sSET\s+(<[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{16}>|IMAGE\*\S+)\s*$)"));
    return re.match(command).hasMatch();
}

void sendImageAssignment(CommandBackend *link, const QString &command, QObject *context,
                         std::function<void(bool, const QString &)> done)
{
    if (!link)
        return;
    const QString location = command.section(u' ', 0, 0);
    const QString container = location.section(u'*', 0, 0);
    const bool classic = location.endsWith(QLatin1String("*IMAGE")) || location.endsWith(QLatin1String("*TEXTURE*IMAGE"));
    QPointer<CommandBackend> l = link;
    auto attempt = std::make_shared<std::function<void(int)>>();
    *attempt = [l, command, location, container, classic, context, done, attempt](int tries) {
        if (!l)
            return;
        l->send(command, context, [l, command, location, container, classic, context, done, attempt, tries](const EngineReply &r) {
            if (!l)
                return;
            if (!r.ok()) {
                if (done)
                    done(false, r.errorReason);
                return;
            }
            // The check: classic textures appear in DATA_EX, V4 slots answer the image.
            const QString check = classic ? container + QStringLiteral("*DATA_EX GET 1") : location + QStringLiteral(" GET");
            l->send(check, context, [classic, done, attempt, tries](const EngineReply &c) {
                const bool took = c.ok() && (classic ? c.payload.contains(QLatin1String("{TEXTURE TEXTURE"))
                                                     : !c.trimmed().isEmpty());
                if (!took && tries < 1) {
                    (*attempt)(tries + 1);
                    return;
                }
                if (done)
                    done(took, took ? QString() : QStringLiteral("the image assignment had no effect"));
            });
        });
    };
    (*attempt)(0);
}

QStringList imageScaling(int handle, int width, int height)
{
    const QString c = loc(handle);
    const double y = width > 0 ? double(height) / double(width) : 1.0;
    // Verbatim form of the original (§5.2), including the trailing '.' that the
    // engine accepts.
    return {c + QStringLiteral("*TRANSFORMATION*SCALING*LOCK SET 1"),
            c + QStringLiteral("*TRANSFORMATION*SCALING*X SET %1.").arg(1.0, 0, 'f', 6),
            c + QStringLiteral("*TRANSFORMATION*SCALING*Y SET %1.").arg(y, 0, 'f', 6),
            c + QStringLiteral("*TRANSFORMATION*SCALING*LOCK SET 2"),
            c + QStringLiteral("*TRANSFORMATION*CENTER*XYZ SET \"C\""),
            c + QStringLiteral("*TRANSFORMATION*POSITION SET 0. 0. 0.")};
}

QString searchReset(const QString &scene)
{
    return scene + QStringLiteral("*TREE SEARCH_RESET");
}

QString searchRegex(const QString &scene, const QString &mode, const QString &pattern, bool ignoreCase)
{
    QString p = pattern;
    p.remove(u'"'); // cannot be quoted safely; names never contain it
    return QStringLiteral("%1*TREE SEARCH_REGEX %2 \"%3\" %4").arg(scene, mode, p).arg(ignoreCase ? 1 : 0);
}

QString searchResultGet(const QString &scene)
{
    return scene + QStringLiteral("*TREE GET_SEARCH_RESULT");
}

QString searchPattern(const QString &text, bool exact, bool regex)
{
    if (regex)
        return text;
    // Escape regex metacharacters with character classes (no backslashes on
    // the wire); '*' is the user's wildcard.
    QString body;
    for (QChar c : text) {
        if (c == u'*')
            body += QStringLiteral(".*");
        else if (QStringLiteral(".+?()[]|{}$").contains(c))
            body += u'[' + QString(c) + u']';
        else if (c == u'^')
            body += QStringLiteral("\\^");
        else if (c == u'\\')
            body += QStringLiteral("\\\\");
        else
            body += c;
    }
    return exact ? body : QStringLiteral(".*") + body + QStringLiteral(".*");
}

QString editorDrop(const QString &editor, int x, int y, const QString &typeId, bool selection)
{
    return QStringLiteral("%1 DROP %2 %3 \"%4\" %5")
        .arg(editor)
        .arg(x)
        .arg(y)
        .arg(typeId, selection ? QStringLiteral("SELECTION") : QStringLiteral("SINGLE"));
}

QString editorDropEnd(const QString &editor)
{
    return editor + QStringLiteral(" DROP -1 -1 \"\"");
}

QString editorUnproject(const QString &editor, int x, int y)
{
    return QStringLiteral("%1 UNPROJECT %2 %3").arg(editor).arg(x).arg(y);
}

} // namespace cmd
} // namespace obc
