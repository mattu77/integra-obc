// GFX channels as scenes use them (specs/render/gfx-channels.md GFX§2, §3; user decision
// 2026-11-20: the 32 GFX channels are engine-global like Live and Clip channels). A scene's
// `#S*GFX*<n>` reads and writes its own record of channel n (the common media-asset part as
// Live, LI§2.4, and the GFX block of GFX§2.3), exactly as its Live / Clip records; the
// channel's scene (SET_OBJECT) and its render settings are the engine's channel n, which
// every scene's GFX<n> shows. Locations below `#S*GFX*<n>` that are not channel properties
// resolve in the channel's scene (GFX§2.5).
#include "Commands.h"
#include "AssetStore.h"
#include "Elements.h"
#include "ScriptBridge.h"
#include "Model.h"
#include "Persistence.h"
#include "Stage.h"

#include "codec/LiveChannels.h"
#include "render/LiveInputs.h"

#include <QLoggingCategory>

namespace obc::native {

using namespace el;
using codec::MediaKind;

namespace {

Q_LOGGING_CATEGORY(lcGfxCmd, "obc.native.gfx")

const QString kAssignFailed = QStringLiteral("Assigning object to GFX channel failed, check log for details.");

Element *leafBefore(Element *rec, quint16 id, const QByteArray &payload, std::initializer_list<quint16> before)
{
    if (Element *e = kid(rec, id))
        return e;
    int at = -1;
    for (quint16 b : before)
        if ((at = indexOf(rec, b)) >= 0)
            break;
    Element &e = at >= 0 ? rec->insertChild(rec->partOfChild(at), Element::leaf(id, payload)) : rec->appendChild(Element::leaf(id, payload));
    return &e;
}

// A GFX block leaf, missing in an older record (no 3FFE, GFX§3.4): before the stage list / trailer.
Element *gfxLeaf(Element *rec, quint16 id, const QByteArray &payload)
{
    return leafBefore(rec, id, payload, {0x0223, 0x2101});
}

Element *keyedValue(Element *rec, quint32 key, const QByteArray &payload)
{
    if (Element *v = tableValue(rec, key))
        return v;
    Element entry = Element::leaf(0x0007, u32Bytes(key));
    entry.appendChild(Element::leaf(0x0410, payload));
    int at = indexOf(rec, 0x0223);
    if (at < 0)
        at = indexOf(rec, 0x2101);
    Element &e = at >= 0 ? rec->insertChild(rec->partOfChild(at), std::move(entry)) : rec->appendChild(std::move(entry));
    return e.child(0x0410);
}

QString cameraName(qint32 c)
{
    return c < 0 ? QStringLiteral("MAIN_SCENE") : c == 0 ? QStringLiteral("AUTO") : QString::number(c);
}

bool onlyOne(const QString &a)
{
    const auto x = fmt::number(a);
    return x && *x == 1;
}

} // namespace

QString Commands::gfxChannelData(Scene &s, int n)
{
    // GFX§2.4: the Live layout with the GFX fields (31, 32, 35, 36, 41, 42, 50).
    auto g = [&](const char *p) {
        ParsedCommand q = ParsedCommand::parse(QStringLiteral("%1*GFX*%2*%3 GET").arg(loc(s.handle)).arg(n).arg(QLatin1String(p)));
        return gfxChannel(s, q, 1).payload;
    };
    const QStringList res = g("RESOLUTION").split(u' ');
    QStringList f{QString::number(n - 1), g("TARGET"), g("POS_X"), g("POS_Y"), g("SIZE_X"), g("SIZE_Y")};
    for (const char *p : {"CROP_LEFT", "CROP_RIGHT", "CROP_TOP", "CROP_BOTTOM", "ALPHA", "PRIORITY"})
        f << g(p);
    f << QStringLiteral("0") << g("ACTIVE") << QStringLiteral("{}") << QStringLiteral("{}") << QStringLiteral("{}") << QStringLiteral("{}")
      << (g("FORMAT") == QLatin1String("1") ? QStringLiteral("RGBA") : QStringLiteral("RGB")) << g("AUDIO_VOLUME") << g("KEYING_MODE")
      << QStringLiteral("0") << QStringLiteral("{}");
    f << QStringLiteral("0") << QStringLiteral("0") << QStringLiteral("0") << QStringLiteral("1") << QStringLiteral("0") << QStringLiteral("0")
      << QStringLiteral("0") << g("CONTROLLED_ANIMATION") << g("FORCE_KEY") << QStringLiteral("0") << QStringLiteral("0") << res.value(0)
      << res.value(1);
    f << QStringLiteral("0") << QStringLiteral("0") << QStringLiteral("0") << QStringLiteral("0") << g("CURRENT_CAMERA") << g("KEEP_ASPECT")
      << QStringLiteral("{}") << QStringLiteral("{}");
    f << QStringLiteral("0") << QStringLiteral("0") << QStringLiteral("0") << QStringLiteral("0") << QStringLiteral("0");
    f << QStringLiteral("{%1 %2 %3}").arg(res.value(0), res.value(1), g("RESOLUTION_DEFAULT"));
    return f.join(u' ');
}

void Commands::pushGfxSettings(Scene &s, int n)
{
    if (n < 1 || n > 32 || s.gfxChannel)
        return; // a channel's own scene does not set channels (its GFX<n> are the engine's)
    const Element *rec = codec::mediaChannelRecord(s.document(), MediaKind::Gfx, n);
    const codec::GfxBlock b = codec::decodeGfxBlock(rec);
    const codec::LiveChannelSettings c = codec::decodeLiveRecord(rec, n, MediaKind::Gfx);
    GfxChannelState &st = m_rt.gfx[size_t(n)];
    st.owner = s.handle;
    st.camera = b.camera;
    st.size = b.width && b.height ? QSize(int(b.width), int(b.height)) : QSize();
    st.forceKey = c.forceKey;
    st.controlled = c.controlledAnimation;
    st.requestedFormat = b.requestedFormat;
    render::live::setResolution(codec::GfxPictureBase + n, st.size.isValid() ? st.size : m_rt.outputSize);
}

std::optional<Reply> Commands::gfxProperty(Scene &s, int n, ParsedCommand &c, const QString &prop)
{
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *rec = codec::mediaChannelRecord(s.document(), MediaKind::Gfx, n);
    const codec::GfxBlock b = codec::decodeGfxBlock(rec);
    const QSize out = m_rt.outputSize.isValid() ? m_rt.outputSize : QSize(1920, 1080);
    auto changed = [&](bool render) {
        m_rt.globalsChanged(s);
        if (render)
            pushGfxSettings(s, n);
    };
    if (get) {
        if (prop == QLatin1String("AVAILABLE"))
            return ok(QStringLiteral("1")); // every GFX channel (GFX§1.1 [V])
        if (prop == QLatin1String("ACTIVE_FORMAT"))
            return ok(QStringLiteral("default"));
        if (prop == QLatin1String("AUX_OUTPUT"))
            return ok(QStringLiteral("OFF"));
        if (prop == QLatin1String("DATA"))
            return ok(gfxChannelData(s, n));
    }
    if (prop == QLatin1String("CURRENT_CAMERA")) {
        // GFX§2.3: MAIN_SCENE, AUTO, 1 … 16 by name; anything else stores MAIN_SCENE.
        if (get)
            return ok(cameraName(b.camera));
        if (set) {
            const QString a = c.args.value(0);
            qint32 cam = -1;
            bool okn = false;
            const int k = a.toInt(&okn);
            if (a == QLatin1String("AUTO"))
                cam = 0;
            else if (okn && k >= 1 && k <= 16 && QString::number(k) == a)
                cam = k;
            if (rec)
                setU32(gfxLeaf(rec, 0x1804, u32Bytes(0)), quint32(cam));
            changed(true);
            return ok();
        }
    }
    if (prop == QLatin1String("RESOLUTION")) {
        if (get)
            return ok(b.width && b.height ? QStringLiteral("%1 %2").arg(b.width).arg(b.height) : QStringLiteral("%1 %2").arg(out.width()).arg(out.height()));
        if (set) {
            if (c.args.size() < 2)
                return fail(why::arguments());
            qint64 w = c.args[0].toLongLong(), h = c.args[1].toLongLong();
            const bool negative = w < 0 || h < 0;
            if (w == 0 || h == 0) {
                w = h = 0; // back to the default
            } else {
                w = std::clamp<qint64>(w < 0 ? 1 : w, 1, 16384);
                h = std::clamp<qint64>(h < 0 ? 1 : h, 1, 16384);
            }
            if (rec) {
                setU32(gfxLeaf(rec, 0x1802, u32Bytes(0)), quint32(w));
                setU32(gfxLeaf(rec, 0x1803, u32Bytes(0)), quint32(h));
            }
            changed(true);
            if (negative)
                return fail(QStringLiteral("Negative resolution values are not allowed"));
            return ok();
        }
    }
    if (prop == QLatin1String("RESOLUTION_DEFAULT")) {
        const bool isDefault = !(b.width && b.height);
        if (get)
            return ok(isDefault ? QStringLiteral("1") : QStringLiteral("0"));
        if (set) {
            const auto x = fmt::number(c.args.value(0));
            const bool on = x && *x != 0;
            if (rec) {
                // SET 0 keeps the size in use as an explicit one (GFX§2.3 [V]).
                const QSize keep = isDefault ? out : QSize(int(b.width), int(b.height));
                setU32(gfxLeaf(rec, 0x1802, u32Bytes(0)), on ? 0 : quint32(keep.width()));
                setU32(gfxLeaf(rec, 0x1803, u32Bytes(0)), on ? 0 : quint32(keep.height()));
            }
            changed(true);
            return ok();
        }
    }
    if (prop == QLatin1String("REQUESTED_FORMAT")) {
        if (get)
            return ok(b.requestedFormat);
        if (set) {
            if (rec)
                setString(keyedValue(rec, 0x00000001, stringBytes(QStringLiteral("default"))), fmt::engineString(c.raw));
            changed(true);
            return ok();
        }
    }
    static const struct {
        const char *prop;
        quint16 id;
        quint8 def;
        bool render;
    } bools[] = {{"FORCE_KEY", 0x1139, 0, true}, {"LENSDISTORTION", 0x1805, 0, false}, {"CUBEMAP", 0x1806, 0, false}};
    for (const auto &bf : bools) {
        if (prop != QLatin1String(bf.prop))
            continue;
        if (get)
            return ok(QString::number(getU8(kid(rec, bf.id), bf.def)));
        if (set) {
            if (rec)
                setU8(bf.id == 0x1139 ? gfxLeaf(rec, bf.id, QByteArray(1, '\0')) : gfxLeaf(rec, bf.id, QByteArray(1, '\0')), onlyOne(c.args.value(0)) ? 1 : 0);
            changed(bf.render);
            return ok();
        }
    }
    if (prop == QLatin1String("CONTROLLED_ANIMATION") && set) {
        if (rec)
            setU8(gfxLeaf(rec, 0x1138, QByteArray(1, '\0')), onlyOne(c.args.value(0)) ? 1 : 0);
        changed(true);
        return ok();
    }
    if (prop == QLatin1String("KEEP_ASPECT")) {
        if (get)
            return ok(QString::number(getU8(kid(rec, 0x113C), 1)));
        if (set) {
            if (rec)
                setU8(gfxLeaf(rec, 0x113C, QByteArray(1, '\1')), onlyOne(c.args.value(0)) ? 1 : 0);
            changed(false);
            return ok();
        }
    }
    if (prop == QLatin1String("CUBEMAP*RESOLUTION")) {
        if (get)
            return ok(QString::number(b.cubeResolution));
        if (set) {
            bool okn = false;
            const int r = c.args.value(0).toInt(&okn);
            if (!okn || r < 128 || r > 4096 || (r & (r - 1)) != 0)
                return fail(QStringLiteral("Invalid setting, cubemap resolution must be 2^n and >= 128 and <= 4096"));
            if (rec)
                setU32(gfxLeaf(rec, 0x1807, u32Bytes(2048)), quint32(r));
            changed(false);
            return ok();
        }
    }
    if (prop == QLatin1String("CUBEMAP*FACES")) {
        if (get)
            return ok(b.cubeFaces);
        if (set) {
            if (c.args.isEmpty())
                return fail(why::arguments());
            static const QStringList faces{QStringLiteral("FRONT"), QStringLiteral("BACK"), QStringLiteral("LEFT"), QStringLiteral("RIGHT"),
                                           QStringLiteral("TOP"), QStringLiteral("BOTTOM")};
            QStringList chosen;
            bool all = false;
            for (const QString &a : std::as_const(c.args)) {
                if (a == QLatin1String("ALL"))
                    all = true;
                else if (faces.contains(a) && !chosen.contains(a))
                    chosen << a;
            }
            QString text;
            if (all || chosen.size() == faces.size())
                text = QStringLiteral("ALL");
            else
                for (const QString &f : std::as_const(chosen))
                    text += f + u' ';
            if (rec)
                setString(gfxLeaf(rec, 0x1808, stringBytes(QStringLiteral("ALL"))), text);
            changed(false);
            return ok();
        }
    }
    if (prop == QLatin1String("WINMASK_AWARENESS")) {
        if (get)
            return ok(b.winmask ? QStringLiteral("1") : QStringLiteral("0"));
        if (set) {
            if (rec)
                setU8(keyedValue(rec, 0x00030000, QByteArray(1, '\1')), onlyOne(c.args.value(0)) ? 1 : 0);
            changed(false);
            return ok();
        }
    }
    if (prop == QLatin1String("NDI_AUX*MODE")) {
        // Kept (GFX§1.5 [V]): key 0x00010020, 0 INACTIVE / 1 SEND; no effect (GFX§8.7).
        Element *e = tableValue(rec, 0x00010020);
        if (get)
            return ok(getU32(e) == 1 ? QStringLiteral("SEND") : QStringLiteral("INACTIVE"));
        if (set) {
            const QString a = c.args.value(0);
            if (rec && (a == QLatin1String("SEND") || a == QLatin1String("INACTIVE")))
                setU32(keyedValue(rec, 0x00010020, u32Bytes(0)), a == QLatin1String("SEND") ? 1 : 0);
            changed(false);
            return ok();
        }
    }
    return std::nullopt;
}

Reply Commands::gfxChannel(Scene &s, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first); // GFX <n> …
    const QString &v = c.verb;
    bool okn = false;
    const int n = steps.value(1).toInt(&okn);
    if (steps.size() < 2 || !okn)
        return fail(why::invalidCommand(v));
    if (n < 1 || n > 32)
        return fail(why::outOfRange());
    const QStringList rest = steps.mid(2);
    const QString prop = rest.join(u'*');
    GfxChannelState &st = m_rt.gfx[size_t(n)];
    Scene *inst = m_rt.scene(st.instance);
    if (rest.isEmpty()) {
        if (v == QLatin1String("SET_OBJECT"))
            return gfxSetObject(s, n, c);
        if (v == QLatin1String("GET_OBJECT"))
            return ok(inst ? loc(inst->handle) : QString());
        if (v == QLatin1String("GET_OBJECT_LOCATION_PATH")) {
            const QString na = QStringLiteral("Location path of the scene is not available. ");
            if (!inst)
                return fail(QStringLiteral("Gfx channel doesn't contain a scene. ERROR <%1 > : ").arg(c.text) + na);
            if (st.locationPath.isEmpty())
                return fail(na);
            return ok(st.locationPath);
        }
        if (v == QLatin1String("CREATE_ANIMATION_CHANNEL"))
            return liveChannel(s, n, c, first + 2, MediaKind::Gfx);
        return fail(why::invalidCommand(v));
    }
    if (std::optional<Reply> r = gfxProperty(s, n, c, prop))
        return *r;
    // The common media-asset part (LI§2.4) on the record; anything else is forwarded (GFX§2.5).
    Reply r = liveChannel(s, n, c, first + 2, MediaKind::Gfx);
    if (!r.error || r.reason != why::invalidCommand(v))
        return r;
    if (!inst)
        return fail(why::atLocation(QStringLiteral("<FUNC>")));
    ParsedCommand d = c;
    d.steps = QStringList{loc(inst->handle)} + rest;
    return sceneObject(*inst, d, 1);
}

