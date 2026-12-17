// Helpers of the V4 text tests (specs/render/text-v4.md): sessions on a memory store,
// synthetic assets (font faces with the free DejaVu Sans, images, material definitions),
// the tables of a saved scene, and the link-list case of TV§0. No recorded data.
#pragma once

#include "native/AssetStore.h"
#include "native/Commands.h"
#include "native/Elements.h"
#include "native/Interpreter.h"
#include "native/Model.h"
#include "native/Runtime.h"
#include "native/SceneMirror.h"
#include "native/V4Text.h"
#include "render/LiveScene.h"
#include "render/TextGeometry.h"

#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"

#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QImage>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <functional>
#include <optional>

namespace obc::tv4 {

using codec::Element;
using namespace obc::native::el;

inline const QString kFolder = QStringLiteral("/t");

inline QByteArray hex(const char *s)
{
    return QByteArray::fromHex(QByteArray(s).replace(' ', ""));
}

inline QByteArray serialized(const Element &e)
{
    Element root;
    root.appendChild(e);
    return codec::ElementStream::serialize(root);
}

inline Element entry(quint32 key, Element value)
{
    Element e = Element::leaf(0x0007, u32Bytes(key));
    e.appendChild(std::move(value));
    return e;
}
inline Element entry(quint32 key, const QByteArray &bytes)
{
    return entry(key, Element::leaf(0x0410, bytes));
}
inline Element wrapValue(Element inner)
{
    Element v(0x0410);
    v.appendChild(std::move(inner));
    return v;
}

// The keys of a key/value table in stored order.
inline QList<quint32> keysOf(const Element &t)
{
    QList<quint32> out;
    for (const Element &c : t.children)
        if (c.id == 0x0007)
            out.append(u32(c.payload()));
    return out;
}

// TV§2.1: the order of the 5.3.0 engine, written out here on its own.
inline QList<quint32> engineOrder()
{
    return {0xFFFF, 0x0001, 0x0002, 0x0008, 0x0004, 0x0005, 0x0006, 0x0007, 0x1001, 0x1002, 0x1003, 0x1101, 0x1301, 0x1302, 0x1201, 0x1202, 0x1203,
            0x2001, 0x2002, 0x2003, 0x2004, 0x3001, 0x3002, 0x3101, 0x3102, 0x3103, 0x3106, 0x3104, 0x3105, 0x3107, 0x3201, 0x3202, 0x3203, 0x3204,
            0x3205, 0x5001, 0x5002, 0x5003, 0x4001, 0x4002, 0x4003, 0x3301, 0x3302, 0x3303, 0x3304, 0x5101, 0x5102, 0x5103, 0x5201, 0x5202};
}
// TV§2.2.
inline QList<quint32> styleOrder()
{
    return {0xFFFF, 0x0001, 0x0002, 0x1001, 0x3001, 0x1101, 0x044F, 0x0450, 0x0452, 0x0453, 0x2001, 0x2002, 0x2003};
}

inline Element dataOf(const codec::AssetItem &item)
{
    const codec::AssetUnit *u = item.unit("Data");
    return u ? codec::ElementStream::parse(u->decoded().raw).root : Element();
}

inline const Element *containerNamed(const Element *e, const QString &name)
{
    for (const Element &k : e->children) {
        if (k.id == 0x0300 && getString(kid(&k, 0x0317)) == name)
            return &k;
        if (const Element *f = containerNamed(&k, name))
            return f;
    }
    return nullptr;
}

inline const Element *firstOf(const Element *e, quint16 id)
{
    if (!e)
        return nullptr;
    for (const Element &k : e->children) {
        if (k.id == id)
            return &k;
        if (k.id == 0x0300)
            continue; // not into child containers
        if (const Element *f = firstOf(&k, id))
            return f;
    }
    return nullptr;
}

// The `20F4` of the text of container `name`.
inline const Element *textOf(const Element &root, const QString &name)
{
    return firstOf(containerNamed(&root, name), 0x20F4);
}

// Every text table below `e` with the name of its container.
inline void collectTexts(const Element *e, const QString &owner, QList<QPair<QString, const Element *>> &out)
{
    for (const Element &k : e->children) {
        const QString name = k.id == 0x0300 ? getString(kid(&k, 0x0317)) : owner;
        if (k.id == 0x20F4)
            out.append({owner, &k});
        collectTexts(&k, name, out);
    }
}

// The link-list index of the text's first face (key 2); −1 without one.
inline int faceIndex(const Element *table)
{
    const Element *i = kid(kid(tableValue(table, 2), 0x2005), 0x0004);
    return i ? int(getU32(i)) : -1;
}

inline QList<int> typesOf(const codec::AssetItem &item)
{
    QList<int> out;
    for (const codec::AssetItem::Reference &r : item.references)
        out.append(int(r.type));
    return out;
}

// Container name → the asset its text's face index names.
inline QHash<QString, codec::AssetId> facesByText(const codec::AssetItem &item)
{
    const Element root = dataOf(item);
    QList<QPair<QString, const Element *>> texts;
    collectTexts(&root, QString(), texts);
    QHash<QString, codec::AssetId> out;
    for (const auto &[name, t] : texts) {
        const int i = faceIndex(t);
        out.insert(name, i >= 0 && i < item.references.size() ? item.references[i].id : codec::AssetId());
    }
    return out;
}

inline int faceIndexOf(const codec::AssetItem &item, const QString &name)
{
    const Element root = dataOf(item);
    QList<QPair<QString, const Element *>> texts;
    collectTexts(&root, QString(), texts);
    for (const auto &[owner, t] : texts)
        if (owner == name)
            return faceIndex(t);
    return -1;
}

// Container name → the assets its reference holders name, texts left out.
inline void collectOtherRefs(const Element *e, const QString &owner, const codec::AssetItem &item, QHash<QString, QList<codec::AssetId>> &out)
{
    for (const Element &k : e->children) {
        if (k.id == 0x20F4)
            continue;
        const QString name = k.id == 0x0300 ? getString(kid(&k, 0x0317)) : owner;
        if (k.id == 0x0004 && k.children.empty() && k.payloadSize() == 4) {
            const quint32 i = getU32(&k);
            out[owner].append(i < quint32(item.references.size()) ? item.references[int(i)].id : codec::AssetId());
        }
        collectOtherRefs(&k, name, item, out);
    }
}
inline QHash<QString, QList<codec::AssetId>> otherRefsByContainer(const codec::AssetItem &item)
{
    const Element root = dataOf(item);
    QHash<QString, QList<codec::AssetId>> out;
    collectOtherRefs(&root, QString(), item, out);
    return out;
}

// The face indices of a text table set to 0 (to compare the rest of two tables).
inline void clearFaceIndices(Element &table)
{
    if (Element *items = kid(tableValue(&table, 2), 0x2005))
        for (Element &k : items->children)
            if (k.id == 0x0004)
                k.setPayload(u32Bytes(0));
}

inline void forEachHolder(Element &e, const std::function<void(Element &)> &f)
{
    for (Element &k : e.children) {
        if (k.id == 0x0004 && k.children.empty() && k.payloadSize() == 4)
            f(k);
        forEachHolder(k, f);
    }
}

inline QString dejaVuPath()
{
    for (const char *c : {"/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                          "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans.ttf"})
        if (QFile::exists(QLatin1String(c)))
            return QLatin1String(c);
    return {};
}

inline QByteArray dejaVu()
{
    QFile f(dejaVuPath());
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

inline std::shared_ptr<render::Font> dejaVuFont()
{
    return dejaVuPath().isEmpty() ? nullptr : render::Font::fromFile(dejaVuPath());
}

// A copy of a TrueType file with other `OS/2` win numbers and the USE_TYPO_METRICS bit
// (fsSelection bit 7) set or cleared; in memory only. Empty when the table is not found.
inline QByteArray withOs2(QByteArray ttf, quint16 winAscent, quint16 winDescent, bool useTypoMetrics)
{
    const auto u16 = [&](qsizetype at) { return quint16(quint8(ttf[at]) << 8 | quint8(ttf[at + 1])); };
    const auto u32 = [&](qsizetype at) { return quint32(u16(at)) << 16 | u16(at + 2); };
    const auto put16 = [&](qsizetype at, quint16 v) {
        ttf[at] = char(v >> 8);
        ttf[at + 1] = char(v & 0xff);
    };
    if (ttf.size() < 12)
        return {};
    const int tables = u16(4);
    for (int i = 0; i < tables; ++i) {
        const qsizetype rec = 12 + 16 * i;
        if (rec + 16 > ttf.size() || ttf.mid(rec, 4) != "OS/2")
            continue;
        const qsizetype at = u32(rec + 8);
        if (at + 78 > ttf.size())
            return {};
        put16(at + 62, useTypoMetrics ? quint16(u16(at + 62) | 0x80) : quint16(u16(at + 62) & ~0x80));
        put16(at + 74, winAscent);
        put16(at + 76, winDescent);
        return ttf;
    }
    return {};
}

// Layout options of a V4 text at font size 600 (em 60), LEFT / TOP, adjustment ALIGNMENT.
inline render::TextLayoutOptions options(const std::shared_ptr<render::Font> &font, const QString &text)
{
    render::TextLayoutOptions o;
    o.font = font;
    o.emUnits = 60;
    o.text = text;
    o.v4Vertical = 1;
    o.v4Adjustment = 2;
    return o;
}

inline bool near(double a, double b, double tolerance = 0.001)
{
    return std::abs(a - b) <= tolerance;
}

struct Session {
    std::shared_ptr<native::MemoryAssetStore> store;
    native::Interpreter in;
    native::ClientContext client;

    explicit Session(std::shared_ptr<native::MemoryAssetStore> s = {}) : store(s ? std::move(s) : std::make_shared<native::MemoryAssetStore>())
    {
        store->addFolder(kFolder);
        in.setAssetStore(store);
    }
    QString run(const QString &cmd) { return in.run(cmd, client).wire(cmd); }
    QString payload(const QString &cmd) { return in.run(cmd, client).payload; }
    QString newV4Scene()
    {
        const QString sc = payload(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        run(sc + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        return sc;
    }
    QString container(const QString &scene, const QString &name)
    {
        const QString c = payload(scene + QStringLiteral("*TREE CREATE TOP"));
        run(c + QStringLiteral("*NAME SET ") + name);
        return c;
    }
    // A container with a V4 text, optionally with a face.
    QString text(const QString &scene, const QString &name, const QString &string, const QString &face = {})
    {
        const QString c = container(scene, name);
        run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*TEXT"));
        if (!face.isEmpty())
            run(c + QStringLiteral("*GEOM*EDITOR*FONT_FACE SET ") + face);
        run(c + QStringLiteral("*GEOM*UTF8_TEXT SET ") + string);
        return c;
    }
    QString load(const codec::AssetItem &item)
    {
        store->put(item, kFolder);
        const QString r = payload(QStringLiteral("SCENE LOAD \"%1\" -1").arg(item.id.toEngineString(true)));
        return r.contains(u'*') ? r.section(u'*', 1) : r;
    }
    std::optional<codec::AssetItem> save(const QString &scene, const QString &name)
    {
        const QString r = payload(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/%3\"").arg(scene, kFolder, name));
        const auto id = store->idOf(kFolder + u'/' + name);
        if (!id || !store->file(*id))
            return std::nullopt;
        return store->file(*id)->item;
    }
    native::Scene *scene(const QString &location) { return in.runtime().scene(location.mid(1).toLongLong()); }
    render::LiveScene &live(const QString &location) { return in.runtime().mirror(*scene(location)).live(); }
    // The live node of the container named `name`.
    render::LiveNode *node(const QString &location, const QString &name)
    {
        for (render::LiveNode *n : live(location).nodes())
            if (n->name == name)
                return n;
        return nullptr;
    }
    // "#handle" of the container named `name`.
    QString handleOf(const QString &location, const QString &name)
    {
        native::Scene *s = scene(location);
        if (s)
            for (native::Container *k : in.runtime().preorder(*s))
                if (getString(kid(&k->get().el, 0x0317)) == name)
                    return QStringLiteral("#%1").arg(k->handle);
        return {};
    }
};

// A font face asset (asset-data.md AD§5.2): the `20F1` table; with `fontFile`, a FONT_FILE
// asset (AD§5.1) holding that file as its `Original`, which the face references.
inline QString addFace(native::MemoryAssetStore &store, const QByteArray &name, const QString &fontFile = {})
{
    codec::AssetItem face;
    face.id = codec::AssetId::createRandom();
    face.type = 321;
    face.name = name;
    if (!fontFile.isEmpty()) {
        QFile f(fontFile);
        if (!f.open(QIODevice::ReadOnly))
            return {};
        codec::AssetItem file;
        file.id = codec::AssetId::createRandom();
        file.type = 319;
        file.name = name + "[ttf]";
        Element list(0x2003);
        list.appendChild(Element::leaf(0x2004, u32Bytes(1) + u32Bytes(0)));
        Element items(0x2005);
        items.appendChild(Element::blobElement(f.readAll()));
        list.appendChild(std::move(items));
        Element t(0x20F0);
        t.appendChild(entry(1, wrapValue(std::move(list))));
        Element root;
        root.appendChild(std::move(t));
        codec::AssetUnit u;
        u.attributes = {"Original"};
        file.units.append(u);
        file.setUnitStream("Original", codec::ElementStream::serialize(root));
        store.put(file, kFolder);
        face.references.append({file.id, {}, 319});
    }
    Element t(0x20F1);
    t.appendChild(entry(1, u32Bytes(0)));
    t.appendChild(entry(3, stringBytes(QString::fromLatin1(name))));
    t.appendChild(entry(4, stringBytes(QStringLiteral("Book"))));
    Element root;
    root.appendChild(std::move(t));
    codec::AssetUnit u;
    u.attributes = {"Data"};
    face.units.append(u);
    face.setUnitStream("Data", codec::ElementStream::serialize(root));
    store.put(face, kFolder);
    return face.id.toEngineString(true);
}

inline QString addImage(native::MemoryAssetStore &store, native::Runtime &rt, const QString &name, QRgb color)
{
    QImage picture(8, 8, QImage::Format_RGBA8888);
    picture.fill(QColor::fromRgba(color));
    auto item = native::importImageItem(rt, picture, name);
    if (!item)
        return {};
    item->id = codec::AssetId::createRandom();
    store.put(*item, kFolder);
    return item->id.toEngineString(true);
}

inline codec::AssetId idOf(const QString &uuid)
{
    bool ok = false;
    const codec::AssetId id = codec::AssetId::parse(uuid, &ok);
    return ok ? id : codec::AssetId();
}

// A complete table of the older schema (TV§2.1: 0x00050102, 49 keys, no 0x3107) as a user
// text has it: values of its own in the table, the style and every record, and one key OBC
// does not know between the known ones.
inline Element olderTable(const QString &text)
{
    Element t = native::v4text::freshTable(text);
    tableValue(&t, 0xFFFF)->setPayload(u32Bytes(native::v4text::Schema512));
    t.removeChild(tableIndex(&t, 0x3107));
    tableValue(&t, 0x1003)->setPayload(QByteArray(1, char(2)));
    tableValue(&t, 0x2003)->setPayload(QByteArray(1, char(2)));
    tableValue(&t, 0x2004)->setPayload(QByteArray(1, char(3)));
    tableValue(&t, 0x4001)->setPayload(f32Bytes({0.77f}));
    tableValue(&t, 0x1202)->setPayload(u32Bytes(90));
    tableValue(&t, 0x1203)->setPayload(u32Bytes(180));
    tableValue(&t, 0x3204)->setPayload(f32Bytes({0.01f}));
    tableValue(&t, 5)->setPayload(u32Bytes(2));
    tableValue(&t, 6)->setPayload(u32Bytes(1));
    tableValue(&t, 7)->setPayload(u32Bytes(1));
    auto own = [](Element *style) {
        tableValue(style, 2)->setPayload(u32Bytes(90));
        tableValue(style, 0x2001)->setPayload(f32Bytes({0.95f}));
    };
    own(native::v4text::editorStyle(&t));
    for (Element &r : native::v4text::records(&t)->children)
        own(&r);
    const int at = tableIndex(&t, 0x2001);
    t.insertChild(t.partOfChild(at), entry(0x6123, QByteArray::fromHex("0102030405")));
    return t;
}

// TV§0 defect 1: a scene whose link list is `SCENE, FONT_FACE, MATERIAL_DEFINITION, FONT_FACE,
// MATERIAL_DEFINITION, FONT_FACE, MATERIAL_DEFINITION, IMAGE × 3`, with the texts a0–a2 of the
// face at index 5, b0–b1 at 1 and c0 at 3, three containers m0–m2 with a material definition
// by reference and three i0–i2 with an image.
struct LinkListCase {
    std::shared_ptr<native::MemoryAssetStore> store = std::make_shared<native::MemoryAssetStore>();
    codec::AssetItem item;
    int materialType = 0;
    QString error;

    bool build()
    {
        Session s(store);
        QStringList images, faces, materials;
        for (int i = 0; i < 3; ++i) {
            images << addImage(*store, s.in.runtime(), QStringLiteral("image%1").arg(i), qRgba(80 * i, 255, 0, 255));
            faces << addFace(*store, QByteArrayLiteral("Face ") + QByteArray::number(i));
        }
        const QString pad = s.newV4Scene();
        for (int i = 0; i < 3; ++i) {
            const QString c = s.container(pad, QStringLiteral("d%1").arg(i));
            s.run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
            s.run(c + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
            const QString md = s.payload(c + QStringLiteral("*MATERIAL_DEFINITION GET")).section(u'*', 1);
            const QString uuid = s.payload(QStringLiteral("MATERIAL_DEFINITION SAVE_AS \"%1\" \"%2/definition%3\"").arg(md, kFolder).arg(i));
            if (!uuid.startsWith(u'<'))
                return fail(QStringLiteral("material definition: ") + uuid);
            materials << uuid;
        }
        materialType = int(store->file(idOf(materials[0]))->item.type);
        const auto sub = s.save(pad, QStringLiteral("other_scene"));
        if (!sub)
            return fail(QStringLiteral("no scene"));

        const QString sc = s.newV4Scene();
        const char *texts[] = {"a0", "a1", "a2", "b0", "b1", "c0"};
        for (const char *name : texts)
            s.text(sc, QLatin1String(name), QStringLiteral("Text ") + QLatin1String(name), faces[name[0] - 'a']);
        for (int i = 0; i < 3; ++i) {
            const QString m = s.container(sc, QStringLiteral("m%1").arg(i));
            s.run(m + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
            if (const QString r = s.run(m + QStringLiteral("*MATERIAL_DEFINITION SET ") + materials[i]); r.startsWith(QLatin1String("ERROR")))
                return fail(r);
            const QString q = s.container(sc, QStringLiteral("i%1").arg(i));
            s.run(q + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
            if (const QString r = s.run(q + QStringLiteral("*IMAGE SET ") + images[i]); r.startsWith(QLatin1String("ERROR")))
                return fail(r);
        }
        const auto saved = s.save(sc, QStringLiteral("link_source"));
        if (!saved)
            return fail(QStringLiteral("not saved"));
        // The engine's order.
        const QList<codec::AssetId> target{sub->id,           idOf(faces[1]),  idOf(materials[0]), idOf(faces[2]),  idOf(materials[1]),
                                           idOf(faces[0]),    idOf(materials[2]), idOf(images[0]), idOf(images[1]), idOf(images[2])};
        item = *saved;
        Element root = dataOf(item);
        bool ok = true;
        forEachHolder(root, [&](Element &h) {
            const quint32 old = getU32(&h);
            const int at = old < quint32(saved->references.size()) ? int(target.indexOf(saved->references[int(old)].id)) : -1;
            ok = ok && at >= 0;
            h.setPayload(u32Bytes(quint32(at)));
        });
        if (!ok)
            return fail(QStringLiteral("a reference of the saved scene is not one of the case"));
        item.references.clear();
        for (const codec::AssetId &id : target) {
            codec::AssetItem::Reference r;
            r.id = id;
            if (const auto *f = store->file(id)) {
                r.type = f->item.type;
                r.checksum = f->item.checksum;
            }
            item.references.append(r);
        }
        item.setUnitStream("Data", codec::ElementStream::serialize(root));
        item.id = codec::AssetId::createRandom();
        item.name = "link_engine";
        return true;
    }
    bool fail(const QString &why)
    {
        error = why;
        return false;
    }
};

} // namespace obc::tv4
