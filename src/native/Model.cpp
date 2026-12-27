#include "Model.h"

#include "Merged.h"

#include "Elements.h"

#include "codec/BlockFraming.h"
#include "codec/LiveChannels.h"
#include "codec/SceneData.h"

#include <QtEndian>

#include <cstring>

namespace obc::native::model {

using namespace el;

namespace {

// The class element of a channel 02A0 (02B2, 02A9, 02D0, 02BC, 02C7, …):
// the first child that is not one of the channel's own trailing fields.
Element *channelBody(Element *ch)
{
    if (!ch)
        return nullptr;
    for (Element &k : ch->children)
        if (k.id != 0x02C0 && k.id != 0x02A4 && k.id != 0x02A5 && k.id != 0x02A1)
            return &k;
    return nullptr;
}

QList<Handle> keyHandles(Runtime &rt, Handle scene, Element *body, Handle container, Handle channel)
{
    QList<Handle> out;
    if (Element *keys = kid(body, 0x02AE))
        for (Element &k : keys->children) {
            Q_UNUSED(k);
            out.append(container ? rt.allocate(Obj::Keyframe, scene, container, QString::number(channel)) : rt.allocate(Obj::Keyframe, scene));
        }
    return out;
}

} // namespace

QList<Element *> subChannels(Element *ch)
{
    QList<Element *> out;
    if (Element *split = kid(channelBody(ch), 0x02D8))
        for (Element &e : split->children)
            if (e.id == 0x02A9)
                out.append(&e);
    return out;
}

ChannelId channelIds(Runtime &rt, Handle scene, Element *ch, Handle container, const QString &owner)
{
    ChannelId id;
    id.handle = container ? rt.allocate(Obj::Channel, scene, container, owner) : rt.allocate(Obj::Channel, scene);
    id.keys = keyHandles(rt, scene, channelBody(ch), container, id.handle);
    for (Element *sub : subChannels(ch)) {
        ChannelId sid;
        sid.handle = container ? rt.allocate(Obj::Channel, scene, container, owner) : rt.allocate(Obj::Channel, scene);
        sid.keys = keyHandles(rt, scene, sub, container, sid.handle);
        id.subs.append(sid);
    }
    return id;
}

bool has(const Element *c, quint16 objectId)
{
    return c && c->child(objectId) != nullptr;
}

Element *transformation(Element *c)
{
    return kid(kid(c, 0x07B0), 0x07B0);
}

Element *slotValue(Element *c, quint32 key)
{
    return tableValue(c, key);
}

quint32 slotObjectClass(Element *c, quint32 key)
{
    return slotClass(slotValue(c, key));
}

Element *transformationCopy(Element *c)
{
    return kid(slotValue(c, 26), 0x07B0);
}

namespace {

// The single payload piece of an element, or null.
QByteArray *onlyPayload(Element *e)
{
    if (!e)
        return nullptr;
    QByteArray *only = nullptr;
    for (Element::Part &p : e->parts)
        if (p.kind == Element::Part::Payload) {
            if (only)
                return nullptr;
            only = &p.bytes;
        }
    return only;
}

} // namespace

const Container::ValueSlots &valueSlots(Container &k)
{
    Container::ValueSlots &s = k.valueSlots;
    if (s.data == k.data.get() && s.version == k.data->version)
        return s;
    s = {};
    s.data = k.data.get();
    s.version = k.data->version;
    Element *c = const_cast<Element *>(&k.data->el);
    auto fill = [](Element *t, Element **out) {
        out[0] = boxed(t, 0x0650, 0x0650);
        out[1] = boxed(t, 0x0670, 0x0670);
        out[2] = path(t, {0x0680, 0x0680, 0x0410});
        out[3] = boxed(t, 0x0290, 0x0290);
    };
    fill(transformation(c), s.tf);
    if (Element *copy = transformationCopy(c, &k.transformCopyIndex)) {
        s.copyRoot = copy;
        fill(copy, s.copy);
        if (Element *t = transformation(c)) {
            QByteArray a, b;
            codec::ElementStream::serializeElement(*t, a);
            codec::ElementStream::serializeElement(*copy, b);
            s.copyInSync = a == b;
        }
    }
    s.alpha = path(c, {0x0302, 0x0220, 0x0226});
    s.hasAlpha = has(c, 0x0302);
    s.hasGeometry = hasGeometry(c);
    s.geometryPlugin = k.data->objects.value(QStringLiteral("GEOM_PLUGIN"));
    return s;
}

void readVec3(const Element *e, float out[3], float def)
{
    const QByteArray *p = onlyPayload(const_cast<Element *>(e));
    if (p && p->size() >= 12) {
        std::memcpy(out, p->constData(), 12);
        return;
    }
    if (e && e->payloadSize() >= 12) {
        const auto v = getVec(e, 3);
        for (int i = 0; i < 3; ++i)
            out[i] = v[size_t(i)];
        return;
    }
    out[0] = out[1] = out[2] = def;
}

void writeVecComponent(Element *e, int component, float v)
{
    if (QByteArray *p = onlyPayload(e); p && p->size() == 12) {
        std::memcpy(p->data() + 4 * component, &v, 4);
        return;
    }
    if (!e)
        return;
    auto x = getVec(e, 3);
    x[size_t(component)] = v;
    const float f[3] = {x[0], x[1], x[2]};
    setVec(e, f, 3);
}

float readF32(const Element *e, float def)
{
    const QByteArray *p = onlyPayload(const_cast<Element *>(e));
    if (p && p->size() >= 4) {
        float f;
        std::memcpy(&f, p->constData(), 4);
        return f;
    }
    return getF32(e, def);
}

void writeF32(Element *e, float v)
{
    if (QByteArray *p = onlyPayload(e); p && p->size() == 4) {
        std::memcpy(p->data(), &v, 4);
        return;
    }
    setF32(e, v);
}

Element *transformationCopy(Element *c, int *hint)
{
    if (!c)
        return nullptr;
    int &ix = *hint;
    if (ix < 0 || ix >= int(c->children.size()) || !isTableEntry(c->children[size_t(ix)], 26))
        ix = tableIndex(c, 26);
    return ix < 0 ? nullptr : kid(kid(&c->children[size_t(ix)], 0x0410), 0x07B0);
}

void syncTransformCopy(Element *c)
{
    Element *t = transformation(c);
    Element *copy = transformationCopy(c);
    if (t && copy)
        *copy = *t;
}

bool hasMaterialDefinition(Element *c)
{
    const quint32 cls = slotObjectClass(c, 1);
    return cls == kMdPhong || cls == kMdPbr || cls == kMdInvisible || cls == kMdPlugin;
}

Element *rendererShaderPlugin(Element *c)
{
    Element *v = slotValue(c, 1);
    if (!v || slotClass(v) != codec::kRendererShaderMaterialClass)
        return nullptr;
    Element *inner = tableValue(kid(v, 0x0600), 1);
    return inner && slotClass(inner) == codec::kRendererShaderInstanceClass ? kid(inner, 0x2027) : nullptr;
}

namespace {
// The trailer of a 2027 item and of the 0600 table as the engine writes them (particles.md §5.3 [V]).
void appendTrailer(Element &e)
{
    Element a(0x2101);
    a.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    e.appendChild(std::move(a));
    e.appendChild(Element::leaf(0x3FFB, QByteArray(1, '\0')));
    Element b(0x2003);
    b.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    Element c(0x3FFC);
    c.appendChild(std::move(b));
    e.appendChild(std::move(c));
}
Element classLeaf(quint32 cls)
{
    QByteArray p(6, '\0');
    qToLittleEndian<quint32>(cls, p.data() + 2);
    return Element::leaf(0x0006, p);
}
} // namespace

Element rendererShaderSlotValue(const QString &name, Element params)
{
    Element item(0x2027);
    Element n = Element::leaf(0x0623, QByteArray());
    el::setString(&n, name);
    item.appendChild(std::move(n));
    params.id = 0x0624;
    item.appendChild(std::move(params));
    appendTrailer(item);
    Element inner(0x0410);
    inner.appendChild(classLeaf(codec::kRendererShaderInstanceClass));
    inner.appendChild(std::move(item));
    Element key = Element::leaf(0x0007, QByteArray("\x01\x00\x00\x00", 4));
    key.appendChild(std::move(inner));
    Element table(0x0600);
    table.appendChild(std::move(key));
    appendTrailer(table);
    Element v(0x0410);
    v.appendChild(classLeaf(codec::kRendererShaderMaterialClass));
    v.appendChild(std::move(table));
    return v;
}

QString materialDefinitionClassName(quint32 cls)
{
    switch (cls) {
    case kMdPhong: return QStringLiteral("RenderSystemMaterialPhong");
    case kMdPbr: return QStringLiteral("RenderSystemMaterialPBR");
    case kMdInvisible: return QStringLiteral("RenderSystemMaterialInvisible");
    case kMdPlugin: return QStringLiteral("RenderSystemMaterialPlugin");
    default: return {};
    }
}

namespace {
Element entry(quint32 key, Element value)
{
    Element e = Element::leaf(0x0007, u32Bytes(key));
    e.appendChild(std::move(value));
    return e;
}
Element wrap(quint16 id, Element inner)
{
    Element e(id);
    e.appendChild(std::move(inner));
    return e;
}
} // namespace

Element invisibleMaterialObject()
{
    // PIM§3.1 [V]: keys in this order, always all three, then the trailer.
    Element m(0x0600);
    m.appendChild(entry(1, wrap(0x0410, wrap(0x0001, Element::leaf(0x0410, f32Bytes({0, 0, 0, 1}))))));
    m.appendChild(entry(2, Element::leaf(0x0410, QByteArray(1, '\0'))));
    m.appendChild(entry(3, Element::leaf(0x0410, f32Bytes({0}))));
    m.appendChild(wrap(0x2101, Element::leaf(0x2004, QByteArray(8, '\0'))));
    m.appendChild(Element::leaf(0x3FFB, QByteArray(1, '\0')));
    m.appendChild(wrap(0x3FFC, wrap(0x2003, Element::leaf(0x2004, QByteArray(8, '\0')))));
    return m;
}

Element invisibleMaterialValue()
{
    QByteArray h(6, '\0');
    h[2] = char(kMdInvisible & 0xFF);
    h[3] = char(kMdInvisible >> 8);
    Element v(0x0410);
    v.appendChild(Element::leaf(0x0006, h));
    v.appendChild(invisibleMaterialObject());
    return v;
}

bool hasV4Light(Element *c)
{
    return kid(slotValue(c, 3), 0x05E0) != nullptr;
}

bool hasGiSettings(Element *c)
{
    return kid(slotValue(c, 6), 0x1970) != nullptr;
}

int subsceneRef(Element *c)
{
    if (Element *r = kid(slotValue(c, 23), 0x0004))
        return int(u32(r->payload()));
    return -1;
}

bool hasSubscene(Element *c)
{
    // Slot 24 is 1 for a subscene, also for the placeholder without a reference (S§6.2).
    return getU8(slotValue(c, 24)) != 0 || subsceneRef(c) >= 0;
}

Element *geometryObject(Element *c)
{
    return kid(kid(kid(c, 0x030D), 0x030D), 0x0581);
}

Element *geometryPlugin(Element *c)
{
    return kid(kid(geometryObject(c), 0x0500), 0x0524);
}

QString geometryPluginName(const Element *c)
{
    return getString(kid(geometryPlugin(const_cast<Element *>(c)), 0x0623));
}

quint32 geometryKind(const Element *c)
{
    return getU32(kid(geometryObject(const_cast<Element *>(c)), 0x0572), 0);
}

bool hasGeometry(const Element *c)
{
    return has(c, 0x030D);
}

Element *functionItem(Element *c, const QString &name)
{
    if (Element *list = path(c, {0x030C, 0x04E0, 0x04E1}))
        for (Element &item : list->children)
            if (item.id == 0x0001)
                if (Element *pl = kid(&item, 0x04E1); pl && getString(kid(pl, 0x0623)) == name)
                    return pl;
    return nullptr;
}

QStringList functionNames(const Element *c)
{
    QStringList out;
    if (const Element *list = path(c, {0x030C, 0x04E0, 0x04E1}))
        for (const Element &item : list->children)
            if (item.id == 0x0001)
                if (const Element *pl = kid(&item, 0x04E1))
                    out << getString(kid(pl, 0x0623));
    return out;
}

Element *scriptHolder(Element *owner)
{
    return kid(owner, 0x0700);
}

bool hasScript(Element *c)
{
    return has(c, 0x0700);
}

Element *scriptInstance(Element *c, bool create)
{
    Element *h = kid(c, ScriptInstanceId);
    if (!h && create) {
        h = &c->appendChild(Element(ScriptInstanceId));
        h->appendChild(scriptInstanceTemplate());
    }
    return kid(h, 0x04E1);
}

Element scriptInstanceTemplate()
{
    // VP§2.1: <04E1 <0623 "Script"> <0621 0> <2101 <2004 0…>> <3FFB 0> <3FFC <2003 <2004 0…>>>>
    Element item(0x04E1);
    item.appendChild(Element::leaf(0x0623, stringBytes(QStringLiteral("Script"))));
    item.appendChild(Element::leaf(0x0621, QByteArray(1, '\0')));
    Element t(0x2101);
    t.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    item.appendChild(std::move(t));
    item.appendChild(Element::leaf(0x3FFB, QByteArray(1, '\0')));
    Element c(0x3FFC);
    Element c2(0x2003);
    c2.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    c.appendChild(std::move(c2));
    item.appendChild(std::move(c));
    return item;
}

namespace {

// The element that holds the channel list of `owner` (S§12.3).
Element *channelParent(Element *c, const QString &owner, bool create)
{
    Element *parent = nullptr;
    if (owner.isEmpty())
        parent = c;
    else if (owner == QLatin1String("TRANSFORMATION"))
        parent = transformation(c);
    else if (owner == QLatin1String("ALPHA"))
        parent = kid(kid(c, 0x0302), 0x0220);
    else if (owner == QLatin1String("GEOM"))
        parent = geometryPlugin(c);
    else if (owner.startsWith(QLatin1String("FUNCTION*")))
        parent = functionItem(c, owner.mid(9));
    else if (owner == QLatin1String("SHADER"))
        parent = kid(kid(c, 0x0335), 0x0A80);
    else if (owner == QLatin1String("RENDERER_SHADER_PLUGIN"))
        parent = rendererShaderPlugin(c);
    else if (owner == QLatin1String("SCRIPT"))
        parent = scriptInstance(c, create);
    else if (owner == QLatin1String("TEXTURE"))
        parent = kid(kid(c, 0x0322), 0x0770);
    else if (owner == QLatin1String("WINDOW_MASK"))
        parent = kid(kid(c, 0x0331), 0x0A00);
    else if (owner == QLatin1String("EXPERT"))
        parent = kid(kid(c, 0x0308), 0x0460);
    else if (owner == QLatin1String("MATERIAL_DEFINITION"))
        parent = kid(slotValue(c, 1), 0x0600);
    else if (owner == QLatin1String("LIGHT"))
        parent = kid(slotValue(c, 3), 0x05E0);
    return parent;
}

} // namespace

void removeChannelList(Element *c, const QString &owner)
{
    removeChildren(channelParent(c, owner, false), 0x0223);
}

Element *channelList(Element *c, const QString &owner, bool create)
{
    Element *parent = channelParent(c, owner, create);
    if (!parent)
        return nullptr;
    Element *list = kid(parent, 0x0223);
    if (list || !create)
        return list;
    // An empty list before the trailer (ES§6.6: 2101 / 3FFB / 3FFC) or, for
    // the container itself, before its trailer too.
    Element l(0x0223);
    l.setPayload(u32Bytes(0));
    const int t = parent->childIndex(0x2101);
    if (t >= 0)
        return &parent->insertChild(parent->partOfChild(t), std::move(l));
    return &parent->appendChild(std::move(l));
}

QStringList channelOwners(const Element *cIn)
{
    Element *c = const_cast<Element *>(cIn);
    QStringList out;
    if (kid(c, 0x0223))
        out << QString();
    if (kid(transformation(c), 0x0223))
        out << QStringLiteral("TRANSFORMATION");
    if (kid(kid(kid(c, 0x0302), 0x0220), 0x0223))
        out << QStringLiteral("ALPHA");
    if (kid(geometryPlugin(c), 0x0223))
        out << QStringLiteral("GEOM");
    for (const QString &f : functionNames(c))
        if (kid(functionItem(c, f), 0x0223))
            out << QStringLiteral("FUNCTION*") + f;
    if (kid(kid(kid(c, 0x0335), 0x0A80), 0x0223))
        out << QStringLiteral("SHADER");
    if (kid(rendererShaderPlugin(c), 0x0223))
        out << QStringLiteral("RENDERER_SHADER_PLUGIN");
    if (kid(scriptInstance(c), 0x0223))
        out << QStringLiteral("SCRIPT");
    // S§12.3: the other objects of a container that hold their own list. A
    // scene-level actor (camera, light, document) has none of these.
    if (c->id == 0x0300)
        for (const QString &owner : {QStringLiteral("TEXTURE"), QStringLiteral("WINDOW_MASK"), QStringLiteral("EXPERT"),
                                     QStringLiteral("MATERIAL_DEFINITION"), QStringLiteral("LIGHT")})
            if (channelList(c, owner))
                out << owner;
    return out;
}

void allocateObjects(Runtime &rt, Handle scene, ContainerData &d)
{
    Element *c = &d.el;
    auto give = [&](const QString &slot, Obj kind) {
        if (!d.objects.contains(slot))
            d.objects.insert(slot, rt.allocate(kind, scene));
    };
    if (hasGeometry(c)) {
        give(QStringLiteral("GEOM"), Obj::Geometry);
        if (geometryPlugin(c))
            give(QStringLiteral("GEOM_PLUGIN"), Obj::GeometryPlugin);
    }
    if (has(c, 0x0314))
        give(QStringLiteral("MATERIAL"), Obj::Material);
    if (has(c, 0x0322)) {
        give(QStringLiteral("TEXTURE"), Obj::Texture);
        // A Live channel as the image (LI§3.1): the channel's shared image object (LI§2.2).
        const int live = codec::mediaPictureOfImageName(el::getString(el::path(c, {0x0322, 0x0770, 0x078B, 0x0778})));
        if (live > 0 && !d.objects.contains(QStringLiteral("IMAGE")))
            d.objects.insert(QStringLiteral("IMAGE"), rt.liveImageHandle(live));
        give(QStringLiteral("IMAGE"), Obj::TextureImage);
    }
    if (has(c, 0x0302))
        give(QStringLiteral("ALPHA"), Obj::Alpha);
    if (has(c, 0x0311))
        give(QStringLiteral("KEY"), Obj::Key);
    if (has(c, 0x0308))
        give(QStringLiteral("EXPERT"), Obj::Expert);
    if (kid(kid(c, 0x0331), 0x0A00))
        give(QStringLiteral("WINDOW_MASK"), Obj::BuiltInObject); // a Stage row's handle
    for (const QString &f : functionNames(c))
        give(QStringLiteral("FUNCTION*") + f, Obj::Function);
    if (has(c, 0x0335))
        give(QStringLiteral("SHADER"), Obj::Shader);
    if (hasScript(c)) {
        give(QStringLiteral("SCRIPT"), Obj::Script);
        if (kid(scriptInstance(c), 0x0223))
            give(QStringLiteral("SCRIPT*INSTANCE"), Obj::Script);
    }
    if (hasMaterialDefinition(c))
        give(QStringLiteral("MATERIAL_DEFINITION"), Obj::MaterialDefinition);
    if (hasV4Light(c))
        give(QStringLiteral("LIGHT"), Obj::Light);
    if (hasGiSettings(c))
        give(QStringLiteral("GLOBAL_ILLUM_SETTINGS"), Obj::GlobalIllum);
    if (hasSubscene(c))
        give(QStringLiteral("SUBSCENE"), Obj::SubsceneWrapper);
}

void allocateChannels(Runtime &rt, Handle scene, ContainerData &d)
{
    d.channels.clear();
    for (const QString &owner : channelOwners(&d.el)) {
        QList<ChannelId> ids;
        if (Element *list = channelList(&d.el, owner))
            for (Element &ch : list->children)
                if (ch.id == 0x02A0)
                    ids.append(channelIds(rt, scene, &ch));
        if (!ids.isEmpty())
            d.channels.insert(owner, ids);
    }
}

void forEachContainerElement(Element *doc, const std::function<void(Element *, int)> &f)
{
    std::function<void(Element *, int)> walk = [&](Element *list, int depth) {
        if (!list)
            return;
        for (Element &e : list->children) {
            if (e.id == 0x07C4) {
                if (Element *c = kid(&e, 0x0300))
                    f(c, depth);
            } else if (e.id == 0x07C5) {
                walk(&e, depth + 1);
            }
        }
    };
    walk(path(doc, {0x07C0, 0x07C0, 0x07C3, 0x07C5}), 0);
}

void clearContent(Runtime &rt, Scene &s)
{
    for (Container *a : QList<Container *>(s.actors))
        rt.destroyContainer(a);
    s.actors.clear();
    for (Container *c : QList<Container *>(s.roots))
        rt.destroyContainer(c);
    s.roots.clear();
    for (const DirectorId &d : s.directors) {
        rt.release(d.handle);
        for (Handle e : d.events)
            rt.release(e);
    }
    s.directors.clear();
    for (Handle h : s.cameras)
        rt.release(h);
    for (Handle h : s.lights)
        rt.release(h);
    for (Handle h : s.lightMaterials)
        rt.release(h);
    for (Handle h : s.layers)
        rt.release(h);
    for (Handle h : {s.globals, s.background, s.stageHandle, s.script, s.scriptPlugin, s.scriptInstance})
        if (h)
            rt.release(h);
    s.cameras.clear();
    s.lights.clear();
    s.lightMaterials.clear();
    s.layers.clear();
    s.edited.clear();
    s.editedCamera = 0;
    s.runs.clear();
    s.currentDirector = 0;
    s.searchHits.clear();
    s.searchCursor = -1;
}

bool populate(Runtime &rt, Scene &s, const codec::AssetItem &item, QString *error)
{
    const codec::AssetUnit *data = item.unit("Data");
    if (!data) {
        if (error)
            *error = QStringLiteral("scene has no Data unit");
        return false;
    }
    const codec::UnframeResult raw = data->decoded();
    if (!raw.ok) {
        if (error)
            *error = raw.error;
        return false;
    }
    codec::ParseResult pr = codec::ElementStream::parse(raw.raw);
    if (!pr.ok || !pr.root.child(0x0690)) {
        if (error)
            *error = pr.ok ? QStringLiteral("no document element") : pr.error;
        return false;
    }
    clearContent(rt, s);
    s.root = std::move(pr.root);
    s.stored = item;
    s.references = item.referenceIds();
    Element *doc = s.document();
    s.v4 = getU32(tableValue(doc, 11), 4) != 3;

    // Handles in document order (NR§2.1): layers, the stage, globals, the
    // containers with their objects, lights, cameras, the scene script.
    for (int i = 0; i < 4; ++i)
        s.layers.append(rt.allocate(Obj::Layer, s.handle, 0, {}, i + 1));
    s.stageHandle = rt.allocate(Obj::Stage, s.handle);
    if (Element *list = path(doc, {0x0740, 0x0740, 0x0744}))
        for (Element &e : list->children)
            if (e.id == 0x042F) {
                DirectorId d;
                d.handle = rt.allocate(Obj::Director, s.handle);
                if (Element *keys = path(kid(&e, 0x0429), {0x042A, 0x02CE, 0x02AE}))
                    for (Element &k : keys->children) {
                        Q_UNUSED(k);
                        d.events.append(rt.allocate(Obj::Event, s.handle, d.handle));
                    }
                s.directors.append(d);
            }
    s.globals = rt.allocate(Obj::Globals, s.handle);
    s.background = rt.allocate(Obj::Background, s.handle);

    // VP§2: the plugin instances of running container scripts go into their
    // containers (ScriptInstanceId) while the scene is in memory.
    QHash<QString, Element> instances;
    QHash<QString, int> ranks; // the entries' order in the file (kept by a save)
    if (Element *list = kid(doc, 0x06B1)) {
        for (int i = 0; i + 1 < int(list->children.size());) {
            const Element &loc = list->children[size_t(i)];
            const QString where = loc.id == 0x0706 ? getString(&loc) : QString();
            if (where.startsWith(QLatin1String("CONTAINER|")) && where.endsWith(QLatin1String("*SCRIPT"))
                && list->children[size_t(i + 1)].id == 0x0709) {
                if (const Element *item = kid(&list->children[size_t(i + 1)], 0x04E1)) {
                    instances.insert(where.mid(10, where.size() - 17), *item);
                    ranks.insert(where.mid(10, where.size() - 17), int(ranks.size()));
                }
                list->removeChild(i + 1);
                list->removeChild(i);
                continue;
            }
            ++i;
        }
    }
    QList<int> counts;

    // Containers: moved out of the document into the live tree.
    QList<Container *> stack;
    forEachContainerElement(doc, [&](Element *el, int depth) {
        auto d = std::make_shared<ContainerData>();
        d->el = std::move(*el);
        counts.resize(depth + 1);
        ++counts[depth];
        QStringList p;
        for (int n : std::as_const(counts))
            p << QString::number(n);
        if (auto it = instances.find(p.join(u'/')); it != instances.end()) {
            Element &h = d->el.appendChild(Element(ScriptInstanceId));
            h.setPayload(u32Bytes(quint32(ranks.value(p.join(u'/')))));
            h.appendChild(std::move(*it));
        }
        Container *c = rt.createContainer(s, d);
        allocateObjects(rt, s.handle, *c->data);
        allocateChannels(rt, s.handle, *c->data);
        rt.registerObjects(*c);
        while (stack.size() > depth)
            stack.removeLast();
        c->parent = stack.isEmpty() ? nullptr : stack.last();
        (c->parent ? c->parent->children : s.roots).append(c);
        stack.append(c);
    });
    if (Element *tree = path(doc, {0x07C0, 0x07C0, 0x07C3})) {
        tree->parts.clear();
        tree->children.clear();
        tree->setPayload(QByteArray(1, '\0'));
    }
    // MS§6.1–6.3: embedded merged geometries become inner containers, their directors
    // stage directors.
    merged::expandLoaded(rt, s);

    for (int i = 0; i < 8; ++i) {
        s.lights.append(rt.allocate(Obj::SceneLight, s.handle, 0, {}, i + 1));
        s.lightMaterials.append(rt.allocate(Obj::SceneLightMaterial, s.handle, 0, {}, i + 1));
    }
    for (int i = 0; i < 16; ++i)
        s.cameras.append(rt.allocate(Obj::Camera, s.handle, 0, {}, i + 1));
    s.script = rt.allocate(Obj::Script, s.handle, 0, QStringLiteral("SCENE"));
    s.scriptPlugin = rt.allocate(Obj::Script, s.handle, 0, QStringLiteral("SCENE*PLUGIN"));
    s.scriptInstance = rt.allocate(Obj::Script, s.handle, 0, QStringLiteral("SCENE*INSTANCE"));

    // Scene-level animation actors with channels (cameras, scene lights, the
    // scene's currentCamera; A§2.1, S§12.3).
    QStringList actorNames;
    for (int i = 1; i <= 16; ++i)
        actorNames << QStringLiteral("CAMERA%1").arg(i);
    for (int i = 1; i <= 8; ++i)
        actorNames << QStringLiteral("LIGHT%1").arg(i);
    actorNames << QStringLiteral("SCENE");
    // The Live and Clip channels' stage channels (their records' 0223, CL§4.4).
    for (int i = 1; i <= 32; ++i)
        actorNames << QStringLiteral("VIDEOIN%1").arg(i) << QStringLiteral("CLIPIN%1").arg(i) << QStringLiteral("GFX%1").arg(i);
    for (const QString &name : std::as_const(actorNames)) {
        const Element *e = rt.actorElement(s, name);
        const Element *list = e ? e->child(0x0223) : nullptr;
        if (!list || indexOf(list, 0x02A0) < 0)
            continue;
        if (Container *a = rt.actor(s, name, false)) {
            allocateChannels(rt, s.handle, a->mut());
            rt.registerObjects(*a);
        }
    }

    // Run time state after a load (NR§6.2): CURRENT_CAMERA = DEFAULT_CAMERA + 1.
    s.currentCamera = int(getU32(path(doc, {0x06B0, 0x06B0, 0x0692}), 0)) + 1;
    for (const DirectorId &d : s.directors)
        s.runs.insert(d.handle, DirectorRun{});
    rt.structureChanged(s, false);
    return true;
}

std::unique_ptr<Scene> build(Runtime &rt, const codec::AssetItem &item, QString *error)
{
    auto s = std::make_unique<Scene>();
    s->handle = rt.allocate(Obj::Scene, 0);
    if (!populate(rt, *s, item, error)) {
        rt.release(s->handle);
        return nullptr;
    }
    return s;
}

} // namespace obc::native::model
