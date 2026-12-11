// Material assets of the native backend (AD§1, AD§4; QUESTIONS MA-1 … MA-5 [V];
// thumbnails R2j):
//   #c*MATERIAL SET <uuid | MATERIAL*<uuid> | MATERIAL*/folder/name>
//       a new embedded instance of the asset's `0600` in the classic slot
//       `0314` (NAME = the asset name, UUID null); an unknown path answers ""
//   #c*MATERIAL_DEFINITION SET <uuid | MATERIAL_DEFINITION*<uuid>>
//       the definition linked to the asset (UUID = the asset, LOCATION_PATH
//       MATERIAL_DEFINITION*/folder/name)
//   MATERIAL SAVE_AS "#m" "/folder/name", MATERIAL_DEFINITION SAVE_AS "#d" "/folder/name"
//       the pool forms (MA-3) → `<uuid>`; same name and type: overwritten in
//       place (same uuid); spaces become `_`; the container is not re-linked.
//       An object id of the other kind is refused (it crashes the original).
// Both pipelines accept both kinds (MA-2: the engine does not filter).
#include "AssetStore.h"
#include "Commands.h"
#include "Elements.h"
#include "Format.h"
#include "Interpreter.h"
#include "Model.h"
#include "Persistence.h"
#include "Templates.h"
#include "Thumbnails.h"

#include "codec/ElementStream.h"
#include "codec/SceneData.h"