Handle Commands::gfxInstance(int n, const codec::AssetId &id, bool broadcastLoading)
{
    GfxChannelState &st = m_rt.gfx[size_t(n)];
    const QString uuid = id.toEngineString(true);
    if (Scene *have = m_rt.scene(st.clones.value(uuid)))
        return have->handle; // the cached clone (GFX§1.3 [V]: the same handle again)
    const AssetEntry e = m_rt.assets.value(id);
    if (!e.item || e.item->type != 48)
        return 0;
    if (broadcastLoading)
        broadcast(QStringLiteral("INFORMATION Loading SCENE %1").arg(e.name));
    QString err;
    auto t = model::build(m_rt, *e.item, &err);
    if (!t) {
        qCWarning(lcGfxCmd).noquote() << "Could not load object" << uuid << err;
        if (broadcastLoading)
            broadcast(QStringLiteral("INFORMATION_END "));
        return 0;
    }
    persist::applyIdentityTo(*t, *e.item);
    t->isTemplate = true; // not a session scene: not listed, not saved by the GUI
    t->session = false;
    t->gfxChannel = n;
    for (const codec::AssetId &r : t->references)
        m_rt.addAssetClosure(*t, r);
    Scene *p = m_rt.addScene(std::move(t));
    m_rt.bind(p->handle, Obj::Scene, p->handle);
    expandMaterialReferences(*p);
    expandGeometryReferences(*p);
    if (!m_client.noScriptInit)
        m_in.scripts().sceneLoaded(*p);
    st.clones.insert(uuid, p->handle);
    if (broadcastLoading)
        broadcast(QStringLiteral("INFORMATION_END "));
    return p->handle;
}

