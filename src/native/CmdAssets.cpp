// Assets by uuid (NC§12.4), image handles, the classic texture assignment
// (P-13), subscenes (NC§20) and the DATABASE commands (S-26 … S-28).
#include "AssetStore.h"
#include "Commands.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include "Elements.h"
#include "Model.h"
#include "Persistence.h"
#include "Templates.h"

#include "codec/AssetData.h"
#include "codec/BlockFraming.h"
#include "codec/ImageConvert.h"

namespace obc::native {

using namespace el;

void cacheItem(Runtime &rt, const codec::AssetItem &it)
{
    AssetEntry e;
    e.id = it.id;
    e.name = QString::fromUtf8(it.name);
    if (e.name.isEmpty())
        e.name = it.path.section(u'/', -1); // some hub reads give the path only
    e.path = it.path;
    e.type = it.type;
    e.item = it;
    if ((it.type == 49 || it.type == 0) && it.unit("Data")) {
        const codec::UnframeResult d = it.unit("Data")->decoded();
        codec::ParseResult pr = codec::ElementStream::parse(d.raw);
        if (pr.ok)
            if (auto img = codec::ImageAsset::decode(pr.root)) {
                e.size = QSize(int(img->picture.width), int(img->picture.height));
                e.type = 49;
            }
    }
    rt.assets.insert(it.id, e);
}

QImage Commands::imageOf(const QString &reference)
{
    const auto id = assetIdOf(reference);
    if (!id)
        return {};
    AssetStore *store = m_in.assetStore();
    if (!m_rt.assets.value(*id).item && store) {
        auto done = std::make_shared<bool>(false);
        Runtime *rt = &m_rt;
        store->fetchClosure(*id, [rt, done](QList<codec::AssetItem> items, QString) {
            for (const codec::AssetItem &it : items)
                cacheItem(*rt, it);
            *done = true;
        });
        QElapsedTimer wait;
        wait.start();
        while (!*done && wait.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    const std::optional<codec::AssetItem> item = m_rt.assets.value(*id).item;
    if (!item)
        return {};
    auto unit = [&](const QByteArray &name) -> QByteArray {
        const codec::AssetUnit *u = item->unit(name);
        return u ? u->decoded().raw : QByteArray();
    };
    const auto a = codec::ImageAsset::decodeUnits(unit);
    return a ? codec::pictureToImage(a->picture).convertToFormat(QImage::Format_RGBA8888) : QImage();
}

Reply Commands::withAssets(const QList<codec::AssetId> &ids, std::function<Reply(Commands &)> then)
{
    QList<codec::AssetId> missing;
    for (const codec::AssetId &id : ids)
        if (!m_rt.assets.contains(id))
            missing << id;
    AssetStore *store = m_in.assetStore();
    if (missing.isEmpty() || !store)
        return then(*this);
    struct State {
        int pending = 0;
        bool async = false;
        std::function<void(Reply)> done;
    };
    auto st = std::make_shared<State>();
    st->pending = int(missing.size());
    Interpreter *in = &m_in;
    ClientContext *client = &m_client;
    auto finish = [st, in, client, then] {
        if (--st->pending > 0)
            return;
        if (st->async && st->done) {
            Commands c(*in, *client);
            st->done(then(c));
        }
    };
    for (const codec::AssetId &id : missing)
        store->fetchClosure(id, [this, in, finish](QList<codec::AssetItem> items, QString) {
            for (const codec::AssetItem &it : items)
                cacheItem(in->runtime(), it);
            Q_UNUSED(this);
            finish();
        });
    if (st->pending <= 0)
        return then(*this);
    if (m_rt.pluginCallbacks > 0) {
        // A command a plugin executes (CMND.execute_command) is answered synchronously: the
        // asset store is waited for here, as assetIdOf() does (Toggle's object loads, TL§1.6).
        QElapsedTimer wait;
        wait.start();
        while (st->pending > 0 && wait.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return st->pending <= 0 ? then(*this) : fail(QStringLiteral("asset not available"));
    }
    st->async = true;
    if (m_async)
        m_async->async = [st](std::function<void(Reply)> done) { st->done = std::move(done); };
    return ok();
}

Handle Commands::imageHandle(Scene &s, const codec::AssetId &id)
{
    const QString key = id.toEngineString(true);
    if (Handle h = s.images.value(key))
        return h;
    const Handle h = m_rt.allocate(Obj::TextureImage, s.handle, 0, key);
    s.images.insert(key, h);
    return h;
}

int Commands::referenceIndex(Scene &s, const codec::AssetId &id)
{
    int i = int(s.references.indexOf(id));
    if (i < 0) {
        s.references.append(id);
        i = int(s.references.size()) - 1;
    }
    m_rt.addAssetClosure(s, id);
    return i;
}

void Commands::loadingInformation(const codec::AssetId &id, const char *kind)
{
    const AssetEntry e = m_rt.assets.value(id);
    broadcast(QStringLiteral("INFORMATION Loading %1 %2").arg(QLatin1String(kind), e.name));
    broadcast(QStringLiteral("INFORMATION_END "));
}

// `<uuid>`, `IMAGE*<path>`, `GEOM*<path>` → the asset id (synchronous lookups only: the
// path form needs the store's index).
std::optional<codec::AssetId> Commands::assetIdOf(const QString &token)
{
    QString t = fmt::engineString(token);
    // MATERIAL*<uuid>, MATERIAL_DEFINITION*<uuid>, FONT*<uuid> (MA-1), FONT_FACE*<uuid> (TV§3.2),
    // GEOM*<uuid> (`GEOM SET GEOM*<uuid>`, ML§5a.1 vectors [V]).
    for (const char *prefix : {"MATERIAL_DEFINITION*", "MATERIAL*", "FONT_FACE*", "FONT*", "GEOM*"})
        if (t.startsWith(QLatin1String(prefix)) && t.mid(int(qstrlen(prefix))).startsWith(u'<')) {
            t = t.mid(int(qstrlen(prefix)));
            break;
        }
    if (t.startsWith(u'<')) {
        bool okId = false;
        const codec::AssetId id = codec::AssetId::parse(t, &okId);
        if (okId)
            return id;
        return std::nullopt;
    }
    const bool geom = t.startsWith(QLatin1String("GEOM*"));
    const bool material = t.startsWith(QLatin1String("MATERIAL*"));
    // MATERIAL_DEFINITION*/folder/name (PIM§1 [V]): any type at that path.
    const bool definition = t.startsWith(QLatin1String("MATERIAL_DEFINITION*"));
    if (definition)
        t = QStringLiteral("IMAGE*") + t.mid(20);
    if ((t.startsWith(QLatin1String("IMAGE*")) || geom || material) && m_in.assetStore()) {
        // IMAGE*<path> (the scripts' "IMAGE SET IMAGE*/folder/name", A9): the
        // hub answers through the event loop.
        std::optional<codec::AssetId> found;
        bool done = false;
        const QString rest = t.mid(geom ? 5 : material ? 9 : 6);
        const QString p = rest.startsWith(u'/') ? rest : u'/' + rest;
        m_in.assetStore()->findFile(p, geom ? 50 : material ? 47 : 0, [&](std::optional<codec::AssetId> id) {
            found = id;
            done = true;
        });
        QElapsedTimer wait;
        wait.start();
        while (!done && wait.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return found;
    }
    return std::nullopt;
}

Reply Commands::assetObject(const QString &uuid, ParsedCommand &c, int first)
{
    // M-31, M-32: `<uuid>*NAME GET`, `<uuid>*SIZE GET`.
    bool okId = false;
    const codec::AssetId id = codec::AssetId::parse(uuid, &okId);
    if (!okId)
        return fail(why::invalidLocation());
    const QString prop = c.steps.mid(first).join(u'*');
    const QString v = c.verb;
    // A font face by its bare uuid (TV§3.5).
    if (prop == QLatin1String("FONT_FAMILY") || prop == QLatin1String("FONT_STYLE") || prop == QLatin1String("FONT_NAME"))
        return fontFaceObject(id, c, first);
    return withAssets({id}, [id, prop, v](Commands &cmd) -> Reply {
        auto it = cmd.rt().assets.find(id);
        if (it == cmd.rt().assets.end())
            return fail(why::invalidLocation());
        if (prop == QLatin1String("NAME") && v == QLatin1String("GET"))
            return ok(it->name);
        if (prop == QLatin1String("SIZE") && v == QLatin1String("GET"))
            return ok(QStringLiteral("%1 %2").arg(it->size.width()).arg(it->size.height()));
        if (prop == QLatin1String("UUID") && v == QLatin1String("GET"))
            return ok(id.toEngineString(true));
        return fail(why::invalidCommand(v));
    });
}

Reply Commands::assignClassicTexture(Container &k, ParsedCommand &c)
{
    const auto id = assetIdOf(c.args.value(0));
    if (!id)
        return fail(c.args.value(0).startsWith(QLatin1String("IMAGE*")) ? QStringLiteral("parameter is invalid location ") : why::invalidParameter());
    const Handle kh = k.handle;
    return withAssets({*id}, [kh, id](Commands &cmd) -> Reply {
        Runtime &rt = cmd.rt();
        Container *k = rt.container(kh);
        Scene *s = k ? rt.scene(k->scene) : nullptr;
        if (!k || !s || !rt.assets.contains(*id))
            return fail(QStringLiteral("could not load image"));
        Element *c = &k->mut().el;
        const Element *tpl = rt.templates().partsContainer(QStringLiteral("parts_v3b"), QStringLiteral("tex"));
        if (!model::has(c, 0x0322) && tpl) {
            // The parts texture with its edits reverted (NP§4.3).
            const Element *src = tpl->child(0x0322);
            const int f = c->childIndex(0x0323);
            c->insertChild(c->partOfChild(f + 1), *src);
            Element *t = path(c, {0x0322, 0x0770});
            setU32(kid(t, 0x077F), 1);
            setU32(kid(t, 0x0780), 0x2901);
            const float zero[2] = {0, 0};
            setVec(kid(t, 0x077A), zero, 2);
        }
        setU8(kid(c, 0x0323), 1);
        if (Element *holder = path(c, {0x0322, 0x0770, 0x078B}); holder && !kid(holder, 0x0004)) {
            // The holder had a media asset name (LI§3.1): a reference again.
            removeChildren(holder, 0x0778);
            holder->appendChild(Element::leaf(0x0004, u32Bytes(0)));
            k->mut().objects.remove(QStringLiteral("IMAGE"));
        }
        setU32(path(c, {0x0322, 0x0770, 0x078B, 0x0004}), quint32(cmd.referenceIndex(*s, *id)));
        ContainerData &d = k->mut();
        if (!d.objects.contains(QStringLiteral("TEXTURE")))
            renewObject(rt, *k, QStringLiteral("TEXTURE"), Obj::Texture);
        const Handle img = cmd.imageHandle(*s, *id);
        d.objects.insert(QStringLiteral("IMAGE"), img);
        rt.bind(img, Obj::TextureImage, s->handle, k->handle, QStringLiteral("IMAGE"));
        rt.containerChanged(*k);
        cmd.loadingInformation(*id, "IMAGE");
        return ok();
    });
}

Reply Commands::subscene(Container &k, ParsedCommand &c, int first, Interpreter::Outcome *async)
{
    Q_UNUSED(async);
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    Element *rd = const_cast<Element *>(&k.get().el);
    Scene *s = m_rt.scene(k.scene);
    const int ref = model::subsceneRef(rd);
    const codec::AssetId refId = s && ref >= 0 && ref < s->references.size() ? s->references[ref] : codec::AssetId();
    Scene *tpl = nullptr;
    if (s && !refId.isNull())
        for (Scene *t : m_rt.scenes())
            if (t->isTemplate && t->templateHost == s->handle && t->uuid == refId.toEngineString(true))
                tpl = t;

    if (steps.isEmpty()) {
        if (v == QLatin1String("SET")) {
            const QString arg = c.args.value(0);
            Element *w = &k.mut().el;
            if (arg == QLatin1String("SUBSCENE*SUBSCENE")) {
                // SU-01: the placeholder (slot 24 = 1, no reference).
                if (model::hasGeometry(w)) {
                    removeChildren(w, 0x030D);
                    setU8(kid(w, 0x030E), 0);
                    dropObject(m_rt, k, QStringLiteral("GEOM"));
                    dropObject(m_rt, k, QStringLiteral("GEOM_PLUGIN"));
                }
                if (Element *e = tableEntry(w, 23))
                    removeChildren(e, 0x0410);
                setU8(tableValue(w, 24), 1);
                renewObject(m_rt, k, QStringLiteral("SUBSCENE"), Obj::SubsceneWrapper);
                m_rt.containerChanged(k);
                return ok();
            }
            const auto id = assetIdOf(arg);
            if (!id || !s)
                return fail(why::invalidParameter());
            const Handle kh = k.handle;
            return withAssets({*id}, [kh, id](Commands &cmd) -> Reply { return cmd.assignSubscene(kh, *id); });
        }
        if (get) {
            if (!model::hasSubscene(rd) || refId.isNull())
                return ok();
            return ok(loc(k.get().objects.value(QStringLiteral("SUBSCENE"))));
        }
        if (v == QLatin1String("DELETE")) {
            Element *w = &k.mut().el;
            if (Element *e = tableEntry(w, 23))
                removeChildren(e, 0x0410);
            setU8(tableValue(w, 24), 0);
            dropObject(m_rt, k, QStringLiteral("SUBSCENE"));
            m_rt.containerChanged(k);
            return ok(); // SU-07: the template stays until the host closes
        }
        if (v == QLatin1String("IS_GROUPED"))
            return ok(QStringLiteral("1"));
        if (v == QLatin1String("UNGROUP") || v == QLatin1String("GROUP"))
            return fail(why::notAvailable());
        if (v == QLatin1String("SAVE_TO_DATABASE"))
            return ok(QStringLiteral("Subscene Tree Saved To Template Scene and DB."));
        if (v == QLatin1String("RE_ESTABLISH"))
            return ok(QStringLiteral("Subscene Tree loaded from Database."));
        return fail(why::invalidCommand(v));
    }
    // TL§6.5a: a scene loaded by Toggle (OBC_TL_OBJECT) is a tree instance in the container where
    // Viz has a subscene; its tree answers as Viz's `SUBSCENE*TREE GET` of the loaded copy does
    // (TL-Q10, CT§12.2: a control client reaches the copy's containers through it).
    if (s && prop == QLatin1String("TREE") && (get || v == QLatin1String("GET_EX"))
        && k.get().side.value(QStringLiteral("OBC_TL_OBJECT")).startsWith(QLatin1String("SCENE*"))) {
        QString rows = treeRows(m_rt, *s, k.inner, true, v == QLatin1String("GET_EX"), v == QLatin1String("GET_EX"), true);
        const QString prefix = m_rt.pathOf(k) + QStringLiteral("/g/");
        rows.replace(QStringLiteral(" {"), QStringLiteral(" {") + prefix);
        return ok(rows);
    }
    if (!model::hasSubscene(rd))
        return fail(why::atLocation(QStringLiteral("SUBSCENE")));
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("SubsceneWrapper"));
    if (prop == QLatin1String("NAME") && get)
        return ok(tpl ? tpl->name : QString());
    if (prop == QLatin1String("UUID") && get)
        return ok(refId.isNull() ? fmt::nullUuid() : refId.toEngineString(true));
    if (prop == QLatin1String("TREE") && v == QLatin1String("GET_EX")) {
        if (!tpl)
            return ok();
        QString rows = treeRows(m_rt, *tpl, tpl->roots, true, true, true, true);
        const QString prefix = m_rt.pathOf(k) + QStringLiteral("/g/");
        rows.replace(QStringLiteral(" {"), QStringLiteral(" {") + prefix);
        return ok(rows);
    }
    if (prop == QLatin1String("REQUESTED_FORMAT") || prop == QLatin1String("ACTIVE_FORMAT") || prop == QLatin1String("FOLLOW_MAIN_SCENE_FORMAT")) {
        const QString key = QStringLiteral("SUBSCENE*") + prop;
        if (get)
            return ok(k.get().side.value(key));
        if (v == QLatin1String("SET") && prop == QLatin1String("REQUESTED_FORMAT")) {
            k.mut().side.insert(key, c.raw.trimmed());
            m_rt.containerChanged(k);
            return ok();
        }
    }
    return fail(QStringLiteral("Command map is malformed"));
}

Reply Commands::assignSubscene(Handle kh, const codec::AssetId &id)
{
    Container *k = m_rt.container(kh);
    Scene *s = k ? m_rt.scene(k->scene) : nullptr;
    const AssetEntry e = m_rt.assets.value(id);
    if (!k || !s || !e.item || e.item->type != 48)
        return fail(QStringLiteral("could not load scene"));
    // SU-02: a template copy of the scene (channel=1, no session), its reference in list 2.
    const QString uuid = id.toEngineString(true);
    bool have = false;
    for (Scene *t : m_rt.scenes())
        have = have || (t->isTemplate && t->templateHost == s->handle && t->uuid == uuid);
    broadcast(QStringLiteral("INFORMATION Loading SCENE %1").arg(e.name));
    if (!have) {
        QString err;
        auto t = model::build(m_rt, *e.item, &err);
        if (!t)
            return fail(err);
        t->isTemplate = true;
        t->session = false;
        t->templateHost = s->handle;
        t->uuid = uuid;
        t->name = e.name;
        Scene *p = m_rt.addScene(std::move(t));
        m_rt.bind(p->handle, Obj::Scene, p->handle);
    }
    broadcast(QStringLiteral("INFORMATION_END "));
    Element *w = &k->mut().el;
    if (model::hasGeometry(w)) {
        removeChildren(w, 0x030D);
        setU8(kid(w, 0x030E), 0);
        dropObject(m_rt, *k, QStringLiteral("GEOM"));
        dropObject(m_rt, *k, QStringLiteral("GEOM_PLUGIN"));
    }
    Element *entry = tableEntry(w, 23);
    if (entry) {
        removeChildren(entry, 0x0410);
        Element v(0x0410);
        v.appendChild(Element::leaf(0x0004, u32Bytes(quint32(referenceIndex(*s, id)))));
        entry->appendChild(std::move(v));
    }
    setU8(tableValue(w, 24), 1);
    if (!k->get().objects.contains(QStringLiteral("SUBSCENE")))
        renewObject(m_rt, *k, QStringLiteral("SUBSCENE"), Obj::SubsceneWrapper);
    m_rt.containerChanged(*k);
    m_rt.structureChanged(*s);
    return ok();
}

Reply Commands::databaseGroup(ParsedCommand &c, Interpreter::Outcome *async)
{
    Q_UNUSED(async);
    AssetStore *store = m_in.assetStore();
    const QString &v = c.verb;
    if (c.location == QLatin1String("DATABASE") && v == QLatin1String("STATUS"))
        return ok(store ? store->statusLine() : QStringLiteral("DISCONNECTED \"\" \"\" \"\" 0 0"));
    if (c.location == QLatin1String("DATABASE") && (v == QLatin1String("LOCK") || v == QLatin1String("UNLOCK") || v == QLatin1String("ISLOCKED"))) {
        bool okId = false;
        const codec::AssetId id = codec::AssetId::parse(c.args.value(0), &okId);
        if (!okId)
            return fail(why::invalidParameter());
        if (!store || !store->isOnline())
            return fail(QStringLiteral("not logged in to the asset server"));
        struct Pending {
            std::optional<Reply> reply;
            std::function<void(Reply)> done;
        };
        auto st = std::make_shared<Pending>();
        auto finish = [st](Reply r) {
            st->reply = r;
            if (st->done)
                st->done(r);
        };
        if (v == QLatin1String("LOCK"))
            store->lock(id, [finish](const QString &e) { finish(e.isEmpty() ? ok() : fail(e)); });
        else if (v == QLatin1String("UNLOCK"))
            store->unlock(id, [finish](const QString &) { finish(ok()); });
        else
            store->lockingUser(id, [finish](int user, const QString &) { finish(ok(user ? QStringLiteral("1") : QStringLiteral("0"))); });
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
    if (c.location == QLatin1String("DATABASE*NAME") || c.location == QLatin1String("DATABASE*PATH"))
        return fail(why::notAvailable()); // S-29 (D)
    return fail(why::notAvailable());
}

} // namespace obc::native