namespace obc::native {

using namespace el;

namespace {

constexpr quint32 kPhong = 0x0153;
constexpr quint32 kPbr = 0x0116;
constexpr quint32 kInvisible = 0x0128; // PIM§3.3

std::array<float, 3> rgb(const std::array<float, 4> &v) { return {v[0], v[1], v[2]}; }

thumbs::ClassicMaterial classicOf(Element *m0600)
{
    thumbs::ClassicMaterial m;
    const codec::SceneMaterial d = codec::decodeMaterialObject(m0600);
    if (d.color.present())
        m.color = rgb(d.color.value);
    if (d.specular.present())
        m.specular = rgb(d.specular.value);
    if (d.emission.present())
        m.emission = rgb(d.emission.value);
    if (d.shininess.present())
        m.shininess = d.shininess.value;
    return m;
}

QByteArray stream(Element top)
{
    Element root;
    root.appendChild(std::move(top));
    return codec::ElementStream::serialize(root);
}

void addUnit(codec::AssetItem &item, const QByteArray &name, const QByteArray &param, const QByteArray &content, int before)
{
    codec::AssetUnit u;
    u.attributes = {name, param};
    item.units.insert(before < 0 ? item.units.size() : before, u);
    for (int i = 0; i < item.units.size(); ++i)
        item.units[i].index = quint16(i);
    item.setUnitStream(name, content);
}

// The class of a material-definition asset: TypeInfo `<0006 [00 00 lo hi 00 00]>`,
// else the Data attribute `material=pbr|phong|invisible` (MA-4, PIM§3.3).
quint32 definitionClass(const codec::AssetItem &item)
{
    if (const codec::AssetUnit *t = item.unit("TypeInfo")) {
        codec::ParseResult pr = codec::ElementStream::parse(t->decoded().raw);
        const Element *e = pr.ok ? pr.root.child(0x0006) : nullptr;
        const QByteArray p = e ? e->payload() : QByteArray();
        if (p.size() >= 4) {
            const quint32 cls = quint8(p[2]) | quint32(quint8(p[3])) << 8;
            if (cls == kPhong || cls == kPbr || cls == kInvisible)
                return cls;
        }
    }
    if (const codec::AssetUnit *d = item.unit("Data")) {
        const QByteArray a = d->attributes.value(1).toLower();
        if (a == "material=phong")
            return kPhong;
        if (a == "material=invisible")
            return kInvisible;
    }
    return kPbr;
}

// "/folder/name" → folder, name; spaces become '_' (MA-3).
bool splitTarget(const QString &raw, QString *folder, QString *name)
{
    QString t = fmt::engineString(raw);
    if (!t.startsWith(u'/'))
        t.prepend(u'/');
    *name = t.section(u'/', -1).replace(u' ', u'_');
    *folder = t.section(u'/', 0, -2);
    if (folder->isEmpty())
        *folder = QStringLiteral("/");
    return !name->isEmpty() && !name->contains(u'*');
}

// The definition of an MD asset installed in slot 1, linked to the asset
// (MA-1): UUID and LOCATION_PATH answer it, a save writes the reference
// (S§6.2) while the copy is unedited.
bool installDefinition(Runtime &rt, Container &k, const codec::AssetItem &item, const Element &src, const codec::AssetId &id)
{
    const quint32 cls = definitionClass(item);
    const bool phong = cls == kPhong;
    // The Invisible class has no parts template: its slot value is built (PIM§3.1).
    const Element invisible = cls == kInvisible ? model::invisibleMaterialValue() : Element();
    const Element *tpl = cls == kInvisible ? nullptr
                                           : rt.templates().partsContainer(QStringLiteral("parts_v4"), phong ? QStringLiteral("phong_img") : QStringLiteral("pbr"));
    const Element *tv = cls == kInvisible ? &invisible : tpl ? tableValue(tpl, 1) : nullptr;
    Element *dst = tv ? writableSlot(rt, k, 1) : nullptr;
    if (!tv || !dst)
        return false;
    *dst = *tv;
    if (Element *m = kid(dst, 0x0600))
        *m = src;
    setU8(writableSlot(rt, k, 2), 1);
    ContainerData &d = k.mut();
    for (auto it = d.side.begin(); it != d.side.end();)
        it = it.key().startsWith(QLatin1String("MATERIAL_DEFINITION*")) ? d.side.erase(it) : std::next(it);
    d.side.insert(QStringLiteral("MATERIAL_DEFINITION*@LINK"), id.toEngineString(true));
    renewObject(rt, k, QStringLiteral("MATERIAL_DEFINITION"), Obj::MaterialDefinition);
    return true;
}

// A material asset's references (its texture images, `0777`/`0004`, S§3.4) index the
// asset's own link list; in a scene they index the scene's (NP§2.4).
void sceneReferences(Runtime &rt, Scene &s, const codec::AssetItem &item, Element &m)
{
    const QList<codec::AssetId> refs = item.referenceIds();
    persist::remapReferences(m, [&](quint32 i) {
        if (i >= quint32(refs.size()))
            return i;
        int at = int(s.references.indexOf(refs[int(i)]));
        if (at < 0) {
            s.references.append(refs[int(i)]);
            at = int(s.references.size()) - 1;
        }
        rt.addAssetClosure(s, refs[int(i)]);
        return quint32(at);
    });
}

// The 0600 of an MD asset's Data unit (null when the item is no definition), its
// references as indices of `s` when a scene is given.
std::optional<Element> definitionObject(const codec::AssetItem &item, Runtime *rt = nullptr, Scene *s = nullptr)
{
    const codec::AssetUnit *u = item.unit("Data");
    codec::ParseResult pr = u ? codec::ElementStream::parse(u->decoded().raw) : codec::ParseResult{};
    const Element *src = pr.ok ? pr.root.child(0x0600) : nullptr;
    const bool isDefinition = item.unit("TypeInfo") || (u && u->attributes.value(1).startsWith("material="));
    if (!src || !isDefinition)
        return std::nullopt;
    Element m = *src;
    if (rt && s)
        sceneReferences(*rt, *s, item, m);
    return m;
}

} // namespace

void Commands::expandMaterialReferences(Scene &s)
{
    for (Container *k : m_rt.preorder(s)) {
        const Element *v = tableValue(&k->get().el, 1);
        const Element *r = v && !kid(v, 0x0006) ? kid(v, 0x0004) : nullptr;
        if (!r || r->payloadSize() < 4)
            continue;
        const quint32 i = u32(r->payload());
        if (i >= quint32(s.references.size()))
            continue;
        const codec::AssetId id = s.references[int(i)];
        const AssetEntry e = m_rt.assets.value(id);
        if (!e.item)
            continue; // missing asset: the reference stays (and is saved as read)
        if (const auto src = definitionObject(*e.item, &m_rt, &s))
            installDefinition(m_rt, *k, *e.item, *src, id);
    }
}

bool Commands::materialReferenceValue(Scene &s, const Container &k, Element *slot)
{
    const QString link = k.get().side.value(QStringLiteral("MATERIAL_DEFINITION*@LINK"));
    if (link.isEmpty() || !slot)
        return false;
    bool okId = false;
    const codec::AssetId id = codec::AssetId::parse(link, &okId);
    const AssetEntry e = okId ? m_rt.assets.value(id) : AssetEntry{};
    const auto src = e.item ? definitionObject(*e.item, &m_rt, &s) : std::nullopt;
    const Element *m = kid(slot, 0x0600);
    // [I] an edited copy is saved inline (QUESTIONS MD-REF-1).
    if (!src || !m || stream(*m) != stream(*src))
        return false;
    slot->children.clear();
    slot->parts.clear();
    slot->appendChild(Element::leaf(0x0004, u32Bytes(quint32(referenceIndex(s, id)))));
    return true;
}

namespace {

} // namespace

Reply Commands::assignMaterialAsset(Handle kh, const codec::AssetId &id, bool definition)
{
    Container *k = m_rt.container(kh);
    Scene *s = k ? m_rt.scene(k->scene) : nullptr;
    const AssetEntry e = m_rt.assets.value(id);
    if (!k || !s || !e.item)
        return ok(); // as an unknown path: nothing assigned
    const codec::AssetUnit *u = e.item->unit("Data");
    codec::ParseResult pr = u ? codec::ElementStream::parse(u->decoded().raw) : codec::ParseResult{};
    Element *src = pr.ok ? pr.root.child(0x0600) : nullptr;
    const bool isDefinition = e.item->unit("TypeInfo") || (u && u->attributes.value(1).startsWith("material="));
    if (!src || isDefinition != definition)
        return fail(QStringLiteral("parameter is invalid location"));
    sceneReferences(m_rt, *s, *e.item, *src);
    const QString C = loc(kh);
    if (!definition) {
        if (!installClassicMaterial(m_rt, *k))
            return fail(why::internal());
        Element *dst = path(&k->mut().el, {0x0314, 0x0600});
        if (!dst)
            return fail(why::internal());
        *dst = *src;
        k->mut().side.insert(QStringLiteral("MATERIAL*@NAME"), e.name);
        renewObject(m_rt, *k, QStringLiteral("MATERIAL"), Obj::Material); // a new instance per SET
        loadingInformation(id, "MATERIAL");
        m_rt.containerChanged(*k);
        const QString h = loc(k->get().objects.value(QStringLiteral("MATERIAL")));
        command(QStringLiteral("ICON_CHANGED %1 MATERIAL*%1 %2*MATERIAL").arg(h, C));
        return ok();
    }
    if (!installDefinition(m_rt, *k, *e.item, *src, id))
        return fail(why::notAvailable());
    referenceIndex(*s, id);
    loadingInformation(id, "MATERIAL_DEFINITION");
    m_rt.containerChanged(*k);
    const Handle md = k->get().objects.value(QStringLiteral("MATERIAL_DEFINITION"));
    command(QStringLiteral("ICON_CHANGED #%1 MATERIAL_DEFINITION*#%1 %2*MATERIAL_DEFINITION").arg(md).arg(C));
    return ok();
}

Reply Commands::poolMaterialSaveAs(ParsedCommand &c, bool definition)
{
    bool okH = false;
    const Handle h = handleOf(fmt::engineString(c.args.value(0)), &okH);
    const HandleRef *r = okH ? m_rt.ref(h) : nullptr;
    Container *k = r ? m_rt.container(r->container) : nullptr;
    // MA-3: never act on an object of the other kind (the original crashes).
    const Obj want = definition ? Obj::MaterialDefinition : Obj::Material;
    if (!r || !k || r->kind != want || k->get().objects.value(r->slot) != h)
        return fail(why::invalidLocation());
    return saveMaterialAsset(*k, c.args.value(1), definition);
}

Reply Commands::saveMaterialAsset(Container &k, const QString &targetArg, bool definition)
{
    AssetStore *store = m_in.assetStore();
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    QString folder, name;
    if (!splitTarget(targetArg, &folder, &name))
        return fail(why::invalidParameter());
    const codec::AssetItem &tpl = m_rt.templates().material();
    const codec::AssetUnit *tu = tpl.unit("Data");
    if (!tu)
        return fail(why::notAvailable());
    Element *rd = const_cast<Element *>(&k.get().el);
    codec::ParseResult pr = codec::ElementStream::parse(tu->decoded().raw);
    Element *slot = pr.ok ? pr.root.child(0x0600) : nullptr;
    if (!slot)
        return fail(why::internal());
    QImage small, large;
    quint32 cls = 0;
    if (!definition) {
        Element *m = path(rd, {0x0314, 0x0600});
        if (!m)
            return fail(why::atLocation(QStringLiteral("MATERIAL")));
        *slot = *m;
        const thumbs::ClassicMaterial cm = classicOf(m);
        small = thumbs::classicMaterialPreview(cm, 64, 64);
        large = thumbs::classicMaterialPreview(cm, 640, 360);
    } else {
        if (!model::hasMaterialDefinition(rd))
            return fail(why::atLocation(QStringLiteral("MATERIAL_DEFINITION")));
        cls = model::slotObjectClass(rd, 1);
        const Element *m = kid(tableValue(rd, 1), 0x0600);
        if (!m)
            return fail(why::internal());
        *slot = *m; // MA-4: the Data root is the `0600` itself
        // PMT§4 [V]: IconSmall = Icon = the live 64 preview; IconLarge = the
        // 256 preview stretched to 640 × 360 (bilinear).
        const std::optional<thumbs::V4Material> vm = thumbs::v4MaterialOf(m_rt, k);
        if (!vm)
            return fail(why::internal());
        small = thumbs::v4MaterialPreview(*vm, 64, 64);
        large = thumbs::v4MaterialPreview(*vm, 256, 256).scaled(640, 360, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    codec::AssetItem item = tpl;
    item.id = codec::AssetId();
    item.name = name.toUtf8();
    item.references.clear();
    // The texture images go into the asset's own link list (S§3.4), in first-appearance order.
    if (const Scene *s = m_rt.scene(k.scene)) {
        QList<codec::AssetId> refs;
        persist::remapReferences(pr.root, [&](quint32 i) {
            if (i >= quint32(s->references.size()))
                return i;
            const codec::AssetId id = s->references[int(i)];
            int at = int(refs.indexOf(id));
            if (at < 0) {
                refs.append(id);
                at = int(refs.size()) - 1;
            }
            return quint32(at);
        });
        for (const codec::AssetId &id : std::as_const(refs)) {
            codec::AssetItem::Reference ref;
            ref.id = id;
            if (m_rt.assets.contains(id) && m_rt.assets[id].item) {
                ref.type = m_rt.assets[id].item->type;
                ref.checksum = m_rt.assets[id].item->checksum;
            }
            item.references.append(ref);
        }
    }
    item.setUnitStream("Data", codec::ElementStream::serialize(pr.root));
    for (const char *unit : {"IconSmall", "Icon", "IconLarge"})
        if (codec::AssetUnit *u = item.unit(unit))
            item.setUnitStream(unit, iconStreamWith(u->decoded().raw, qstrcmp(unit, "IconLarge") == 0 ? large : small));
    if (definition) {
        // MA-4: 7 units; Data `material=pbr|phong|invisible` [phong: I, invisible: V PIM§3.3]; TypeInfo before VERSION.
        if (codec::AssetUnit *u = item.unit("Data"))
            u->attributes = {QByteArrayLiteral("Data"), cls == kPhong       ? QByteArrayLiteral("material=phong")
                                                        : cls == kInvisible ? QByteArrayLiteral("material=invisible")
                                                                            : QByteArrayLiteral("material=pbr")};
        int at = -1;
        for (int i = 0; i < item.units.size(); ++i)
            if (item.units[i].name() == "VERSION")
                at = i;
        const QByteArray p = QByteArray(2, '\0') + char(cls & 0xFF) + char(cls >> 8) + QByteArray(2, '\0');
        addUnit(item, "TypeInfo", "-1", stream(Element::leaf(0x0006, p)), at);
    }
    const QString target = folder == QLatin1String("/") ? u'/' + name : folder + u'/' + name;
    const QString typeName = definition ? QStringLiteral("MATERIAL_DEFINITION") : QStringLiteral("MATERIAL");
    // PMT§3 [V]: a definition's save broadcasts ICON_CHANGED for a new
    // object, the saved asset as loaded; the container keeps its own.
    Interpreter *in = &m_in;
    const Handle scene = k.scene;
    const QString C = loc(k.handle);
    auto saved = [in, definition, scene, C](const codec::AssetId &id) {
        if (!definition)
            return;
        Runtime &rt = in->runtime();
        const Handle h = rt.allocate(Obj::MaterialDefinition, scene, 0, id.toEngineString(true));
        emit in->broadcast(QStringLiteral("COMMAND ICON_CHANGED #%1 MATERIAL_DEFINITION*#%1 %2*MATERIAL_DEFINITION").arg(h).arg(C));
    };
    return later([store, folder, name, item, target, typeName, saved](std::function<void(Reply)> done) {
        store->typeIdOf(typeName, [store, folder, name, item, target, done, saved](int type) mutable {
            if (type <= 0)
                return done(fail(QStringLiteral("the asset server has no type for this material")));
            item.type = quint16(type);
            store->findFile(target, type, [store, folder, name, item, done, saved](std::optional<codec::AssetId> existing) {
                if (existing) {
                    const codec::AssetId id = *existing;
                    store->overwrite(id, item, [id, done, saved](const QString &err) {
                        if (err.isEmpty())
                            saved(id);
                        done(err.isEmpty() ? ok(id.toEngineString(true)) : fail(err));
                    });
                    return;
                }
                store->create(folder, name, item, {}, [done, saved](codec::AssetId id, QString err) {
                    if (err.isEmpty())
                        saved(id);
                    done(err.isEmpty() ? ok(id.toEngineString(true)) : fail(err));
                });
            });
        });
    });
}

} // namespace obc::native