Reply Commands::gfxSetObject(Scene &s, int n, ParsedCommand &c)
{
    QString arg = fmt::engineString(c.raw).trimmed();
    const Handle sh = s.handle;
    // The record's scene reference (1801 <0004 [i]>, GFX§3.2), written only with a scene.
    auto writeRef = [](Commands &cmd, Scene &host, int ch, const QString &uuid) {
        Element *rec = codec::mediaChannelRecord(host.document(), MediaKind::Gfx, ch);
        if (!rec)
            return;
        bool okId = false;
        const codec::AssetId id = codec::AssetId::parse(uuid, &okId);
        if (uuid.isEmpty() || !okId || id.isNull()) {
            removeChildren(rec, 0x1801);
            return;
        }
        Element *h = kid(rec, 0x1801);
        if (!h) {
            int at = indexOf(rec, 0x3FFE);
            at = at >= 0 ? at + 1 : indexOf(rec, 0x1804);
            if (at < 0)
                at = std::max(0, indexOf(rec, 0x2101));
            h = &rec->insertChild(rec->partOfChild(at), Element(0x1801));
        }
        removeChildren(h, 0x0004);
        h->appendChild(Element::leaf(0x0004, u32Bytes(quint32(cmd.referenceIndex(host, id)))));
    };
    // The channel takes the scene (refused for a cycle: the scene uses channel n, GFX§8.2.3).
    auto assign = [writeRef, n, sh](Commands &cmd, Handle instance, const QString &locationPath, const QString &uuid) -> Reply {
        Runtime &rt = cmd.rt();
        Scene *host = rt.scene(sh);
        if (!host)
            return fail(why::invalidLocation());
        GfxChannelState &st = rt.gfx[size_t(n)];
        const Handle before = st.instance;
        const QString beforePath = st.locationPath;
        st.instance = instance;
        if (instance == sh || rt.gfxCycle(n)) {
            st.instance = before;
            st.locationPath = beforePath;
            qCWarning(lcGfxCmd).noquote() << (instance == sh ? "Self-referencing is NOT supported by GFX channels!" : "GFX channel cycle: the scene uses its own channel");
            return fail(kAssignFailed);
        }
        st.locationPath = locationPath;
        writeRef(cmd, *host, n, uuid);
        cmd.pushGfxSettings(*host, n);
        rt.globalsChanged(*host);
        return ok();
    };
    if (arg.isEmpty() || arg == QLatin1String("\"\"")) {
        GfxChannelState &st = m_rt.gfx[size_t(n)];
        st.instance = 0;
        st.locationPath.clear();
        writeRef(*this, s, n, QString());
        m_rt.globalsChanged(s);
        return ok();
    }
    // An existing scene by handle: that scene itself (GFX§1.3 [V]).
    QString h = arg;
    if (h.startsWith(QLatin1String("SCENE*#")))
        h = h.mid(6);
    if (h.startsWith(u'#')) {
        bool okh = false;
        Scene *t = m_rt.scene(handleOf(h, &okh));
        if (!okh || !t) {
            qCWarning(lcGfxCmd).noquote() << "Could not load object" << arg;
            return fail(kAssignFailed);
        }
        QString path;
        if (!t->name.isEmpty()) {
            QString folder = t->folder;
            if (folder.startsWith(u'/'))
                folder.remove(0, 1);
            path = QStringLiteral("SCENE*") + (folder.isEmpty() ? t->name : folder + u'/' + t->name);
        }
        return assign(*this, t->handle, t->uuid.isEmpty() ? QString() : path, t->uuid);
    }
    if (arg.startsWith(QLatin1String("IMAGE*")) || arg.startsWith(QLatin1String("GEOM*")) || arg.startsWith(QLatin1String("MATERIAL")) || arg.startsWith(QLatin1String("FONT*"))) {
        qCWarning(lcGfxCmd).noquote() << "Could not load object" << arg;
        return fail(kAssignFailed);
    }
    AssetStore *store = m_in.assetStore();
    Interpreter *in = &m_in;
    ClientContext *client = &m_client;
    // Then the clone of the scene's asset (fetched with its closure when needed).
    auto withScene = [in, client, n, assign](const codec::AssetId &id, const QString &locationPath, std::function<void(Reply)> done) {
        auto finish = [in, client, n, assign, id, locationPath, done] {
            Commands cmd(*in, *client);
            const Handle t = cmd.gfxInstance(n, id, true);
            if (!t) {
                qCWarning(lcGfxCmd).noquote() << "Could not load object" << id.toEngineString(true);
                return done(fail(kAssignFailed));
            }
            done(assign(cmd, t, locationPath, id.toEngineString(true)));
        };
        Runtime &rt = in->runtime();
        if (rt.assets.value(id).item || !in->assetStore())
            return finish();
        in->assetStore()->fetchClosure(id, [in, finish](QList<codec::AssetItem> items, QString) {
            for (const codec::AssetItem &it : items)
                cacheItem(in->runtime(), it);
            finish();
        });
    };
    if (arg.startsWith(u'<')) {
        bool okId = false;
        const codec::AssetId id = codec::AssetId::parse(arg, &okId);
        if (!okId)
            return fail(kAssignFailed);
        return later([withScene, id](std::function<void(Reply)> done) { withScene(id, QString(), done); });
    }
    // SCENE*<path>, SCENE*/<path> or a bare path.
    QString p = arg.startsWith(QLatin1String("SCENE*")) ? arg.mid(6) : arg;
    if (!p.startsWith(u'/'))
        p.prepend(u'/');
    if (!store)
        return fail(kAssignFailed);
    const QString locationPath = QStringLiteral("SCENE*") + p.mid(1);
    return later([store, p, withScene, locationPath](std::function<void(Reply)> done) {
        store->findFile(p, 48, [withScene, locationPath, done](std::optional<codec::AssetId> id) {
            if (!id) {
                qCWarning(lcGfxCmd).noquote() << "Could not load object" << locationPath;
                return done(fail(kAssignFailed));
            }
            withScene(*id, locationPath, done);
        });
    });
}

