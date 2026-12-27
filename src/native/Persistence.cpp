#include "Persistence.h"

#include "AssetStore.h"
#include "Elements.h"
#include "Merged.h"
#include "Model.h"
#include "ScriptBridge.h"
#include "Stage.h"
#include "Thumbnails.h"
#include "SceneMirror.h"
#include "V4Scene.h"
#include "V4Text.h"

#include "render/SceneEvaluator.h"

#include "codec/VdbFile.h"

#include <QDateTime>
#include <QImage>

#include <cmath>
#include <cstring>
#include <QHash>
#include <QSet>

namespace obc::native::persist {

using namespace el;

namespace {

// The version that saved the file (the first field of VERSION GET, S-13):
// the newest revision note's `ver=`.
QString savedByVersion(const codec::AssetItem &item)
{
    const codec::AssetUnit *u = item.unit("VERSION");
    if (!u)
        return QStringLiteral("0.0.0.0");
    const auto v = codec::VersionUnit::parse(u->bytes);
    if (!v)
        return QStringLiteral("0.0.0.0");
    for (const codec::VersionUnit::Note &n : v->notes) {
        const QString t = QString::fromLatin1(n.text);
        const qsizetype i = t.indexOf(QLatin1String("ver="));
        if (i >= 0)
            return t.mid(i + 4).section(u';', 0, 0);
    }
    return QStringLiteral("0.0.0.0");
}

void applyIdentity(Scene &s, const codec::AssetItem &item)
{
    s.uuid = item.id.toEngineString(true);
    s.name = QString::fromUtf8(item.name);
    const QString p = item.path.isEmpty() ? QString() : u'/' + item.path;
    s.folder = p.section(u'/', 0, -2);
    if (s.folder.isEmpty())
        s.folder = QStringLiteral("/");
    s.versionText = savedByVersion(item);
}

// The reference holders of a document in pre-order (S§3.4, NP§2.4): the
// u32 at `offset` of each element is a link-list index. Every `<0004 [u32 i]>`
// leaf is one, wherever it sits: texture slots `0777`, `078B` and `078C`,
// geometry assets `030F`, container slots 1 and 23, GFX `1801`, image
// parameters `062C`, the V4 text's font faces (`20F4` key 2, S§8.6) and any
// holder not described yet (a corpus of 4611 blobs has no `0004` leaf of four
// bytes that is not a reference, S§3.4). A classic text's font is
// `0760 { 0001 [u32 0, u32 index] }` (QUESTIONS R2k-1).
struct Holder {
    Element *el;
    int offset;
};
void collectHolders(Element *e, const Element *parent, QList<Holder> &out)
{
    for (Element &k : e->children) {
        if (k.id == 0x0004 && k.children.empty() && k.payloadSize() == 4)
            out.append({&k, 0});
        if (k.id == 0x0001 && e->id == 0x0760 && parent && parent->id == 0x0550 && k.payloadSize() >= 8)
            out.append({&k, 4});
        collectHolders(&k, e, out);
    }
}

void collectNotSaved(Runtime &rt, Scene &s, QStringList *out)
{
    if (!out)
        return;
    for (Container *k : rt.preorder(s))
        for (auto it = k->get().side.cbegin(); it != k->get().side.cend(); ++it)
            if (!it.key().startsWith(QLatin1String("SET_KEY*"))
                // a V4 text's editing state the file does not hold (TV§14.1: the other
                // orientation's values, a size or colour set with an empty selection)
                && !it.key().startsWith(QLatin1String("V4TEXT*"))
                // the light type is the class id of the slot header (render R2, S§11.2)
                && it.key() != QLatin1String("LIGHT*OBJECT_TYPE"))
                out->append(QStringLiteral("%1 %2").arg(getString(kid(&k->get().el, 0x0317)), it.key()));
    for (auto it = s.side.cbegin(); it != s.side.cend(); ++it)
        if (!it.key().startsWith(QLatin1String("SET_KEY*")) && !it.key().startsWith(QLatin1String("ANIMATION_OFFSET*")))
            out->append(QStringLiteral("scene %1").arg(it.key()));
}

} // namespace

void applyIdentityTo(Scene &s, const codec::AssetItem &item)
{
    applyIdentity(s, item);
}

void remapReferences(codec::Element &root, const std::function<quint32(quint32)> &f)
{
    QList<Holder> holders;
    collectHolders(&root, nullptr, holders);
    for (const Holder &hd : holders) {
        QByteArray pl = hd.el->payload();
        if (pl.size() < hd.offset + 4)
            continue;
        const quint32 old = el::u32(pl.mid(hd.offset, 4));
        pl.replace(hd.offset, 4, u32Bytes(f(old)));
        hd.el->setPayload(pl);
    }
}

codec::AssetItem buildItem(Commands &cmd, Scene &s, QStringList *notSaved)
{
    Runtime &rt = cmd.rt();
    // NR§7.3: animated properties are saved with their value at the current time.
    stage::evaluateRunning(rt, s);
    // Directors (S§12.2): 0428 holds the director's time at the save (V:10,
    // eval_show05: 0.5 after SHOW 0.5), and the V4 table key 4 carries a copy
    // of the event channel 042A/02CE (V:07 parts_v4) [I].
    for (const stage::DirNode &d : stage::directors(s)) {
        if (!d.dir)
            continue;
        if (d.index > 0)
            setF64(kid(d.dir, 0x0428), stage::directorTime(rt, s, d.handle));
        const Element *events = path(d.dir, {0x042A, 0x02CE});
        Element *copy = path(tableValue(d.dir, 4), {0x200C, 0x200E, 0x2000, 0x2002});
        if (events && copy && kid(copy, 0x02CE))
            setChild(copy, *events);
        // Key 3 carries a copy of the action channels, the same element by element (S§12.7).
        if (Element *table = path(tableValue(d.dir, 3), {0x200C, 0x200E, 0x2000, 0x2002, 0x2003})) {
            const Element *actions = kid(d.dir, 0x042B);
            quint64 count = 0;
            if (actions)
                for (const Element &a : actions->children)
                    count += a.id == 0x02CB ? 1 : 0;
            Element *data = kid(table, 0x2005);
            if (!data && count)
                data = &table->appendChild(Element(0x2005)); // a table of no channels has none
            if (data) {
                while (!data->children.empty())
                    data->removeChild(int(data->children.size()) - 1);
                if (actions)
                    for (const Element &a : actions->children)
                        if (a.id == 0x02CB)
                            data->appendChild(a);
            }
            if (Element *n = kid(table, 0x2004))
                n->setPayload(QByteArray(reinterpret_cast<const char *>(&count), 8));
        }
    }
    QList<Handle> order;
    Element root = merged::storedRoot(rt, s, &order); // MS§6.1: merged geometries in their stored form
    // TV§2.1: a V4 text read with fewer keys than its schema is written with all of them
    // (complete texts stay byte for byte).
    v4text::completeAll(&root);
    // A linked, unedited material definition is saved as the reference to its
    // asset (S§6.2), keeping the hub link.
    {
        int i = 0;
        model::forEachContainerElement(root.child(0x0690), [&](Element *c, int) {
            Container *k = i < order.size() ? rt.container(order[i]) : nullptr;
            ++i;
            if (k)
                cmd.materialReferenceValue(s, *k, tableValue(c, 1));
        });
    }
    // Shader plugins as a save writes them (PSH§2.4 [V]): a tracked centre, an unresolved reference.
    {
        int i = 0;
        model::forEachContainerElement(root.child(0x0690), [&](Element *c, int) {
            Container *k = i < order.size() ? rt.container(order[i]) : nullptr;
            ++i;
            Element *inst = el::kid(el::kid(c, 0x0335), 0x0A80);
            if (k && inst)
                cmd.shaderSaveValues(s, *k, inst);
        });
    }
    // Window Mask (window-mask.md PWM§7 [V]): a V3 scene whose Window Mask tracks a container
    // is saved with the POSITION / SIZE its tracking made of the box (in percent, PWM§4.1) in
    // place of the manual values, which stay what the commands answer. The engine stores the
    // values of its last frame; here the scene is evaluated as it is now, for the output frame.
    if (!s.v4) {
        auto tracking = [](const Element *c) {
            const Element *w = path(c, {0x0331, 0x0A00});
            return w && getU8(kid(c, 0x0332), 0) != 0 && getU8(kid(w, 0x0A06), 0) != 0;
        };
        bool any = false;
        model::forEachContainerElement(root.child(0x0690), [&](Element *c, int) { any = any || tracking(c); });
        if (any) {
            SceneMirror &m = rt.mirror(s);
            render::EvalOptions eo;
            eo.animate = false;
            eo.camera = s.currentCamera;
            eo.v4 = v4Settings(s);
            eo.outputSize = rt.outputSize;
            const render::EvaluatedScene e = render::SceneEvaluator::evaluate(m.live(), eo);
            int i = 0;
            model::forEachContainerElement(root.child(0x0690), [&](Element *c, int) {
                const Handle h = i < order.size() ? order[i] : 0;
                ++i;
                if (!h || !tracking(c))
                    return;
                const auto it = e.windowMaskStored.constFind(m.node(h));
                Element *w = path(c, {0x0331, 0x0A00});
                if (it == e.windowMaskStored.cend() || !w)
                    return;
                for (int f = 0; f < 4; ++f)
                    if (Element *v = kid(w, quint16(0x0A01 + f)))
                        setF32(v, (*it)[size_t(f)]);
            });
        }
    }
    // The scene video fields as the save writes them (GMA§3.1, §3.2).
    videoFieldsForSave(s, root.child(0x0690));
    // VP§1, §2: run flags and the script instances (06B1).
    cmd.interp().scripts().writeSaveState(s, root);
    // 0690/1821: content flags (S§4 [?]; derived from the corpus scenes [I]):
    // 1 a function plugin, 4 a geometry, 16 a classic texture, 64 a container script.
    quint32 content = 0;
    for (Container *k : rt.preorder(s)) {
        Element *c = &const_cast<ContainerData &>(k->get()).el;
        if (!model::functionNames(c).isEmpty())
            content |= 1;
        if (model::hasGeometry(c))
            content |= 4;
        if (model::has(c, 0x0322))
            content |= 16;
        if (model::hasScript(c))
            content |= 64;
    }
    if (Element *flags = kid(kid(&root, 0x0690), 0x1821))
        flags->setPayload(u32Bytes(content));
    // Link list 2 (NP§2.4, S§3.4). Every holder is a `<0004 [i]>` leaf or a classic
    // font, so the ids in use are known. The references the scene was loaded with (or
    // last saved with) come first, in their order; references assigned in the session
    // follow in first-appearance order. Unused loaded references are dropped (as the
    // engine drops a replaced font, render/text-fix.md §4) only when every loaded
    // reference is an asset of a kind whose holders OBC decodes. Otherwise (a missing
    // asset, a kind OBC does not know) every loaded reference keeps its place, used or
    // not: a holder OBC cannot see may name it, and its index must not move. The
    // indices are rewritten through the map.
    QList<Holder> holders;
    collectHolders(&root, nullptr, holders);
    // Plugin IMAGE parameters stored as the uuid text (`062C "<uuid>"`) name their image without a holder;
    // the reference list keeps it (b4b §8: DisplacementMap's image [V]).
    QList<codec::AssetId> imageParams;
    std::function<void(const Element &)> collectImageParams = [&](const Element &e) {
        for (const Element &k : e.children) {
            if (k.id == 0x062C && k.children.empty()) {
                const QString t = getString(&k).trimmed();
                bool okId = false;
                const codec::AssetId id = t.startsWith(u'<') ? codec::AssetId::parse(t, &okId) : codec::AssetId();
                if (okId && !imageParams.contains(id))
                    imageParams.append(id);
            }
            collectImageParams(k);
        }
    };
    collectImageParams(root);
    QSet<codec::AssetId> used(imageParams.cbegin(), imageParams.cend());
    for (const Holder &hd : holders) {
        const quint32 old = el::u32(hd.el->payload().mid(hd.offset, 4));
        if (old < quint32(s.references.size()))
            used.insert(s.references[int(old)]);
    }
    QSet<codec::AssetId> loaded;
    for (const codec::AssetItem::Reference &r : s.stored.references)
        loaded.insert(r.id);
    auto decodedKind = [&](const codec::AssetId &id) {
        const auto e = rt.assets.constFind(id);
        if (e == rt.assets.cend() || !e->item)
            return false;
        switch (e->item->type) {
        case 48: // scene (slot 23)
        case 49: // image
        case 50: // geometry
        case 51: // font (classic text 0760)
        case 321: // font face (V4 text)
            return true;
        default: { // a material definition asset (slot 1, S§6.2); its type id is the hub's
            const codec::AssetUnit *u = e->item->unit("Data");
            return e->item->unit("TypeInfo") || (u && u->attributes.value(1).startsWith("material="));
        }
        }
    };
    bool compact = true;
    for (const codec::AssetId &id : std::as_const(loaded))
        compact = compact && decodedKind(id);
    QList<codec::AssetId> refs;
    QHash<codec::AssetId, int> at;
    auto indexOf = [&](const codec::AssetId &id) {
        auto it = at.constFind(id);
        if (it != at.cend())
            return *it;
        refs.append(id);
        at.insert(id, int(refs.size()) - 1);
        return int(refs.size()) - 1;
    };
    for (const codec::AssetId &id : s.references)
        if (loaded.contains(id) && (!compact || used.contains(id)))
            indexOf(id);
    for (const Holder &hd : holders) {
        Element *h = hd.el;
        const QByteArray pl = h->payload();
        const quint32 old = el::u32(pl.mid(hd.offset, 4));
        if (old >= quint32(s.references.size()))
            continue;
        QByteArray np = pl;
        np.replace(hd.offset, 4, u32Bytes(quint32(indexOf(s.references[int(old)]))));
        h->setPayload(np);
    }
    for (const codec::AssetId &id : std::as_const(imageParams))
        indexOf(id);
    codec::AssetItem item = s.stored;
    item.type = 48;
    item.setUnitStream("Data", codec::ElementStream::serialize(root));
    // External files: the scripts' FILE parameter values (VSG§4.1, a06:
    // <0690 <06B6 <06B5 "dummy.txt">>>); a stored list stays otherwise.
    if (const QStringList files = cmd.interp().scripts().externalFiles(s); !files.isEmpty()) {
        Element refsRoot(0x0690);
        Element list(0x06B6);
        for (const QString &f : files)
            list.appendChild(Element::leaf(0x06B5, stringBytes(f)));
        refsRoot.appendChild(std::move(list));
        Element stream; // the stream's root holds the document (as assembleRoot's)
        stream.appendChild(std::move(refsRoot));
        item.setUnitStream("ExternalFileReferences", codec::ElementStream::serialize(stream));
    }
    // The Data unit's parameter names the render engine (V§4: rev=4 / rev=3).
    if (codec::AssetUnit *u = item.unit("Data"); u && u->attributes.size() > 1)
        u->attributes[1] = s.v4 ? QByteArrayLiteral("rev=4") : QByteArrayLiteral("rev=3");
    const QList<codec::AssetItem::Reference> before = s.stored.references;
    item.references.clear();
    for (const codec::AssetId &id : refs) {
        codec::AssetItem::Reference r;
        r.id = id;
        if (rt.assets.contains(id) && rt.assets[id].item) {
            r.type = rt.assets[id].item->type;
            r.checksum = rt.assets[id].item->checksum;
        } else {
            for (const codec::AssetItem::Reference &b : before)
                if (b.id == id)
                    r = b; // not fetched: as it was stored
        }
        item.references.append(r);
    }
    collectNotSaved(rt, s, notSaved);
    return item;
}

// The icons of a saved scene, drawn from the scene as it is now (the engine does the same
// at every save): IconLarge the frame over black, Icon and IconSmall that picture fitted
// into the unit's size between bars of (206, 209, 216), TransparentIcon the frame with its
// key. Without a renderer (or a frame) the stored icons stay.
double sceneIconAspect(Scene &s)
{
    const auto mode = codec::readSceneSetting(codec::sceneSettingElement(s.document(), *codec::findSceneSetting(QStringLiteral("CAMERA_ASPECT"))),
                                              *codec::findSceneSetting(QStringLiteral("CAMERA_ASPECT")));
    const int m = mode ? int((*mode)[0]) : 0;
    if (m == 1)
        return 4.0 / 3.0;
    if (m == 4) {
        const auto u = codec::readSceneSetting(codec::sceneSettingElement(s.document(), *codec::findSceneSetting(QStringLiteral("USER_ASPECT"))),
                                               *codec::findSceneSetting(QStringLiteral("USER_ASPECT")));
        return u && (*u)[0] > 0 ? (*u)[0] : 4.0 / 3.0;
    }
    return 0;
}

// The save rewrites the derived horizontal field of view of camera 1, 0278[0] =
// 2·atan(tan(fovy/2)·A) — 0 with ASPECT_16X9_VERTICAL, left as it is with ASPECT_CONFIG (RQ§3,
// the stored diffs; the arctangent in single precision matches all four measured values).
static void deriveCameraFov(Scene &s)
{
    Element *list = kid(s.document(), 0x06A9);
    Element *cam = nullptr;
    if (list)
        for (Element &c : list->children)
            if (c.id == 0x0270) {
                cam = &c;
                break;
            }
    const codec::SceneSettingKey *k = codec::findSceneSetting(QStringLiteral("CAMERA_ASPECT"));
    const auto mode = codec::readSceneSetting(codec::sceneSettingElement(s.document(), *k), *k);
    const int m = mode ? int((*mode)[0]) : 0;
    Element *fov = cam ? kid(cam, 0x0278) : nullptr;
    if (!fov || m == 0 || getU32(kid(cam, 0x0274), 0) == 2)
        return;
    auto v = getVec(fov, 2, {72.734f, 45, 0, 0});
    double a = 16.0 / 9.0;
    if (m == 1 || m == 4)
        a = sceneIconAspect(s);
    v[0] = m == 3 ? 0.0f : float(2.0 * double(std::atan(float(std::tan(double(v[1]) * M_PI / 360.0) * a))) * 180.0 / M_PI);
    setVec(fov, v.data(), 2);
}

QImage transparentSceneIcon(const QImage &frame, double aspect)
{
    QImage f = frame.convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < f.height(); ++y) {
        uchar *line = f.scanLine(y);
        for (int x = 0; x < f.width(); ++x)
            if (line[4 * x + 3] == 0)
                line[4 * x] = line[4 * x + 1] = line[4 * x + 2] = 0;
    }
    if (aspect <= 0)
        return f;
    const int w = std::max(1, int(std::lround(360 * aspect))), h = 360;
    const double k = std::min(double(w) / f.width(), double(h) / f.height());
    const int fw = std::max(1, int(std::lround(f.width() * k))), fh = std::max(1, int(std::lround(f.height() * k)));
    QImage out(w, h, QImage::Format_RGBA8888);
    out.fill(Qt::transparent);
    const QImage scaled = f.scaled(fw, fh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const int ox = (w - fw) / 2, oy = (h - fh) / 2;
    for (int y = 0; y < fh; ++y)
        std::memcpy(out.scanLine(oy + y) + 4 * ox, scaled.constScanLine(y), size_t(fw) * 4);
    return out;
}

static void drawSceneIcons(Commands &cmd, Scene &s, codec::AssetItem &item)
{
    const Interpreter::SceneFrameRenderer &render = cmd.interp().sceneFrameRenderer();
    if (!render)
        return;
    const QImage frame = render(s, QSize(640, 360));
    if (frame.isNull())
        return;
    // Premultiplied colour is the frame over black.
    const QImage large = frame.convertToFormat(QImage::Format_RGBA8888).convertToFormat(QImage::Format_RGBX8888).convertToFormat(QImage::Format_RGB888);
    for (const char *unit : {"IconSmall", "Icon", "IconLarge"}) {
        codec::AssetUnit *u = item.unit(unit);
        if (!u)
            continue;
        QImage picture = large;
        if (qstrcmp(unit, "IconLarge") != 0) {
            // The unit's parameter names its size ("s=153*115").
            const QByteArray size = u->attributes.value(1);
            const QList<QByteArray> wh = size.mid(2).split('*');
            const int w = size.startsWith("s=") && wh.size() == 2 ? wh[0].toInt() : 64, h = wh.size() == 2 ? wh[1].toInt() : 64;
            picture = thumbs::letterbox(large, w > 0 ? w : 64, h > 0 ? h : 64, qRgb(206, 209, 216));
        }
        item.setUnitStream(unit, iconStreamWith(u->decoded().raw, picture));
    }
    if (codec::AssetUnit *u = item.unit("TransparentIcon"))
        item.setUnitStream("TransparentIcon", transparentIconStreamWith(u->decoded().raw, transparentSceneIcon(frame, sceneIconAspect(s)), true));
}

static void savedBroadcasts(Commands &cmd, Scene &s, bool saveAs)
{
    // V:07, V:10: SCRIPT REFRESH (Save As), ANIMATOR SET_TIME (a stage),
    // CONTROL_CHANNEL_EDITOR REBUILD, STAGE_EDITOR REBUILD (Save of a stage),
    // ICON_CHANGED of the scene (Save As: of the temporary copy).
    Runtime &rt = cmd.rt();
    const QList<stage::DirNode> tree = stage::directors(s);
    const bool hasStage = tree.size() > 1; // a director besides $root
    Handle copy = 0, script = 0;
    if (saveAs) {
        copy = rt.allocate(Obj::None, 0);
        script = rt.allocate(Obj::None, 0);
        cmd.command(QStringLiteral("NO_DELAY SCRIPT REFRESH #%1 CVScript").arg(script));
    }
    if (hasStage) {
        Handle d = s.currentDirector;
        if (!stage::director(tree, d))
            d = tree[tree.first().children.value(0)].handle;
        cmd.command(QStringLiteral("ANIMATOR SET_TIME %1").arg(fmt::fixedN(stage::directorTime(rt, s, d), 16)));
    }
    // A save that wrote running container scripts logs it (s01, s02: LOG CHANGED) [I].
    if (cmd.interp().scripts().savesContainerScripts(s))
        cmd.command(QStringLiteral("LOG CHANGED"));
    cmd.command(QStringLiteral("CONTROL_CHANNEL_EDITOR REBUILD"));
    if (!saveAs && hasStage)
        cmd.command(QStringLiteral("STAGE_EDITOR REBUILD"));
    const Handle icon = saveAs ? copy : s.handle;
    cmd.command(QStringLiteral("ICON_CHANGED #%1 SCENE*#%1 ").arg(icon));
    if (saveAs) {
        rt.release(copy);
        rt.release(script);
    }
}

static void notSavedMessage(Commands &cmd, const QStringList &notSaved)
{
    // NR§3.3: values whose file field is unknown are dropped, once per save.
    if (notSaved.isEmpty())
        return;
    cmd.broadcast(QStringLiteral("MESSAGE Not saved: %1 (file field unknown)").arg(notSaved.mid(0, 8).join(QStringLiteral(", "))
                                                                                     + (notSaved.size() > 8 ? QStringLiteral(", …") : QString())));
    cmd.broadcast(QStringLiteral("MESSAGE_END "));
}

Reply saveAs(Commands &cmd, ParsedCommand &c, Interpreter::Outcome *)
{
    Scene *s = cmd.sceneOf(c.args.value(0));
    if (!s)
        return fail(why::invalidLocation());
    AssetStore *store = cmd.interp().assetStore();
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    const QString target = c.args.value(1);
    const QString folder = target.section(u'/', 0, -2).isEmpty() ? QStringLiteral("/") : target.section(u'/', 0, -2);
    const QString name = target.section(u'/', -1);
    if (name.isEmpty())
        return fail(QStringLiteral("could not create object"));
    QStringList notSaved;
    cmd.interp().scripts().host().sceneSaving(s->handle, false); // VS-SC33: OnScenePreSave
    deriveCameraFov(*s);
    codec::AssetItem item = buildItem(cmd, *s, &notSaved);
    drawSceneIcons(cmd, *s, item);
    Interpreter *in = &cmd.interp();
    ClientContext *client = &cmd.client();
    const Handle sh = s->handle;
    return cmd.later([store, folder, name, item, in, client, sh, target, notSaved](std::function<void(Reply)> done) {
        auto write = [store, folder, name, item, in, client, sh, done, notSaved](const codec::AssetId &existing) {
            auto finish = [in, client, sh, done, notSaved](const QString &err, const codec::AssetId &id) {
                Commands cmd(*in, *client);
                Scene *s = cmd.rt().scene(sh);
                if (!err.isEmpty() || !s)
                    return done(fail(err.isEmpty() ? QStringLiteral("could not create object") : err));
                in->scripts().host().sceneSaving(sh, true); // OnScenePostSave
                savedBroadcasts(cmd, *s, true);
                notSavedMessage(cmd, notSaved);
                done(ok(id.toEngineString(true)));
            };
            if (!existing.isNull()) {
                // N-Q9 [I]: an existing name is overwritten under a lock.
                store->overwrite(existing, item, [existing, finish](const QString &err) { finish(err, existing); });
                return;
            }
            store->create(folder, name, item, {}, [finish](codec::AssetId id, QString err) { finish(err, id); });
        };
        store->findFile(target, 48, [write](std::optional<codec::AssetId> id) { write(id.value_or(codec::AssetId())); });
    });
}

Reply save(Commands &cmd, ParsedCommand &c, Interpreter::Outcome *)
{
    Scene *s = cmd.sceneOf(c.args.value(0));
    if (!s)
        return fail(why::invalidLocation());
    if (s->uuid.isEmpty())
        return fail(QStringLiteral("scene has no database location"));
    AssetStore *store = cmd.interp().assetStore();
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    bool okId = false;
    const codec::AssetId id = codec::AssetId::parse(s->uuid, &okId);
    QStringList notSaved;
    cmd.interp().scripts().host().sceneSaving(s->handle, false);
    deriveCameraFov(*s);
    codec::AssetItem item = buildItem(cmd, *s, &notSaved);
    drawSceneIcons(cmd, *s, item);
    Interpreter *in = &cmd.interp();
    ClientContext *client = &cmd.client();
    const Handle sh = s->handle;
    return cmd.later([store, id, item, in, client, sh, notSaved](std::function<void(Reply)> done) {
        store->overwrite(id, item, [in, client, sh, done, notSaved, item](const QString &err) {
            Commands cmd(*in, *client);
            Scene *s = cmd.rt().scene(sh);
            if (!err.isEmpty() || !s)
                return done(fail(err.isEmpty() ? QStringLiteral("invalid location") : err));
            s->dirty = false;
            s->stored = item; // the saved units are the base of the next save
            in->scripts().host().sceneSaving(sh, true);
            savedBroadcasts(cmd, *s, false);
            notSavedMessage(cmd, notSaved);
            done(ok());
        });
    });
}

Reply load(Commands &cmd, ParsedCommand &c, Interpreter::Outcome *)
{
    bool okId = false;
    const codec::AssetId id = codec::AssetId::parse(c.args.value(0), &okId);
    if (!okId)
        return fail(QStringLiteral("could not load scene"));
    const QString uuid = id.toEngineString(true);
    // A uuid loaded for editing already: the same scene (S-02, E§3.1) — within
    // the client's scope (O5§5.2: a MUX session loads its own instance).
    const int scope = cmd.client().muxSession;
    const bool scripts = !cmd.client().noScriptInit;
    for (Scene *s : cmd.rt().scenes())
        if (s->session && s->uuid == uuid && s->muxSession == scope)
            return ok(Commands::loc(s->handle));
    AssetStore *store = cmd.interp().assetStore();
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    Interpreter *in = &cmd.interp();
    ClientContext *client = &cmd.client();
    return cmd.later([store, id, in, client, scope, scripts, uuid](std::function<void(Reply)> done) {
        store->fetchClosure(id, [in, client, scope, scripts, uuid, done](QList<codec::AssetItem> items, QString err) {
            Commands cmd(*in, *client);
            if (!err.isEmpty() || items.isEmpty() || items.first().type != 48)
                return done(fail(err.isEmpty() ? QStringLiteral("could not load scene") : err));
            // Two loads of one scene in one scope while the first was fetching: one instance.
            for (Scene *s : cmd.rt().scenes())
                if (s->session && s->uuid == uuid && s->muxSession == scope)
                    return done(ok(Commands::loc(s->handle)));
            const codec::AssetItem &root = items.first();
            cmd.broadcast(QStringLiteral("INFORMATION Loading SCENE %1").arg(QString::fromUtf8(root.name)));
            QString why;
            auto s = model::build(cmd.rt(), root, &why);
            if (!s) {
                cmd.broadcast(QStringLiteral("INFORMATION_END "));
                return done(fail(why));
            }
            for (const codec::AssetItem &it : items.mid(1))
                cacheItem(cmd.rt(), it);
            applyIdentity(*s, root);
            s->session = true;
            s->muxSession = scope;
            s->dirty = false;
            for (const codec::AssetId &r : s->references)
                cmd.rt().addAssetClosure(*s, r);
            Scene *p = cmd.rt().addScene(std::move(s));
            cmd.rt().bind(p->handle, Obj::Scene, p->handle);
            cmd.expandMaterialReferences(*p);
            cmd.expandGeometryReferences(*p);
            // A missing referenced file does not fail the load (NP§1 rule 6).
            for (const codec::AssetId &r : p->references)
                if (!cmd.rt().assets.contains(r)) {
                    cmd.broadcast(QStringLiteral("MESSAGE Missing asset %1").arg(r.toEngineString(true)));
                    cmd.broadcast(QStringLiteral("MESSAGE_END "));
                }
            cmd.broadcast(QStringLiteral("INFORMATION_END "));
            if (scripts)
                in->scripts().sceneLoaded(*p); // VS-SC35 (VR§3.3)
            cmd.loadSceneClips(*p); // clip_load_on_scene_load (clip-channels.md CL§1.3)
            cmd.loadSceneGfx(*p);   // the scenes of its GFX records into the global channels (GFX§3.3)
            cmd.syncImageChannels(*p); // the images of its Image channel records (image-channels.md IC§4.2)
            done(ok(Commands::loc(p->handle)));
        });
    });
}

Reply reload(Commands &cmd, ParsedCommand &c, Interpreter::Outcome *)
{
    Scene *s = cmd.sceneOf(c.args.value(0));
    if (!s)
        return fail(why::invalidLocation());
    if (s->uuid.isEmpty())
        return fail(QStringLiteral("scene has no database location"));
    AssetStore *store = cmd.interp().assetStore();
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    bool okId = false;
    const codec::AssetId id = codec::AssetId::parse(s->uuid, &okId);
    Interpreter *in = &cmd.interp();
    ClientContext *client = &cmd.client();
    const Handle sh = s->handle;
    return cmd.later([store, id, in, client, sh](std::function<void(Reply)> done) {
        store->fetchClosure(id, [in, client, sh, done](QList<codec::AssetItem> items, QString err) {
            Commands cmd(*in, *client);
            Scene *s = cmd.rt().scene(sh);
            if (!s || !err.isEmpty() || items.isEmpty())
                return done(fail(err.isEmpty() ? QStringLiteral("could not load scene") : err));
            cmd.broadcast(QStringLiteral("INFORMATION Loading SCENE %1").arg(QString::fromUtf8(items.first().name)));
            // S-06: the scene handle stays, every other handle changes; the flag stays.
            const bool dirty = s->dirty;
            QString why;
            in->scripts().sceneReloading(*s);
            if (!model::populate(cmd.rt(), *s, items.first(), &why)) {
                cmd.broadcast(QStringLiteral("INFORMATION_END "));
                return done(fail(why));
            }
            for (const codec::AssetItem &it : items.mid(1))
                cacheItem(cmd.rt(), it);
            applyIdentity(*s, items.first());
            cmd.expandMaterialReferences(*s);
            cmd.expandGeometryReferences(*s);
            s->dirty = dirty;
            s->images.clear();
            cmd.syncImageChannels(*s); // the reloaded records' images (IC§4.2)
            cmd.broadcast(QStringLiteral("INFORMATION_END "));
            in->scripts().sceneLoaded(*s);
            done(ok());
        });
    });
}

Handle clone(Commands &cmd, Scene &src, QString *why)
{
    // O5§5.2: the source as a save would write it (animated values at their
    // current time, director times in 0428), rebuilt as a new instance.
    Runtime &rt = cmd.rt();
    QStringList notSaved;
    codec::AssetItem item = buildItem(cmd, src, &notSaved);
    QString err;
    auto s = model::build(rt, item, &err);
    if (!s) {
        if (why)
            *why = err.isEmpty() ? QStringLiteral("cannot copy the scene") : err;
        return 0;
    }
    s->uuid = src.uuid;
    s->name = src.name;
    s->folder = src.folder;
    s->versionText = src.versionText;
    s->session = true;
    s->muxSession = cmd.client().muxSession;
    s->dirty = src.dirty;
    for (const codec::AssetId &r : s->references)
        rt.addAssetClosure(*s, r);
    Scene *p = rt.addScene(std::move(s));
    rt.bind(p->handle, Obj::Scene, p->handle);
    cmd.expandMaterialReferences(*p);
    cmd.expandGeometryReferences(*p);
    // Run-time state (NR§3.2) and the directors' playback (aligned pre-order lists).
    p->currentCamera = src.currentCamera;
    p->mergeStyle = src.mergeStyle;
    p->side = src.side;
    // The copy's Image channels show what the source's do (image-channels.md IC§4.2).
    p->imageRequested = src.imageRequested;
    p->channelImages = src.channelImages;
    for (const codec::AssetId &id : std::as_const(p->channelImages))
        rt.addAssetClosure(*p, id);
    for (qsizetype i = 0; i < std::min(p->directors.size(), src.directors.size()); ++i)
        if (src.runs.contains(src.directors[i].handle)) {
            DirectorRun r = src.runs.value(src.directors[i].handle);
            r.evaluatedAt = std::numeric_limits<double>::quiet_NaN();
            p->runs.insert(p->directors[i].handle, r);
        }
    if (!cmd.client().noScriptInit)
        cmd.interp().scripts().sceneLoaded(*p);
    return p->handle;
}

} // namespace obc::native::persist
