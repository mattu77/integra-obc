#include "Commands.h"

#include "AssetStore.h"
#include "Catalog.h"
#include "Elements.h"
#include "Model.h"
#include "ScriptBridge.h"

#include <QRegularExpression>
#include <QSettings>

namespace obc::native {

ParsedCommand ParsedCommand::parse(const QString &command)
{
    ParsedCommand c;
    c.text = command;
    QString s = command;
    // Location: the first word.
    qsizetype i = 0;
    while (i < s.size() && s[i].isSpace())
        ++i;
    qsizetype e = i;
    while (e < s.size() && !s[e].isSpace())
        ++e;
    c.location = s.mid(i, e - i);
    if (c.location.startsWith(u'@')) {
        c.meta = true;
        c.location.remove(0, 1);
    }
    c.steps = c.location.split(u'*');
    // Verb: the second word.
    i = e;
    while (i < s.size() && s[i] == u' ')
        ++i;
    e = i;
    while (e < s.size() && !s[e].isSpace())
        ++e;
    c.verb = s.mid(i, e - i);
    // Raw argument: everything after "<verb> " (exactly one separator, P§1.5).
    if (e < s.size())
        c.raw = s.mid(e + 1);
    c.args = fmt::arguments(c.raw);
    return c;
}

Commands::Commands(Interpreter &in, ClientContext &client)
    : m_in(in)
    , m_rt(in.runtime())
    , m_client(client)
{
}

const Catalog &Commands::catalog() const
{
    return m_in.catalog();
}

void Commands::viewCommand(const QString &rest)
{
    for (const Runtime::View &v : std::as_const(m_rt.views))
        if (v.editor)
            command(QStringLiteral("EDITOR*%1 ").arg(v.number) + rest);
}

QString Commands::viewLocation() const
{
    for (const Runtime::View &v : std::as_const(m_rt.views))
        if (v.editor)
            return QStringLiteral("EDITOR*%1").arg(v.number);
    return QStringLiteral("EDITOR*1");
}

Handle Commands::handleOf(const QString &tokenIn, bool *ok)
{
    QString t = tokenIn.trimmed();
    if (t.startsWith(u'"') && t.endsWith(u'"') && t.size() >= 2)
        t = t.mid(1, t.size() - 2);
    if (t.startsWith(QLatin1String("SCENE*")))
        t = t.mid(6);
    if (t.startsWith(u'#'))
        t = t.mid(1);
    bool k = false;
    const Handle h = t.toLongLong(&k);
    if (ok)
        *ok = k && h > 0;
    return k ? h : 0;
}

Scene *Commands::sceneOf(const QString &token)
{
    bool k = false;
    const Handle h = handleOf(token, &k);
    return k ? m_rt.scene(h) : nullptr;
}

Container *Commands::containerOf(const QString &token)
{
    bool k = false;
    const Handle h = handleOf(token, &k);
    return k ? m_rt.container(h) : nullptr;
}

Commands::Bracket &Commands::bracket()
{
    static QHash<QString, Bracket> brackets;
    return brackets[m_client.name];
}

UndoInstance *Commands::currentInstance()
{
    if (m_client.undoInstances.isEmpty())
        return nullptr;
    auto it = m_rt.instances.find(m_client.name + u'\x1f' + m_client.undoInstances.last());
    return it == m_rt.instances.end() ? nullptr : &*it;
}

Interpreter::Outcome Commands::run(const QString &command)
{
    ParsedCommand c = ParsedCommand::parse(command);
    return run(c);
}

Interpreter::Outcome Commands::run(ParsedCommand &c)
{
    Interpreter::Outcome o;
    m_async = &o;
    o.reply = dispatch(c);
    m_async = nullptr;
    return o;
}

Reply Commands::dispatch(ParsedCommand &c)
{
    if (c.location.isEmpty())
        return fail(why::invalidCommand(c.verb));
    if (c.verb == QLatin1String("SET_IMAGE"))
        return setImage(c);
    const QString root = c.steps.first();

    // Engine-only and system objects (NC§2, §3, §21–§23).
    if (root.startsWith(u'#')) {
        bool ok = false;
        const Handle h = handleOf(root, &ok);
        // A Live channel's image object, shared by every scene (live-inputs.md LI§2.2).
        if (const int live = ok ? m_rt.liveImageChannel(h) : 0)
            return liveImageObject(live, c, 1);
        // A scene's Live / Clip channel object (a stage actor row, CL§4.1).
        if (const auto [sh, picture] = ok ? m_rt.mediaChannelOf(h) : QPair<Handle, int>{0, 0}; picture > 0) {
            Scene *ms = m_rt.scene(sh);
            if (!ms)
                return fail(why::notInitialized());
            if (codec::pictureKind(picture) == codec::MediaKind::Gfx) {
                ParsedCommand d = c;
                d.steps = QStringList{loc(ms->handle), QStringLiteral("GFX"), QString::number(codec::pictureChannel(picture))} + c.steps.mid(1);
                return gfxChannel(*ms, d, 1);
            }
            if (codec::pictureKind(picture) == codec::MediaKind::Image) {
                ParsedCommand d = c;
                d.steps = QStringList{loc(ms->handle), QStringLiteral("IMAGECHANNEL"), QString::number(codec::pictureChannel(picture))} + c.steps.mid(1);
                return imageChannel(*ms, d, 1);
            }
            return liveChannel(*ms, codec::pictureChannel(picture), c, 1, codec::pictureKind(picture));
        }
        const HandleRef *r = ok ? m_rt.ref(h) : nullptr;
        if (!r)
            return fail(why::notInitialized());
        return handleObject(h, *r, c, 1);
    }
    if (root.startsWith(u'<'))
        return assetObject(root, c, 1);
    // OBC export (obc-export.md OX§2): GEOM OBC_EXPORT …, GEOM*<ref> OBC_EXPORT …, SCENE OBC_EXPORT …, SCENE*<ref> OBC_EXPORT ….
    if ((root == QLatin1String("SCENE") || root == QLatin1String("GEOM")) && c.verb == QLatin1String("OBC_EXPORT"))
        return obcExport(c);
    // `MATERIAL_DEFINITION*#d*<PROP>`: the definition object by its handle (PIM§1 [V]).
    if (root == QLatin1String("MATERIAL_DEFINITION") && c.steps.size() >= 3 && c.steps[1].startsWith(u'#')) {
        bool ok = false;
        const Handle h = handleOf(c.steps[1], &ok);
        const HandleRef *r = ok ? m_rt.ref(h) : nullptr;
        if (r && r->kind == Obj::MaterialDefinition)
            return handleObject(h, *r, c, 2);
    }
    // The types an archive holds besides the pools (FI-02): the Import dialog asks about every item.
    if ((root == QLatin1String("MATERIAL") || root == QLatin1String("BASE_FONT") || root == QLatin1String("FONT_FACE") || root == QLatin1String("FONT_FILE")
         || root == QLatin1String("MATERIAL_DEFINITION"))
        && c.steps.size() == 1 && c.verb == QLatin1String("EXIST"))
        return importGroup(c, m_async);
    if (root == QLatin1String("SCENE") && c.steps.size() == 1
        && (c.verb == QLatin1String("EXIST") || c.verb == QLatin1String("FOLDER_EXIST") || c.verb == QLatin1String("IMPORT")
            || c.verb == QLatin1String("IS_IMPORTABLE") || c.verb == QLatin1String("IMPORT_GET_NAME") || c.verb == QLatin1String("CANCEL_IMPORT")))
        return importGroup(c, m_async); // FI-02, FI-04, FI-08
    if (root == QLatin1String("SCENE")) {
        if (c.steps.size() >= 2 && c.steps[1].startsWith(u'#')) {
            Scene *s = sceneOf(c.steps[1]);
            if (!s)
                return fail(why::notInitialized());
            return sceneObject(*s, c, 2);
        }
        return sceneVerb(c, m_async);
    }
    if ((root == QLatin1String("MATERIAL") || root == QLatin1String("MATERIAL_DEFINITION")) && c.steps.size() == 1
        && c.verb == QLatin1String("SAVE_AS"))
        return poolMaterialSaveAs(c, root == QLatin1String("MATERIAL_DEFINITION")); // MA-3
    // MS§7.1: the geometry asset save, a pool command on the geometry object.
    if (root == QLatin1String("GEOM") && c.steps.size() == 1 && (c.verb == QLatin1String("SAVE_AS") || c.verb == QLatin1String("SAVE_TO_DATABASE")))
        return poolGeometrySave(c);
    if (root == QLatin1String("UNDOREDO"))
        return undoGroup(c);
    // VC§6: System.Map and VizCommunication.Map.
    if ((root == QLatin1String("GLOBAL") || root == QLatin1String("VIZ_COMMUNICATION")) && c.steps.size() == 2
        && c.steps[1] == QLatin1String("MAP"))
        return sharedMap(root == QLatin1String("GLOBAL") ? ScriptBridge::SystemMap : ScriptBridge::VizCommunicationMap, c);
    if (root == QLatin1String("EDITOR")) {
        if (c.steps.size() >= 2) {
            bool ok = false;
            const int n = c.steps[1].toInt(&ok);
            if (ok)
                return viewObject(n, c, 2);
        }
        return mainGroup(c);
    }
    if (root == QLatin1String("BUILT_IN"))
        return builtInGroup(c);
    if (root == QLatin1String("ARCHIVE"))
        return archiveGroup(c, m_async);
    if (root == QLatin1String("DATABASE"))
        return databaseGroup(c, m_async);
    if (root == QLatin1String("IMPORTER"))
        return importerGroup(c);
    if (root == QLatin1String("FONT_LIBRARY"))
        return fontLibraryGroup(c); // AD§5.2, TV§3.5
    // A font face object by its uuid (TV§3.5): FONT_FACE*<uuid>*FONT_FAMILY GET …
    if (root == QLatin1String("FONT_FACE") && c.steps.size() >= 3 && c.steps[1].startsWith(u'<')) {
        bool okId = false;
        const codec::AssetId id = codec::AssetId::parse(c.steps[1], &okId);
        if (!okId)
            return fail(why::invalidLocation());
        return fontFaceObject(id, c, 2);
    }
    if ((root == QLatin1String("IMAGE") || root == QLatin1String("GEOM") || root == QLatin1String("FONT")
         || root == QLatin1String("AUDIO_CLIP") || root == QLatin1String("VIDEO_CLIP") || root == QLatin1String("SUBSTANCE"))
        && c.verb != QLatin1String("GET_BUILT_IN_GROUPS"))
        return importGroup(c, m_async);
    if (root == QLatin1String("MAIN") && (c.verb == QLatin1String("GET_IMPORTABLE_FILES") || c.verb == QLatin1String("IS_IMPORTABLE")))
        return importGroup(c, m_async);
    if (root == QLatin1String("MAIN_SCENE") || root == QLatin1String("THIS_SCENE")) {
        const Runtime::View *v = m_rt.views.isEmpty() ? nullptr : &m_rt.views.first();
        Scene *s = v ? m_rt.scene(v->scene) : nullptr;
        if (!s)
            return fail(why::invalidLocation());
        return sceneObject(*s, c, 1);
    }
    return mainGroup(c);
}

Reply Commands::handleObject(Handle h, const HandleRef &r, ParsedCommand &c, int first)
{
    Scene *s = m_rt.scene(r.scene ? r.scene : h);
    switch (r.kind) {
    case Obj::Scene:
        if (!s)
            return fail(why::notInitialized());
        return sceneObject(*s, c, first);
    case Obj::Container: {
        Container *k = m_rt.container(h);
        if (!k)
            return fail(why::notInitialized());
        return containerObject(*k, c, first);
    }
    case Obj::Director:
        if (!s)
            return fail(why::notInitialized());
        return directorObject(*s, h, c, first);
    case Obj::ActionChannel:
    case Obj::ActionKey:
        if (!s)
            return fail(why::notInitialized());
        return actionHandleObject(*s, r.container, h, c, first);
    case Obj::Event:
        if (!s)
            return fail(why::notInitialized());
        return eventObject(*s, r.container, h, c, first);
    case Obj::Channel: {
        Container *k = m_rt.container(r.container);
        if (!s || !k)
            return fail(why::notInitialized());
        return channelObject(*s, *k, h, c, first);
    }
    case Obj::Keyframe: {
        Container *k = m_rt.container(r.container);
        if (!s || !k)
            return fail(why::notInitialized());
        return keyObject(*s, *k, r.slot.toLongLong(), h, c, first);
    }
    case Obj::Camera:
        if (!s)
            return fail(why::notInitialized());
        return camera(*s, r.index, c, first);
    case Obj::SceneLight:
        if (!s)
            return fail(why::notInitialized());
        return sceneLight(*s, r.index, c, first);
    case Obj::Stage:
        if (!s)
            return fail(why::notInitialized());
        return stageObject(*s, c, first);
    case Obj::ImportTask:
        return importTaskObject(h, c, first);
    default:
        break;
    }
    // A font in use (`#c*GEOM*FONT GET`, `#c*GEOM*EDITOR*FONT_FACE GET` → #f, MA-1): NAME, UUID.
    if (r.kind == Obj::None && r.slot.startsWith(QLatin1String("FONT*"))) {
        const QString prop = c.steps.mid(first).join(u'*');
        if (c.verb != QLatin1String("GET"))
            return fail(why::invalidCommand(c.verb));
        const QString uuid = r.slot.mid(5);
        bool okId = false;
        const codec::AssetId id = codec::AssetId::parse(uuid, &okId);
        if (prop == QLatin1String("UUID"))
            return ok(uuid);
        if (prop == QLatin1String("NAME"))
            return ok(okId ? m_rt.assets.value(id).name : QString());
        if (prop == QLatin1String("OBJECT_TYPE"))
            return ok(QStringLiteral("FONT")); // [I]
        // The face of a V4 text (TV§3.5): FONT_FAMILY, FONT_STYLE, FONT_NAME.
        if (okId && (prop == QLatin1String("FONT_FAMILY") || prop == QLatin1String("FONT_STYLE") || prop == QLatin1String("FONT_NAME")))
            return fontFaceObject(id, c, first);
        return fail(why::invalidCommand(c.verb));
    }
    // A V4 image slot's TEXTURE_IMAGE object, shared per scene (P§5.2, M-30 … M-33).
    if (r.kind == Obj::TextureImage && !r.container) {
        const QString prop = c.steps.mid(first).join(u'*');
        if (c.verb != QLatin1String("GET"))
            return fail(why::invalidCommand(c.verb));
        if (prop == QLatin1String("UUID"))
            return ok(r.slot);
        if (prop == QLatin1String("OBJECT_TYPE"))
            return ok(QStringLiteral("TextureImageCompat"));
        if (prop == QLatin1String("NAME"))
            return ok(loc(h)); // a loaded image answers NAME with its handle (P§5.2)
        bool okId = false;
        const codec::AssetId id = codec::AssetId::parse(r.slot, &okId);
        if (prop == QLatin1String("SIZE") && okId && m_rt.assets.contains(id)) {
            const QSize sz = m_rt.assets.value(id).size;
            return ok(QStringLiteral("%1 %2").arg(sz.width()).arg(sz.height()));
        }
        return fail(why::invalidCommand(c.verb));
    }
    // Objects owned by a container: their location form (#c*<SLOT>).
    if (Container *k = m_rt.container(r.container)) {
        if (k->get().objects.value(r.slot) != h)
            return fail(why::notInitialized());
        if (r.kind == Obj::TextureImage) {
            // #t*UUID GET, #t*OBJECT_TYPE GET (NC§12.4).
            const QString prop = c.steps.mid(first).join(u'*');
            if (prop == QLatin1String("OBJECT_TYPE") && c.verb == QLatin1String("GET"))
                return ok(QStringLiteral("TextureImageCompat"));
        }
        // PIM§1 [V]: an Invisible definition's handle alone is no command.
        if (r.kind == Obj::MaterialDefinition && c.steps.size() == first
            && model::slotObjectClass(const_cast<Element *>(&k->get().el), 1) == model::kMdInvisible)
            return fail(why::invalidCommand(loc(h)));
        ParsedCommand d = c;
        QString slot = r.slot;
        if (r.kind == Obj::GeometryPlugin)
            slot = QStringLiteral("GEOM");
        else if (r.kind == Obj::TextureImage)
            slot = QStringLiteral("TEXTURE");
        d.steps = QStringList{loc(k->handle)} + slot.split(u'*') + c.steps.mid(first);
        return containerObject(*k, d, 1);
    }
    if (s && (r.kind == Obj::Globals || r.kind == Obj::Background || r.kind == Obj::Layer || r.kind == Obj::Script
              || r.kind == Obj::SceneLightMaterial)) {
        ParsedCommand d = c;
        QStringList base;
        if (r.kind == Obj::Globals)
            base = {QStringLiteral("GLOBALS")};
        else if (r.kind == Obj::Background)
            base = {QStringLiteral("BACKGROUND"), QStringLiteral("COLOR")};
        else if (r.kind == Obj::Script)
            base = r.slot.split(u'*').mid(1).isEmpty() ? QStringList{QStringLiteral("SCRIPT")}
                                                         : QStringList{QStringLiteral("SCRIPT")} + r.slot.split(u'*').mid(1);
        else if (r.kind == Obj::SceneLightMaterial)
            base = {QStringLiteral("LIGHT%1").arg(r.index), QStringLiteral("COLOR")};
        d.steps = QStringList{loc(s->handle)} + base + c.steps.mid(first);
        return sceneObject(*s, d, 1);
    }
    return fail(why::invalidCommand(c.verb));
}

Reply Commands::later(std::function<void(std::function<void(Reply)>)> op)
{
    struct Pending {
        std::optional<Reply> reply;
        std::function<void(Reply)> done;
    };
    auto st = std::make_shared<Pending>();
    op([st](Reply r) {
        st->reply = r;
        if (st->done)
            st->done(r);
    });
    if (st->reply)
        return *st->reply;
    if (m_async)
        m_async->async = [st](std::function<void(Reply)> done) {
            st->done = std::move(done);
            if (st->reply)
                st->done(*st->reply);
        };
    return ok();
}


// OBC internal (specs/plugins/ts.md PTS§6, SDK SKA§21): the image write of a plugin's
// SCEN.set_image_property. A SET of the location when it answers a GET and the image
// resolves; otherwise nothing changes (empty answer: a missing slot / an unknown image
// keeps the current one, unlike TEXTURE SET, which clears).
Reply Commands::setImage(ParsedCommand &c)
{
    ParsedCommand probe = ParsedCommand::parse(c.location + QStringLiteral(" GET"));
    if (dispatch(probe).error)
        return ok();
    const auto id = assetIdOf(fmt::engineString(c.raw));
    if (!id)
        return ok();
    const QString set = c.location + QStringLiteral(" SET ") + c.raw;
    return withAssets({*id}, [id, set](Commands &cmd) -> Reply {
        if (!cmd.rt().assets.contains(*id))
            return ok();
        ParsedCommand w = ParsedCommand::parse(set);
        return cmd.dispatch(w);
    });
}

} // namespace obc::native
