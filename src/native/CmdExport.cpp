// OBC export commands (specs/protocol/obc-export.md, cited OX§n; an OBC extension, the
// original has no such export):
//   GEOM OBC_EXPORT <ref> "<file>" [TEXTURES <0|1>]            GEOM*<ref> OBC_EXPORT "<file>" …
//   SCENE OBC_EXPORT <ref> "<file>" [TEXTURES <0|1>] [EMBED <0|1>] [ANIMATION <0|1>]
//         [SKINNING <0|1>] [ASCII <0|1>]                       SCENE*<ref> OBC_EXPORT "<file>" …
// A geometry asset is put on a container of a private scene and written as Wavefront OBJ
// (ObjExport.h); a scene — the loaded one with its live state, or a private instance loaded from
// the asset store — as FBX 7.4 (FbxExport.h). The private scenes are in no view and no layer and
// are closed before the reply.
#include "AssetStore.h"
#include "Commands.h"
#include "FbxExport.h"
#include "Model.h"
#include "ObjExport.h"
#include "SceneMirror.h"
#include "Templates.h"

#include "codec/FbxWrite.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace obc::native {

namespace {

struct Token {
    QString value;
    bool quoted = false;
};

// The arguments, keeping whether a token was quoted (a quoted file name may hold spaces).
QList<Token> tokens(const QString &args)
{
    QList<Token> out;
    qsizetype i = 0;
    const qsizetype n = args.size();
    while (i < n) {
        while (i < n && args[i].isSpace())
            ++i;
        if (i >= n)
            break;
        if (args[i] == u'"') {
            QString v;
            ++i;
            while (i < n && args[i] != u'"') {
                if (args[i] == u'\\' && i + 1 < n && args[i + 1] == u'"') {
                    v += u'"';
                    i += 2;
                    continue;
                }
                v += args[i++];
            }
            ++i;
            out.append({v, true});
        } else {
            const qsizetype s = i;
            while (i < n && !args[i].isSpace())
                ++i;
            out.append({args.mid(s, i - s), false});
        }
    }
    return out;
}

// A path as the editor sends it: a local path, or the Wine form of older callers ("Z:\home\…").
QString localFile(QString p)
{
    if (p.size() >= 2 && (p.startsWith(QLatin1String("Z:")) || p.startsWith(QLatin1String("z:")))) {
        p = p.mid(2);
        p.replace(u'\\', u'/');
    }
    return p;
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    if (path.isEmpty() || QFileInfo(path).isDir())
        return false;
    QSaveFile file(path);
    file.setDirectWriteFallback(true);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

struct Request {
    bool scene = false;
    QString sent;  // the reference as sent (for messages)
    QString where; // "/folder/name", or empty with `direct`
    std::optional<codec::AssetId> direct;
    Handle handle = 0; // SCENE*#h: a loaded scene by its handle
    QString file;      // the local main file, with its extension
    bool textures = true, embed = false, animation = true, skinning = true, ascii = false;
};

Reply cannotWrite(const QString &path)
{
    return fail(QStringLiteral("export failed: cannot write file ") + path);
}

// The main file first, then the side files into its directory; the reply lists them (OX§2.3).
Reply writeAll(const QString &mainFile, const QByteArray &mainBytes, const QList<QPair<QString, QByteArray>> &sideFiles)
{
    QStringList written;
    auto undo = [&] {
        for (const QString &f : std::as_const(written))
            QFile::remove(f);
    };
    if (!writeFile(mainFile, mainBytes))
        return cannotWrite(mainFile);
    written << mainFile;
    const QDir dir = QFileInfo(mainFile).absoluteDir();
    for (const auto &[name, bytes] : sideFiles) {
        const QString path = dir.filePath(name);
        if (!writeFile(path, bytes)) {
            undo();
            return cannotWrite(path);
        }
        written << path;
    }
    QStringList quoted;
    for (const QString &f : std::as_const(written))
        quoted << u'"' + f + u'"';
    return ok(quoted.join(u' '));
}

// A private scene: not a session scene, in no view; the interpreter's broadcasts are blocked
// while it lives and the commands its plugins post are dropped.
struct PrivateScene {
    Interpreter &in;
    Runtime &rt;
    Handle handle = 0;
    bool blocked = false;
    qsizetype pluginCommands = 0;

    PrivateScene(Commands &cmd)
        : in(cmd.interp())
        , rt(cmd.rt())
    {
        blocked = in.blockSignals(true);
        pluginCommands = rt.pluginCommands.size();
    }
    ~PrivateScene()
    {
        if (Scene *s = rt.scene(handle))
            closeScene(rt, *s);
        if (rt.pluginCommands.size() > pluginCommands)
            rt.pluginCommands.resize(pluginCommands);
        in.blockSignals(blocked);
    }
    Scene *adopt(std::unique_ptr<Scene> fresh, int muxSession)
    {
        fresh->session = false;
        fresh->muxSession = muxSession;
        fresh->dirty = false;
        Scene *s = rt.addScene(std::move(fresh));
        rt.bind(s->handle, Obj::Scene, s->handle);
        handle = s->handle;
        return s;
    }
};

Reply exportFbx(Commands &cmd, Scene &s, const Request &rq)
{
    Runtime &rt = cmd.rt();
    SceneMirror &mirror = rt.mirror(s);
    if (!mirror.isValid())
        return fail(QStringLiteral("export failed: ") + mirror.error());
    fbxexport::Options o;
    o.textures = rq.textures;
    o.embed = rq.embed;
    o.animation = rq.animation;
    o.skinning = rq.skinning;
    o.ascii = rq.ascii;
    o.frameRate = rt.fieldRate > 0 ? rt.fieldRate : 50;
    const fbxexport::Result r = fbxexport::build(mirror.live(), o, rq.file);
    QList<QPair<QString, QByteArray>> side;
    for (const fbxexport::SideFile &f : r.files)
        side.append({f.name, f.data});
    return writeAll(rq.file, codec::fbx::write(r.document), side);
}

Reply exportObj(Commands &cmd, const codec::AssetId &id, const Request &rq)
{
    Runtime &rt = cmd.rt();
    if (!rt.templates().isValid())
        return fail(QStringLiteral("export failed: ") + rt.templates().error());
    PrivateScene keep(cmd);
    QString e;
    auto fresh = model::build(rt, rt.templates().scene(true), &e);
    if (!fresh)
        return fail(QStringLiteral("export failed: ") + e);
    Scene *s = keep.adopt(std::move(fresh), cmd.client().muxSession);
    Container *k = rt.createContainer(*s, freshContainer(rt));
    s->roots.append(k);
    rt.structureChanged(*s, false);
    const Reply assigned = cmd.assignGeometry(k->handle, id);
    if (assigned.error)
        return fail(QStringLiteral("export failed: ") + assigned.reason);
    SceneMirror &mirror = rt.mirror(*s);
    if (!mirror.isValid())
        return fail(QStringLiteral("export failed: ") + mirror.error());
    render::LiveScene &live = mirror.live();
    const render::LiveNode *node = mirror.node(k->handle);
    if (!node)
        return fail(QStringLiteral("export failed: internal error"));
    objexport::Options o;
    o.textures = rq.textures;
    const objexport::Result r = objexport::build(live, *node, QFileInfo(rq.file).completeBaseName(), o);
    if (r.parts == 0)
        return fail(QStringLiteral("export failed: the geometry has no mesh"));
    QList<QPair<QString, QByteArray>> side;
    if (!r.mtl.isEmpty())
        side.append({r.mtlName, r.mtl});
    for (const fbxexport::SideFile &f : r.files)
        side.append({f.name, f.data});
    return writeAll(rq.file, r.obj, side);
}

} // namespace

Reply Commands::obcExport(ParsedCommand &c)
{
    Request rq;
    rq.scene = c.steps.first() == QLatin1String("SCENE");
    const bool object = c.steps.size() > 1;
    const QList<Token> t = tokens(c.raw);
    const int first = object ? 0 : 1;
    if (t.size() < first + 1 || t[first].value.isEmpty())
        return fail(why::arguments());
    // The options: NAME <0|1> pairs in any order (OX§2.2).
    if ((t.size() - first - 1) % 2 != 0)
        return fail(why::arguments());
    for (qsizetype i = first + 1; i + 1 < t.size(); i += 2) {
        const QString name = t[i].value.toUpper(), value = t[i + 1].value;
        if (value != QLatin1String("0") && value != QLatin1String("1"))
            return fail(why::arguments());
        const bool on = value == QLatin1String("1");
        if (name == QLatin1String("TEXTURES"))
            rq.textures = on;
        else if (rq.scene && name == QLatin1String("EMBED"))
            rq.embed = on;
        else if (rq.scene && name == QLatin1String("ANIMATION"))
            rq.animation = on;
        else if (rq.scene && name == QLatin1String("SKINNING"))
            rq.skinning = on;
        else if (rq.scene && name == QLatin1String("ASCII"))
            rq.ascii = on;
        else
            return fail(why::arguments());
    }
    // The file: the extension is appended unless the name ends with it (OX§2.1).
    const QString extension = rq.scene ? QStringLiteral(".fbx") : QStringLiteral(".obj");
    rq.file = localFile(t[first].value);
    if (rq.file.endsWith(u'/') || rq.file.endsWith(u'\\'))
        return cannotWrite(rq.file);
    if (!rq.file.endsWith(extension, Qt::CaseInsensitive))
        rq.file += extension;

    // The reference: <uuid>, "/folder/name", with or without the pool prefix (as IMAGE EXPORT, IX§2.2).
    const QString pool = rq.scene ? QStringLiteral("SCENE") : QStringLiteral("GEOM");
    rq.sent = object ? c.location : t[0].value;
    QString where = object ? c.steps.mid(1).join(u'*') : t[0].value;
    if (!object && where.startsWith(pool + u'*'))
        where = where.mid(pool.size() + 1);
    const Reply missing = fail(QStringLiteral("export failed: %1 <%2> does not exist").arg(rq.scene ? QStringLiteral("scene") : QStringLiteral("geometry"), rq.sent));
    const Reply wrongType = fail(QStringLiteral("export failed: <%1> is not a %2").arg(rq.sent, rq.scene ? QStringLiteral("scene") : QStringLiteral("geometry")));
    if (where.startsWith(u'#')) {
        Scene *s = rq.scene ? sceneOf(where) : nullptr;
        if (!s)
            return rq.scene ? missing : wrongType;
        return exportFbx(*this, *s, rq);
    }
    if (where.startsWith(u'<')) {
        bool okId = false;
        const codec::AssetId id = codec::AssetId::parse(where, &okId);
        if (!okId || id.isNull())
            return missing;
        rq.direct = id;
    } else if (where.isEmpty()) {
        return missing;
    } else {
        if (!where.startsWith(u'/'))
            where.prepend(u'/');
        rq.where = where;
    }

    Interpreter *in = &m_in;
    ClientContext *client = &m_client;
    AssetStore *store = m_in.assetStore();
    const quint16 wantType = rq.scene ? 48 : 50;
    return later([=](std::function<void(Reply)> done) {
        auto withId = [=](std::optional<codec::AssetId> found) {
            if (!found)
                return done(missing);
            const codec::AssetId id = *found;
            Commands cmd(*in, *client);
            Runtime &rt = cmd.rt();
            if (rq.scene) {
                // OX§2.4: a loaded scene is exported with its live state — the client's own
                // session instance first, then any other instance (a layer's scene).
                const QString uuid = id.toEngineString(true);
                Scene *live = nullptr;
                for (Scene *s : rt.scenes()) {
                    if (s->uuid != uuid || s->isTemplate)
                        continue;
                    if (s->session && s->muxSession == client->muxSession) {
                        live = s;
                        break;
                    }
                    if (!live)
                        live = s;
                }
                if (live)
                    return done(exportFbx(cmd, *live, rq));
            } else if (const std::optional<codec::AssetItem> item = rt.assets.value(id).item; item && item->type == 50) {
                return done(exportObj(cmd, id, rq));
            }
            if (!store || !store->isOnline())
                return done(fail(QStringLiteral("not logged in to the asset server")));
            store->fetchClosure(id, [=](QList<codec::AssetItem> items, QString err) {
                Commands cmd(*in, *client);
                Runtime &rt = cmd.rt();
                const codec::AssetItem *root = nullptr;
                for (const codec::AssetItem &it : items)
                    if (it.id == id)
                        root = &it;
                Q_UNUSED(err);
                if (!root)
                    return done(missing);
                if (root->type != wantType)
                    return done(wrongType);
                for (const codec::AssetItem &it : items)
                    if (it.id != id || !rq.scene)
                        cacheItem(rt, it);
                if (!rq.scene)
                    return done(exportObj(cmd, id, rq));
                // A private instance of the stored scene: no identity (it is not "loaded"), no
                // scripts, no view.
                Reply reply;
                {
                    PrivateScene keep(cmd);
                    QString why;
                    auto fresh = model::build(rt, *root, &why);
                    if (!fresh) {
                        reply = fail(QStringLiteral("export failed: ") + why);
                    } else {
                        for (const codec::AssetId &r : fresh->references)
                            rt.addAssetClosure(*fresh, r);
                        Scene *s = keep.adopt(std::move(fresh), client->muxSession);
                        cmd.expandMaterialReferences(*s);
                        cmd.expandGeometryReferences(*s);
                        reply = exportFbx(cmd, *s, rq);
                    }
                }
                done(reply);
            });
        };
        if (rq.direct)
            return withId(rq.direct);
        if (!store || !store->isOnline())
            return done(fail(QStringLiteral("not logged in to the asset server")));
        store->findFile(rq.where, wantType, [=](std::optional<codec::AssetId> id) {
            if (id)
                return withId(id);
            // A file of another type under that name: not a geometry / not a scene.
            store->findFile(rq.where, 0, [=](std::optional<codec::AssetId> any) { done(any ? wrongType : missing); });
        });
    });
}

} // namespace obc::native
