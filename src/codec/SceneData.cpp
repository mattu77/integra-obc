#include "SceneData.h"

#include "Bytes.h"

#include <QJsonArray>
#include <QStringList>

#include <cstring>
#include <functional>

namespace obc::codec {

namespace {

// --- element navigation ----------------------------------------------------------

Element *kid(Element *e, quint16 id, int nth = 0)
{
    return e ? e->child(id, nth) : nullptr;
}

// <outer <0001 <inner value>>> (S§2)
Element *boxed(Element *e, quint16 outer, quint16 inner)
{
    return kid(kid(kid(e, outer), 0x0001), inner);
}

// Key/value table entries (ES§6.3): the 0410 value of key `key`, or null.
Element *tableValue(Element *e, quint32 key)
{
    if (!e)
        return nullptr;
    for (Element &c : e->children) {
        if (c.id != 0x0007)
            continue;
        const QByteArray p = c.payload();
        if (p.size() == 4 && readU32(p.constData()) == key)
            return c.child(0x0410);
    }
    return nullptr;
}

quint32 objectClass(const Element *header) // 0006: u16 0, u32 class (ES§6.4)
{
    if (!header)
        return 0;
    const QByteArray p = header->payload();
    return p.size() == 6 ? readU32(p.constData() + 2) : 0;
}

// --- typed payloads --------------------------------------------------------------

template<typename T> bool decodeValue(const QByteArray &p, T *out);

template<> bool decodeValue(const QByteArray &p, float *out)
{
    if (p.size() != 4)
        return false;
    *out = f32At(p);
    return true;
}
template<> bool decodeValue(const QByteArray &p, double *out)
{
    if (p.size() != 8)
        return false;
    *out = f64At(p);
    return true;
}
template<> bool decodeValue(const QByteArray &p, quint8 *out)
{
    if (p.size() != 1)
        return false;
    *out = quint8(p[0]);
    return true;
}
template<> bool decodeValue(const QByteArray &p, quint32 *out)
{
    if (p.size() != 4)
        return false;
    *out = readU32(p.constData());
    return true;
}
template<size_t N> bool decodeVec(const QByteArray &p, std::array<float, N> *out)
{
    if (p.size() != qsizetype(4 * N))
        return false;
    for (size_t i = 0; i < N; ++i)
        (*out)[i] = f32At(p, qsizetype(4 * i));
    return true;
}
template<> bool decodeValue(const QByteArray &p, Vec2 *out) { return decodeVec(p, out); }
template<> bool decodeValue(const QByteArray &p, Vec3 *out) { return decodeVec(p, out); }
template<> bool decodeValue(const QByteArray &p, Vec4 *out) { return decodeVec(p, out); }
template<> bool decodeValue(const QByteArray &p, UVec2 *out)
{
    if (p.size() != 8)
        return false;
    (*out)[0] = readU32(p.constData());
    (*out)[1] = readU32(p.constData() + 4);
    return true;
}
template<> bool decodeValue(const QByteArray &p, QByteArray *out)
{
    if (p.size() < 2 || readU16(p.constData()) != p.size() - 2)
        return false;
    *out = p.mid(2);
    return true;
}

QByteArray encodeValue(float v) { return f32Bytes(v); }
QByteArray encodeValue(double v) { return f64Bytes(v); }
QByteArray encodeValue(quint8 v) { return QByteArray(1, char(v)); }
QByteArray encodeValue(quint32 v) { return u32Bytes(v); }
QByteArray encodeValue(const UVec2 &v) { return u32Bytes(v[0]) + u32Bytes(v[1]); }
template<size_t N> QByteArray encodeValue(const std::array<float, N> &v)
{
    QByteArray b;
    for (float f : v)
        b += f32Bytes(f);
    return b;
}
QByteArray encodeValue(const QByteArray &s)
{
    QByteArray b(2, '\0');
    b[0] = char(s.size() & 0xff);
    b[1] = char((s.size() >> 8) & 0xff);
    return b + s;
}

template<typename T> Field<T> field(Element *leaf)
{
    Field<T> f;
    if (leaf && leaf->children.empty() && !leaf->hasBlob && decodeValue(leaf->payload(), &f.value))
        f.el = leaf;
    return f;
}

template<typename T> void put(const Field<T> &f)
{
    if (f.el)
        f.el->setPayload(encodeValue(f.value));
}

// --- decoders --------------------------------------------------------------------

SceneHandle decodeHandle(Element *h)
{
    SceneHandle s;
    s.el = h;
    s.leftBias = field<float>(kid(h, 0x0241));
    s.leftWeight = field<float>(kid(h, 0x0243));
    s.leftMode = field<quint32>(kid(h, 0x0242));
    s.rightBias = field<float>(kid(h, 0x0245));
    s.rightWeight = field<float>(kid(h, 0x0247));
    s.rightMode = field<quint32>(kid(h, 0x0246));
    s.lockMode = field<quint32>(kid(h, 0x0244));
    return s;
}

void syncHandle(const SceneHandle &s)
{
    put(s.leftBias);
    put(s.leftWeight);
    put(s.leftMode);
    put(s.rightBias);
    put(s.rightWeight);
    put(s.rightMode);
    put(s.lockMode);
}

SceneKey decodeKey(Element *k)
{
    SceneKey key;
    key.el = k;
    key.tag = k->id;
    key.name = field<QByteArray>(kid(k, 0x05BF));
    key.time = field<double>(kid(k, 0x05C6));
    if (Element *v = kid(k, 0x05C7)) {
        if (v->children.empty()) {
            if (v->payloadSize() == 4 && k->id == 0x05BD) // int key (plugins B1)
                key.integer = field<quint32>(v);
            else if (v->payloadSize() == 4)
                key.scalar = field<float>(v);
            else if (v->payloadSize() == 1)
                key.flag = field<quint8>(v);
        } else if (Element *vec = kid(kid(v, 0x0001), 0x0670)) {
            key.vector = field<Vec3>(vec);
        } else if (Element *sc = kid(v, 0x0680)) {
            key.vector = field<Vec3>(kid(sc, 0x0410));
            key.vectorLock = field<quint32>(kid(sc, 0x0681));
        }
    }
    if (Element *v = kid(k, 0x05D0)) // key 05C1 of a RADIO channel (S§12.3)
        key.integer = field<quint32>(v);
    if (Element *h = kid(kid(k, 0x0240), 0x0240))
        key.handles.append(decodeHandle(h));
    for (quint16 id : {quint16(0x05BA), quint16(0x05BB), quint16(0x05BC)})
        if (Element *h = kid(kid(k, id), 0x0240)) {
            // Keys created by OBC before 0.1.4 nest the handle once more.
            Element *inner = kid(h, 0x0240);
            key.handles.append(decodeHandle(inner ? inner : h));
        }
    return key;
}

void syncKey(const SceneKey &k)
{
    put(k.name);
    put(k.time);
    put(k.scalar);
    put(k.integer);
    put(k.flag);
    put(k.vector);
    put(k.vectorLock);
    for (const SceneHandle &h : k.handles)
        syncHandle(h);
}

namespace {

// The body of a channel; the X, Y, Z of a split transformation channel nest one in it (S§12.3).
void decodeChannelBody(Element *body, SceneChannel &ch, bool nested)
{
    ch.name = field<QByteArray>(kid(body, 0x02B1));
    ch.property = field<QByteArray>(kid(body, 0x02A3));
    ch.loopType = field<quint32>(kid(body, 0x02D5));
    ch.preSwing = field<quint8>(kid(body, 0x02BA));
    ch.postSwing = field<quint8>(kid(body, 0x02B6));
    ch.preLoop = field<quint8>(kid(body, 0x02B8));
    ch.postLoop = field<quint8>(kid(body, 0x02B4));
    ch.preLoopCount = field<quint32>(kid(body, 0x02B9));
    ch.postLoopCount = field<quint32>(kid(body, 0x02B5));
    ch.preLoopInfinite = field<quint8>(kid(body, 0x02C8));
    ch.postLoopInfinite = field<quint8>(kid(body, 0x02C9));
    if (Element *keys = kid(body, 0x02AE))
        for (Element &k : keys->children)
            ch.keys.append(decodeKey(&k));
    if (Element *pts = kid(kid(kid(body, 0x0613), 0x0001), 0x061F))
        for (Element &p : pts->children) {
            if (p.id != 0x0614)
                continue;
            ScenePathPoint pp;
            pp.el = &p;
            pp.position = field<Vec3>(kid(&p, 0x0615));
            pp.leftTangent = field<Vec3>(kid(&p, 0x0644));
            pp.rightTangent = field<Vec3>(kid(&p, 0x0645));
            pp.keyName = field<QByteArray>(kid(&p, 0x05D1));
            ch.path.append(pp);
        }
    if (Element *split = kid(body, 0x02D8); split && !nested && ch.keys.isEmpty()
        && (ch.classTag == 0x02B2 || ch.classTag == 0x02BC || ch.classTag == 0x02C7 || ch.classTag == 0x02DE || ch.classTag == 0x02DD))
        for (Element &c : split->children)
            if (c.id == 0x02A9) {
                SceneChannel axis;
                axis.el = &c;
                axis.classTag = 0x02A9;
                decodeChannelBody(&c, axis, true);
                ch.axes.append(axis);
            }
}

} // namespace

QList<SceneChannel> decodeChannels(Element *list) // 0223
{
    QList<SceneChannel> out;
    if (!list)
        return out;
    for (Element &c : list->children) {
        if (c.id != 0x02A0)
            continue;
        SceneChannel ch;
        ch.el = &c;
        // The class is the payload of 02A0 itself (which also has children):
        // reported, never rewritten.
        decodeValue(c.payload(), &ch.channelClass.value);
        Element *body = c.children.empty() ? nullptr : &c.children.front();
        if (body && body->id != 0x02C0)
            ch.classTag = body->id;
        else
            body = nullptr;
        ch.director = field<QByteArray>(kid(&c, 0x02C0));
        if (body)
            decodeChannelBody(body, ch, false);
        out.append(ch);
    }
    return out;
}

void syncChannels(const QList<SceneChannel> &list)
{
    for (const SceneChannel &ch : list) {
        put(ch.director);
        put(ch.name);
        put(ch.property);
        put(ch.loopType);
        put(ch.preSwing);
        put(ch.postSwing);
        put(ch.preLoop);
        put(ch.postLoop);
        put(ch.preLoopCount);
        put(ch.postLoopCount);
        put(ch.preLoopInfinite);
        put(ch.postLoopInfinite);
        for (const SceneKey &k : ch.keys)
            syncKey(k);
        for (const ScenePathPoint &p : ch.path) {
            put(p.position);
            put(p.leftTangent);
            put(p.rightTangent);
            put(p.keyName);
        }
    }
}

SceneTransform decodeTransform(Element *t) // object 07B0
{
    SceneTransform s;
    s.el = t;
    s.position = field<Vec3>(boxed(t, 0x0650, 0x0650));
    s.rotation = field<Vec3>(boxed(t, 0x0670, 0x0670));
    Element *sc = kid(kid(t, 0x0680), 0x0680);
    s.scaling = field<Vec3>(kid(sc, 0x0410));
    s.scalingLock = field<quint32>(kid(sc, 0x0681));
    s.center = field<Vec3>(boxed(t, 0x0290, 0x0290));
    s.unknown07B3 = field<Vec3>(boxed(t, 0x07B3, 0x0650));
    s.channels = decodeChannels(kid(t, 0x0223));
    return s;
}

void syncTransform(const SceneTransform &s)
{
    put(s.position);
    put(s.rotation);
    put(s.scaling);
    put(s.scalingLock);
    put(s.center);
    put(s.unknown07B3);
    syncChannels(s.channels);
}

SceneMaterial decodeMaterial(Element *m) // object 0600
{
    SceneMaterial s;
    s.el = m;
    s.ambient = field<Vec4>(boxed(m, 0x0602, 0x0410));
    s.diffuse = field<Vec4>(boxed(m, 0x0604, 0x0410));
    s.emission = field<Vec4>(boxed(m, 0x0605, 0x0410)); // R-F1: 0605 is the emission
    s.specular = field<Vec4>(boxed(m, 0x0608, 0x0410));
    s.color = field<Vec4>(boxed(m, 0x0603, 0x0410));
    s.shininess = field<float>(kid(m, 0x0607));
    s.alpha = field<float>(kid(m, 0x0601));
    s.lit = field<quint8>(kid(m, 0x0606));
    return s;
}

void syncMaterial(const SceneMaterial &s)
{
    put(s.ambient);
    put(s.diffuse);
    put(s.specular);
    put(s.emission);
    put(s.color);
    put(s.shininess);
    put(s.alpha);
    put(s.lit);
}

SceneTexture decodeTexture(Element *t) // 0770
{
    SceneTexture s;
    s.el = t;
    s.mapping = field<quint32>(kid(t, 0x077F));
    s.environment = field<quint32>(kid(t, 0x0776));
    s.wrap = field<quint32>(kid(t, 0x0780));
    s.quality = field<quint32>(kid(t, 0x077B));
    s.scale = field<Vec2>(kid(t, 0x077D));
    s.position = field<Vec2>(kid(t, 0x077A));
    s.center = field<Vec2>(kid(t, 0x0772));
    s.rotation = field<Vec3>(kid(t, 0x077C));
    s.constantColor = field<Vec4>(kid(t, 0x078E));
    s.imageRef = field<quint32>(kid(kid(t, 0x078B), 0x0004));
    s.unit = field<quint32>(kid(t, 0x0783));
    s.inheritable = field<quint8>(kid(t, 0x0784));
    s.blendFactor = field<float>(kid(t, 0x0785));
    s.sourceUnit = field<quint32>(kid(t, 0x0786));
    if (Element *n = kid(kid(t, 0x078B), 0x0778)) {
        // LI§3.1: a media asset by its built-in name (u16 length + ASCII).
        const QByteArray p = n->payload();
        if (p.size() >= 2)
            s.builtInImage = QString::fromUtf8(p.mid(2, readU16(p.constData())));
        s.liveChannel = mediaPictureOfImageName(s.builtInImage); // Live n, or 32 + Clip n (CL§3.1)
    }
    if (Element *img = kid(kid(kid(t, 0x078B), 0x0001), 0x0590)) {
        // DT§1: the inline dynamic image.
        const Element *kind = img->child(0x0B00);
        s.dynamicKind = kind && kind->payloadSize() >= 4 ? readU32(kind->payload().constData()) : 0;
        Element *pic = kid(kid(img, 0x0592), 0x0591);
        Element *size = kid(pic, 0x0594), *fmt = kid(pic, 0x0597);
        Element *blob = kid(kid(pic, 0x0593), Element::BlobId);
        if (size && size->payloadSize() == 8 && fmt && fmt->payloadSize() == 4) {
            s.dynamicWidth = readU32(size->payload().constData());
            s.dynamicHeight = readU32(size->payload().constData() + 4);
            s.dynamicFormat = readU32(fmt->payload().constData());
            if (blob && blob->hasBlob)
                s.dynamicPixels = blob->blob;
        }
    }
    s.channels = decodeChannels(kid(t, 0x0223));
    return s;
}

void syncTexture(const SceneTexture &s)
{
    put(s.mapping);
    put(s.environment);
    put(s.wrap);
    put(s.quality);
    put(s.scale);
    put(s.position);
    put(s.center);
    put(s.rotation);
    put(s.constantColor);
    put(s.imageRef);
    put(s.unit);
    put(s.inheritable);
    put(s.blendFactor);
    put(s.sourceUnit);
    syncChannels(s.channels);
}

// Parameter block 0624: triples name / type / [value] (S§8.5).
QList<ScenePluginParam> decodeParams(Element *block)
{
    QList<ScenePluginParam> out;
    if (!block)
        return out;
    for (size_t i = 0; i < block->children.size(); ++i) {
        Element &c = block->children[i];
        if (c.id != 0x062E)
            continue;
        ScenePluginParam p;
        p.name = field<QByteArray>(&c);
        size_t j = i + 1;
        if (j < block->children.size() && block->children[j].id == 0x0631) {
            p.type = field<quint32>(&block->children[j]);
            ++j;
        }
        if (j < block->children.size() && block->children[j].id != 0x062E) {
            Element &v = block->children[j];
            p.valueEl = &v;
            p.valueTag = v.id;
            p.value = v.payload();
        }
        out.append(p);
    }
    return out;
}

void syncParams(const QList<ScenePluginParam> &params)
{
    for (const ScenePluginParam &p : params) {
        put(p.name);
        put(p.type);
        if (p.valueEl && p.valueEl->children.empty())
            p.valueEl->setPayload(p.value);
    }
}

ScenePlugin decodePlugin(Element *e) // 0524 or 04E1
{
    ScenePlugin p;
    p.el = e;
    p.name = field<QByteArray>(kid(e, 0x0623));
    p.active = field<quint8>(kid(e, 0x0621));
    p.params = decodeParams(kid(e, 0x0624));
    p.channels = decodeChannels(kid(e, 0x0223));
    return p;
}

void syncPlugin(const ScenePlugin &p)
{
    put(p.name);
    put(p.active);
    syncParams(p.params);
    syncChannels(p.channels);
}

std::optional<SceneScript> findScript(Element *owner)
{
    if (!owner)
        return std::nullopt;
    auto at = [](Element *e) -> std::optional<SceneScript> {
        Element *src = kid(kid(kid(e, 0x0704), 0x0704), 0x0702);
        if (!src)
            return std::nullopt;
        SceneScript s;
        s.el = kid(e, 0x0704);
        s.source = field<QByteArray>(src);
        return s;
    };
    // The holder is a property element with its object inside (S§3.1):
    // <X <X <0704 …>>> or <X <0704 …>> among the owner's direct children.
    // Scene and container scripts both sit in 0700/0700 in the samples
    // (QUESTIONS.md C-I5); any holder of that shape is accepted.
    if (auto s = at(owner))
        return s;
    for (Element &c : owner->children) {
        if (c.id == 0x07C0 || c.id == 0x030D)
            continue; // scene tree, geometry
        if (auto s = at(&c))
            return s;
        if (Element *inner = c.child(c.id))
            if (auto s = at(inner))
                return s;
    }
    return std::nullopt;
}

// Sampler block (S§9.6): u32 1, then u32 id / u32 value pairs; ids 3–8 are
// u32-valued (3/4 mag/min filter, 5 mip filter, 6/7 wrap U/V), the first id
// outside that range ends the list we read.
SceneV4Sampler decodeSampler(const Element *v)
{
    SceneV4Sampler s;
    if (!v || !v->children.empty())
        return s;
    const QByteArray p = v->payload();
    if (p.size() < 4)
        return s;
    s.present = true;
    for (qsizetype pos = 4; pos + 8 <= p.size(); pos += 8) {
        const quint32 id = readU32(p.constData() + pos);
        const quint32 value = readU32(p.constData() + pos + 4);
        switch (id) {
        case 3: s.magFilter = value; break;
        case 4: s.minFilter = value; break;
        case 5: s.mipFilter = value; break;
        case 6: s.wrapU = value; break;
        case 7: s.wrapV = value; break;
        case 8: break;
        default: return s;
        }
    }
    return s;
}

// Typed keys of the V4 material table (S§9.6, render R1).
void decodeV4MaterialKeys(Element *m, SceneV4Material &mat)
{
    auto colour = [m](quint32 key) { return field<Vec4>(kid(kid(tableValue(m, key), 0x0001), 0x0410)); };
    auto f32 = [m](quint32 key) { return field<float>(tableValue(m, key)); };
    auto slot = [m](quint32 key, quint32 samplerKey) {
        SceneV4Material::TextureSlot s;
        s.ref = field<quint32>(kid(kid(kid(tableValue(m, key), 0x0770), 0x0777), 0x0004));
        s.live = mediaPictureOfImageName(mediaAssetSlotName(tableValue(m, key))); // LI§3.2, CL§3.1
        s.sampler = decodeSampler(tableValue(m, samplerKey));
        return s;
    };
    if (mat.classId == SceneV4Material::ClassInvisible) {
        // PIM§3.1: keys 1 … 3 [V].
        mat.shadowColor = colour(1);
        mat.reflective = field<quint8>(tableValue(m, 2));
        mat.roughness = f32(3);
        return;
    }
    if (mat.classId == SceneV4Material::ClassPbr) {
        // R4M§4 (scene-data.md §9.6, render R2).
        mat.baseColor = colour(0x0B);
        mat.emissiveColor = colour(0x0C);
        mat.emissiveColorFactor = colour(0x2C);
        mat.emissiveIntensity = f32(0x08);
        mat.roughness = f32(0x09);
        mat.metallic = f32(0x0A);
        mat.roughnessScale = f32(0x2A);
        mat.metallicScale = f32(0x2B);
        mat.normalMapIntensity = f32(0x15);
        mat.aoIntensity = f32(0x30);          // [I] (R4M§4)
        mat.environmentIntensity = f32(0x1A); // / 100 [V S§13.5]
        mat.environmentRotation = f32(0x0F);  // radians [V S§13.5]
        mat.refractiveIndex = f32(0x16);
        mat.alphaFresnelPower = f32(0x17);
        mat.alphaFresnelRange = field<Vec2>(tableValue(m, 0x18));
        mat.baseColorSrgb = field<quint32>(tableValue(m, 0x29));
        mat.reflective = field<quint8>(tableValue(m, 0x1B));
        mat.scaleUV = field<Vec2>(tableValue(m, 0x0E));
        mat.offsetUV = field<Vec2>(tableValue(m, 0x13));
        mat.postRotationScaleUV = field<Vec2>(tableValue(m, 0x40));
        mat.positionUV = field<Vec2>(tableValue(m, 0x42));
        const SceneV4Material::TextureSlot colorSlot = slot(0x02, 0x21);
        mat.colorTextureRef = colorSlot.ref;
        mat.colorTextureLive = colorSlot.live;
        mat.colorSampler = colorSlot.sampler;
        mat.aoMap = slot(0x01, 0x20);
        mat.normalMap = slot(0x03, 0x22);
        mat.roughnessMap = slot(0x04, 0x23);
        mat.metallicMap = slot(0x05, 0x24);
        mat.environmentMap = slot(0x06, 0x25);
        mat.emissiveMap = slot(0x0D, 0x26);
        mat.heightMap = slot(0x14, 0x27);
        mat.specularMaskMap = slot(0x1F, 0x28);
        return;
    }
    mat.color = colour(12);
    mat.diffuseColor = colour(19);
    mat.lit = field<quint8>(tableValue(m, 2));
    const SceneV4Material::TextureSlot colorSlot = slot(10, 11);
    mat.colorTextureRef = colorSlot.ref;
    mat.colorTextureLive = colorSlot.live;
    mat.colorSampler = colorSlot.sampler;
    mat.angleUV = f32(6);
    mat.scaleUV = field<Vec2>(tableValue(m, 7));
    mat.postRotationScaleUV = field<Vec2>(tableValue(m, 42));
    mat.offsetUV = field<Vec2>(tableValue(m, 8));
    mat.positionUV = field<Vec2>(tableValue(m, 44));
    // Render R2 (R4M§3, §4): the lit Phong parameters [I beyond SHININESS].
    mat.shininess = f32(1);
    mat.ambientColor = colour(0x0F);
    mat.ambientIntensity = f32(0x10);
    mat.diffuseIntensity = f32(0x14);
    mat.specularColor = colour(0x17);
    mat.specularIntensity = f32(0x18);
    mat.emissiveColor = colour(0x1B);
    mat.emissiveIntensity = f32(0x1C);
    mat.baseColorSrgb8 = field<quint8>(tableValue(m, 0x1D));
    mat.ambientMap = slot(0x0D, 0x0E);
    mat.diffuseMap = slot(0x11, 0x12);
    mat.specularMap = slot(0x15, 0x16);
    mat.emissiveMap = slot(0x19, 0x1A);
}

SceneV4Light decodeV4Light(Element *l, quint32 classId)
{
    SceneV4Light v;
    v.el = l;
    v.classId = classId;
    v.color = field<Vec4>(kid(kid(tableValue(l, 1), 0x0001), 0x0410));
    v.intensity = field<float>(tableValue(l, 2));
    v.diffuseIntensity = field<float>(tableValue(l, 0x0A));
    v.specularIntensity = field<float>(tableValue(l, 0x0B));
    v.radius = field<float>(tableValue(l, 4));
    v.innerConeAngle = field<float>(tableValue(l, 6));
    v.outerConeAngle = field<float>(tableValue(l, 7));
    v.ltcEnabled = field<quint8>(tableValue(l, 0x0E));
    v.layer = field<quint32>(tableValue(l, 0x0C));
    v.shadowEnabled = field<quint8>(tableValue(l, 0x0E));
    v.shadowCascades = field<quint32>(tableValue(l, 0x0F));
    v.polygonOffsetFactor = field<float>(tableValue(l, 0x12));
    v.polygonOffsetUnits = field<float>(tableValue(l, 0x13));
    v.cascadesLambda = field<float>(tableValue(l, 0x14));
    v.pureShadowLight = field<quint8>(tableValue(l, 0x18));
    v.shadowLightMask = field<float>(tableValue(l, 0x19));
    return v;
}

// A u16-length string payload (S§2) as text.
QString decodeStringPayload(const QByteArray &p)
{
    QByteArray b;
    return decodeValue(p, &b) ? textFromBytes(b) : QString();
}

SceneContainer decodeContainer(Element *c) // 0300
{
    SceneContainer s;
    s.el = c;
    s.name = field<QByteArray>(kid(c, 0x0317));
    s.uuid = field<QByteArray>(kid(c, 0x0349));
    s.active = field<quint8>(kid(c, 0x0301));
    s.colorLabel = field<quint8>(kid(c, 0x0330));
    s.locked = field<quint8>(kid(c, 0x0313));
    s.rotationOrder = field<quint32>(kid(c, 0x034E));
    s.transform = decodeTransform(kid(kid(c, 0x07B0), 0x07B0));
    if (Element *m = kid(kid(c, 0x0314), 0x0600))
        s.material = decodeMaterial(m);
    s.geometryActive = field<quint8>(kid(c, 0x030E));
    if (Element *g = kid(c, 0x030D)) {
        SceneGeometry geo;
        if (Element *ref = kid(g, 0x030F)) {
            geo.kind = SceneGeometry::AssetReference;
            geo.assetRef = field<quint32>(kid(ref, 0x0004));
            s.geometry = geo;
        } else if (Element *obj = kid(kid(g, 0x030D), 0x0581)) {
            geo.el = obj;
            geo.name = field<QByteArray>(kid(obj, 0x0522));
            geo.geometryKind = field<quint32>(kid(obj, 0x0572));
            if (Element *body = kid(obj, 0x0500)) {
                if (Element *pl = kid(body, 0x0524))
                    geo.plugin = decodePlugin(pl);
                if (Element *txt = kid(body, 0x20F3))
                    geo.text = field<QByteArray>(tableValue(kid(tableValue(txt, 1), 0x20F4), 1));
                if (Element *ct = kid(body, 0x0550)) { // classic text (render R1)
                    geo.classicText = field<QByteArray>(kid(ct, 0x056E));
                    geo.classicOrientation = field<UVec2>(kid(ct, 0x0557));
                }
            }
            s.geometry = geo;
        }
    }
    s.textureActive = field<quint8>(kid(c, 0x0323));
    if (Element *t = kid(kid(c, 0x0322), 0x0770))
        s.texture = decodeTexture(t);
    s.alphaActive = field<quint8>(kid(c, 0x0303));
    if (Element *a = kid(kid(c, 0x0302), 0x0220)) {
        SceneAlpha al;
        al.el = a;
        al.value = field<float>(kid(a, 0x0226));
        al.channels = decodeChannels(kid(a, 0x0223));
        s.alpha = al;
    }
    s.hasKey = kid(c, 0x0311) != nullptr;
    s.keyActive = field<quint8>(kid(c, 0x0312));
    if (Element *x = kid(kid(c, 0x0311), 0x05A0)) {
        SceneKeyFunction k;
        k.el = x;
        k.drawRgb = field<quint8>(kid(x, 0x05A5));
        k.drawKey = field<quint8>(kid(x, 0x05A4));
        k.alphaAsKeyOnly = field<quint8>(kid(x, 0x05A1));
        k.automaticAlpha = field<quint8>(kid(x, 0x05A3));
        k.alpha = field<float>(kid(x, 0x05A2));
        k.renderMode = field<quint32>(kid(x, 0x05A6));
        k.secondKey = field<quint8>(kid(x, 0x05A7));
        k.combineWithBgKey = field<quint8>(kid(x, 0x05A8));
        k.drawDepthOnly = field<quint8>(kid(x, 0x05A9));
        k.separateDepthPass = field<quint8>(kid(x, 0x05AA));
        s.key = k;
    }
    s.hasExpert = kid(c, 0x0308) != nullptr;
    s.expertActive = field<quint8>(kid(c, 0x0309));
    if (Element *x = kid(kid(c, 0x0308), 0x0460)) {
        SceneExpert e;
        e.el = x;
        e.backside = field<quint8>(kid(x, 0x0461));
        e.twoSidedLighting = field<quint8>(kid(x, 0x0222));
        e.wireframe = field<quint8>(kid(x, 0x0465));
        e.outline = field<quint8>(kid(x, 0x0464));
        e.wireframeWidth = field<float>(kid(x, 0x0466));
        e.zbufferDraw = field<quint8>(kid(x, 0x0467));
        e.zbufferRead = field<quint8>(kid(x, 0x046D));
        e.lineAntialias = field<quint8>(kid(x, 0x0463));
        e.exactPicking = field<quint8>(kid(x, 0x046C));
        e.separateSpecular = field<quint8>(kid(x, 0x0468));
        e.lights = field<quint32>(kid(x, 0x0462));
        e.renderMode = field<quint32>(kid(x, 0x0469));
        e.transparencyMode = field<quint32>(kid(x, 0x046A));
        e.shadeModel = field<quint32>(kid(x, 0x046B));
        e.drawLayer = field<quint32>(kid(x, 0x046E));
        e.multisampleMask = field<quint32>(kid(x, 0x046F));
        e.mirror = field<quint32>(kid(x, 0x0221));
        e.blendingEnabled = field<quint8>(tableValue(x, 1));
        e.programPointSize = field<quint8>(tableValue(x, 3));
        e.gbufferWrite = field<quint8>(tableValue(x, 4));
        s.expert = e;
    }
    if (Element *list = kid(kid(kid(c, 0x030C), 0x04E0), 0x04E1))
        for (Element &item : list->children)
            if (item.id == 0x0001)
                if (Element *pl = kid(&item, 0x04E1))
                    s.functions.append(decodePlugin(pl));
    // Classic shader slot (plugins B1): <0335 <0A80 <0623 name> <0624 …> …>>.
    if (Element *sh = kid(kid(c, 0x0335), 0x0A80))
        s.shader = decodePlugin(sh);
    s.shaderActive = field<quint8>(kid(c, 0x0336)); // SHADER*ACTIVE (PSH§2.6 [V])
    // V4 property slots (S§6.2).
    if (Element *v = tableValue(c, 1)) {
        const quint32 cls = objectClass(kid(v, 0x0006));
        Element *inner = cls == kRendererShaderMaterialClass ? tableValue(kid(v, 0x0600), 1) : nullptr;
        if (Element *rs = kid(inner, 0x2027); rs && objectClass(kid(inner, 0x0006)) == kRendererShaderInstanceClass) {
            s.rendererShader = decodePlugin(rs); // a renderer shader material (SKA§34.4, particles.md §5.3 [V])
            s.rendererShaderActive = field<quint8>(tableValue(c, 2));
        } else if (Element *m = kid(v, 0x0600); cls && m && cls != kRendererShaderMaterialClass)
            s.v4Material = decodeV4MaterialObject(m, cls);
        else if (!kid(v, 0x0006))
            s.v4MaterialRef = field<quint32>(kid(v, 0x0004)); // reference to an MD asset (S§6.2, §3.4)
    }
    if (Element *v = tableValue(c, 3)) {
        if (Element *l = kid(v, 0x05E0)) {
            s.hasV4Light = true;
            s.v4LightColor = field<Vec4>(kid(kid(tableValue(l, 1), 0x0001), 0x0410));
            s.v4Light = decodeV4Light(l, objectClass(kid(v, 0x0006)));
            s.v4Light->active = field<quint8>(tableValue(c, 4));
        }
    }
    s.subsceneRef = field<quint32>(kid(tableValue(c, 23), 0x0004));
    if (Element *v = tableValue(c, 26)) {
        if (Element *t = kid(v, 0x07B0); t && objectClass(kid(v, 0x0006)) == 0x006B)
            s.transformCopy = decodeTransform(t);
    }
    s.script = findScript(c);
    s.maskSourceActive = field<quint8>(kid(c, 0x0305));
    s.maskTargetActive = field<quint8>(kid(c, 0x0307));
    auto mask = [](Element *m) {
        SceneContainer::Mask k;
        k.el = m;
        k.layers = field<quint32>(kid(m, 0x0260));
        k.inherited = field<quint32>(kid(m, 0x0263));
        k.forceVisible = field<quint32>(kid(m, 0x0264));
        return k;
    };
    if (Element *m = kid(kid(c, 0x0304), 0x0261))
        s.maskSource = mask(m);
    if (Element *m = kid(kid(c, 0x0306), 0x0262))
        s.maskTarget = mask(m);
    // B4f global built-ins (PB4F§1–§10).
    auto on = [&](quint16 flag) { const Element *f = kid(c, flag); return !f || f->payloadSize() < 1 || quint8(f->payload()[0]) != 0; };
    auto f32Of = [](const Element *e, float fb) { float v = fb; if (e && e->payloadSize() >= 4) std::memcpy(&v, e->payload().constData(), 4); return v; };
    auto u32Of = [](const Element *e, quint32 fb) { return e && e->payloadSize() >= 4 ? readU32(e->payload().constData()) : fb; };
    auto u8Of = [](const Element *e, quint8 fb) { return e && e->payloadSize() >= 1 ? quint8(e->payload()[0]) : fb; };
    if (Element *g = kid(kid(c, 0x0345), 0x0C00)) {
        SceneContainer::Glow x;
        x.active = on(0x0346);
        x.blurWidth = f32Of(kid(g, 0x0C01), 17);
        x.strength = f32Of(kid(g, 0x0C02), 1);
        x.objectStrength = f32Of(kid(g, 0x0C03), 0);
        x.drawTexture = qint32(u32Of(kid(g, 0x0C04), 0));
        x.useColor = qint32(u32Of(kid(g, 0x0C06), 0));
        x.textured = qint32(u32Of(kid(g, 0x0C08), 0));
        if (const Element *d = kid(kid(kid(kid(kid(g, 0x0C07), 0x0600), 0x0604), 0x0001), 0x0410); d && d->payloadSize() >= 16)
            std::memcpy(x.color.data(), d->payload().constData(), 16);
        s.glow = x;
    }
    if (Element *p = kid(kid(c, 0x032F), 0x0810); p && on(0x032E))
        s.clipperPlanes = u32Of(kid(p, 0x0811), 1);
    if (Element *l = kid(kid(c, 0x0328), 0x0830)) {
        SceneContainer::LookAt x;
        x.active = on(0x0329);
        x.autoRotation = u32Of(kid(l, 0x0831), 0);
        x.axis = u32Of(kid(l, 0x0832), 2);
        x.keepSize = u8Of(kid(l, 0x0833), 0) != 0;
        s.lookAt = x;
    }
    s.priority = kid(c, 0x0319) && on(0x031A);
    if (Element *w = kid(kid(c, 0x0331), 0x0A00)) {
        SceneContainer::WindowMask x;
        x.active = on(0x0332);
        x.x = f32Of(kid(w, 0x0A01), 0);
        x.y = f32Of(kid(w, 0x0A02), 0);
        x.width = f32Of(kid(w, 0x0A03), 10);
        x.height = f32Of(kid(w, 0x0A04), 10);
        x.track = u8Of(kid(w, 0x0A06), 0) != 0;
        x.origin = u32Of(tableValue(w, 1), 3);
        if (const Element *t = kid(w, 0x0A07))
            x.trackObject = decodeStringPayload(t->payload()).section(QLatin1String("T0/"), 1);
        x.channels = decodeChannels(kid(w, 0x0223));
        s.windowMask = x;
    }
    if (Element *p = kid(kid(c, 0x031C), 0x0664)) {
        SceneContainer::Projector x;
        x.active = on(0x031D);
        x.layers = u32Of(kid(p, 0x0666), 0xFF);
        x.fovy = f32Of(kid(p, 0x0665), 45);
        x.show = u8Of(kid(p, 0x0667), 1) != 0;
        s.projector = x;
    }
    if (Element *p = kid(kid(c, 0x0327), 0x0660)) {
        SceneContainer::ProjectionTarget x;
        x.active = on(0x031B);
        x.layers = u32Of(kid(p, 0x0663), 1);
        x.applyMaterial = u8Of(kid(p, 0x0668), 1) != 0;
        s.projectionTarget = x;
    }
    s.instancing = objectClass(kid(tableValue(c, 0x13), 0x0006)) == 0x0152;
    s.instancingProducer = objectClass(kid(tableValue(c, 0x15), 0x0006)) == 0x0151;
    s.virtualWindow = objectClass(kid(tableValue(c, 0x1F), 0x0006)) == 0x017A;
    // Shadow Caster / Receiver (R4H§4.2).
    s.shadowCasterActive = field<quint8>(kid(c, 0x031F));
    s.shadowReceiverActive = field<quint8>(kid(c, 0x0321));
    if (Element *o = kid(c, 0x031E)) {
        SceneContainer::ShadowCaster k;
        k.el = o;
        k.autoFading = field<quint8>(kid(o, 0x0711));
        k.color = field<Vec4>(kid(o, 0x0712));
        k.layers = field<quint32>(kid(o, 0x0713));
        k.lights = field<quint32>(kid(o, 0x0714));
        k.clipNear = field<float>(tableValue(kid(o, 0x071D), 1));
        k.clipFar = field<float>(tableValue(kid(o, 0x071D), 2));
        s.shadowCaster = k;
    }
    if (Element *o = kid(c, 0x0320)) {
        SceneContainer::ShadowReceiver r;
        r.el = o;
        r.alpha = field<float>(kid(o, 0x0716));
        r.clipping = field<quint8>(kid(o, 0x0717));
        r.culling = field<quint8>(kid(o, 0x0718));
        r.drawKey = field<quint8>(kid(o, 0x0719));
        r.keyValue = field<float>(kid(o, 0x071A));
        r.layers = field<quint32>(kid(o, 0x071B));
        r.show = field<quint8>(kid(o, 0x071C));
        s.shadowReceiver = r;
    }
    // V4 built-ins in property slots (R4H§8–10).
    auto slotObject = [c](quint32 key, quint32 cls, quint16 table) -> Element * {
        Element *v = tableValue(c, key);
        return v && objectClass(kid(v, 0x0006)) == cls ? kid(v, table) : nullptr;
    };
    if (Element *t = slotObject(0x0D, 0x0132, 0x2021)) {
        s.lightLayer = SceneContainer::LightLayer{t, field<quint32>(tableValue(t, 1))};
        s.lightLayerActive = field<quint8>(tableValue(c, 0x0E));
    }
    if (Element *t = slotObject(0x0F, 0x0133, 0x2022)) {
        s.masking = SceneContainer::Masking{t, field<float>(tableValue(t, 1)), field<float>(tableValue(t, 2))};
        s.maskingActive = field<quint8>(tableValue(c, 0x10));
    }
    if (Element *t = slotObject(0x1B, 0x016A, 0x202C)) {
        s.hasTextureSlots = true;
        s.textureSlotActive = field<quint8>(tableValue(c, 0x1C));
        // The list (PTS§7): <0410 <2004 n> <2005 (<0006 0x016B> <202D>)…>>;
        // OBC files before PTS: <0410 (<0001 <0006> <202D>>)…>.
        QList<Element *> tables;
        if (Element *list = tableValue(t, 1)) {
            if (Element *pairs = kid(list, 0x2005)) {
                for (Element &e : pairs->children)
                    if (e.id == 0x202D)
                        tables << &e;
            } else {
                for (Element &item : list->children)
                    if (item.id == 0x0001 && objectClass(kid(&item, 0x0006)) == 0x016B)
                        if (Element *d = kid(&item, 0x202D))
                            tables << d;
            }
        }
        {
            for (Element *d : tables) {
                SceneContainer::TextureSlot ts;
                ts.el = d;
                ts.name = field<QByteArray>(tableValue(d, 1));
                ts.texture = tableValue(d, 2);
                ts.textureRef = field<quint32>(kid(kid(kid(ts.texture, 0x0770), 0x0777), 0x0004));
                ts.target = field<quint32>(tableValue(d, 4));
                ts.blendFactor = field<float>(tableValue(d, 5));
                ts.blendColor = field<quint32>(tableValue(d, 0x0C));
                ts.blendAlpha = field<quint32>(tableValue(d, 0x0D));
                ts.srgb = field<quint8>(tableValue(d, 0x12));
                ts.sampler = tableValue(d, 3);
                ts.angle = field<float>(tableValue(d, 6));
                ts.offset = field<Vec2>(tableValue(d, 7));
                ts.scale = field<Vec2>(tableValue(d, 8));
                ts.scalingPivot = field<Vec2>(tableValue(d, 9));
                ts.rotationPivot = field<Vec2>(tableValue(d, 0x0A));
                ts.texGen = field<quint32>(tableValue(d, 0x0B));
                for (quint32 i = 0; i < 4; ++i)
                    ts.swizzle[i] = field<quint32>(tableValue(d, 0x0E + i));
                ts.axisRotationU = field<float>(tableValue(d, 0x13));
                ts.axisRotationV = field<float>(tableValue(d, 0x14));
                ts.preserveAspect = field<quint8>(tableValue(d, 0x15));
                ts.autoSwizzle = field<quint8>(tableValue(d, 0x16));
                ts.postRotationScale = field<Vec2>(tableValue(d, 0x17));
                ts.postRotationScalingPivot = field<Vec2>(tableValue(d, 0x18));
                ts.position = field<Vec2>(tableValue(d, 0x19));
                ts.premultiply = field<quint8>(tableValue(d, 0x1A));
                s.textureSlots.append(ts);
            }
        }
    }
    s.channels = decodeChannels(kid(c, 0x0223));
    return s;
}

void syncContainer(const SceneContainer &s)
{
    put(s.name);
    put(s.uuid);
    put(s.active);
    put(s.colorLabel);
    put(s.locked);
    put(s.rotationOrder);
    syncTransform(s.transform);
    if (s.transformCopy)
        syncTransform(*s.transformCopy);
    if (s.material)
        syncMaterial(*s.material);
    put(s.geometryActive);
    if (s.geometry) {
        put(s.geometry->name);
        put(s.geometry->geometryKind);
        put(s.geometry->text);
        put(s.geometry->classicText);
        put(s.geometry->classicOrientation);
        put(s.geometry->assetRef);
        if (s.geometry->plugin)
            syncPlugin(*s.geometry->plugin);
    }
    put(s.textureActive);
    if (s.texture)
        syncTexture(*s.texture);
    put(s.expertActive);
    if (const auto &e = s.expert) {
        for (const Field<quint8> *f : {&e->backside, &e->twoSidedLighting, &e->wireframe, &e->outline, &e->zbufferDraw, &e->zbufferRead,
                                       &e->lineAntialias, &e->exactPicking, &e->separateSpecular, &e->blendingEnabled,
                                       &e->programPointSize, &e->gbufferWrite})
            put(*f);
        put(e->wireframeWidth);
        for (const Field<quint32> *f : {&e->lights, &e->renderMode, &e->transparencyMode, &e->shadeModel, &e->drawLayer,
                                        &e->multisampleMask, &e->mirror})
            put(*f);
    }
    put(s.alphaActive);
    if (s.alpha) {
        put(s.alpha->value);
        syncChannels(s.alpha->channels);
    }
    for (const ScenePlugin &p : s.functions)
        syncPlugin(p);
    put(s.shaderActive);
    if (s.shader)
        syncPlugin(*s.shader);
    if (s.v4Material) {
        const SceneV4Material &m = *s.v4Material;
        put(m.color);
        put(m.diffuseColor);
        put(m.lit);
        put(m.colorTextureRef);
        put(m.angleUV);
        put(m.scaleUV);
        put(m.postRotationScaleUV);
        put(m.offsetUV);
        put(m.positionUV);
        put(m.baseColor);
        for (const Field<float> *f : {&m.roughness, &m.metallic, &m.roughnessScale, &m.metallicScale, &m.emissiveIntensity,
                                      &m.normalMapIntensity, &m.aoIntensity, &m.environmentIntensity, &m.refractiveIndex,
                                      &m.alphaFresnelPower, &m.environmentRotation, &m.shininess, &m.ambientIntensity, &m.diffuseIntensity,
                                      &m.specularIntensity})
            put(*f);
        for (const Field<Vec4> *f : {&m.emissiveColor, &m.emissiveColorFactor, &m.ambientColor, &m.specularColor, &m.shadowColor})
            put(*f);
        put(m.alphaFresnelRange);
        put(m.baseColorSrgb);
        put(m.baseColorSrgb8);
        put(m.reflective);
        for (const SceneV4Material::TextureSlot *t : {&m.aoMap, &m.normalMap, &m.roughnessMap, &m.metallicMap, &m.environmentMap,
                                                       &m.emissiveMap, &m.heightMap, &m.specularMaskMap, &m.ambientMap, &m.diffuseMap,
                                                       &m.specularMap})
            put(t->ref);
    }
    put(s.v4LightColor);
    if (s.v4Light) {
        put(s.v4Light->color);
        for (const Field<float> *f : {&s.v4Light->intensity, &s.v4Light->diffuseIntensity, &s.v4Light->specularIntensity,
                                      &s.v4Light->radius, &s.v4Light->innerConeAngle, &s.v4Light->outerConeAngle})
            put(*f);
        const SceneV4Light &l = *s.v4Light;
        // Key 0x0E: LTC_ENABLED of an area light, SHADOW_ENABLED of the others.
        put(l.classId == SceneV4Light::ClassArea ? l.ltcEnabled : l.shadowEnabled);
        put(l.active);
        put(l.layer);
        put(l.shadowCascades);
        put(l.pureShadowLight);
        for (const Field<float> *f : {&l.polygonOffsetFactor, &l.polygonOffsetUnits, &l.cascadesLambda, &l.shadowLightMask})
            put(*f);
    }
    put(s.subsceneRef);
    put(s.v4MaterialRef);
    if (s.script)
        put(s.script->source);
    put(s.maskSourceActive);
    put(s.maskTargetActive);
    for (const std::optional<SceneContainer::Mask> *m : {&s.maskSource, &s.maskTarget})
        if (*m) {
            put((*m)->layers);
            put((*m)->inherited);
            put((*m)->forceVisible);
        }
    put(s.shadowCasterActive);
    put(s.shadowReceiverActive);
    if (const auto &k = s.shadowCaster) {
        put(k->autoFading);
        put(k->color);
        put(k->layers);
        put(k->lights);
        put(k->clipNear);
        put(k->clipFar);
    }
    if (const auto &r = s.shadowReceiver) {
        put(r->alpha);
        put(r->keyValue);
        for (const Field<quint8> *f : {&r->clipping, &r->culling, &r->drawKey, &r->show})
            put(*f);
        put(r->layers);
    }
    if (s.lightLayer)
        put(s.lightLayer->mask);
    if (s.masking) {
        put(s.masking->tonemap);
        put(s.masking->gamma);
    }
    for (const SceneContainer::TextureSlot &t : s.textureSlots) {
        put(t.name);
        put(t.textureRef);
        put(t.target);
        put(t.blendColor);
        put(t.blendAlpha);
        put(t.blendFactor);
        put(t.srgb);
        put(t.angle);
        for (const Field<Vec2> *f : {&t.offset, &t.scale, &t.scalingPivot, &t.rotationPivot, &t.postRotationScale,
                                     &t.postRotationScalingPivot, &t.position})
            put(*f);
        put(t.texGen);
        for (const Field<quint32> &f : t.swizzle)
            put(f);
        put(t.axisRotationU);
        put(t.axisRotationV);
        for (const Field<quint8> *f : {&t.preserveAspect, &t.autoSwizzle, &t.premultiply})
            put(*f);
    }
    put(s.lightLayerActive);
    put(s.maskingActive);
    put(s.textureSlotActive);
    syncChannels(s.channels);
    for (const SceneContainer &c : s.children)
        syncContainer(c);
}

void decodeEntries(Element *list, QList<SceneContainer> &out) // 07C5 (S§5)
{
    if (!list)
        return;
    for (Element &e : list->children) {
        if (e.id == 0x07C4) {
            if (Element *c = kid(&e, 0x0300))
                out.append(decodeContainer(c));
        } else if (e.id == 0x07C5 && !out.isEmpty()) {
            decodeEntries(&e, out.last().children);
        }
    }
}

// --- JSON ------------------------------------------------------------------------

template<size_t N> QJsonArray jsonVec(const std::array<float, N> &v)
{
    QJsonArray a;
    for (float f : v)
        a.append(double(f));
    return a;
}

QJsonObject jsonMaterial(const SceneMaterial &m)
{
    QJsonObject o;
    if (m.ambient.present())
        o[QStringLiteral("ambient")] = jsonVec(m.ambient.value);
    if (m.diffuse.present())
        o[QStringLiteral("diffuse")] = jsonVec(m.diffuse.value);
    if (m.emission.present())
        o[QStringLiteral("emission")] = jsonVec(m.emission.value);
    if (m.specular.present())
        o[QStringLiteral("specular")] = jsonVec(m.specular.value);
    if (m.color.present())
        o[QStringLiteral("base_color")] = jsonVec(m.color.value);
    if (m.shininess.present())
        o[QStringLiteral("shininess")] = double(m.shininess.value);
    if (m.alpha.present())
        o[QStringLiteral("alpha")] = double(m.alpha.value);
    if (m.lit.present())
        o[QStringLiteral("lit")] = int(m.lit.value);
    return o;
}

QJsonArray jsonChannels(const QList<SceneChannel> &list)
{
    QJsonArray out;
    for (const SceneChannel &ch : list) {
        QJsonObject o;
        o[QStringLiteral("class")] = qint64(ch.channelClass.value);
        o[QStringLiteral("class_tag")] = idHex(ch.classTag);
        o[QStringLiteral("name")] = fieldText(ch.name);
        o[QStringLiteral("property")] = fieldText(ch.property);
        o[QStringLiteral("director")] = fieldText(ch.director);
        QJsonArray keys;
        for (const SceneKey &k : ch.keys) {
            QJsonObject ko;
            ko[QStringLiteral("tag")] = idHex(k.tag);
            ko[QStringLiteral("name")] = fieldText(k.name);
            ko[QStringLiteral("time")] = k.time.value;
            QJsonArray v;
            if (k.scalar.present())
                v.append(double(k.scalar.value));
            else if (k.integer.present())
                v.append(qint64(qint32(k.integer.value)));
            else if (k.flag.present())
                v.append(int(k.flag.value));
            else if (k.vector.present())
                v = jsonVec(k.vector.value);
            ko[QStringLiteral("value")] = v;
            keys.append(ko);
        }
        o[QStringLiteral("keys")] = keys;
        if (!ch.path.isEmpty()) {
            QJsonArray pts;
            for (const ScenePathPoint &p : ch.path)
                pts.append(jsonVec(p.position.value));
            o[QStringLiteral("path_points")] = pts;
        }
        out.append(o);
    }
    return out;
}

QJsonObject jsonTransform(const SceneTransform &t)
{
    QJsonObject o;
    o[QStringLiteral("position")] = jsonVec(t.position.value);
    o[QStringLiteral("rotation")] = jsonVec(t.rotation.value);
    o[QStringLiteral("center")] = jsonVec(t.center.value);
    o[QStringLiteral("0x07b3")] = jsonVec(t.unknown07B3.value);
    o[QStringLiteral("scaling")] = jsonVec(t.scaling.value);
    o[QStringLiteral("scaling_lock?")] = qint64(t.scalingLock.value);
    if (!t.channels.isEmpty())
        o[QStringLiteral("channels")] = jsonChannels(t.channels);
    return o;
}

QJsonArray jsonParams(const QList<ScenePluginParam> &params)
{
    QJsonArray out;
    for (const ScenePluginParam &p : params) {
        QJsonObject o;
        o[QStringLiteral("name")] = fieldText(p.name);
        const QString type = p.typeName();
        o[QStringLiteral("type")] = type;
        if (p.valueEl) {
            if (type == QLatin1String("float"))
                o[QStringLiteral("value")] = double(p.toFloat());
            else if (type == QLatin1String("int") || type == QLatin1String("radio"))
                o[QStringLiteral("value")] = p.toInt();
            else if (type == QLatin1String("bool"))
                o[QStringLiteral("value")] = p.toBool() ? 1 : 0;
            else if (type == QLatin1String("string") || type == QLatin1String("text") || type == QLatin1String("image")
                     || type == QLatin1String("container"))
                o[QStringLiteral("value")] = p.toText();
            else if (type == QLatin1String("list") || type == QLatin1String("data"))
                o[QStringLiteral("value")] = p.toInt();
            else
                o[QStringLiteral("value")] = QString::fromLatin1(p.value.toHex());
        }
        out.append(o);
    }
    return out;
}

QJsonObject jsonRef(const QList<AssetId> &refs, quint32 index)
{
    QJsonObject r;
    r[QStringLiteral("ref_index")] = qint64(index);
    if (index < quint32(refs.size()))
        r[QStringLiteral("uuid")] = refs[index].toHex();
    return r;
}

QJsonObject jsonContainer(const SceneContainer &c, const QList<AssetId> &refs)
{
    QJsonObject o;
    o[QStringLiteral("name")] = fieldText(c.name);
    o[QStringLiteral("uuid")] = fieldText(c.uuid);
    o[QStringLiteral("active")] = int(c.active.value);
    o[QStringLiteral("color_label")] = int(c.colorLabel.value);
    o[QStringLiteral("locked")] = int(c.locked.value);
    if (c.rotationOrder.present())
        o[QStringLiteral("rotation_order")] = qint64(c.rotationOrder.value);
    if (c.transform.el)
        o[QStringLiteral("transformation")] = jsonTransform(c.transform);
    if (c.material)
        o[QStringLiteral("material")] = jsonMaterial(*c.material);
    if (c.geometry) {
        QJsonObject g;
        if (c.geometry->kind == SceneGeometry::AssetReference) {
            g[QStringLiteral("asset_ref")] = jsonRef(refs, c.geometry->assetRef.value);
        } else {
            g[QStringLiteral("name")] = fieldText(c.geometry->name);
            g[QStringLiteral("kind")] = qint64(c.geometry->geometryKind.value);
            if (c.geometry->plugin) {
                g[QStringLiteral("plugin")] = fieldText(c.geometry->plugin->name);
                g[QStringLiteral("params")] = jsonParams(c.geometry->plugin->params);
            }
            if (c.geometry->text.present())
                g[QStringLiteral("text")] = fieldText(c.geometry->text);
            if (c.geometry->classicText.present())
                g[QStringLiteral("classic_text")] = fieldText(c.geometry->classicText);
            if (c.geometry->classicOrientation.present())
                g[QStringLiteral("classic_orientation")] = QJsonArray{qint64(c.geometry->classicOrientation.value[0]),
                                                                      qint64(c.geometry->classicOrientation.value[1])};
        }
        o[QStringLiteral("geometry")] = g;
    }
    if (c.texture && c.texture->imageRef.present()) {
        const SceneTexture &x = *c.texture;
        QJsonObject t;
        t[QStringLiteral("ref")] = jsonRef(refs, x.imageRef.value);
        if (x.mapping.present())
            t[QStringLiteral("mapping")] = qint64(x.mapping.value);
        if (x.environment.present())
            t[QStringLiteral("environment")] = qint64(x.environment.value);
        if (x.wrap.present())
            t[QStringLiteral("wrap")] = qint64(x.wrap.value);
        if (x.quality.present())
            t[QStringLiteral("quality")] = qint64(x.quality.value);
        if (x.scale.present())
            t[QStringLiteral("scaling")] = jsonVec(x.scale.value);
        if (x.position.present())
            t[QStringLiteral("position")] = jsonVec(x.position.value);
        if (x.center.present())
            t[QStringLiteral("center")] = jsonVec(x.center.value);
        if (x.rotation.present())
            t[QStringLiteral("rotation")] = jsonVec(x.rotation.value);
        o[QStringLiteral("texture")] = t;
    }
    if (const auto &e = c.expert) {
        QJsonObject x;
        auto flag = [&](const char *name, const Field<quint8> &f) {
            if (f.present())
                x[QLatin1String(name)] = f.value != 0;
        };
        auto u32 = [&](const char *name, const Field<quint32> &f) {
            if (f.present())
                x[QLatin1String(name)] = double(f.value);
        };
        if (c.expertActive.present())
            x[QStringLiteral("active")] = c.expertActive.value != 0;
        flag("backside", e->backside);
        flag("twoSidedLighting", e->twoSidedLighting);
        flag("wireframe", e->wireframe);
        flag("outline", e->outline);
        if (e->wireframeWidth.present())
            x[QStringLiteral("wireframeWidth")] = double(e->wireframeWidth.value);
        flag("zbufferDraw", e->zbufferDraw);
        flag("zbufferRead", e->zbufferRead);
        flag("lineAntialias", e->lineAntialias);
        flag("exactPicking", e->exactPicking);
        flag("separateSpecular", e->separateSpecular);
        flag("blendingEnabled", e->blendingEnabled);
        flag("programPointSize", e->programPointSize);
        flag("gbufferWrite", e->gbufferWrite);
        u32("lights", e->lights);
        u32("renderMode", e->renderMode);
        u32("transparencyMode", e->transparencyMode);
        u32("shadeModel", e->shadeModel);
        if (e->drawLayer.present())
            x[QStringLiteral("drawLayer")] = double(qint32(e->drawLayer.value));
        u32("multisampleMask", e->multisampleMask);
        u32("mirror", e->mirror);
        o[QStringLiteral("expert")] = x;
    }
    if (c.alpha) {
        QJsonObject a;
        a[QStringLiteral("value")] = double(c.alpha->value.value);
        if (!c.alpha->channels.isEmpty())
            a[QStringLiteral("channels")] = jsonChannels(c.alpha->channels);
        o[QStringLiteral("alpha")] = a;
    }
    if (!c.functions.isEmpty()) {
        QJsonArray fa;
        for (const ScenePlugin &p : c.functions) {
            QJsonObject po;
            po[QStringLiteral("plugin")] = fieldText(p.name);
            po[QStringLiteral("params")] = jsonParams(p.params);
            if (!p.channels.isEmpty())
                po[QStringLiteral("channels")] = jsonChannels(p.channels);
            fa.append(po);
        }
        o[QStringLiteral("functions")] = fa;
    }
    if (c.shader)
        o[QStringLiteral("shader")] = QJsonObject{{QStringLiteral("plugin"), fieldText(c.shader->name)},
                                                  {QStringLiteral("params"), jsonParams(c.shader->params)}};
    if (c.v4Material) {
        QJsonObject m;
        m[QStringLiteral("class")] = qint64(c.v4Material->classId);
        QJsonArray table;
        for (const SceneV4Material::Entry &e : c.v4Material->table) {
            QString repr;
            if (e.value) {
                const QByteArray p = e.value->payload();
                if (!p.isEmpty())
                    repr = QString::fromLatin1(p.toHex());
                else if (!e.value->children.empty())
                    repr = idHex(e.value->children.front().id);
            }
            table.append(QJsonArray{qint64(e.key), repr});
        }
        m[QStringLiteral("table")] = table;
        const SceneV4Material &v = *c.v4Material;
        if (v.color.present())
            m[QStringLiteral("color")] = jsonVec(v.color.value);
        if (v.diffuseColor.present())
            m[QStringLiteral("diffuse_color")] = jsonVec(v.diffuseColor.value);
        if (v.baseColor.present())
            m[QStringLiteral("base_color")] = jsonVec(v.baseColor.value);
        if (v.shadowColor.present())
            m[QStringLiteral("shadow_color")] = jsonVec(v.shadowColor.value);
        if (v.lit.present())
            m[QStringLiteral("lit")] = int(v.lit.value);
        if (v.angleUV.present())
            m[QStringLiteral("angle_uv")] = double(v.angleUV.value);
        if (v.scaleUV.present())
            m[QStringLiteral("scale_uv")] = jsonVec(v.scaleUV.value);
        if (v.postRotationScaleUV.present())
            m[QStringLiteral("post_rotation_scale_uv")] = jsonVec(v.postRotationScaleUV.value);
        if (v.offsetUV.present())
            m[QStringLiteral("offset_uv")] = jsonVec(v.offsetUV.value);
        if (v.positionUV.present())
            m[QStringLiteral("position_uv")] = jsonVec(v.positionUV.value);
        if (v.colorSampler.present)
            m[QStringLiteral("color_sampler")] = QJsonObject{{QStringLiteral("mag"), qint64(v.colorSampler.magFilter)},
                                                            {QStringLiteral("min"), qint64(v.colorSampler.minFilter)},
                                                            {QStringLiteral("mip"), qint64(v.colorSampler.mipFilter)},
                                                            {QStringLiteral("wrap_u"), qint64(v.colorSampler.wrapU)},
                                                            {QStringLiteral("wrap_v"), qint64(v.colorSampler.wrapV)}};
        o[QStringLiteral("material_definition")] = m;
    }
    if (c.subsceneRef.present())
        o[QStringLiteral("subscene")] = jsonRef(refs, c.subsceneRef.value);
    if (c.v4MaterialRef.present())
        o[QStringLiteral("materialDefinition")] = jsonRef(refs, c.v4MaterialRef.value);
    if (c.script)
        o[QStringLiteral("script")] = fieldText(c.script->source);
    if (!c.channels.isEmpty())
        o[QStringLiteral("channels")] = jsonChannels(c.channels);
    if (!c.children.isEmpty()) {
        QJsonArray kids;
        for (const SceneContainer &k : c.children)
            kids.append(jsonContainer(k, refs));
        o[QStringLiteral("children")] = kids;
    }
    return o;
}

void collect(QList<SceneContainer> &list, QList<SceneContainer *> &out)
{
    for (SceneContainer &c : list) {
        out.append(&c);
        collect(c.children, out);
    }
}

} // namespace

// --- public helpers -----------------------------------------------------------------

QString fieldText(const StringField &f)
{
    return textFromBytes(f.value);
}

float ScenePluginParam::toFloat() const { return f32At(value); }
qint32 ScenePluginParam::toInt() const { return value.size() == 4 ? qint32(readU32(value.constData())) : 0; }
bool ScenePluginParam::toBool() const { return !value.isEmpty() && value[0] != 0; }
QString ScenePluginParam::toText() const
{
    QByteArray s;
    return decodeValue(value, &s) ? textFromBytes(s) : QString();
}

QString ScenePluginParam::typeName() const
{
    switch (type.value) {
    case 1:
    case 29:
        return QStringLiteral("float");
    case 2:
        return QStringLiteral("int");
    case 3:
        return QStringLiteral("bool");
    case 4:
        return QStringLiteral("color");
    case 5:
        return QStringLiteral("radio");
    case 6:
        return QStringLiteral("pushbutton");
    case 8:
        return QStringLiteral("string");
    case 10:
        return QStringLiteral("info");
    case 11: // plugins B1 (S§8.5)
        return QStringLiteral("text");
    case 12:
        return QStringLiteral("list");
    case 13:
        return QStringLiteral("image");
    case 16:
        return QStringLiteral("container");
    case 17:
        return QStringLiteral("data");
    case 7: // PB4H§0 (S§8.5)
        return QStringLiteral("file");
    case 31:
        return QStringLiteral("dropdown");
    default:
        return QStringLiteral("type_%1").arg(type.value);
    }
}

void ScenePluginParam::setFloat(float f) { value = f32Bytes(f); }
void ScenePluginParam::setInt(qint32 i) { value = u32Bytes(quint32(i)); }
void ScenePluginParam::setText(const QString &s) { value = encodeValue(s.toUtf8()); }

ScenePluginParam *ScenePlugin::param(const QString &n)
{
    for (ScenePluginParam &p : params)
        if (fieldText(p.name) == n)
            return &p;
    return nullptr;
}

void SceneContainer::setPosition(const Vec3 &p)
{
    transform.position.value = p;
    if (transformCopy)
        transformCopy->position.value = p;
}

void SceneContainer::setRotation(const Vec3 &r)
{
    transform.rotation.value = r;
    if (transformCopy)
        transformCopy->rotation.value = r;
}

void SceneContainer::setScaling(const Vec3 &s)
{
    transform.scaling.value = s;
    if (transformCopy)
        transformCopy->scaling.value = s;
}

void SceneContainer::setName(const QString &n) { name.value = n.toUtf8(); }
void SceneContainer::setUuid(const QString &u) { uuid.value = u.toLatin1(); }

SceneMaterial decodeMaterialObject(Element *material) { return decodeMaterial(material); }

SceneV4Material decodeV4MaterialObject(Element *m, quint32 cls)
{
    SceneV4Material mat;
    mat.el = m;
    mat.classId = cls;
    for (Element &e : m->children) {
        if (e.id != 0x0007 || e.payloadSize() != 4)
            continue;
        SceneV4Material::Entry en;
        en.key = readU32(e.payload().constData());
        en.value = e.child(0x0410);
        mat.table.append(en);
        if (Element *ref = kid(kid(kid(en.value, 0x0770), 0x0777), 0x0004)) {
            quint32 i = 0;
            if (decodeValue(ref->payload(), &i))
                mat.textureRefs.append(i);
        }
    }
    decodeV4MaterialKeys(m, mat);
    mat.channels = decodeChannels(kid(m, 0x0223));
    return mat;
}

void writeMaterialObject(const SceneMaterial &m) { syncMaterial(m); }

SceneContainer decodeContainerElement(Element *container) { return decodeContainer(container); }

QList<SceneContainer> decodeContainerTree(Element *tree)
{
    QList<SceneContainer> out;
    decodeEntries(kid(kid(kid(tree, 0x07C0), 0x07C3), 0x07C5), out);
    return out;
}
void writeContainerElement(const SceneContainer &c) { syncContainer(c); }
QList<SceneChannel> decodeChannelList(Element *list) { return decodeChannels(list); }
void writeChannelList(const QList<SceneChannel> &list) { syncChannels(list); }
ScenePlugin decodePluginElement(Element *plugin) { return decodePlugin(plugin); }
QJsonObject materialToJson(const SceneMaterial &m) { return jsonMaterial(m); }

QString SceneDocument::newContainerUuid()
{
    return AssetId::createRandom().toEngineString();
}

// --- SceneDocument ------------------------------------------------------------------

std::optional<SceneDocument> SceneDocument::decode(QByteArrayView dataUnit, const QList<AssetId> &references, QString *error)
{
    ParseResult pr = ElementStream::parse(dataUnit);
    if (!pr.ok) {
        if (error)
            *error = pr.error;
        return std::nullopt;
    }
    SceneDocument d;
    d.m_root = std::make_unique<Element>(std::move(pr.root));
    d.references = references;
    if (!d.decodeAll(error))
        return std::nullopt;
    return d;
}

std::optional<SceneDocument> SceneDocument::fromRoot(Element root, const QList<AssetId> &references, QString *error)
{
    SceneDocument d;
    d.m_root = std::make_unique<Element>(std::move(root));
    d.references = references;
    if (!d.decodeAll(error))
        return std::nullopt;
    return d;
}

void SceneDocument::redecodeCamera(SceneCamera &cam)
{
    Element *c = cam.el;
    cam = SceneCamera{};
    cam.el = c;
    cam.position = field<Vec3>(boxed(c, 0x0650, 0x0650));
    cam.rotation = field<Vec3>(boxed(c, 0x0275, 0x0670));
    cam.fov = field<Vec2>(kid(c, 0x0278));
    cam.view = field<quint32>(kid(c, 0x0274));
    cam.name = field<QByteArray>(kid(c, 0x0291));
    cam.orthoFrustum = field<Vec4>(kid(c, 0x0285));
    cam.centerShift = field<Vec2>(kid(c, 0x0286));
    cam.channels = decodeChannels(kid(c, 0x0223));
    int n = 0;
    const SceneSettingKey *keys = cameraSettingKeys(&n);
    for (int i = 0; i < n; ++i) {
        Element *e = cameraSettingElement(c, keys[i]);
        if (const auto v = readSceneSetting(e, keys[i])) {
            SceneSetting st;
            st.key = &keys[i];
            st.el = e;
            st.value = *v;
            cam.settings.append(st);
        }
    }
}

void SceneDocument::redecodeLight(SceneLight &l)
{
    Element *c = l.el;
    l = SceneLight{};
    l.el = c;
    l.position = field<Vec3>(boxed(c, 0x0650, 0x0650));
    l.rotation = field<Vec3>(boxed(c, 0x0670, 0x0670));
    if (Element *m = kid(kid(c, 0x0600), 0x0600))
        l.material = decodeMaterial(m);
    l.type = field<quint32>(kid(c, 0x05E5));
    l.active = field<quint8>(kid(c, 0x05E1));
    l.spotCutoff = field<float>(kid(c, 0x05E2));
    l.spotExponent = field<float>(kid(c, 0x05E3));
    l.name = field<QByteArray>(kid(c, 0x05E4));
}

void SceneDocument::redecodeGlobals()
{
    Element *doc = m_doc;
    globals = {};
    ++globalsRevision;
    if (Element *g = kid(kid(doc, 0x06B0), 0x06B0)) {
        globals.defaultCamera = field<quint32>(kid(g, 0x0692));
        globals.cameraNear = field<float>(kid(g, 0x0698));
        globals.cameraFar = field<float>(kid(g, 0x0699));
        globals.aspect = field<float>(kid(g, 0x06BC));
        if (Element *m = kid(kid(g, 0x0696), 0x0600))
            globals.background = decodeMaterial(m);
    }
    globals.renderEngine = field<quint32>(tableValue(doc, 11));
    globals.initializeOnLoad = field<quint8>(kid(doc, 0x06CA));
    globals.infoText = field<QByteArray>(kid(doc, 0x06CF));
    globals.globalIllumination = field<quint8>(kid(doc, 0x1950));
    globals.environmentMapRef = field<quint32>(kid(kid(kid(tableValue(doc, 0x0C), 0x0770), 0x0777), 0x0004));
    globals.live = decodeMediaChannels(doc); // LI§3.4, CL§3.2, GFX§3.2, IC§3: Live, Clip, GFX, Image 1 … 32 each (index = picture − 1)
    globals.video = decodeSceneVideoGlobals(doc); // GMA§3.1
    for (int z = 0; z < 4; ++z)
        globals.zones[size_t(z)] = decodeImageZone(doc, ImageZone(z));
    int n = 0;
    const SceneSettingKey *keys = sceneSettingKeys(&n);
    for (int i = 0; i < n; ++i) {
        Element *e = sceneSettingElement(doc, keys[i]);
        if (const auto v = readSceneSetting(e, keys[i])) {
            SceneSetting st;
            st.key = &keys[i];
            st.el = e;
            st.value = *v;
            globals.settings.append(st);
        }
    }
}

void SceneDocument::redecodeContainer(SceneContainer &c)
{
    QList<SceneContainer> children = std::move(c.children);
    Element *el = c.el;
    c = decodeContainer(el);
    c.children = std::move(children);
}

bool SceneDocument::decodeAll(QString *error)
{
    containers.clear();
    cameras.clear();
    lights.clear();
    directors.clear();
    globals = {};
    script.reset();
    scenePlugins.clear();
    m_doc = m_root->child(0x0690);
    if (!m_doc) {
        if (error)
            *error = QStringLiteral("no document element 0690");
        return false;
    }
    Element *doc = m_doc;
    decodeEntries(kid(kid(kid(kid(doc, 0x07C0), 0x07C0), 0x07C3), 0x07C5), containers);

    if (Element *list = kid(doc, 0x06A9))
        for (Element &c : list->children) {
            if (c.id != 0x0270)
                continue;
            SceneCamera cam;
            cam.el = &c;
            redecodeCamera(cam);
            cameras.append(cam);
        }
    if (Element *list = kid(doc, 0x06A0))
        for (Element &c : list->children) {
            if (c.id != 0x05E0)
                continue;
            SceneLight l;
            l.el = &c;
            redecodeLight(l);
            lights.append(l);
        }

    // The scene clipper planes (PB4F§2.2).
    clippers.clear();
    if (Element *list = kid(kid(doc, 0x06AE), 0x06AE))
        for (Element &p : list->children) {
            if (p.id != 0x0812)
                continue;
            ClipperPlane cp;
            auto b = [&](quint16 id) { const Element *e = kid(&p, id); return e && e->payloadSize() >= 1 && e->payload()[0] != 0; };
            cp.track = b(0x0814);
            cp.active = b(0x0815);
            cp.show = b(0x0816);
            cp.reverse = b(0x0817);
            auto v3 = [&](quint16 outer, quint16 inner, Vec3 &out) {
                if (const Element *e = kid(kid(kid(&p, outer), 0x0001), inner); e && e->payloadSize() >= 12)
                    std::memcpy(out.data(), e->payload().constData(), 12);
            };
            v3(0x0818, 0x0650, cp.position);
            v3(0x0819, 0x0670, cp.rotation);
            if (const Element *t = kid(&p, 0x0813))
                cp.trackObject = decodeStringPayload(t->payload());
            clippers.append(cp);
        }

    // Directors: pre-order entries with child counts (S§12.1).
    if (Element *list = kid(kid(kid(doc, 0x0740), 0x0740), 0x0744)) {
        QList<quint32> remaining; // children still to come per open level
        for (size_t i = 0; i < list->children.size(); ++i) {
            Element &e = list->children[i];
            if (e.id != 0x042F)
                continue;
            Element *d = kid(&e, 0x0429);
            if (!d)
                continue;
            SceneDirector dir;
            dir.el = d;
            dir.name = field<QByteArray>(kid(d, 0x0422));
            dir.offset = field<double>(kid(d, 0x0423));
            dir.reverse = field<quint8>(kid(d, 0x0425));
            dir.autoStart = field<quint8>(kid(d, 0x043A));
            if (Element *keys = kid(kid(kid(d, 0x042A), 0x02CE), 0x02AE))
                for (Element &k : keys->children)
                    dir.events.append(decodeKey(&k));
            if (i + 1 < list->children.size() && list->children[i + 1].id == 0x0430)
                dir.childCount = field<quint32>(&list->children[i + 1]);
            while (!remaining.isEmpty() && remaining.last() == 0)
                remaining.removeLast();
            dir.depth = int(remaining.size());
            if (!remaining.isEmpty())
                --remaining.last();
            remaining.append(dir.childCount.value);
            directors.append(dir);
        }
    }

    redecodeGlobals();
    script = findScript(doc);
    // Scene plugins (plugins B1): 0690 → <04E0 <04E0 <04E1 <0001 <04E1 …>>>>>.
    if (Element *list = kid(kid(kid(doc, 0x04E0), 0x04E0), 0x04E1))
        for (Element &item : list->children)
            if (item.id == 0x0001)
                if (Element *pl = kid(&item, 0x04E1))
                    scenePlugins.append(decodePlugin(pl));
    return true;
}

void SceneDocument::sync()
{
    for (const SceneContainer &c : containers)
        syncContainer(c);
    for (const SceneCamera &c : cameras) {
        put(c.position);
        put(c.rotation);
        put(c.fov);
        put(c.view);
        put(c.name);
        put(c.orthoFrustum);
        put(c.centerShift);
        syncChannels(c.channels);
        for (const SceneSetting &st : c.settings)
            writeSceneSetting(st.el, *st.key, st.value);
    }
    for (const SceneLight &l : lights) {
        put(l.position);
        put(l.rotation);
        if (l.material)
            syncMaterial(*l.material);
        put(l.type);
        put(l.active);
        put(l.spotCutoff);
        put(l.spotExponent);
        put(l.name);
    }
    for (const SceneDirector &d : directors) {
        put(d.name);
        put(d.offset);
        put(d.reverse);
        put(d.autoStart);
        put(d.childCount);
        for (const SceneKey &k : d.events)
            syncKey(k);
    }
    put(globals.defaultCamera);
    put(globals.cameraNear);
    put(globals.cameraFar);
    put(globals.aspect);
    if (globals.background)
        syncMaterial(*globals.background);
    put(globals.renderEngine);
    put(globals.initializeOnLoad);
    put(globals.infoText);
    put(globals.globalIllumination);
    for (const SceneSetting &st : globals.settings)
        writeSceneSetting(st.el, *st.key, st.value);
    if (script)
        put(script->source);
    for (const ScenePlugin &p : scenePlugins)
        syncPlugin(p);
}

QByteArray SceneDocument::encode()
{
    sync();
    return ElementStream::serialize(*m_root);
}

QList<SceneContainer *> SceneDocument::allContainers()
{
    QList<SceneContainer *> out;
    collect(containers, out);
    return out;
}

SceneContainer *SceneDocument::findContainer(const QString &nameOrPath)
{
    if (nameOrPath.contains(u'/')) {
        const QStringList parts = nameOrPath.split(u'/', Qt::SkipEmptyParts);
        QList<SceneContainer> *level = &containers;
        SceneContainer *found = nullptr;
        for (const QString &p : parts) {
            found = nullptr;
            for (SceneContainer &c : *level)
                if (c.nameText() == p) {
                    found = &c;
                    break;
                }
            if (!found)
                return nullptr;
            level = &found->children;
        }
        return found;
    }
    for (SceneContainer *c : allContainers())
        if (c->nameText() == nameOrPath)
            return c;
    return nullptr;
}

namespace {

// The 07C5 list and index of the 07C4 entry holding container `c`.
bool locateEntry(Element *list, const Element *c, Element **outList, int *outIndex)
{
    for (size_t i = 0; i < list->children.size(); ++i) {
        Element &e = list->children[i];
        if (e.id == 0x07C4 && e.child(0x0300) == c) {
            *outList = list;
            *outIndex = int(i);
            return true;
        }
        if (e.id == 0x07C5 && locateEntry(&e, c, outList, outIndex))
            return true;
    }
    return false;
}

bool entryHasChildren(const Element &entry) // the flag byte after the container (S§5)
{
    const QByteArray p = entry.payload();
    return !p.isEmpty() && p.back() != 0;
}

void renewUuids(Element &e)
{
    if (e.id == 0x0300)
        if (Element *u = e.child(0x0349))
            u->setPayload(encodeValue(SceneDocument::newContainerUuid().toLatin1()));
    for (Element &c : e.children)
        renewUuids(c);
}

} // namespace

bool SceneDocument::duplicateContainer(const QString &path, const QString &newName)
{
    return duplicateContainer(path, QStringList{newName});
}

bool SceneDocument::duplicateContainer(const QString &path, const QStringList &newNames)
{
    SceneContainer *c = findContainer(path);
    Element *top = kid(kid(kid(kid(m_doc, 0x07C0), 0x07C0), 0x07C3), 0x07C5);
    Element *list = nullptr;
    int idx = -1;
    if (!c || !top || !locateEntry(top, c->el, &list, &idx))
        return false;
    const bool hasKids = entryHasChildren(list->children[size_t(idx)]);
    const Element source = list->children[size_t(idx)];
    std::optional<Element> sourceKids;
    if (hasKids && idx + 1 < int(list->children.size()) && list->children[size_t(idx) + 1].id == 0x07C5)
        sourceKids = list->children[size_t(idx) + 1];
    int partPos = list->partOfChild(idx + (sourceKids ? 1 : 0)) + 1;
    for (const QString &newName : newNames) {
        Element entry = source;
        renewUuids(entry);
        if (Element *n = kid(entry.child(0x0300), 0x0317))
            n->setPayload(encodeValue(newName.toUtf8()));
        list->insertChild(partPos++, std::move(entry));
        if (sourceKids) {
            Element kids = *sourceKids;
            renewUuids(kids);
            list->insertChild(partPos++, std::move(kids));
        }
    }
    return decodeAll(nullptr); // once for all the copies
}

bool SceneDocument::removeContainer(const QString &path)
{
    SceneContainer *c = findContainer(path);
    Element *top = kid(kid(kid(kid(m_doc, 0x07C0), 0x07C0), 0x07C3), 0x07C5);
    Element *list = nullptr;
    int idx = -1;
    if (!c || !top || !locateEntry(top, c->el, &list, &idx))
        return false;
    const bool hasKids = entryHasChildren(list->children[size_t(idx)]);
    if (hasKids && idx + 1 < int(list->children.size()) && list->children[size_t(idx) + 1].id == 0x07C5)
        list->removeChild(idx + 1);
    list->removeChild(idx);
    if (list->children.empty()) {
        // The list is gone: clear the owner's has-children flag (S§5).
        Element *owner = kid(kid(kid(m_doc, 0x07C0), 0x07C0), 0x07C3);
        if (list == top) {
            owner->setPayload(QByteArray(1, '\0'));
            owner->removeChild(owner->childIndex(0x07C5));
        } else {
            std::function<bool(Element *)> fix = [&](Element *l) -> bool {
                for (size_t i = 0; i < l->children.size(); ++i) {
                    Element &e = l->children[i];
                    if (e.id == 0x07C5 && &e == list && i > 0) {
                        Element &entry = l->children[i - 1];
                        QByteArray p = entry.payload();
                        if (!p.isEmpty())
                            p.back() = 0;
                        entry.setPayload(p);
                        l->removeChild(int(i));
                        return true;
                    }
                    if (e.id == 0x07C5 && fix(&e))
                        return true;
                }
                return false;
            };
            fix(top);
        }
    }
    return decodeAll(nullptr);
}

QJsonObject SceneDocument::toJson() const
{
    QJsonObject o;
    QJsonArray refs;
    for (const AssetId &r : references)
        refs.append(r.toHex());
    o[QStringLiteral("refs")] = refs;
    QJsonArray tree;
    for (const SceneContainer &c : containers)
        tree.append(jsonContainer(c, references));
    o[QStringLiteral("tree")] = tree;
    QJsonArray cams;
    for (const SceneCamera &c : cameras) {
        QJsonObject co;
        co[QStringLiteral("position")] = jsonVec(c.position.value);
        co[QStringLiteral("rotation")] = jsonVec(c.rotation.value);
        co[QStringLiteral("fov")] = jsonVec(c.fov.value);
        co[QStringLiteral("view")] = qint64(c.view.value);
        if (c.orthoFrustum.present())
            co[QStringLiteral("ortho_frustum")] = jsonVec(c.orthoFrustum.value);
        if (c.centerShift.present())
            co[QStringLiteral("center_shift")] = jsonVec(c.centerShift.value);
        co[QStringLiteral("name")] = fieldText(c.name);
        if (!c.channels.isEmpty())
            co[QStringLiteral("channels")] = jsonChannels(c.channels);
        cams.append(co);
    }
    o[QStringLiteral("cameras")] = cams;
    QJsonArray lts;
    for (const SceneLight &l : lights) {
        QJsonObject lo;
        lo[QStringLiteral("name")] = fieldText(l.name);
        lo[QStringLiteral("type")] = qint64(l.type.value);
        lo[QStringLiteral("active")] = int(l.active.value);
        lo[QStringLiteral("position")] = jsonVec(l.position.value);
        lo[QStringLiteral("rotation")] = jsonVec(l.rotation.value);
        if (l.spotCutoff.present())
            lo[QStringLiteral("spot_cutoff")] = double(l.spotCutoff.value);
        if (l.spotExponent.present())
            lo[QStringLiteral("spot_exponent")] = double(l.spotExponent.value);
        if (l.material)
            lo[QStringLiteral("material")] = jsonMaterial(*l.material);
        lts.append(lo);
    }
    o[QStringLiteral("lights")] = lts;
    QJsonArray dirs;
    for (const SceneDirector &d : directors) {
        QJsonObject dobj;
        dobj[QStringLiteral("depth")] = d.depth;
        dobj[QStringLiteral("name")] = fieldText(d.name);
        dobj[QStringLiteral("offset")] = d.offset.value;
        dobj[QStringLiteral("reverse")] = int(d.reverse.value);
        dobj[QStringLiteral("auto_start")] = int(d.autoStart.value);
        dobj[QStringLiteral("children")] = qint64(d.childCount.value);
        if (!d.events.isEmpty()) {
            QJsonArray ev;
            for (const SceneKey &k : d.events)
                ev.append(QJsonObject{{QStringLiteral("name"), fieldText(k.name)}, {QStringLiteral("time"), k.time.value}});
            dobj[QStringLiteral("events")] = ev;
        }
        dirs.append(dobj);
    }
    o[QStringLiteral("directors")] = dirs;
    QJsonObject g;
    if (globals.defaultCamera.present())
        g[QStringLiteral("default_camera")] = qint64(globals.defaultCamera.value);
    if (globals.cameraNear.present())
        g[QStringLiteral("camera_near")] = double(globals.cameraNear.value);
    if (globals.cameraFar.present())
        g[QStringLiteral("camera_far")] = double(globals.cameraFar.value);
    if (globals.renderEngine.present())
        g[QStringLiteral("render_engine")] = qint64(globals.renderEngine.value);
    if (globals.initializeOnLoad.present())
        g[QStringLiteral("initialize_on_load")] = int(globals.initializeOnLoad.value);
    if (globals.infoText.present())
        g[QStringLiteral("info_text")] = fieldText(globals.infoText);
    if (globals.background)
        g[QStringLiteral("background")] = jsonMaterial(*globals.background);
    o[QStringLiteral("globals")] = g;
    if (script)
        o[QStringLiteral("script")] = fieldText(script->source);
    if (!scenePlugins.isEmpty()) {
        QJsonArray sp;
        for (const ScenePlugin &p : scenePlugins)
            sp.append(QJsonObject{{QStringLiteral("plugin"), fieldText(p.name)}, {QStringLiteral("params"), jsonParams(p.params)}});
        o[QStringLiteral("scene_plugins")] = sp;
    }
    return o;
}

// --- scene settings with a file field (S§13.1, §13.4, §13.5; RK§3) ------------------

namespace {

constexpr double kRadToDeg = 57.29577951308232; // 180 / π

using K = SceneSettingKey;
const SceneSettingKey kSceneSettings[] = {
    // 06B0 › 06B0 children.
    {"AO*MODE", K::Globals, 0x06FF, K::Enum, 1, "INACTIVE SSAO HBAO"},
    {"MASK_INVERT", K::Globals, 0x06A1, K::Layers},
    // Render sequence (S§13.1, RQ§2) [V for 0 … 4; the others by their place in the command's list, I].
    {"BACKGROUND*ALPHA", K::Globals, 0x0695, K::Enum, 1,
     "VIRTUAL FULLSCREEN OVERLAY BACKGROUND_IMAGE AUTO_KEY LIBERO ARENA ARENA_LIBERO ECLIPSE EXTERNAL_VS EXTERNAL_AR "
     "ARENA_LIBERO_FILL_AND_KEY PASSTHROUGH MULTILAYER_VS MULTILAYER_XR MULTILAYER_EXTERNAL_VS"},
    {"ENABLE_SHADOWS", K::Globals, 0x0691, K::Bit16, 1, nullptr, 0x0100},
    // Camera aspect (render/render-sequence.md RQ§3) [V 2026-12-16].
    {"CAMERA_ASPECT", K::Globals, 0x06B4, K::Enum, 1,
     "ASPECT_CONFIG ASPECT_4X3 ASPECT_16X9_HORIZONTAL ASPECT_16X9_VERTICAL ASPECT_USER ASPECT_FORMAT"},
    {"USER_ASPECT", K::Globals, 0x06BC, K::F32},
    // Globals key/value table.
    {"GLOBALS*TONEMAPPING", K::GlobalsTable, 1, K::U8},
    {"GLOBALS*GAMMA_CORRECTION", K::GlobalsTable, 4, K::U8},
    {"GLOBALS*SSR", K::GlobalsTable, 0x0B, K::U8},
    {"GLOBALS*COLOR_CORRECTION", K::GlobalsTable, 0x14, K::U8},
    {"GLOBALS*BLOOM", K::Globals, 0x660C, K::U8},
    // R2h (render/v4/r2h.md R4H§1, S§13.1) [V].
    {"GLOBALS*LIGHT_GLARES", K::GlobalsTable, 5, K::U8},
    {"GLOBALS*CHROMATIC_ABERRATION", K::Globals, 0x6607, K::U8},
    {"GLOBALS*FOG", K::GlobalsTable, 9, K::U8},
    {"DEFOCUS_MODE", K::Globals, 0x06C8, K::Enum, 1, "INACTIVE - - - ACTIVE"},
    {"GLOBALS*ANTIALIASING_MODE", K::GlobalsTable, 8, K::Enum, 1, "INACTIVE FXAA TAA"},
    {"GLOBALS*MSAA", K::GlobalsTable, 0x16, K::U8},
    {"GLOBALS*MSAA_SAMPLES", K::GlobalsTable, 0x17, K::U32},
    {"GLOBALS*JITTER", K::GlobalsTable, 0x12, K::U8},
    {"GLOBALS*SHADING_RATE", K::GlobalsTable, 7, K::F32, 100}, // percent; the file holds value / 100
    // Shadows (R4H§1, §2) [V]: SHADOW_TYPE STENCIL 0 / SHADOWMAP 1, SHADOW_COLOR (meaning unknown, R2-7).
    {"SHADOW_TYPE", K::Globals, 0x06FC, K::Enum, 1, "STENCIL SHADOWMAP"},
    {"GLOBALS*SHADOW_COLOR", K::GlobalsTable, 0x13, K::U8},
    // The scene's depth function (RG§2.2, S§13.1) [V]: the GL enumerant, V3 and V4.
    {"GLOBALS*DEPTH_FUNCTION", K::Globals, 0x06B8, K::Coded, 1, "LESS=0x0201 LEQUAL=0x0203"},
    // Post-processing parameters, globals key 13 › 202E (S§13.4). Bloom
    // 0x101 / 0x102 / 0x104 and the chromatic aberration offsets are
    // assigned by their new-scene defaults (QUESTIONS.md, notes R2g) [I].
    {"GLOBALS*BLOOM*THRESHOLD", K::PostTable, 0x101, K::F32},
    {"GLOBALS*BLOOM*SOFT_THRESHOLD", K::PostTable, 0x102, K::F32},
    {"GLOBALS*BLOOM*INTENSITY", K::PostTable, 0x103, K::F32},
    {"GLOBALS*BLOOM*ITERATIONS", K::PostTable, 0x104, K::U32},
    {"GLOBALS*SSR*MAX_RAYS", K::PostTable, 0x201, K::U32},
    {"GLOBALS*SSR*MIN_RAYS", K::PostTable, 0x202, K::U32},
    {"GLOBALS*SSR*MAX_ITERATIONS", K::PostTable, 0x203, K::U32},
    {"GLOBALS*SSR*MAX_HISTORY", K::PostTable, 0x204, K::U32},
    {"GLOBALS*SSR*REPROJECT_FACTOR", K::PostTable, 0x205, K::F32},
    {"GLOBALS*SSR*MAX_ROUGHNESS", K::PostTable, 0x206, K::F32},
    {"GLOBALS*SSR*MAX_THICKNESS", K::PostTable, 0x207, K::F32},
    {"GLOBALS*SSR*BRDF_BIAS", K::PostTable, 0x208, K::F32},
    {"GLOBALS*SSR*VIGNETTE", K::PostTable, 0x209, K::F32},
    {"GLOBALS*SSR*STRENGTH", K::PostTable, 0x20A, K::F32},
    {"GLOBALS*SSR*ROUGHNESS_SCALE", K::PostTable, 0x20B, K::F32},
    {"GLOBALS*SSR*DENOISE", K::PostTable, 0x20C, K::U8},
    {"GLOBALS*SSR*DENOISE_STRENGTH", K::PostTable, 0x20D, K::F32},
    {"GLOBALS*SSR*FADE_DISTANCE", K::PostTable, 0x20E, K::F32},
    {"GLOBALS*SSR*USE_HALF_RESOLUTION", K::PostTable, 0x20F, K::U8},
    {"GLOBALS*SSAO*SAMPLES", K::PostTable, 0x301, K::U32},
    {"GLOBALS*SSAO*RANGE", K::PostTable, 0x302, K::F32},
    {"GLOBALS*SSAO*THRESHOLD", K::PostTable, 0x303, K::F32},
    {"GLOBALS*SSAO*COMPENSATE", K::PostTable, 0x304, K::F32},
    {"GLOBALS*SSAO*FACTOR", K::PostTable, 0x305, K::F32},
    {"GLOBALS*SSAO*BLUR_FACTOR", K::PostTable, 0x306, K::F32},
    {"GLOBALS*SSAO*BLUR_KERNEL", K::PostTable, 0x307, K::Enum, 1, "K6 K8 K12 K16"},
    {"GLOBALS*SSAO*CULLING", K::PostTable, 0x30B, K::F32},
    {"GLOBALS*SSAO*BLUR_ITERATIONS", K::PostTable, 0x30C, K::U32},
    {"GLOBALS*CHROMATIC_ABERRATION*OFFSET_R", K::PostTable, 0x401, K::F32x2},
    {"GLOBALS*CHROMATIC_ABERRATION*OFFSET_G", K::PostTable, 0x402, K::F32x2},
    {"GLOBALS*CHROMATIC_ABERRATION*OFFSET_B", K::PostTable, 0x403, K::F32x2},
    // Fog, light glares (R4H§2, S§13.4) [V].
    {"GLOBALS*FOG*MODE", K::PostTable, 0x501, K::Enum, 1, "LINEAR EXP EXP2"},
    {"GLOBALS*FOG*INTENSITY", K::PostTable, 0x502, K::F32},
    {"GLOBALS*FOG*START", K::PostTable, 0x503, K::F32},
    {"GLOBALS*FOG*LENGTH", K::PostTable, 0x504, K::F32},
    {"GLOBALS*FOG*DENSITY", K::PostTable, 0x505, K::F32},
    {"GLOBALS*FOG*COLOR", K::PostTable, 0x506, K::F32x3},
    {"GLOBALS*LIGHT_GLARES*THRESHOLD", K::PostTable, 0x601, K::F32},
    {"GLOBALS*LIGHT_GLARES*SOFT_THRESHOLD", K::PostTable, 0x602, K::F32},
    {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR1", K::PostTable, 0x603, K::F32x3},
    {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR2", K::PostTable, 0x604, K::F32x3},
    {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR3", K::PostTable, 0x605, K::F32x3},
    {"GLOBALS*LIGHT_GLARES*SAMPLES", K::PostTable, 0x606, K::U32},
    {"GLOBALS*LIGHT_GLARES*STREAK_COUNT", K::PostTable, 0x607, K::U32},
    {"GLOBALS*LIGHT_GLARES*ANGLE_OFFSET", K::PostTable, 0x608, K::F32},
    {"GLOBALS*LIGHT_GLARES*ANGLE_STEP", K::PostTable, 0x609, K::F32},
    {"GLOBALS*LIGHT_GLARES*LENGTH", K::PostTable, 0x60A, K::F32},
    {"GLOBALS*LIGHT_GLARES*SPREAD", K::PostTable, 0x60B, K::F32},
    {"GLOBALS*LIGHT_GLARES*SWIRL", K::PostTable, 0x60C, K::U8},
    {"GLOBALS*LIGHT_GLARES*INTENSITY", K::PostTable, 0x60D, K::F32},
    {"GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MIN", K::PostTable, 0x701, K::F32},
    {"GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MAX", K::PostTable, 0x702, K::F32},
    {"GLOBALS*COLOR_LIMITS*LIMIT_OUTPUT", K::PostTable, 0x703, K::U8},
    {"GLOBALS*TONEMAPPING*EXPOSURE", K::PostTable, 0x801, K::F32},
    {"GLOBALS*TONEMAPPING*SATURATION", K::PostTable, 0x802, K::F32},
    {"GLOBALS*TONEMAPPING*CONTRAST", K::PostTable, 0x803, K::F32},
    {"GLOBALS*TONEMAPPING*SHOULDER_STRENGTH", K::PostTable, 0x804, K::F32},
    {"GLOBALS*TONEMAPPING*LINEAR_STRENGTH", K::PostTable, 0x805, K::F32},
    {"GLOBALS*TONEMAPPING*LINEAR_ANGLE", K::PostTable, 0x806, K::F32},
    {"GLOBALS*TONEMAPPING*TOE_STRENGTH", K::PostTable, 0x807, K::F32},
    {"GLOBALS*TONEMAPPING*TOE_NUMERATOR", K::PostTable, 0x808, K::F32},
    {"GLOBALS*TONEMAPPING*TOE_DENOMINATOR", K::PostTable, 0x809, K::F32},
    {"GLOBALS*TONEMAPPING*WHITE_POINT", K::PostTable, 0x80A, K::F32},
    {"GLOBALS*TONEMAPPING*LIFT", K::PostTable, 0x80B, K::F32x3},
    {"GLOBALS*TONEMAPPING*GAMMA", K::PostTable, 0x80C, K::F32x3},
    {"GLOBALS*TONEMAPPING*GAIN", K::PostTable, 0x80D, K::F32x3},
    {"GLOBALS*TONEMAPPING*USE_COLOR_LUT", K::PostTable, 0x80E, K::U8},
    // Shadow maps (R4H§2) [V].
    {"GLOBALS*SHADOWMAPS*RESOLUTION", K::PostTable, 0xA01, K::U32},
    {"GLOBALS*SHADOWMAPS*PCF_SAMPLES", K::PostTable, 0xA02, K::U32},
    {"GLOBALS*SHADOWMAPS*ALPHA_DISCARD_THRESHOLD", K::PostTable, 0xA03, K::F32},
    // Anti-aliasing (R4H§2) [V].
    {"GLOBALS*RESOLVE*FILTER", K::PostTable, 0x901, K::Enum, 1, "AVERAGE TRIANGLE"},
    {"GLOBALS*TAA*CLIP_BOX_SCALE", K::PostTable, 0xC01, K::F32},
    {"GLOBALS*TAA*CONTRIBUTION", K::PostTable, 0xC02, K::F32},
    // Document table (S§13.5).
    {"ENVIRONMENT_MAP*RENDER", K::DocumentTable, 0x0D, K::U8},
    {"ENVIRONMENT_MAP*ROTATION", K::DocumentTable, 0x0E, K::F32, kRadToDeg},
    {"ENVIRONMENT_MAP*INTENSITY", K::DocumentTable, 0xA2, K::F32, 100},
    {"ENVIRONMENT_MAP*USE_DEFAULT", K::DocumentTable, 0xA3, K::U8},
};

// Camera rows (S§13.6, R4H§6) [V].
const SceneSettingKey kCameraSettings[] = {
    {"FOCAL_PLANE_INTERNAL", K::CameraElement, 0x0280, K::F32},
    {"DEFOCUS*BLUR_KERNEL", K::CameraTable, 0x101, K::Enum, 1, "K6 K8 K12 K16 K24 K32"},
    {"DEFOCUS*COC_SCALE_NEAR", K::CameraTable, 0x102, K::F32},
    {"DEFOCUS*COC_SCALE_FAR", K::CameraTable, 0x103, K::F32},
    {"DEFOCUS*FOCUS_OFFSET", K::CameraTable, 0x104, K::F32},
    {"DEFOCUS*FOCUS_RANGE", K::CameraTable, 0x105, K::F32},
    {"DEFOCUS*FSTOP_OVERRIDE", K::CameraTable, 0x106, K::U8},
    {"DEFOCUS*FSTOP", K::CameraTable, 0x107, K::F32},
    {"DEFOCUS*FOCAL_LENGTH_OVERRIDE", K::CameraTable, 0x108, K::U8},
    {"DEFOCUS*FOCAL_LENGTH", K::CameraTable, 0x109, K::F32},
};

QStringList enumNames(const SceneSettingKey &k)
{
    return QString::fromLatin1(k.enums).split(u' ', Qt::SkipEmptyParts);
}

} // namespace

std::optional<quint32> sceneSettingCode(const SceneSettingKey &k, const QString &name)
{
    if (k.kind != SceneSettingKey::Coded || !k.enums)
        return std::nullopt;
    for (const QString &pair : QString::fromLatin1(k.enums).split(u' ', Qt::SkipEmptyParts)) {
        const qsizetype eq = pair.indexOf(u'=');
        if (eq > 0 && QStringView(pair).left(eq) == name)
            return quint32(pair.mid(eq + 1).toUInt(nullptr, 0));
    }
    return std::nullopt;
}

QString sceneSettingCodeName(const SceneSettingKey &k, quint32 code)
{
    if (k.kind != SceneSettingKey::Coded || !k.enums)
        return {};
    for (const QString &pair : QString::fromLatin1(k.enums).split(u' ', Qt::SkipEmptyParts)) {
        const qsizetype eq = pair.indexOf(u'=');
        if (eq > 0 && pair.mid(eq + 1).toUInt(nullptr, 0) == code)
            return pair.left(eq);
    }
    return {};
}

const SceneSettingKey *sceneSettingKeys(int *count)
{
    *count = int(std::size(kSceneSettings));
    return kSceneSettings;
}

const SceneSettingKey *findSceneSetting(const QString &prop)
{
    const QString p = prop == QLatin1String("GLOBALS*MASK_INVERT") ? prop.mid(8) : prop; // RK§2: the same setting
    for (const SceneSettingKey &k : kSceneSettings)
        if (p == QLatin1String(k.prop))
            return &k;
    return nullptr;
}

const SceneSettingKey *cameraSettingKeys(int *count)
{
    *count = int(std::size(kCameraSettings));
    return kCameraSettings;
}

const SceneSettingKey *findCameraSetting(const QString &prop)
{
    for (const SceneSettingKey &k : kCameraSettings)
        if (prop == QLatin1String(k.prop))
            return &k;
    return nullptr;
}

Element *cameraSettingElement(Element *camera, const SceneSettingKey &k)
{
    switch (k.where) {
    case SceneSettingKey::CameraElement: return kid(camera, quint16(k.id));
    case SceneSettingKey::CameraTable: return tableValue(kid(tableValue(camera, 2), 0x202F), k.id);
    default: return nullptr;
    }
}

Element *sceneSettingElement(Element *doc, const SceneSettingKey &k)
{
    Element *g = kid(kid(doc, 0x06B0), 0x06B0);
    switch (k.where) {
    case SceneSettingKey::Globals: return kid(g, quint16(k.id));
    case SceneSettingKey::GlobalsTable: return tableValue(g, k.id);
    case SceneSettingKey::PostTable: return tableValue(kid(tableValue(g, 13), 0x202E), k.id);
    case SceneSettingKey::DocumentTable: return tableValue(doc, k.id);
    case SceneSettingKey::CameraElement:
    case SceneSettingKey::CameraTable: return nullptr; // cameraSettingElement()
    }
    return nullptr;
}

const Element *sceneSettingElement(const Element *doc, const SceneSettingKey &k)
{
    return sceneSettingElement(const_cast<Element *>(doc), k);
}

std::optional<std::array<double, 3>> readSceneSetting(const Element *el, const SceneSettingKey &k)
{
    if (!el || !el->children.empty() || el->hasBlob)
        return std::nullopt;
    const QByteArray p = el->payload();
    std::array<double, 3> v{};
    switch (k.kind) {
    case SceneSettingKey::U8:
        if (p.size() != 1)
            return std::nullopt;
        v[0] = quint8(p[0]);
        break;
    case SceneSettingKey::U32:
    case SceneSettingKey::Enum:
    case SceneSettingKey::Layers:
    case SceneSettingKey::Coded:
        if (p.size() != 4)
            return std::nullopt;
        v[0] = readU32(p.constData());
        break;
    case SceneSettingKey::Bit16:
        if (p.size() != 2)
            return std::nullopt;
        v[0] = (readU16(p.constData()) & k.bit) ? 1 : 0;
        break;
    case SceneSettingKey::F32:
        if (p.size() != 4)
            return std::nullopt;
        v[0] = double(f32At(p)) * k.scale;
        break;
    case SceneSettingKey::F32x2:
        if (p.size() != 8)
            return std::nullopt;
        for (int i = 0; i < 2; ++i)
            v[size_t(i)] = double(f32At(p, 4 * i)) * k.scale;
        break;
    case SceneSettingKey::F32x3:
        if (p.size() != 12)
            return std::nullopt;
        for (int i = 0; i < 3; ++i)
            v[size_t(i)] = double(f32At(p, 4 * i)) * k.scale;
        break;
    }
    return v;
}

void writeSceneSetting(Element *el, const SceneSettingKey &k, const std::array<double, 3> &v)
{
    if (!el)
        return;
    const QByteArray old = el->payload();
    QByteArray p;
    switch (k.kind) {
    case SceneSettingKey::U8: p = QByteArray(1, char(quint8(v[0]))); break;
    case SceneSettingKey::U32:
    case SceneSettingKey::Enum:
    case SceneSettingKey::Layers:
    case SceneSettingKey::Coded: p = u32Bytes(quint32(qint64(v[0]))); break;
    case SceneSettingKey::Bit16: {
        if (old.size() != 2)
            return;
        quint16 bits = readU16(old.constData());
        bits = v[0] != 0 ? quint16(bits | k.bit) : quint16(bits & ~k.bit);
        p = QByteArray(2, '\0');
        p[0] = char(bits & 0xff);
        p[1] = char(bits >> 8);
        break;
    }
    case SceneSettingKey::F32:
        // Keep the stored float when the wire value is the one it reads as
        // (the scaled value need not round-trip through the division).
        if (old.size() == 4 && double(f32At(old)) * k.scale == v[0])
            return;
        p = f32Bytes(float(v[0] / k.scale));
        break;
    case SceneSettingKey::F32x2:
        for (int i = 0; i < 2; ++i)
            p += f32Bytes(float(v[size_t(i)] / k.scale));
        break;
    case SceneSettingKey::F32x3:
        for (int i = 0; i < 3; ++i)
            p += f32Bytes(float(v[size_t(i)] / k.scale));
        break;
    }
    if (p != old)
        el->setPayload(p);
}

QString layerSetText(quint32 bits)
{
    QStringList out;
    for (int i = 0; i < 8; ++i)
        if (bits & (1u << i))
            out << QString::number(i + 1);
    return out.join(u' ');
}

QString SceneSetting::text() const
{
    if (!key)
        return {};
    switch (key->kind) {
    case SceneSettingKey::U8:
    case SceneSettingKey::U32:
    case SceneSettingKey::Bit16: return QString::number(qint64(value[0]));
    case SceneSettingKey::Layers: return layerSetText(quint32(qint64(value[0])));
    case SceneSettingKey::Coded: {
        const QString n = sceneSettingCodeName(*key, quint32(qint64(value[0])));
        return n.isNull() ? QStringLiteral("-1") : n;
    }
    case SceneSettingKey::Enum: {
        const QStringList names = enumNames(*key);
        const qint64 i = qint64(value[0]);
        return i >= 0 && i < names.size() ? names[int(i)] : QString();
    }
    case SceneSettingKey::F32: return QString::number(value[0], 'g', 17);
    case SceneSettingKey::F32x2: return QStringLiteral("%1 %2").arg(value[0], 0, 'g', 17).arg(value[1], 0, 'g', 17);
    case SceneSettingKey::F32x3:
        return QStringLiteral("%1 %2 %3").arg(value[0], 0, 'g', 17).arg(value[1], 0, 'g', 17).arg(value[2], 0, 'g', 17);
    }
    return {};
}

const SceneSetting *SceneCamera::setting(const QString &prop) const
{
    const SceneSettingKey *k = findCameraSetting(prop);
    for (const SceneSetting &s : settings)
        if (s.key == k)
            return &s;
    return nullptr;
}

const SceneSetting *SceneGlobals::setting(const QString &prop) const
{
    const SceneSettingKey *k = findSceneSetting(prop);
    for (const SceneSetting &s : settings)
        if (s.key == k)
            return &s;
    return nullptr;
}

} // namespace obc::codec
