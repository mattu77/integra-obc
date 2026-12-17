// Dynamic texture (render/dynamic-texture.md DT§): `#c*IMAGE SET BUILT_IN*IMAGE*DYNAMIC_TEXTURE`
// / `…*DYNAMIC_SCENE` write the inline image "Dynamic" (078B › 0001 › 0590) with the stored
// defaults the engine writes, and `#c*TEXTURE*IMAGE*DYNAMIC*…` reads and writes its measured
// fields (DT§2). Only what was measured: the procedural generators are not implemented — a
// procedural picture keeps its stored bytes, and one OBC makes or resizes is mid grey [I]; a
// sub-scene stores zero bytes (DT§3).
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "Templates.h"

#include <QtEndian>

namespace obc::native {

using namespace el;

namespace {

// WIDTH / HEIGHT values in the order of their stored index (0B01, DT§2).
const QStringList &sizeNames()
{
    static const QStringList n{QStringLiteral("NONE"), QStringLiteral("8"),     QStringLiteral("16"),     QStringLiteral("32"),
                               QStringLiteral("64"),   QStringLiteral("128"),   QStringLiteral("256"),    QStringLiteral("512"),
                               QStringLiteral("1024"), QStringLiteral("VIDEO"), QStringLiteral("CUSTOM"), QStringLiteral("2048")};
    return n;
}

// The FORMAT names and their GL enums (DT§2; the DXT ones are not measured).
const QList<QPair<QString, quint32>> &formats()
{
    static const QList<QPair<QString, quint32>> f{{QStringLiteral("ALPHA"), 0x1906},
                                                  {QStringLiteral("RGB"), 0x1907},
                                                  {QStringLiteral("RGBA"), 0x1908},
                                                  {QStringLiteral("LUMINANCE_ALPHA"), 0x190A},
                                                  {QStringLiteral("LUMINANCE"), 0x1909}};
    return f;
}

int bytesPerPixel(quint32 gl)
{
    switch (gl) {
    case 0x1906:
    case 0x1909: return 1;
    case 0x190A: return 2;
    case 0x1908: return 4;
    default: return 3;
    }
}

QByteArray u32Pair(quint32 a, quint32 b)
{
    QByteArray p(8, '\0');
    qToLittleEndian<quint32>(a, p.data());
    qToLittleEndian<quint32>(b, p.data() + 4);
    return p;
}

// The procedural parameters a type stores (DT§2, the engine's defaults) [V].
Element proceduralParams(quint32 type)
{
    Element params(0x0B22);
    auto f = [&](quint16 id, float v) { params.appendChild(Element::leaf(id, f32Bytes({v}))); };
    auto i = [&](quint16 id, quint32 v) { params.appendChild(Element::leaf(id, u32Bytes(v))); };
    switch (type) {
    case 1: // GRID
        i(0x0B4B, 5), i(0x0B4C, 5), f(0x0B4D, 5), f(0x0B4E, 5), i(0x0B4F, 1), f(0x0B50, 1);
        break;
    case 2: // GRADIENT
        i(0x0B45, 0);
        break;
    case 3: // LIGHTBLUR
        f(0x0B54, 50), f(0x0B55, 50), f(0x0B56, 50), i(0x0B57, 1), f(0x0B58, 1);
        break;
    default: // NOISE
        f(0x0B30, 100), f(0x0B3A, 100), f(0x0B3B, 0.3f), f(0x0B3C, 1.4f), i(0x0B3D, 15), i(0x0B3E, 10), f(0x0B3F, 10), i(0x0B40, 800);
        break;
    }
    Element list(0x0B22);
    list.appendChild(std::move(params));
    return list;
}

// The procedural record 0B20 › 0B20 (type, parameters, 0B23, 0B24) [V values; the nesting of
// 0B23 / 0B24 inside the record is I].
Element proceduralRecord(quint32 type)
{
    Element rec(0x0B20);
    rec.appendChild(Element::leaf(0x0B21, u32Bytes(type)));
    rec.appendChild(proceduralParams(type));
    rec.appendChild(Element::leaf(0x0B23, u32Bytes(0xFFFFFFFF)));
    rec.appendChild(Element::leaf(0x0B24, u32Bytes(0)));
    Element list(0x0B20);
    list.appendChild(std::move(rec));
    return list;
}

// The sub-scene record 0B04 › 0B10 with its defaults (DT§2) [V].
Element subsceneRecord()
{
    Element rec(0x0B10);
    rec.appendChild(Element::leaf(0x0B05, u32Bytes(0)));
    rec.appendChild(Element::leaf(0x0B06, u32Bytes(1)));
    rec.appendChild(Element::leaf(0x0B07, u32Bytes(1)));
    rec.appendChild(Element::leaf(0x0B09, u32Bytes(0)));
    rec.appendChild(Element::leaf(0x0B0A, QByteArray(1, '\0')));
    rec.appendChild(Element::leaf(0x0B01, QByteArray::fromHex("000000000000c8420000c842000000000000000000")));
    Element list(0x0B04);
    list.appendChild(std::move(rec));
    return list;
}

// The pixels of a w × h picture in `gl`: mid grey (alpha 255) for a procedural source, zero for
// a sub-scene (DT§3, DT§5 item 3 [I]).
QByteArray placeholder(quint32 kind, quint32 w, quint32 h, quint32 gl)
{
    const int bpp = bytesPerPixel(gl);
    QByteArray px(qsizetype(w) * h * bpp, kind == 2 ? char(128) : '\0');
    if (kind == 2 && (gl == 0x1908 || gl == 0x190A || gl == 0x1906))
        for (qsizetype i = bpp - 1; i < px.size(); i += bpp)
            px[i] = char(255);
    return px;
}

// The inline image of a new dynamic texture (DT§1), in the layout of an image object (AD§2.1).
Element dynamicImage(bool scene)
{
    const quint32 kind = scene ? 1 : 2, w = scene ? 1920 : 64, h = scene ? 1080 : 64, index = scene ? 9 : 4;
    Element img(0x0590);
    img.appendChild(Element::leaf(0x0599, stringBytes(QStringLiteral("Dynamic"))));
    Element pic(0x0591);
    pic.appendChild(Element::leaf(0x0594, u32Pair(w, h)));
    pic.appendChild(Element::leaf(0x0597, u32Bytes(0x1907)));
    Element px(0x0593);
    px.appendChild(Element::blobElement(placeholder(kind, w, h, 0x1907)));
    pic.appendChild(std::move(px));
    pic.appendChild(Element::leaf(0x059A, QByteArray(8, '\0')));
    Element holder(0x0592);
    holder.appendChild(std::move(pic));
    img.appendChild(std::move(holder));
    img.appendChild(Element::leaf(0x0598, u32Bytes(1)));
    img.appendChild(Element::leaf(0x0B00, u32Bytes(kind)));
    img.appendChild(Element::leaf(0x0B03, u32Bytes(0x1907)));
    img.appendChild(Element::leaf(0x0B01, u32Pair(index, index)));
    if (scene)
        img.appendChild(subsceneRecord());
    img.appendChild(Element::leaf(0x0B11, u32Pair(0, 0)));
    if (!scene)
        img.appendChild(proceduralRecord(0));
    img.appendChild(Element::leaf(0x0B5B, u32Bytes(0)));
    img.appendChild(Element::leaf(0x0B5C, u32Bytes(0)));
    img.appendChild(Element::leaf(0x0B65, u32Bytes(0)));
    img.appendChild(Element::leaf(0x0B60, QByteArray(2, '\0')));
    return img;
}

// The pixel size of a WIDTH / HEIGHT index (custom: `custom`).
quint32 sizeOf(quint32 index, quint32 custom, bool height)
{
    if (index >= 1 && index <= 8)
        return 1u << (index + 2);
    if (index == 9)
        return height ? 1080 : 1920; // VIDEO: the output size (1920 × 1080 measured)
    if (index == 10)
        return custom;
    if (index == 11)
        return 2048;
    return 0;
}

// Rewrites 0594 and the pixels after a size or format change.
void resize(Element *img)
{
    const quint32 kind = getU32(kid(img, 0x0B00));
    const QByteArray idx = kid(img, 0x0B01) ? kid(img, 0x0B01)->payload() : QByteArray();
    const QByteArray cus = kid(img, 0x0B11) ? kid(img, 0x0B11)->payload() : QByteArray();
    const quint32 iw = idx.size() >= 8 ? qFromLittleEndian<quint32>(idx.constData()) : 4;
    const quint32 ih = idx.size() >= 8 ? qFromLittleEndian<quint32>(idx.constData() + 4) : 4;
    const quint32 cw = cus.size() >= 8 ? qFromLittleEndian<quint32>(cus.constData()) : 0;
    const quint32 ch = cus.size() >= 8 ? qFromLittleEndian<quint32>(cus.constData() + 4) : 0;
    const quint32 w = sizeOf(iw, cw, false), h = sizeOf(ih, ch, true);
    Element *pic = path(img, {0x0592, 0x0591});
    if (!pic)
        return;
    const quint32 gl = getU32(kid(pic, 0x0597), 0x1907);
    setChild(pic, Element::leaf(0x0594, u32Pair(w, h)));
    Element *px = kid(pic, 0x0593);
    if (!px)
        return;
    px->children.clear();
    px->parts.clear();
    px->appendChild(Element::blobElement(placeholder(kind, w, h, gl)));
}

} // namespace

Reply Commands::assignDynamicTexture(Container &k, bool scene)
{
    Element *c = &k.mut().el;
    if (!model::has(c, 0x0322)) {
        // The parts texture with its edits reverted (NP§4.3), as for an image.
        const Element *tpl = m_rt.templates().partsContainer(QStringLiteral("parts_v3b"), QStringLiteral("tex"));
        if (!tpl || !tpl->child(0x0322))
            return fail(why::notAvailable());
        const int f = c->childIndex(0x0323);
        c->insertChild(c->partOfChild(f + 1), *tpl->child(0x0322));
        Element *t = path(c, {0x0322, 0x0770});
        setU32(kid(t, 0x077F), 1);
        setU32(kid(t, 0x0780), 0x2901);
        const float zero[2] = {0, 0};
        setVec(kid(t, 0x077A), zero, 2);
    }
    setU8(kid(c, 0x0323), 1);
    Element *holder = path(c, {0x0322, 0x0770, 0x078B});
    if (!holder)
        return fail(why::notAvailable());
    removeChildren(holder, 0x0004);
    removeChildren(holder, 0x0778);
    removeChildren(holder, 0x0001);
    Element inl(0x0001);
    inl.appendChild(dynamicImage(scene));
    holder->appendChild(std::move(inl));
    if (!k.get().objects.contains(QStringLiteral("TEXTURE")))
        renewObject(m_rt, k, QStringLiteral("TEXTURE"), Obj::Texture);
    m_rt.containerChanged(k);
    return ok();
}

std::optional<Reply> Commands::dynamicTextureProps(Container &k, const QString &prop, ParsedCommand &c)
{
    if (!prop.startsWith(QLatin1String("IMAGE*DYNAMIC")))
        return std::nullopt;
    const Element *rd = path(&k.get().el, {0x0322, 0x0770, 0x078B, 0x0001, 0x0590});
    if (!rd)
        return fail(why::invalidCommand(c.verb));
    const QString p = prop.mid(int(qstrlen("IMAGE*DYNAMIC*")));
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET"), set = v == QLatin1String("SET");
    const QString arg = c.args.value(0);
    auto img = [&]() { return path(&k.mut().el, {0x0322, 0x0770, 0x078B, 0x0001, 0x0590}); };
    auto changed = [&] {
        m_rt.containerChanged(k);
        return ok();
    };
    const QString side = QStringLiteral("TEXTURE*IMAGE*DYNAMIC*") + p;

    if (prop == QLatin1String("IMAGE*DYNAMIC") && set)
        return ok(); // DYNAMIC SET: accepted, nothing stored [I]
    if (p == QLatin1String("WIDTH") || p == QLatin1String("HEIGHT")) {
        const int at = p == QLatin1String("WIDTH") ? 0 : 4;
        const QByteArray idx = rd->child(0x0B01) ? rd->child(0x0B01)->payload() : QByteArray();
        if (get) {
            const quint32 i = idx.size() >= 8 ? qFromLittleEndian<quint32>(idx.constData() + at) : 0;
            return ok(sizeNames().value(int(i)));
        }
        if (set) {
            const int i = int(sizeNames().indexOf(arg));
            if (i < 0)
                return fail(why::invalidParameter());
            Element *e = img();
            QByteArray pair = idx.size() >= 8 ? idx : u32Pair(4, 4);
            qToLittleEndian<quint32>(quint32(i), pair.data() + at);
            setChild(e, Element::leaf(0x0B01, pair));
            resize(e);
            return changed();
        }
    }
    if (p == QLatin1String("CUSTOM_WIDTH") || p == QLatin1String("CUSTOM_HEIGHT")) {
        const int at = p == QLatin1String("CUSTOM_WIDTH") ? 0 : 4;
        const QByteArray cus = rd->child(0x0B11) ? rd->child(0x0B11)->payload() : QByteArray();
        if (get)
            return ok(QStringLiteral("%1 10").arg(cus.size() >= 8 ? qFromLittleEndian<quint32>(cus.constData() + at) : 0));
        if (set) {
            bool okn = false;
            const int n = arg.toInt(&okn);
            if (!okn || n < 0)
                return fail(why::invalidParameter());
            Element *e = img();
            QByteArray pair = cus.size() >= 8 ? cus : u32Pair(0, 0);
            qToLittleEndian<quint32>(quint32(n), pair.data() + at);
            setChild(e, Element::leaf(0x0B11, pair));
            resize(e);
            return changed();
        }
    }
    if (p == QLatin1String("FORMAT") || p == QLatin1String("TYPE")) {
        const quint32 gl = getU32(rd->child(0x0B03), 0x1907);
        if (get) {
            if (k.get().side.contains(QStringLiteral("TEXTURE*IMAGE*DYNAMIC*FORMAT")))
                return ok(k.get().side.value(QStringLiteral("TEXTURE*IMAGE*DYNAMIC*FORMAT")));
            for (const auto &f : formats())
                if (f.second == gl)
                    return ok(f.first);
            return ok();
        }
        if (set) {
            for (const auto &f : formats())
                if (f.first == arg) {
                    Element *e = img();
                    setU32(kid(e, 0x0B03), f.second);
                    setU32(path(e, {0x0592, 0x0591, 0x0597}), f.second);
                    resize(e);
                    k.mut().side.remove(QStringLiteral("TEXTURE*IMAGE*DYNAMIC*FORMAT"));
                    return changed();
                }
            if (arg == QLatin1String("DXT1") || arg == QLatin1String("DXT5")) {
                k.mut().side.insert(QStringLiteral("TEXTURE*IMAGE*DYNAMIC*FORMAT"), arg); // not measured
                return changed();
            }
            return fail(why::invalidParameter());
        }
    }
    if (p == QLatin1String("PROCEDURAL*TYPE")) {
        static const QStringList types{QStringLiteral("NOISE"), QStringLiteral("GRID"), QStringLiteral("GRADIENT"), QStringLiteral("LIGHTBLUR")};
        const Element *rec = path(rd, {0x0B20, 0x0B20});
        if (get)
            return ok(types.value(int(getU32(kid(rec, 0x0B21)))));
        if (set) {
            const int i = int(types.indexOf(arg));
            if (i < 0)
                return fail(why::invalidParameter());
            Element *r = path(img(), {0x0B20, 0x0B20});
            if (!r)
                return ok(); // a sub-scene source has no procedural record [I]
            setU32(kid(r, 0x0B21), quint32(i));
            if (Element *list = kid(r, 0x0B22))
                *list = proceduralParams(quint32(i));
            return changed();
        }
    }
    if (p == QLatin1String("SUBSCENE"))
        return set ? ok() : fail(why::invalidCommand(v)); // DT§1: accepted, nothing stored
    if (p == QLatin1String("SUBSCENE*RENDER"))
        return v == QLatin1String("INVOKE") ? ok() : fail(why::invalidCommand(v)); // DT§2: empty reply
    struct SubField {
        const char *name;
        quint16 id;
        QList<QPair<QString, quint32>> values; // empty: a number (bool: one byte)
        bool byte;
    };
    static const QList<SubField> subs = {
        {"SUBSCENE*TYPE", 0x0B05, {{QStringLiteral("LOCAL"), 0}, {QStringLiteral("MAIN_LAYER"), 4}}, false},
        {"SUBSCENE*CAMERA", 0x0B06, {}, false},
        {"SUBSCENE*LIGHT", 0x0B07, {}, false},
        {"SUBSCENE*UPDATE_MODE", 0x0B09, {{QStringLiteral("AUTO"), 0}, {QStringLiteral("ALWAYS"), 2}}, false},
        {"SUBSCENE*DRAW_ME", 0x0B0A, {}, true},
    };
    for (const SubField &f : subs) {
        if (p != QLatin1String(f.name))
            continue;
        const Element *rec = path(rd, {0x0B04, 0x0B10});
        const Element *defaults = nullptr;
        Element def = subsceneRecord();
        if (!rec)
            defaults = def.child(0x0B10);
        const Element *fe = kid(rec ? rec : defaults, f.id);
        if (get) {
            if (k.get().side.contains(side))
                return ok(k.get().side.value(side));
            const quint32 x = f.byte ? getU8(fe) : getU32(fe);
            if (f.values.isEmpty())
                return ok(QString::number(x));
            for (const auto &e : f.values)
                if (e.second == x)
                    return ok(e.first);
            return ok(QString::number(x));
        }
        if (!set)
            return fail(why::invalidCommand(v));
        quint32 x = 0;
        bool known = f.values.isEmpty();
        if (known) {
            bool okn = false;
            x = quint32(arg.toInt(&okn));
            if (!okn)
                return fail(why::invalidParameter());
        } else {
            for (const auto &e : f.values)
                if (e.first == arg)
                    x = e.second, known = true;
        }
        Element *e = img();
        // The record is made by the first SUBSCENE* property set, after 0B01 (DT§2) [V].
        if (!path(e, {0x0B04, 0x0B10})) {
            const int at = e->childIndex(0x0B01);
            e->insertChild(e->partOfChild(at + 1), subsceneRecord());
        }
        if (!known) {
            k.mut().side.insert(side, arg); // OTHER, CHANGE, COMMAND, GRAB: values not measured
            return changed();
        }
        k.mut().side.remove(side);
        Element *r = path(e, {0x0B04, 0x0B10});
        if (f.byte)
            setU8(kid(r, f.id), x ? 1 : 0);
        else
            setU32(kid(r, f.id), x);
        return changed();
    }
    return fail(why::invalidCommand(v));
}

} // namespace obc::native