void Commands::loadSceneGfx(Scene &s)
{
    if (s.gfxChannel)
        return;
    for (int n = 1; n <= 32; ++n) {
        const Element *rec = codec::mediaChannelRecord(s.document(), MediaKind::Gfx, n);
        const codec::GfxBlock b = codec::decodeGfxBlock(rec);
        if (!b.hasScene)
            continue;
        const codec::AssetId id = b.sceneRef < quint32(s.references.size()) ? s.references[int(b.sceneRef)] : codec::AssetId();
        const Handle t = id.isNull() ? 0 : gfxInstance(n, id, false);
        if (!t) {
            // A referenced scene missing from the hub: the channel stays as it was (GFX§3.3 [I]).
            broadcast(QStringLiteral("MESSAGE Missing GFX%1 scene %2").arg(n).arg(id.toEngineString(true)));
            broadcast(QStringLiteral("MESSAGE_END "));
            continue;
        }
        GfxChannelState &st = m_rt.gfx[size_t(n)];
        const Handle before = st.instance;
        st.instance = t;
        if (t == s.handle || m_rt.gfxCycle(n)) {
            st.instance = before;
            continue;
        }
        st.locationPath.clear(); // after a load the path is not available (GFX§2.2 [V])
        pushGfxSettings(s, n);
    }
}

void Commands::gfxControlledStage(Scene &s, const QString &verb)
{
    // GFX§8.2.6 [I]: CONTROLLED_ANIMATION 1 — the scene's stage verb runs on the channel's scene too.
    static int depth = 0;
    if (depth > 8)
        return;
    ++depth;
    for (int n = 1; n <= 32; ++n) {
        const codec::LiveChannelSettings c = codec::decodeLiveRecord(codec::mediaChannelRecord(s.document(), MediaKind::Gfx, n), n, MediaKind::Gfx);
        Scene *inst = m_rt.scene(m_rt.gfx[size_t(n)].instance);
        if (!c.controlledAnimation || !inst || inst == &s)
            continue;
        ParsedCommand d = ParsedCommand::parse(QStringLiteral("%1*STAGE %2").arg(loc(inst->handle), verb));
        stageObject(*inst, d, 2);
    }
    --depth;
}

} // namespace obc::native
