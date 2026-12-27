// NC§17: channels and keys (animation-commands.md A§4, §5, §8), created from
// the channel and key templates of the parts scene (NR§7.2).
#include "Catalog.h"
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "Props.h"
#include "Stage.h"
#include "Templates.h"

#include "codec/LiveChannels.h"
#include "codec/SceneData.h"
#include "render/Animation.h"

#include <cmath>

namespace obc::native {

using namespace el;
using stage::ChannelRef;
using stage::DirNode;

int stageRowOf(Runtime &rt, Scene &s, Handle h);

namespace {

struct ChannelKind {
    quint32 classId;
    quint16 body;     // class element
    quint16 key;      // key element
    const char *name; // channel name
    const char *property;
};

// The channel of a property (A§4.3).
std::optional<ChannelKind> kindFor(const QString &owner, const QString &prop, const QString &actor = {})
{
    const QString p = prop.toUpper();
    if (actor.startsWith(QLatin1String("CAMERA"))) {
        // A§4.3: Pos and Float (class 14 as the engine stores camera floats, vs2).
        if (p == QLatin1String("POSITION"))
            return ChannelKind{5, 0x02B2, 0x05C4, "Position", "POSITION"};
        if (p == QLatin1String("PAN"))
            return ChannelKind{14, 0x02A9, 0x05B9, "Pan", "PAN"};
        if (p == QLatin1String("TILT"))
            return ChannelKind{14, 0x02A9, 0x05B9, "Tilt", "TILT"};
        if (p == QLatin1String("TWIST"))
            return ChannelKind{14, 0x02A9, 0x05B9, "Twist", "TWIST"};
        if (p == QLatin1String("ZOOM"))
            return ChannelKind{14, 0x02A9, 0x05B9, "Zoom", "ZOOM"};
        return std::nullopt;
    }
    if (stage::mediaActorChannel(actor)) {
        // A Live / Clip channel (CL§4.1): the DVE floats, Priority, and the Clip channel `ID`.
        bool clip = false;
        stage::mediaActorChannel(actor, &clip);
        if (clip && p == QLatin1String("ID"))
            return ChannelKind{codec::ClipChannelClass, 0x02BF, 0x05C9, "Clip", "ID"};
        if (const stage::MediaAnimProp *m = stage::mediaAnimProp(p); m && p == QLatin1String(m->property))
            return m->integer ? ChannelKind{2, 0x02AC, 0x05BD, m->name, m->property} : ChannelKind{1, 0x02A9, 0x05B9, m->name, m->property};
        return std::nullopt;
    }
    if (actor.startsWith(QLatin1String("LIGHT"))) {
        // The classic light colour (a Material channel) and currentCamera: class
        // layouts not captured [I: N-Q11]; position only.
        if (p == QLatin1String("POSITION"))
            return ChannelKind{5, 0x02B2, 0x05C4, "Position", "POSITION"};
        return std::nullopt;
    }
    if (!actor.isEmpty())
        return std::nullopt;
    if (owner == QLatin1String("TRANSFORMATION")) {
        if (p == QLatin1String("POSITION"))
            return ChannelKind{5, 0x02B2, 0x05C4, "Position", "POSITION"};
        if (p == QLatin1String("ROTATION"))
            return ChannelKind{6, 0x02BC, 0x05C2, "Rotation", "ROTATION"};
        if (p == QLatin1String("SCALING"))
            return ChannelKind{7, 0x02C7, 0x05C3, "Scaling", "SCALING"};
    } else if (owner.isEmpty()) {
        if (p == QLatin1String("ACTIVE"))
            return ChannelKind{3, 0x02D0, 0x05B3, "Active", "ACTIVE"};
    } else if (owner == QLatin1String("ALPHA")) {
        if (p == QLatin1String("ALPHA"))
            return ChannelKind{17, 0x02A9, 0x05B9, "Alpha", "ALPHA"};
    } else if (owner == QLatin1String("TEXTURE")) {
        // One float per axis, as stored (S§12.3).
        if (p == QLatin1String("POSITION*X"))
            return ChannelKind{1, 0x02A9, 0x05B9, "PositionX", "POSITION*X"};
        if (p == QLatin1String("POSITION*Y"))
            return ChannelKind{1, 0x02A9, 0x05B9, "PositionY", "POSITION*Y"};
    }
    return std::nullopt;
}

const Element *templateChannel(Runtime &rt, const char *container, std::initializer_list<quint16> listPath)
{
    const Element *c = rt.templates().partsContainer(QStringLiteral("parts_v4"), QString::fromLatin1(container));
    const Element *l = path(c, listPath);
    if (!l)
        return nullptr;
    for (const Element &e : l->children)
        if (e.id == 0x02A0)
            return &e;
    return nullptr;
}

// A new, empty channel element of `kind` (NR§7.2): the parts templates for
// position and float channels; other classes are the float template with
// their class element and key ids [I].
Element newChannel(Runtime &rt, const ChannelKind &kind, const QString &name, const QString &property, const QString &dirPath)
{
    Element ch;
    if (kind.classId == 5) {
        if (const Element *t = templateChannel(rt, "rect", {0x07B0, 0x07B0, 0x0223}))
            ch = *t;
    } else if (kind.classId == 1) {
        const Element *c = rt.templates().partsContainer(QStringLiteral("parts_v4"), QStringLiteral("rect"));
        if (const Element *l = path(c, {0x030D, 0x030D, 0x0581, 0x0500, 0x0524, 0x0223}))
            for (const Element &e : l->children)
                if (e.id == 0x02A0)
                    ch = e;
    } else if (const Element *t = templateChannel(rt, "builtins", {0x0302, 0x0220, 0x0223})) {
        ch = *t;
    }
    ch.setPayload(u32Bytes(kind.classId));
    Element *body = stage::channelBody(&ch);
    if (body) {
        body->id = kind.body;
        setString(kid(body, 0x02B1), name);
        setString(kid(body, 0x02A3), property);
        if (Element *keys = kid(body, 0x02AE)) {
            keys->children.clear();
            keys->parts.clear();
            keys->setPayload(u32Bytes(0));
        }
        if (Element *pathEl = path(body, {0x0613, 0x0001})) {
            if (Element *pts = kid(pathEl, 0x061F)) {
                pts->children.clear();
                pts->parts.clear();
            }
            setU32(kid(pathEl, 0x063E), 0);
        }
        for (quint16 f : {0x02BA, 0x02B6, 0x02B8, 0x02B4, 0x02C8, 0x02C9})
            setU8(kid(body, f), 0);
        setU32(kid(body, 0x02B9), 1);
        setU32(kid(body, 0x02B5), 1);
    }
    if (kind.classId == 29 && body) // a plugin button (TL§1.5): no value range [I]
        for (quint16 id : {0x02AB, 0x02B0, 0x02AA, 0x02AF})
            removeChildren(body, id);
    if (kind.classId == 2 && body) {
        // An Integer channel (s02, a script's INT parameter): the range as
        // integers, 02AD 02AB 02D3 <min> 02AA 02D2 <max>, instead of the
        // float channel's 02AB 02B0 02AA 02AF.
        for (quint16 id : {0x02AB, 0x02B0, 0x02AA, 0x02AF, 0x02AD, 0x02D3, 0x02D2})
            removeChildren(body, id);
        body->appendChild(Element::leaf(0x02AD, QByteArray(1, '\x01')));
        body->appendChild(Element::leaf(0x02AB, QByteArray(1, '\x01')));
        body->appendChild(Element::leaf(0x02D3, u32Bytes(0)));
        body->appendChild(Element::leaf(0x02AA, QByteArray(1, '\x01')));
        body->appendChild(Element::leaf(0x02D2, u32Bytes(0)));
    }
    setString(kid(&ch, 0x02C0), dirPath);
    return ch;
}

// A channel of a Live / Clip channel's record (CL§4.4 [V obc_cl_d]): built field by field.
Element mediaChannelElement(quint32 cls, quint16 bodyId, const QString &name, const QString &property, const QString &dirPath)
{
    Element body(bodyId);
    auto u8 = [&](quint16 id, int v) { body.appendChild(Element::leaf(id, QByteArray(1, char(v)))); };
    auto u32 = [&](quint16 id, quint32 v) { body.appendChild(Element::leaf(id, u32Bytes(v))); };
    body.appendChild(Element::leaf(0x02B1, stringBytes(name)));
    u32(0x02DF, 0);
    body.appendChild(Element::leaf(0x02A3, stringBytes(property)));
    u32(0x02D5, 0);
    for (quint16 id : {0x02BA, 0x02B6, 0x02B8, 0x02B4})
        u8(id, 0);
    u32(0x02B9, 1);
    u32(0x02B5, 1);
    u8(0x02C8, 0);
    u8(0x02C9, 0);
    u32(0x02AE, 0);
    u32(0x02A6, 0xFFFFFFFFu);
    u32(0x02D7, 0);
    u32(0x02D8, 0);
    u32(0x02DA, 0);
    if (cls == 1) {
        u8(0x02AB, 0);
        u32(0x02B0, 0);
        u8(0x02AA, 0);
        u32(0x02AF, 0);
    } else if (cls == 2) {
        u8(0x02AD, 0); // [I]: no range (Priority)
        u8(0x02AB, 0);
        u32(0x02D3, 0);
        u8(0x02AA, 0);
        u32(0x02D2, 0);
    }
    Element ch = Element::leaf(0x02A0, u32Bytes(cls));
    ch.appendChild(std::move(body));
    ch.appendChild(Element::leaf(0x02C0, stringBytes(dirPath)));
    return ch;
}

// The 02A4 02A5 02A1 trio after the first channel of a list only (S§12.3, CL§4.4 [V]).
void normalizeTrios(Element *list)
{
    bool firstSeen = false;
    for (Element &ch : list->children) {
        if (ch.id != 0x02A0)
            continue;
        const bool has = ch.child(0x02A4) != nullptr;
        if (!firstSeen && !has) {
            ch.appendChild(Element::leaf(0x02A4, QByteArray(8, '\0')));
            ch.appendChild(Element::leaf(0x02A5, QByteArray(1, '\1')));
            ch.appendChild(Element::leaf(0x02A1, QByteArray(1, '\1')));
        } else if (firstSeen && has) {
            for (quint16 id : {0x02A4, 0x02A5, 0x02A1})
                removeChildren(&ch, id);
        }
        firstSeen = true;
    }
}

// A key element for a channel (templates: the parts position / alpha keys).
Element newKey(Runtime &rt, quint32 classId, quint16 keyId)
{
    Element k;
    if (classId == 5) {
        if (const Element *t = templateChannel(rt, "rect", {0x07B0, 0x07B0, 0x0223}))
            if (const Element *keys = kid(stage::channelBody(const_cast<Element *>(t)), 0x02AE); keys && !keys->children.empty())
                k = keys->children.front();
    } else if (const Element *t = templateChannel(rt, "builtins", {0x0302, 0x0220, 0x0223})) {
        if (const Element *keys = kid(stage::channelBody(const_cast<Element *>(t)), 0x02AE); keys && !keys->children.empty())
            k = keys->children.front();
    }
    k.id = keyId;
    setString(kid(&k, 0x05BF), QString());
    if (Element *h = path(&k, {0x0240, 0x0240})) {
        setF32(kid(h, 0x0241), 0);
        setF32(kid(h, 0x0243), 0.3f);
        setU32(kid(h, 0x0242), 0);
        setF32(kid(h, 0x0245), classId == 5 ? -0.0f : 0.0f);
        setF32(kid(h, 0x0247), 0.3f);
        setU32(kid(h, 0x0246), 0);
        setU32(kid(h, 0x0244), 0);
    }
    if (classId == 6 || classId == 7) {
        // Vector keys: the value boxed, one handle per curve (S§12.4).
        Element *v = kid(&k, 0x05C7);
        if (v) {
            Element box(0x05C7);
            Element one(0x0001);
            one.appendChild(Element::leaf(0x0670, f32Bytes({0, 0, 0})));
            box.appendChild(std::move(one));
            *v = std::move(box);
        }
        Element *h = kid(&k, 0x0240);
        if (h) {
            const Element handle = kid(h, 0x0240) ? *kid(h, 0x0240) : *h; // <05BA <0240 fields>> (S§12.4)
            const int at = k.childIndex(0x0240);
            k.removeChild(at);
            for (quint16 id : {0x05BA, 0x05BB, 0x05BC}) {
                Element w(id);
                w.appendChild(handle);
                k.appendChild(std::move(w));
            }
        }
        if (classId == 7)
            k.appendChild(Element::leaf(0x0681, u32Bytes(0)));
    }
    return k;
}

} // namespace

// FBX import (CmdFbxImport.cpp): an empty channel element and a float key from the templates.
Element importChannelElement(Runtime &rt, quint32 classId, quint16 body, const QString &name, const QString &property, const QString &dirPath)
{
    return newChannel(rt, ChannelKind{classId, body, 0, nullptr, nullptr}, name, property, dirPath);
}

Element importKeyElement(Runtime &rt, quint32 classId, quint16 keyId)
{
    return newKey(rt, classId, keyId);
}

namespace {

// A field `id` of a channel body set to `payload` (its children dropped), added after `after`
// when missing.
Element *putField(Element *b, quint16 id, const QByteArray &payload, quint16 after)
{
    if (Element *x = kid(b, id)) {
        x->setPayload(payload);
        x->children.clear();
        x->parts.clear();
        x->setPayload(payload);
        return x;
    }
    const int at = b->childIndex(after);
    if (at >= 0 && at + 1 < int(b->children.size()))
        b->insertChild(b->partOfChild(at + 1), Element::leaf(id, payload));
    else
        b->appendChild(Element::leaf(id, payload));
    return kid(b, id);
}

} // namespace

Element *splitFields(Element *body, int axes)
{
    putField(body, 0x02A6, u32Bytes(0xFFFFFFFF), 0x02AE);
    putField(body, 0x02D7, u32Bytes(1), 0x02A6);
    QByteArray counts = u32Bytes(quint32(axes));
    for (int a = 0; a < axes; ++a)
        counts += u32Bytes(1);
    return putField(body, 0x02D8, counts, 0x02D7);
}

Element splitAxisElement(Runtime &rt, const QString &name, const QString &dirPath, bool colour)
{
    Element axisChannel = importChannelElement(rt, 1, 0x02A9, name, name, dirPath);
    Element axis = *stage::channelBody(&axisChannel);
    putField(&axis, 0x02A6, u32Bytes(0xFFFFFFFF), 0x02AE);
    putField(&axis, 0x02D7, u32Bytes(2), 0x02A6);
    putField(&axis, 0x02D8, u32Bytes(0), 0x02D7);
    if (colour) {
        putField(&axis, 0x02AB, QByteArray(1, '\1'), 0x02D8);
        putField(&axis, 0x02B0, f32Bytes({0.0f}), 0x02AB);
        putField(&axis, 0x02AA, QByteArray(1, '\1'), 0x02B0);
        putField(&axis, 0x02AF, f32Bytes({1.0f}), 0x02AA);
    } else {
        for (quint16 id : {quint16(0x02AB), quint16(0x02B0), quint16(0x02AA), quint16(0x02AF)})
            removeChildren(&axis, id);
    }
    return axis;
}

namespace {

// The handle of one curve of a vector or colour key (S§12.4). Keys created by OBC before
// 0.1.4 nest it once more.
Element *curveHandle(Element *key, quint16 id)
{
    Element *h = path(key, {id, 0x0240});
    Element *inner = kid(h, 0x0240);
    return inner ? inner : h;
}

Element *pathPoints(Element *ch)
{
    return path(stage::channelBody(ch), {0x0613, 0x0001, 0x061F});
}

// A path handle on top of the default tangent [I]: weight 50 % keeps its length, and the angle
// tilts it towards world +Y (+X on a vertical tangent). Neutral handles keep the bits.
render::Vec3d pathTangent(const render::Vec3d &t, double bias, double weight)
{
    const double len = std::sqrt(dot(t, t));
    if (len <= 0 || (bias == 0 && weight == 0.5))
        return t;
    const render::Vec3d dir = t / len;
    const render::Vec3d ref = std::abs(dir.y) > 0.99 ? render::Vec3d{1, 0, 0} : render::Vec3d{0, 1, 0};
    render::Vec3d up = ref - dir * dot(ref, dir);
    up = up / std::sqrt(dot(up, up));
    const double b = bias * M_PI / 180;
    return (dir * std::cos(b) + up * std::sin(b)) * (len * weight / 0.5);
}

// Position channels: distances, tangents and indices as the engine keeps them
// (A§5.3, RA§3; the default tangent rule is R-A4 [I]: chord / (2·1.3)).
void relayoutPath(Element *ch)
{
    Element *pts = pathPoints(ch);
    const QList<Element *> ks = stage::keys(ch);
    if (!pts)
        return;
    const int n = int(ks.size());
    QList<render::Vec3d> p;
    for (Element &pt : pts->children) {
        const auto v = getVec(kid(&pt, 0x0615), 3);
        p.append({v[0], v[1], v[2]});
    }
    while (p.size() < n)
        p.append(p.isEmpty() ? render::Vec3d{} : p.last());
    QList<double> cum{0};
    for (int i = 1; i < n; ++i) {
        const render::Vec3d d = p[i] - p[i - 1];
        cum.append(cum.last() + std::sqrt(dot(d, d)));
    }
    const double total = cum.isEmpty() ? 0 : cum.last();
    constexpr double c = 2 * 1.30;
    for (int i = 0; i < n && i < int(pts->children.size()); ++i) {
        Element *pt = &pts->children[size_t(i)];
        // The engine's signs of zero (parts_v4): a first key's left tangent is
        // (0, −0, −0), a last key's right tangent (0, 0, 0); the right tangent is
        // −(P_i − P_{i+1}) / c, the left (P_i − P_{i−1}) / c.
        render::Vec3d tl{0, -0.0, -0.0}, tr{0, 0, 0};
        if (n > 1) {
            if (i > 0)
                tl = i == n - 1 ? (p[i] - p[i - 1]) / c : (p[i + 1] - p[i - 1]) / (2 * c);
            if (i < n - 1)
                tr = i == 0 ? -((p[i] - p[i + 1]) / c) : (p[i + 1] - p[i - 1]) / (2 * c);
        }
        tl = pathTangent(tl, -getF64(kid(pt, 0x0616)), getF64(kid(pt, 0x0618), 0.5));
        tr = pathTangent(tr, getF64(kid(pt, 0x0617)), getF64(kid(pt, 0x0619), 0.5));
        const float l[3] = {float(tl.x), float(tl.y), float(tl.z)};
        const float r[3] = {float(tr.x), float(tr.y), float(tr.z)};
        setVec(kid(pt, 0x0644), l, 3);
        setVec(kid(pt, 0x0645), r, 3);
        setU32(kid(pt, 0x063F), quint32(i));
        setU32(kid(ks[i], 0x05C8), quint32(i));
        setF32(kid(ks[i], 0x05C7), total > 0 ? float(100.0 * cum[i] / total) : (i == 0 ? 0.0f : 100.0f));
    }
    setU32(path(stage::channelBody(ch), {0x0613, 0x0001, 0x063E}), quint32(n));
}

Element newPathPoint(Runtime &rt)
{
    if (const Element *t = templateChannel(rt, "rect", {0x07B0, 0x07B0, 0x0223}))
        if (const Element *pts = path(stage::channelBody(const_cast<Element *>(t)), {0x0613, 0x0001, 0x061F}); pts && !pts->children.empty())
            return pts->children.front();
    return Element(0x0614);
}

QString modeName(quint32 m, bool right)
{
    if (m == 1)
        return QStringLiteral("LINEAR");
    if (m == 2 && right)
        return QStringLiteral("JUMP");
    return QStringLiteral("SMOOTH");
}

// Weights read back in percent; the engine's untouched defaults print as
// 30.000004 / 50.000004 (V:06).
QString weightText(float w)
{
    if (w == 0.3f)
        return QStringLiteral("30.000004");
    if (w == 0.5f)
        return QStringLiteral("50.000004");
    return fmt::shortFloat(w * 100.0f);
}

// The bias on the wire is an angle in degrees; the file holds radians (S§12.4.1, FX§8.3 [V]).
constexpr float kRadToDeg = 57.29577951308232f;
QString biasText(float stored)
{
    return fmt::shortFloat(stored * kRadToDeg);
}

QString handleData(Element *h)
{
    static const QStringList locks{QStringLiteral("LOCKED"), QStringLiteral("SINGLE"), QStringLiteral("MIRROR")};
    const quint32 lock = getU32(kid(h, 0x0244));
    return QStringLiteral("%1  %2 %3  %4  %5 %6  %7")
        .arg(modeName(getU32(kid(h, 0x0242)), false), biasText(getF32(kid(h, 0x0241))), weightText(getF32(kid(h, 0x0243), 0.3f)),
             modeName(getU32(kid(h, 0x0246)), true), biasText(getF32(kid(h, 0x0245))), weightText(getF32(kid(h, 0x0247), 0.3f)),
             lock < 3 ? locks[int(lock)] : QStringLiteral("LOCKED"));
}

void applyPreset(Element *h, const QString &preset)
{
    if (!h)
        return;
    if (preset == QLatin1String("LINEAR_LINEAR")) {
        setU32(kid(h, 0x0242), 1);
        setU32(kid(h, 0x0246), 1);
        setF32(kid(h, 0x0241), 0);
        setF32(kid(h, 0x0245), -0.0f);
        setU32(kid(h, 0x0244), 0);
    } else if (preset == QLatin1String("SMOOTH_LINEAR") || preset == QLatin1String("LINEAR_SMOOTH")) {
        const bool sl = preset == QLatin1String("SMOOTH_LINEAR");
        setU32(kid(h, 0x0242), sl ? 0 : 1);
        setU32(kid(h, 0x0246), sl ? 1 : 0);
        setF32(kid(h, 0x0241), 0);
        setF32(kid(h, 0x0245), 0);
        setU32(kid(h, 0x0244), 1);
    } else { // SMOOTH_SMOOTH, TANGENTIAL [I: the engine computes the tangent]
        setU32(kid(h, 0x0242), 0);
        setU32(kid(h, 0x0246), 0);
        setF32(kid(h, 0x0241), 0);
        setF32(kid(h, 0x0245), -0.0f);
        setF32(kid(h, 0x0243), 0.3f);
        setF32(kid(h, 0x0247), 0.3f);
        setU32(kid(h, 0x0244), 0);
    }
}

double fieldMin(Element *ch)
{
    return getF32(kid(stage::channelBody(ch), 0x02B0), 0);
}
double fieldMax(Element *ch)
{
    return getF32(kid(stage::channelBody(ch), 0x02AF), 0);
}

} // namespace

// The direction of a plugin button's key (05C1: 05D0 1 NORMAL, 2 REVERSE, 0 BOTH; TL§1.5).
static QString buttonKeyDirection(const Element *key)
{
    const quint32 d = getU32(kid(const_cast<Element *>(key), 0x05D0));
    return d == 1 ? QStringLiteral("NORMAL") : d == 2 ? QStringLiteral("REVERSE") : QStringLiteral("BOTH");
}

QString channelClassOf(Runtime &rt, Handle ch)
{
    const ChannelRef r = stage::findChannel(rt, ch, false);
    return r.valid() ? stage::channelClassName(r.channel) : QStringLiteral("CChannelFloat");
}

QString keyClassOf(Runtime &rt, Handle key)
{
    const HandleRef *ref = rt.ref(key);
    if (!ref)
        return QStringLiteral("CKeyframeFloat");
    const ChannelRef r = stage::findChannel(rt, ref->slot.toLongLong(), false);
    return r.valid() ? stage::keyClassName(r.channel) : QStringLiteral("CKeyframeFloat");
}

// The current value of the property a channel animates, as a key value.
static QList<double> currentValue(Runtime &rt, Container &k, const QString &owner, Element *ch)
{
    Element *c = const_cast<Element *>(&k.get().el);
    const quint32 cls = stage::channelClassId(ch);
    if (stage::mediaActorChannel(k.actor)) {
        // A Live / Clip channel's record field (CL§4.1).
        Scene *s = rt.scene(k.scene);
        Element *rec = s ? rt.actorElement(*s, k.actor) : nullptr;
        if (const stage::MediaAnimProp *m = stage::mediaAnimProp(getString(kid(stage::channelBody(ch), 0x02A3))))
            return {m->integer ? double(qint32(getU32(kid(rec, m->field)))) : double(getF32(kid(rec, m->field), m->def))};
        return {0};
    }
    if (owner == QLatin1String("TRANSFORMATION")) {
        Element *t = model::transformation(c);
        Element *e = cls == 5 ? boxed(t, 0x0650, 0x0650) : cls == 6 ? boxed(t, 0x0670, 0x0670) : path(t, {0x0680, 0x0680, 0x0410});
        const auto v = getVec(e, 3, cls == 7 ? std::array<float, 4>{1, 1, 1, 0} : std::array<float, 4>{0, 0, 0, 0});
        return {v[0], v[1], v[2]};
    }
    if (owner == QLatin1String("ALPHA"))
        return {getF32(path(c, {0x0302, 0x0220, 0x0226}), 1) * 100.0};
    if (owner.isEmpty())
        return {double(getU8(kid(c, 0x0301), 1))};
    if (owner == QLatin1String("TEXTURE")) {
        const auto x = getVec(path(c, {0x0322, 0x0770, 0x077A}), 2);
        return {x[getString(kid(stage::channelBody(ch), 0x02A3)).endsWith(QLatin1String("*Y")) ? 1 : 0]};
    }
    if (owner == QLatin1String("SCRIPT"))
        return {rt.scripts ? rt.scripts->parameter(k, getString(kid(stage::channelBody(ch), 0x02A3))).value : 0.0};
    if (owner == QLatin1String("MATERIAL_DEFINITION") && (cls == 37 || cls == 38)) {
        // FX§8.2: BASE_COLOR (PBR key 11), EMISSIVE_COLOR (key 12) as r g b a.
        const QString prop = getString(kid(stage::channelBody(ch), 0x02A3)).toUpper();
        const quint32 key = prop == QLatin1String("BASE_COLOR") ? 11 : prop == QLatin1String("EMISSIVE_COLOR") ? 12 : 0;
        Element *md = kid(tableValue(c, 1), 0x0600);
        const auto x = getVec(key ? path(tableValue(md, key), {0x0001, 0x0410}) : nullptr, 4, {0, 0, 0, 1});
        return {x[0], x[1], x[2], x[3]};
    }
    Element *inst = owner == QLatin1String("GEOM") ? model::geometryPlugin(c)
                    : owner == QLatin1String("SHADER") ? path(c, {0x0335, 0x0A80}) : model::functionItem(c, owner.mid(9));
    const QString name = getString(kid(stage::channelBody(ch), 0x02A3));
    if (Element *block = kid(inst, 0x0624))
        for (size_t i = 0; i + 2 < block->children.size(); ++i)
            if (block->children[i].id == 0x062E && getString(&block->children[i]) == name) {
                const Element &val = block->children[i + 2];
                if (val.id == 0x062A)
                    return {getF32(&val)};
                if (val.id == 0x062D)
                    return {double(qint32(getU32(&val)))};
                if (val.id == 0x0625)
                    return {double(getU8(&val))};
            }
    return {0};
}

// Adds a key at `t` with `value` (empty = the property's current value);
// an existing key at the same time is replaced when `replace` (A§5.1).
Handle Commands::addKey(Container &k, const QString &owner, Handle chHandle, double t, QList<double> value, bool replace)
{
    ChannelRef r = stage::findChannel(m_rt, chHandle, true);
    if (!r.valid())
        return 0;
    if (value.isEmpty()) {
        value = currentValue(m_rt, k, owner, r.top());
        if (r.isSub())
            value = {value.value(r.sub)};
    }
    if (!r.isSub() && !r.id->subs.isEmpty()) {
        // A split channel (S§12.3) keeps no keys of its own: one key per axis, with that
        // axis' value, replacing a key at the same time [I]. The reply names the first.
        const QList<Handle> subs = [&] {
            QList<Handle> out;
            for (const ChannelId &sub : r.id->subs)
                out.append(sub.handle);
            return out;
        }();
        Handle firstKey = 0;
        for (int j = 0; j < subs.size(); ++j) {
            const Handle h = addKey(k, owner, subs[j], t, {value.value(j, value.isEmpty() ? 0.0 : value.last())}, true);
            if (!firstKey)
                firstKey = h;
        }
        return firstKey;
    }
    Scene *s = m_rt.scene(k.scene);
    const quint32 cls = stage::channelClassId(r.channel);
    Element *keys = stage::keyList(r.channel);
    if (!keys)
        return 0;
    QList<Handle> &ids = r.id->keys;
    int pos = 0;
    for (Element &e : keys->children) {
        if (replace && std::abs(stage::keyTime(&e) - t) < 1e-9) {
            m_rt.release(ids.value(pos));
            keys->removeChild(pos);
            ids.removeAt(pos);
            if (Element *pts = pathPoints(r.channel); pts && pos < int(pts->children.size()))
                pts->removeChild(pos);
            break;
        }
        if (stage::keyTime(&e) > t)
            break;
        ++pos;
    }
    pos = 0;
    for (Element &e : keys->children) {
        if (stage::keyTime(&e) > t)
            break;
        ++pos;
    }
    if (cls == codec::ClipChannelClass) {
        // A clip key (CL§4.2): an empty key of 3 s, black after its end; the time as the
        // engine keeps it (f32, CL§4.4).
        codec::ClipKey ck;
        ck.time = double(float(t));
        ck.u05CF = 3;
        Element key = codec::newClipKeyElement(ck);
        if (pos < int(keys->children.size()))
            keys->insertChild(keys->partOfChild(pos), std::move(key));
        else
            keys->appendChild(std::move(key));
        setU32(keys, quint32(keys->children.size()));
        const Handle h = m_rt.allocate(Obj::Keyframe, k.scene, k.handle, QString::number(chHandle));
        ids.insert(pos, h);
        m_rt.containerChanged(k);
        if (s) {
            // The director's length is taken now and kept while keys are edited (CL-Q8 [V]: 3 after a
            // key whose clip later made it 2 s long).
            const QString dirPath = stage::channelDirector(r.top());
            stage::touchLength(*s, dirPath);
            const QList<DirNode> tree = stage::directors(*s);
            for (const DirNode &d : tree)
                if (d.depth > 0)
                    stage::directorLength(m_rt, *s, d);
        }
        return h;
    }
    if (cls == 29) {
        // A plugin button's key (TL§1.5, S§12.3): name, time, direction (0 BOTH by hand [V]).
        Element key(0x05C1);
        key.appendChild(Element::leaf(0x05BF, stringBytes(QString())));
        key.appendChild(Element::leaf(0x05C6, QByteArray(reinterpret_cast<const char *>(&t), sizeof(double))));
        key.appendChild(Element::leaf(0x05D0, u32Bytes(0)));
        if (pos < int(keys->children.size()))
            keys->insertChild(keys->partOfChild(pos), std::move(key));
        else
            keys->appendChild(std::move(key));
        setU32(keys, quint32(keys->children.size()));
        const Handle h = m_rt.allocate(Obj::Keyframe, k.scene, k.handle, QString::number(chHandle));
        ids.insert(pos, h);
        m_rt.containerChanged(k);
        if (s)
            stage::touchLength(*s, stage::channelDirector(r.top()));
        return h;
    }
    const quint16 keyId = cls == 5 ? 0x05C4 : cls == 6 ? 0x05C2 : cls == 7 ? 0x05C3 : cls == 3 ? 0x05B3 : cls == 2 ? 0x05BD : 0x05B9;
    Element key = newKey(m_rt, cls, keyId);
    setF64(kid(&key, 0x05C6), t);
    if (cls == 6 || cls == 7) {
        while (value.size() < 3)
            value.append(value.isEmpty() ? (cls == 7 ? 1 : 0) : value.last());
        const float f[3] = {float(value[0]), float(value[1]), float(value[2])};
        setVec(path(&key, {0x05C7, 0x0001, 0x0670}), f, 3);
    } else if (cls == 3) {
        if (Element *v = kid(&key, 0x05C7))
            *v = Element::leaf(0x05C7, QByteArray(1, char(value.value(0) != 0)));
    } else if (cls == 2) {
        // An Integer key: the value, no Bezier handles (s02).
        if (Element *v = kid(&key, 0x05C7))
            *v = Element::leaf(0x05C7, u32Bytes(quint32(qint32(std::lround(value.value(0))))));
        removeChildren(&key, 0x0240);
    } else if (cls != 5) {
        setF32(kid(&key, 0x05C7), float(value.value(0)));
    }
    if (pos < int(keys->children.size()))
        keys->insertChild(keys->partOfChild(pos), std::move(key));
    else
        keys->appendChild(std::move(key));
    setU32(keys, quint32(keys->children.size()));
    if (cls == 5) {
        Element pt = newPathPoint(m_rt);
        while (value.size() < 3)
            value.append(0);
        const float f[3] = {float(value[0]), float(value[1]), float(value[2])};
        setVec(kid(&pt, 0x0615), f, 3);
        setString(kid(&pt, 0x05D1), QString());
        Element *pts = pathPoints(r.channel);
        if (pts) {
            if (pos < int(pts->children.size()))
                pts->insertChild(pts->partOfChild(pos), std::move(pt));
            else
                pts->appendChild(std::move(pt));
        }
        relayoutPath(r.channel);
    }
    const Handle h = m_rt.allocate(Obj::Keyframe, k.scene, k.handle, QString::number(chHandle));
    ids.insert(pos, h);
    model::syncTransformCopy(&k.mut().el);
    m_rt.containerChanged(k);
    if (s)
        stage::touchLength(*s, stage::channelDirector(r.top()));
    return h;
}

Handle Commands::createChannel(Container &k, const QString &owner, const ChannelSpec &spec, const QString &dirPath)
{
    if (owner == QLatin1String("SCRIPT") && !k.get().objects.contains(QStringLiteral("SCRIPT*INSTANCE"))) {
        // The script instance shows on the stage as a function plugin (c05).
        const Handle h = m_rt.allocate(Obj::Script, k.scene, k.handle, QStringLiteral("SCRIPT*INSTANCE"));
        k.mut().objects.insert(QStringLiteral("SCRIPT*INSTANCE"), h);
    }
    // The channels already there (a loaded scene's, moved ones) take their places in the stage
    // order before this one joins.
    if (Scene *js = m_rt.scene(k.scene))
        stage::channelsOf(m_rt, *js, QString());
    ContainerData &d = k.mut();
    Element *list = model::channelList(&d.el, owner, true);
    if (!list)
        return 0;
    ChannelKind kind{spec.classId, spec.body, 0, nullptr, nullptr};
    const bool media = stage::mediaActorChannel(k.actor) != 0;
    Element ch = media ? mediaChannelElement(spec.classId, spec.body, spec.name, spec.property, dirPath)
                       : newChannel(m_rt, kind, spec.name, spec.property, dirPath);
    if (spec.hasRange) {
        Element *b = stage::channelBody(&ch);
        if (spec.classId == 2) {
            setU32(kid(b, 0x02D3), quint32(qint32(spec.min)));
            setU32(kid(b, 0x02D2), quint32(qint32(spec.max)));
        } else {
            setF32(kid(b, 0x02B0), float(spec.min));
            setF32(kid(b, 0x02AF), float(spec.max));
        }
    }
    list->appendChild(std::move(ch));
    if (media)
        normalizeTrios(list);
    ChannelId id;
    id.handle = m_rt.allocate(Obj::Channel, k.scene, k.handle, owner);
    if (Scene *js = m_rt.scene(k.scene)) { // it joins its director now (stage order, VR§5.3)
        id.joined = ++js->joinSequence;
        id.joinedPath = dirPath;
    }
    d.channels[owner].append(id);
    setU32(list, quint32(d.channels[owner].size()));
    model::syncTransformCopy(&d.el);
    m_rt.containerChanged(k);
    if (Scene *s = m_rt.scene(k.scene)) {
        stage::touchLength(*s, dirPath);
        m_rt.structureChanged(*s);
    }
    if (owner == QLatin1String("SCRIPT") && m_rt.scripts)
        m_rt.scripts->channelCreated(k, spec.name);
    return id.handle;
}

// The channel spec for a name (CHANNEL_FORCED): known property channels or a
// plugin parameter by name (A§4.2 B).
std::optional<Commands::ChannelSpec> Commands::specForName(Container &k, QString &owner, const QString &name)
{
    ChannelSpec sp;
    if (stage::mediaActorChannel(k.actor)) {
        // CL§4.1: the find-or-create names (PosX … Priority, Clip).
        for (const char *p : {"ID", "POS_X", "POS_Y", "SIZE_X", "SIZE_Y", "CROP_LEFT", "CROP_RIGHT", "CROP_TOP", "CROP_BOTTOM", "CENTER_X", "CENTER_Y",
                              "ALPHA", "AUDIO_VOLUME", "PRIORITY"})
            if (auto kind = kindFor(QString(), QLatin1String(p), k.actor); kind && name == QLatin1String(kind->name))
                return ChannelSpec{kind->classId, kind->body, name, QString::fromLatin1(kind->property)};
        return std::nullopt;
    }
    if (!k.actor.isEmpty()) {
        for (const char *p : {"POSITION", "PAN", "TILT", "TWIST", "ZOOM"})
            if (auto kind = kindFor(QString(), QLatin1String(p), k.actor); kind && name == QLatin1String(kind->name))
                return ChannelSpec{kind->classId, kind->body, name, QString::fromLatin1(kind->property)};
        return std::nullopt;
    }
    if (owner.isEmpty() || owner == QLatin1String("TRANSFORMATION")) {
        for (const QString &p : {QStringLiteral("POSITION"), QStringLiteral("ROTATION"), QStringLiteral("SCALING")})
            if (auto kind = kindFor(QStringLiteral("TRANSFORMATION"), p); kind && name == QLatin1String(kind->name)) {
                owner = QStringLiteral("TRANSFORMATION");
                return ChannelSpec{kind->classId, kind->body, name, QString::fromLatin1(kind->property)};
            }
        if (name == QLatin1String("Active") && owner.isEmpty())
            return ChannelSpec{3, 0x02D0, name, QStringLiteral("ACTIVE")};
        return std::nullopt;
    }
    if (owner == QLatin1String("ALPHA")) {
        if (name == QLatin1String("Alpha"))
            return ChannelSpec{17, 0x02A9, name, QStringLiteral("ALPHA"), true, 0, 100};
        return std::nullopt;
    }
    if (owner == QLatin1String("SCRIPT")) {
        // A registered script parameter (VR§5.3): FLOAT, INT, BOOL channels.
        const ScriptHooks::ParameterInfo p = m_rt.scripts ? m_rt.scripts->parameter(k, name) : ScriptHooks::ParameterInfo{};
        if (p.kind == 1)
            return ChannelSpec{1, 0x02A9, name, name, true, p.min, p.max};
        if (p.kind == 2)
            return ChannelSpec{2, 0x02AC, name, name, true, p.min, p.max};
        if (p.kind == 3)
            return ChannelSpec{3, 0x02D0, name, name};
        return std::nullopt;
    }
    // Plugin parameters (GEOM, FUNCTION*<N>, SHADER, RENDERER_SHADER_PLUGIN: the V4 material's plugin, SKA§34.4).
    Element *c = const_cast<Element *>(&k.get().el);
    const bool renderer = owner == QLatin1String("RENDERER_SHADER_PLUGIN");
    const QString plugin = owner == QLatin1String("GEOM") ? model::geometryPluginName(c)
                           : owner == QLatin1String("SHADER") ? getString(path(c, {0x0335, 0x0A80, 0x0623}))
                           : renderer                          ? getString(kid(model::rendererShaderPlugin(c), 0x0623))
                                                               : owner.mid(9);
    const QString kindName = owner == QLatin1String("GEOM") ? QStringLiteral("GEOM")
                             : owner == QLatin1String("SHADER") ? QStringLiteral("SHADER")
                             : renderer                          ? QStringLiteral("RENDERER_SHADER")
                                                                 : QStringLiteral("FUNCTION");
    const PluginClass *cls = catalog().plugin(kindName, plugin);
    if (!cls)
        return std::nullopt;
    for (const ParamDescriptor &p : cls->params) {
        if (p.name != name)
            continue;
        if (p.type == QLatin1String("FLOAT") || p.type == QLatin1String("SLIDER_FLOAT"))
            return ChannelSpec{1, 0x02A9, name, name, true, p.min, p.max};
        if (p.type == QLatin1String("INT") || p.type == QLatin1String("RADIO"))
            return ChannelSpec{2, 0x02AC, name, name, true, p.min, p.max};
        if (p.type == QLatin1String("BOOL"))
            return ChannelSpec{3, 0x02D0, name, name};
        if (p.type == QLatin1String("PUSHBUTTON")) // keys that press the button (TL§1.5)
            return ChannelSpec{29, 0x02BB, name, name};
        return std::nullopt;
    }
    return std::nullopt;
}

Reply Commands::animationOf(Container &k, const QString &ownerIn, ParsedCommand &c, int first)
{
    Scene *s = m_rt.scene(k.scene);
    if (!s)
        return fail(why::notInitialized());
    QStringList steps = c.steps.mid(first);
    if (steps.value(0) == QLatin1String("ANIMATION"))
        steps.removeFirst();
    const QString &v = c.verb;
    QString owner = ownerIn;
    QList<DirNode> tree = stage::directors(s ? *s : *m_rt.scene(k.scene));

    if (steps.isEmpty() && v == QLatin1String("CREATE_ANIMATION_CHANNEL")) {
        const QString prop = c.args.value(0);
        auto kind = kindFor(owner, prop, k.actor);
        if (!kind && (owner == QLatin1String("GEOM") || owner == QLatin1String("SHADER") || owner.startsWith(QLatin1String("FUNCTION*")))) {
            // A plugin parameter by its name (Toggle's buttons, TL§1.2 [C]).
            QString o = owner;
            if (const auto sp = specForName(k, o, prop))
                kind = ChannelKind{sp->classId, sp->body, 0, nullptr, nullptr};
        }
        if (!kind)
            return fail(QStringLiteral("Invalid location: ") + prop);
        const QString dirName = c.args.value(1, QStringLiteral("Default"));
        const DirNode *d = stage::directorByName(tree, dirName);
        if (!d && c.args.size() < 2) {
            ParsedCommand add = ParsedCommand::parse(loc(s->handle) + QStringLiteral("*STAGE ADD Default"));
            stageObject(*s, add, 2); // the steps after STAGE
            tree = stage::directors(*s);
            d = stage::directorByName(tree, dirName);
        }
        if (!d)
            return fail(QStringLiteral("Invalid director name."));
        // A§4.2 hazard (kept): an existing channel of the property in that director is replaced.
        for (const ChannelRef &ch : stage::channelsOf(m_rt, *s, d->path))
            if (ch.container == &k && ch.owner == owner
                && getString(kid(stage::channelBody(ch.channel), 0x02A3)).compare(prop, Qt::CaseInsensitive) == 0) {
                removeChannel(k, ch.id->handle);
                break;
            }
        ChannelSpec sp{kind->classId, kind->body, kind->name ? QString::fromLatin1(kind->name) : prop, kind->property ? QString::fromLatin1(kind->property) : prop};
        if (!kind->name) {
            QString o = owner;
            if (const auto spec = specForName(k, o, prop))
                sp = *spec;
        }
        if (owner == QLatin1String("ALPHA")) {
            sp.hasRange = true;
            sp.max = 100;
        }
        return ok(loc(createChannel(k, owner, sp, d->path)));
    }
    if (steps.isEmpty() && v == QLatin1String("DELETE")) {
        // ST-29: every channel of the container in every director.
        ContainerData &d = k.mut();
        for (const QString &o : model::channelOwners(&d.el)) {
            for (const ChannelId &id : d.channels.value(o))
                m_rt.releaseChannel(id);
            d.channels.remove(o);
            if (Element *list = model::channelList(&d.el, o)) {
                for (int i = int(list->children.size()) - 1; i >= 0; --i)
                    if (list->children[size_t(i)].id == 0x02A0)
                        list->removeChild(i);
                setU32(list, 0);
            }
        }
        // Empty lists are dropped as the engine writes them only when animated (S§7).
        for (const QString &o : {QString(), QStringLiteral("TRANSFORMATION"), QStringLiteral("ALPHA"), QStringLiteral("GEOM")})
            if (Element *list = model::channelList(&d.el, o); list && list->children.empty()) {
                Element *parent = o.isEmpty() ? &d.el : o == QLatin1String("TRANSFORMATION") ? model::transformation(&d.el)
                                                     : o == QLatin1String("ALPHA") ? path(&d.el, {0x0302, 0x0220}) : model::geometryPlugin(&d.el);
                removeChildren(parent, 0x0223);
            }
        model::syncTransformCopy(&d.el);
        m_rt.containerChanged(k);
        stage::touchLength(*s, QString());
        m_rt.structureChanged(*s);
        return ok();
    }
    if (steps.value(0) == QLatin1String("OFFSET")) {
        const QString key = QStringLiteral("ANIMATION_OFFSET*") + loc(k.handle);
        if (v == QLatin1String("GET"))
            return ok(s->side.value(key, QStringLiteral("0")));
        if (v == QLatin1String("SET")) {
            s->side.insert(key, fmt::shortDouble(fmt::time(c.args.value(0), m_rt.fieldRate)));
            m_rt.touch(*s);
            return ok();
        }
    }
    if (steps.value(0) == QLatin1String("CHANNEL") || steps.value(0) == QLatin1String("CHANNEL_FORCED")) {
        const bool forced = steps.value(0) == QLatin1String("CHANNEL_FORCED");
        const QString spec = steps.value(1);
        if (!spec.startsWith(u'$'))
            return fail(why::invalidLocation());
        const QStringList parts = spec.mid(1).split(u'$');
        const QString name = parts.last();
        const QString dirName = parts.mid(0, parts.size() - 1).join(u'$');
        const DirNode *d = dirName.isEmpty() ? nullptr : stage::directorByName(tree, dirName);
        if (!dirName.isEmpty() && !d)
            return fail(QStringLiteral("Invalid director name."));
        Handle found = 0;
        for (const ChannelRef &ch : stage::channelsOf(m_rt, *s, d ? d->path : QString()))
            if (ch.container == &k && (owner.isEmpty() || ch.owner == owner || (owner.isEmpty() && ch.owner == QLatin1String("TRANSFORMATION")))
                && stage::channelName(ch.channel) == name) {
                found = ch.id->handle;
                break;
            }
        if (!found && ownerIn.isEmpty())
            for (const ChannelRef &ch : stage::channelsOf(m_rt, *s, d ? d->path : QString()))
                if (ch.container == &k && ch.owner == QLatin1String("TRANSFORMATION") && stage::channelName(ch.channel) == name) {
                    found = ch.id->handle;
                    break;
                }
        if (!found) {
            if (!forced)
                return fail(QStringLiteral("no channel: %1$%2").arg(dirName, name));
            QString o = owner;
            const auto sp = specForName(k, o, name);
            if (!sp)
                return fail(QStringLiteral("no channel named: ") + (dirName.isEmpty() ? name : dirName + u'$' + name)); // VSG§1.4
            if (!d)
                return fail(QStringLiteral("Invalid director name."));
            found = createChannel(k, o, *sp, d->path);
        }
        ParsedCommand cc = c;
        cc.steps = QStringList{loc(found)} + steps.mid(2);
        return channelObject(*s, k, found, cc, 1);
    }
    if (steps.value(0) == QLatin1String("KEY") && steps.size() >= 2)
        return namedKey(k, ownerIn, QString(), steps[1], c, steps.mid(2));
    if (steps.value(0) == QLatin1String("KEY"))
        return fail(why::notAvailable());
    if (steps.value(0) == QLatin1String("ANIM_CHANNELS"))
        return fail(why::notAvailable());
    return fail(why::invalidCommand(v));
}

// `#c*ANIMATION*KEY*$<name>*…` (PCT§3.3: the ControlKeyframe / DataKeyFrame target) and
// `#c*TRANSFORMATION*<group>*ANIMATION*KEY*$<name>*…` (PC2§4.2: a ControlContainer stop key): the
// first key of that name among the container's channels (of `owner`, else all; of the channel
// named `channel`, case-insensitive, if given), in order.
Reply Commands::namedKey(Container &k, const QString &owner, const QString &channel, const QString &key, ParsedCommand &c, const QStringList &rest)
{
    Scene *s = m_rt.scene(k.scene);
    if (!s)
        return fail(why::notInitialized());
    const QString name = key.startsWith(u'$') ? key.mid(1) : key;
    for (const ChannelRef &ch : stage::channelsOf(m_rt, *s, QString())) {
        if (ch.container != &k || (!owner.isEmpty() && ch.owner != owner)
            || (!channel.isEmpty() && stage::channelName(ch.channel).compare(channel, Qt::CaseInsensitive) != 0))
            continue;
        const QList<Element *> ks = stage::keys(ch.channel);
        for (int i = 0; i < ks.size(); ++i)
            if (getString(kid(ks[i], 0x05BF)) == name && i < ch.id->keys.size()) {
                const Handle chHandle = ch.id->handle, keyHandle = ch.id->keys[i];
                ParsedCommand kc = c;
                kc.steps = QStringList{loc(keyHandle)} + rest;
                return keyObject(*s, k, chHandle, keyHandle, kc, 1);
            }
    }
    return fail(why::invalidLocation());
}

void Commands::removeChannel(Container &k, Handle chHandle)
{
    ChannelRef r = stage::findChannel(m_rt, chHandle, true);
    if (!r.valid())
        return;
    ContainerData &d = k.mut();
    Element *list = model::channelList(&d.el, r.owner);
    int n = 0;
    for (int i = 0; list && i < int(list->children.size()); ++i)
        if (list->children[size_t(i)].id == 0x02A0 && n++ == r.index) {
            list->removeChild(i);
            break;
        }
    QList<ChannelId> &ids = d.channels[r.owner];
    m_rt.releaseChannel(ids[r.index]);
    ids.removeAt(r.index);
    if (list)
        setU32(list, quint32(ids.size()));
    if (ids.isEmpty())
        d.channels.remove(r.owner);
    model::syncTransformCopy(&d.el);
    m_rt.containerChanged(k);
}

Reply Commands::subChannelsCommand(Scene &s, Container &k, Handle chHandle, const QString &verb)
{
    ChannelRef r = stage::findChannel(m_rt, chHandle, false);
    if (!r.valid())
        return fail(why::notInitialized());
    const quint32 cls = stage::channelClassId(r.channel);
    const bool split = !r.isSub() && !r.id->subs.isEmpty();
    if (verb == QLatin1String("GET")) {
        // Unsplit: `0` [V channels.log]; split: the sub-channels' handles in stored order [I].
        if (!split)
            return ok(QStringLiteral("0"));
        QStringList out;
        for (const ChannelId &sub : r.id->subs)
            out << loc(sub.handle);
        return ok(out.join(u' '));
    }
    const bool create = verb == QLatin1String("CREATE");
    if (!create && verb != QLatin1String("DELETE"))
        return fail(why::invalidCommand(verb));
    // Position, rotation and scaling split into X Y Z (the stage tree's Split / Unsplit Channel).
    if (r.isSub() || (cls != 5 && cls != 6 && cls != 7))
        return fail(why::notAvailable());
    if (create == split)
        return ok(); // already in that form [I]
    const QString owner = r.owner;
    if (create) {
        ChannelRef w = stage::findChannel(m_rt, chHandle, true);
        Element *top = w.channel;
        Element *body = stage::channelBody(top);
        const QString dir = stage::channelDirector(top);
        const QList<Element *> ks = stage::keys(top);
        Element *pts = pathPoints(top);
        static const char axisNames[] = "XYZ";
        QList<Element> axes;
        for (int a = 0; a < 3; ++a) {
            Element axis = splitAxisElement(m_rt, QString(QChar::fromLatin1(axisNames[a])), dir, false);
            Element *keys = kid(&axis, 0x02AE);
            for (int i = 0; keys && i < ks.size(); ++i) {
                // The same curve per axis: the key's time, name, axis value and that axis' handle.
                Element key = newKey(m_rt, 1, 0x05B9);
                setString(kid(&key, 0x05BF), getString(kid(ks[i], 0x05BF)));
                setF64(kid(&key, 0x05C6), stage::keyTime(ks[i]));
                std::array<float, 4> v{0, 0, 0, 0};
                if (cls == 5)
                    v = getVec(pts && i < int(pts->children.size()) ? kid(&pts->children[size_t(i)], 0x0615) : nullptr, 3);
                else
                    v = getVec(path(ks[i], {0x05C7, 0x0001, 0x0670}), 3);
                setF32(kid(&key, 0x05C7), v[size_t(a)]);
                if (cls != 5)
                    if (Element *from = curveHandle(ks[i], quint16(0x05BA + a)); from && path(&key, {0x0240, 0x0240})) {
                        Element h = *from;
                        h.id = 0x0240;
                        *path(&key, {0x0240, 0x0240}) = std::move(h);
                    }
                keys->appendChild(std::move(key));
            }
            if (keys)
                setU32(keys, quint32(keys->children.size()));
            axes.append(std::move(axis));
        }
        if (Element *keys = stage::keyList(top)) {
            keys->children.clear();
            keys->parts.clear();
            keys->setPayload(u32Bytes(0));
        }
        if (pts) {
            pts->children.clear();
            pts->parts.clear();
            relayoutPath(top);
        }
        Element *splitEl = splitFields(body, 3);
        for (Element &a : axes)
            splitEl->appendChild(std::move(a));
        for (Handle h : w.id->keys)
            m_rt.release(h);
        w.id->keys.clear();
        for (Element *sub : stage::subChannels(top)) {
            ChannelId sid;
            sid.handle = m_rt.allocate(Obj::Channel, k.scene, k.handle, owner);
            if (Element *keys = kid(sub, 0x02AE))
                for (size_t i = 0; i < keys->children.size(); ++i)
                    sid.keys.append(m_rt.allocate(Obj::Keyframe, k.scene, k.handle, QString::number(sid.handle)));
            w.id->subs.append(sid);
        }
    } else {
        // Unsplit: one key at every time of a sub key, holding the split channel's value there
        // (an axis without keys keeps the stored value) and that axis' handle where it has a key.
        Element old = *r.channel;
        const QList<double> now = currentValue(m_rt, k, owner, r.channel);
        QList<double> times;
        struct AxisKey {
            double t;
            int axis;
            Element handle;
        };
        QList<AxisKey> axisKeys;
        const QList<Element *> subs = stage::subChannels(r.channel);
        for (int a = 0; a < subs.size(); ++a)
            if (Element *keys = kid(subs[a], 0x02AE))
                for (Element &key : keys->children) {
                    const double t = stage::keyTime(&key);
                    if (std::none_of(times.begin(), times.end(), [&](double x) { return std::abs(x - t) < 1e-9; }))
                        times.append(t);
                    if (Element *h = path(&key, {0x0240, 0x0240}))
                        axisKeys.append({t, a, *h});
                }
        std::sort(times.begin(), times.end());
        Element tmp(0x0223);
        tmp.setPayload(u32Bytes(1));
        tmp.appendChild(old);
        const QList<codec::SceneChannel> decoded = codec::decodeChannelList(&tmp);
        ChannelRef w = stage::findChannel(m_rt, chHandle, true);
        if (Element *splitEl = kid(stage::channelBody(w.channel), 0x02D8)) {
            splitEl->children.clear();
            splitEl->parts.clear();
            splitEl->setPayload(u32Bytes(0));
        }
        putField(stage::channelBody(w.channel), 0x02D7, u32Bytes(0), 0x02A6);
        for (const ChannelId &sub : w.id->subs)
            m_rt.releaseChannel(sub);
        w.id->subs.clear();
        for (double t : times) {
            QList<double> value = now;
            if (!decoded.isEmpty())
                if (const auto v = render::evaluateChannel(decoded.first(), t)) {
                    if (v->axes & 1)
                        value[0] = v->vector.x;
                    if (v->axes & 2)
                        value[1] = v->vector.y;
                    if (v->axes & 4)
                        value[2] = v->vector.z;
                }
            const Handle h = addKey(k, owner, chHandle, t, value, true);
            if (cls == 5 || !h)
                continue;
            ChannelRef nw = stage::findChannel(m_rt, chHandle, true);
            const int idx = int(nw.id->keys.indexOf(h));
            Element *key = stage::keys(nw.channel).value(idx);
            for (const AxisKey &ak : axisKeys)
                if (std::abs(ak.t - t) < 1e-9)
                    if (Element *to = curveHandle(key, quint16(0x05BA + ak.axis))) {
                        Element hh = ak.handle;
                        hh.id = to->id;
                        *to = std::move(hh);
                    }
        }
    }
    model::syncTransformCopy(&k.mut().el);
    m_rt.containerChanged(k);
    stage::touchLength(s, QString());
    m_rt.structureChanged(s);
    command(QStringLiteral("ANIMATION OBJECT_CHANGED #%1 {%2} %3 1").arg(chHandle).arg(stage::channelClassName(stage::findChannel(m_rt, chHandle, false).channel)).arg(stageRowOf(m_rt, s, chHandle)));
    return ok();
}

Reply Commands::channelObject(Scene &s, Container &k, Handle chHandle, ParsedCommand &c, int first)
{
    ChannelRef r = stage::findChannel(m_rt, chHandle, false);
    if (!r.valid())
        return fail(why::notInitialized());
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *b = stage::channelBody(r.channel);
    const quint32 cls = stage::channelClassId(r.channel);
    // As for keys: the change reaches the transformation copy (slot 26) the renderer reads.
    struct CopySync {
        Container *written = nullptr;
        ~CopySync()
        {
            if (written)
                model::syncTransformCopy(&written->mut().el);
        }
    } copySync;
    auto write = [&]() -> ChannelRef {
        copySync.written = &k;
        ChannelRef w = stage::findChannel(m_rt, chHandle, true);
        m_rt.containerChanged(k);
        return w;
    };

    if (steps.isEmpty()) {
        if (v == QLatin1String("GET_SPLINE_INFO"))
            return ok(cls == 6 || cls == 7 ? QStringLiteral("3 1") : (cls == 3 || cls == 2 || cls == 29 || cls == 24 || cls == 28) ? QStringLiteral("0 1") : QStringLiteral("1 1"));
        if (v == QLatin1String("ADD") || v == QLatin1String("ADD_KEYFRAME") || v == QLatin1String("ADD_KEYFRAME_AT_TIME") || v == QLatin1String("ADD_VALUE")) {
            const QList<DirNode> tree = stage::directors(s);
            const DirNode *d = stage::directorByPath(tree, stage::channelDirector(r.top()));
            double t = 0;
            QString name;
            QList<double> value;
            if (v == QLatin1String("ADD_KEYFRAME")) {
                t = d ? stage::directorTime(m_rt, s, d->handle) - stage::offsetChain(tree, *d) : 0;
                name = c.args.value(0);
            } else {
                t = fmt::time(c.args.value(0), m_rt.fieldRate);
                if (v == QLatin1String("ADD_KEYFRAME_AT_TIME"))
                    name = c.args.value(1);
                if (v == QLatin1String("ADD_VALUE"))
                    for (const QString &a : c.args.mid(1))
                        value.append(fmt::number(a).value_or(0));
            }
            const Handle h = addKey(k, r.owner, chHandle, std::max(0.0, t), value, v == QLatin1String("ADD_VALUE"));
            if (!h)
                return fail(why::notAvailable());
            if (!name.isEmpty()) {
                ParsedCommand nm = ParsedCommand::parse(loc(h) + QStringLiteral("*NAME SET ") + name);
                keyObject(s, k, chHandle, h, nm, 1);
            }
            if (v != QLatin1String("ADD_VALUE"))
                command(QStringLiteral("ANIMATION OBJECT_CHANGED #%1 {%2} -1 1").arg(h).arg(keyClassOf(m_rt, h)));
            return ok(loc(h));
        }
        if (v == QLatin1String("DELETE")) {
            // A§4.7: every key goes; the channel stays.
            ChannelRef w = write();
            if (Element *keys = stage::keyList(w.channel)) {
                keys->children.clear();
                keys->parts.clear();
                keys->setPayload(u32Bytes(0));
            }
            if (Element *pts = pathPoints(w.channel)) {
                pts->children.clear();
                pts->parts.clear();
                relayoutPath(w.channel);
            }
            for (Handle h : w.id->keys)
                m_rt.release(h);
            w.id->keys.clear();
            // A split channel: the keys of its sub-channels too (S§12.3) [I].
            const QList<Element *> subs = stage::subChannels(w.channel);
            for (int j = 0; j < subs.size() && j < w.id->subs.size(); ++j) {
                if (Element *keys = kid(subs[j], 0x02AE)) {
                    keys->children.clear();
                    keys->parts.clear();
                    keys->setPayload(u32Bytes(0));
                }
                for (Handle h : w.id->subs[j].keys)
                    m_rt.release(h);
                w.id->subs[j].keys.clear();
            }
            s.markedChannel = chHandle;
            stage::touchLength(s, QString());
            return ok();
        }
        if (v == QLatin1String("LOCK_ALL") || v == QLatin1String("UNLOCK_ALL")) {
            ChannelRef w = write();
            for (Element *key : stage::keys(w.channel))
                if (Element *l = kid(key, 0x05C8); l && cls == 5)
                    Q_UNUSED(l);
            s.side.insert(QStringLiteral("CHANNEL*%1*LOCKED").arg(chHandle), v == QLatin1String("LOCK_ALL") ? QStringLiteral("1") : QStringLiteral("0"));
            return ok();
        }
        if (v == QLatin1String("SUB_CHANNELS_POSSIBLE")) // position [V]; rotation, scaling, colours [I]
            return ok(!r.isSub() && (cls == 5 || cls == 6 || cls == 7 || cls == 37 || cls == 38) ? QStringLiteral("1") : QStringLiteral("0"));
        if (v == QLatin1String("SUB_CHANNELS"))
            return subChannelsCommand(s, k, chHandle, c.args.value(0));
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("SUB_CHANNELS"))
        return subChannelsCommand(s, k, chHandle, v);
    if (cls == codec::ClipChannelClass && (v.isEmpty() || v == QLatin1String("GET_SPLINE_INFO")) && (prop == QLatin1String("GET_SPLINE_INFO") || prop.isEmpty()))
        return fail(why::invalidCommand(c.location)); // no curve (CL§4.1 [V])
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(stage::channelClassName(r.channel));
    if (prop == QLatin1String("CHANNEL_ID") && get)
        return ok(QString::number(std::max(0, stage::mediaActorChannel(k.actor)))); // the channel number (CL§4.1 [V])
    if (prop == QLatin1String("HAS_ANIMATION_LOOP") && get)
        return ok(QStringLiteral("0"));
    if (prop == QLatin1String("DATA") && get) {
        QString out = QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9")
                          .arg(stage::channelClassName(r.channel))
                          .arg(getU8(kid(b, 0x02BA)))
                          .arg(getU8(kid(b, 0x02B6)))
                          .arg(getU8(kid(b, 0x02B8)))
                          .arg(getU8(kid(b, 0x02B4)))
                          .arg(getU32(kid(b, 0x02B9), 1))
                          .arg(getU32(kid(b, 0x02B5), 1))
                          .arg(getU8(kid(b, 0x02C8)))
                          .arg(getU8(kid(b, 0x02C9)));
        out += getU32(kid(b, 0x02D5)) == 1 ? QStringLiteral(" LOOP_FROM_FIRST_KEYFRAME") : QStringLiteral(" LOOP_FROM_ZERO");
        if (cls == 5)
            out += QStringLiteral(" %1 %2").arg(getU8(kid(b, 0x02C6))).arg(getU8(kid(b, 0x02D1), 1));
        if (stage::channelClassName(r.channel) == QLatin1String("CChannelInt"))
            out += u' ' + s.side.value(QStringLiteral("CHANNEL*%1*INTEGER_INTERPOLATION").arg(chHandle), QStringLiteral("1")); // [V CL cf2]
        return ok(out);
    }
    if (prop == QLatin1String("NAME") && get)
        return ok(stage::channelName(r.channel));
    struct Field {
        const char *name;
        quint16 id;
        bool u32;
    };
    static const Field fields[] = {{"PRE_SWING", 0x02BA, false}, {"POST_SWING", 0x02B6, false}, {"SWING", 0x02B6, false},
                                   {"PRE_LOOP", 0x02B8, false}, {"POST_LOOP", 0x02B4, false}, {"LOOP", 0x02B4, false},
                                   {"PRE_LOOP_COUNTER", 0x02B9, true}, {"POST_LOOP_COUNTER", 0x02B5, true},
                                   {"PRE_LOOP_INFINITE", 0x02C8, false}, {"POST_LOOP_INFINITE", 0x02C9, false},
                                   {"CLOSE_PATH", 0x02C6, false}, {"AUTO_REARRANGE", 0x02D1, false}};
    for (const Field &f : fields) {
        if (prop != QLatin1String(f.name))
            continue;
        if (get)
            return ok(QString::number(f.u32 ? getU32(kid(b, f.id), 1) : getU8(kid(b, f.id))));
        if (set) {
            QString why;
            const auto n = parseFloat(c.args, &why);
            if (!n)
                return fail(why);
            ChannelRef w = write();
            Element *wb = stage::channelBody(w.channel);
            if (f.u32)
                setU32(kid(wb, f.id), quint32(std::max(0.0f, *n)));
            else
                setU8(kid(wb, f.id), *n != 0);
            stage::touchLength(s, QString());
            return ok();
        }
    }
    if (prop == QLatin1String("LOOP_TYPE")) {
        if (get)
            return ok(getU32(kid(b, 0x02D5)) == 1 ? QStringLiteral("LOOP_FROM_FIRST_KEYFRAME") : QStringLiteral("LOOP_FROM_ZERO"));
        if (set) {
            ChannelRef w = write();
            setU32(kid(stage::channelBody(w.channel), 0x02D5), c.args.value(0) == QLatin1String("LOOP_FROM_FIRST_KEYFRAME") ? 1 : 0);
            stage::touchLength(s, QString());
            return ok();
        }
    }
    if (prop == QLatin1String("INTEGER_INTERPOLATION")) {
        const QString key = QStringLiteral("CHANNEL*%1*%2").arg(chHandle).arg(prop);
        if (get)
            return ok(s.side.value(key, QStringLiteral("1")));
        if (set) {
            s.side.insert(key, c.args.value(0));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("HANDLES_MODE") && set) {
        // Path handles of every key (A§4.6) [I: smooth = the default weights].
        write();
        return ok();
    }
    if (prop == QLatin1String("INTERPOLATION_MODE") && set) {
        ChannelRef w = write();
        for (Element *key : stage::keys(w.channel)) {
            if (cls == 6 || cls == 7)
                for (quint16 id : {0x05BA, 0x05BB, 0x05BC})
                    applyPreset(curveHandle(key, id), c.args.value(0));
            else
                applyPreset(path(key, {0x0240, 0x0240}), c.args.value(0));
        }
        return ok();
    }
    if (steps.value(0) == QLatin1String("KEYN")) {
        bool okn = false;
        const int i = steps.value(1).toInt(&okn);
        if (!okn || i < 0 || i >= r.id->keys.size())
            return fail(QStringLiteral("no keyframe at index %1").arg(steps.value(1)));
        // A§5.2 quirk (kept): INTERPOLATION_MODE through KEYN is accepted and ignored.
        if (steps.value(2) == QLatin1String("INTERPOLATION_MODE") && set)
            return ok();
        ParsedCommand kc = c;
        kc.steps = QStringList{loc(r.id->keys[i])} + steps.mid(2);
        return keyObject(s, k, chHandle, r.id->keys[i], kc, 1);
    }
    if (steps.value(0) == QLatin1String("KEY") && steps.size() >= 2) {
        const QString t = steps[1];
        Handle h = 0;
        if (t.startsWith(u'#'))
            h = handleOf(t);
        else {
            const QString name = t.startsWith(u'$') ? t.mid(1) : t;
            const QList<Element *> ks = stage::keys(r.channel);
            for (int i = 0; i < ks.size(); ++i)
                if (getString(kid(ks[i], 0x05BF)) == name)
                    h = r.id->keys.value(i);
        }
        if (!h || !r.id->keys.contains(h))
            return fail(why::invalidLocation());
        ParsedCommand kc = c;
        kc.steps = QStringList{loc(h)} + steps.mid(2);
        return keyObject(s, k, chHandle, h, kc, 1);
    }
    return fail(why::invalidCommand(v));
}

Reply Commands::keyObject(Scene &s, Container &k, Handle chHandle, Handle keyHandle, ParsedCommand &c, int first)
{
    ChannelRef r = stage::findChannel(m_rt, chHandle, false);
    if (!r.valid())
        return fail(why::notInitialized());
    const int idx = int(r.id->keys.indexOf(keyHandle));
    const QList<Element *> ks = stage::keys(r.channel);
    if (idx < 0 || idx >= ks.size())
        return fail(why::notInitialized());
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    const quint32 cls = stage::channelClassId(r.channel);
    if (cls == codec::ClipChannelClass && !m_clipKeyFallback)
        return clipKeyObject(s, k, chHandle, keyHandle, c, first); // CL§4.2
    Element *key = ks[idx];
    Element *pt = cls == 5 && pathPoints(r.channel) ? &pathPoints(r.channel)->children[size_t(idx)] : nullptr;
    // Whatever a key edit changed reaches the transformation copy (slot 26) the renderer reads.
    struct CopySync {
        Container *written = nullptr;
        ~CopySync()
        {
            if (written)
                model::syncTransformCopy(&written->mut().el);
        }
    } copySync;
    // Write access: re-resolve on the cloned data.
    auto writable = [&](Element **wkey, Element **wpt) -> ChannelRef {
        copySync.written = &k;
        ChannelRef w = stage::findChannel(m_rt, chHandle, true);
        const QList<Element *> wk = stage::keys(w.channel);
        *wkey = wk.value(idx);
        if (wpt)
            *wpt = cls == 5 && pathPoints(w.channel) ? &pathPoints(w.channel)->children[size_t(idx)] : nullptr;
        m_rt.containerChanged(k);
        return w;
    };
    auto resort = [&](ChannelRef &w) {
        // Keys stay ordered by time (A§2.3), the handles follow.
        Element *list = stage::keyList(w.channel);
        if (!list)
            return;
        QList<int> order;
        for (int i = 0; i < int(list->children.size()); ++i)
            order << i;
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            return stage::keyTime(&list->children[size_t(a)]) < stage::keyTime(&list->children[size_t(b)]);
        });
        bool sorted = true;
        for (int i = 0; i < order.size(); ++i)
            sorted = sorted && order[i] == i;
        if (sorted)
            return;
        std::vector<Element> keysOld = list->children;
        QList<Handle> idsOld = w.id->keys;
        Element *pts = pathPoints(w.channel);
        std::vector<Element> ptsOld = pts ? pts->children : std::vector<Element>{};
        for (int i = 0; i < order.size(); ++i) {
            list->children[size_t(i)] = keysOld[size_t(order[i])];
            w.id->keys[i] = idsOld[order[i]];
            if (pts && size_t(order[i]) < ptsOld.size())
                pts->children[size_t(i)] = ptsOld[size_t(order[i])];
        }
        if (cls == 5)
            relayoutPath(w.channel);
    };

    if (steps.isEmpty()) {
        if (v == QLatin1String("DELETE")) {
            copySync.written = &k;
            ChannelRef w = stage::findChannel(m_rt, chHandle, true);
            Element *list = stage::keyList(w.channel);
            list->removeChild(idx);
            setU32(list, quint32(list->children.size()));
            if (Element *pts = pathPoints(w.channel); pts && idx < int(pts->children.size())) {
                pts->removeChild(idx);
                relayoutPath(w.channel);
            }
            w.id->keys.removeAt(idx);
            m_rt.release(keyHandle);
            m_rt.containerChanged(k);
            stage::touchLength(s, QString());
            // A§5.6: OBJECT_CHANGED of the channel with its row, EDIT_CONTAINER, selection.
            command(QStringLiteral("ANIMATION OBJECT_CHANGED #%1 {%2} %3 1").arg(chHandle).arg(stage::channelClassName(w.channel)).arg(stageRowOf(m_rt, s, chHandle)));
            if (k.actor.isEmpty()) { // scene-level actors are not containers to select [I]
                viewCommand(QStringLiteral("EDIT_CONTAINER {#%1}").arg(k.handle));
                s.edited = {k.handle};
                s.editedCamera = 0;
            }
            return ok();
        }
        if (v == QLatin1String("MOVE") || v == QLatin1String("ADD")) {
            QString why;
            const auto d = fmt::number(c.args.value(0));
            if (!d)
                return fail(why::internal());
            Element *wk = nullptr;
            ChannelRef w = writable(&wk, nullptr);
            setF64(kid(wk, 0x05C6), std::max(0.0, stage::keyTime(wk) + double(float(*d))));
            resort(w);
            return ok();
        }
        if (v == QLatin1String("GET_NEXT_KEYFRAME") || v == QLatin1String("GET_PREVIOUS_KEYFRAME")) {
            const int j = v == QLatin1String("GET_NEXT_KEYFRAME") ? idx + 1 : idx - 1;
            return ok(j >= 0 && j < r.id->keys.size() ? loc(r.id->keys[j]) : QString());
        }
        return fail(why::invalidCommand(v));
    }
    // VR§5.4 [V m02_anim_edits]: a key's value or time edit re-evaluates its channel at the
    // director's current time, and a script parameter's callback runs even for the same value;
    // a script's Keyframe writes change the key only (Runtime::keyEditsOnly).
    auto reevaluate = [&] {
        if (m_rt.keyEditsOnly == 0) {
            model::syncTransformCopy(&k.mut().el);
            stage::evaluateChannel(m_rt, s, chHandle, ScriptHooks::Callback::Always);
        }
    };
    if (prop == QLatin1String("TIME")) {
        if (get)
            return ok(fmt::shortDouble(stage::keyTime(key)));
        if (set) {
            Element *wk = nullptr;
            ChannelRef w = writable(&wk, nullptr);
            setF64(kid(wk, 0x05C6), std::max(0.0, double(float(fmt::time(c.args.value(0), m_rt.fieldRate)))));
            resort(w);
            reevaluate();
            return ok();
        }
    }
    if (prop == QLatin1String("NAME")) {
        if (get)
            return ok(getString(kid(key, 0x05BF)));
        if (set) {
            Element *wk = nullptr, *wp = nullptr;
            writable(&wk, &wp);
            setString(kid(wk, 0x05BF), fmt::engineString(c.raw));
            if (wp)
                setString(kid(wp, 0x05D1), fmt::engineString(c.raw));
            return ok();
        }
    }
    if (prop == QLatin1String("DATA") && get) {
        const QString head = QStringLiteral("KEYFRAME %1 {%2} %3 ").arg(stage::keyClassName(r.channel), getString(kid(key, 0x05BF)), fmt::fixedN(stage::keyTime(key), 14));
        if (cls == 5) {
            const auto p = getVec(kid(pt, 0x0615), 3);
            return ok(head + QStringLiteral("%1 0 1 %2 %3 %4 %5 %6 %7 %8 %9 1 1 LOCKED 1")
                                 .arg(fmt::fixed(getF32(kid(key, 0x05C7))))
                                 .arg(getU32(kid(key, 0x05C8)))
                                 .arg(fmt::fixed(p[0]), fmt::fixed(p[1]), fmt::fixed(p[2]))
                                 .arg(fmt::fixed(getF64(kid(pt, 0x0616))), fmt::fixed(getF64(kid(pt, 0x0617))))
                                 .arg(fmt::fixed(getF64(kid(pt, 0x0618)) * 100), fmt::fixed(getF64(kid(pt, 0x0619)) * 100)));
        }
        if (cls == 6 || cls == 7) {
            const auto x = getVec(path(key, {0x05C7, 0x0001, 0x0670}), 3);
            if (cls == 6)
                return ok(head + QStringLiteral("0.000000 %1 %2 %3 AXIS 0").arg(fmt::fixed(x[0]), fmt::fixed(x[1]), fmt::fixed(x[2])));
            return ok(head + QStringLiteral("%1 %2 %3 %4").arg(fmt::fixed(x[0]), fmt::fixed(x[1]), fmt::fixed(x[2])).arg(getU32(kid(key, 0x0681))));
        }
        if (cls == 3)
            return ok(head + QString::number(getU8(kid(key, 0x05C7))));
        if (cls == 29) // a plugin button's key: a time and a direction, no value (TL§1.5 [V])
            return ok(head + buttonKeyDirection(key));
        if (cls == 2)
            return ok(head + QStringLiteral("%1 %2 %3").arg(qint32(getU32(kid(key, 0x05C7)))).arg(fmt::fixed(fieldMin(r.channel)), fmt::fixed(fieldMax(r.channel))));
        if (cls == 24 || cls == 28) {
            // A§5.3: ambient, diffuse, specular, emission, shininess, alpha %, 0.
            const Element *m = path(key, {0x05C7, 0x0600});
            QStringList out;
            for (quint16 id : {quint16(0x0602), quint16(0x0604), quint16(0x0608), quint16(0x0605)}) {
                const auto x = getVec(path(const_cast<Element *>(m), {id, 0x0001, 0x0410}), 3);
                out << fmt::fixed(x[0]) << fmt::fixed(x[1]) << fmt::fixed(x[2]);
            }
            const auto a = getVec(path(const_cast<Element *>(m), {0x0604, 0x0001, 0x0410}), 4);
            return ok(head + out.join(u' ') + QStringLiteral(" 0.000000 %1 0").arg(fmt::fixed(a[3] * 100)));
        }
        return ok(head + QStringLiteral("%1 %2 %3 0").arg(fmt::fixed(getF32(kid(key, 0x05C7))), fmt::fixed(fieldMin(r.channel)), fmt::fixed(fieldMax(r.channel))));
    }
    if (prop == QLatin1String("XYZ") || prop == QLatin1String("VALUE") || prop.startsWith(QLatin1String("VALUE*"))) {
        const bool vector = cls == 5 || cls == 6 || cls == 7;
        Element *vEl = cls == 5 ? kid(pt, 0x0615) : vector ? path(key, {0x05C7, 0x0001, 0x0670}) : kid(key, 0x05C7);
        const int axis = prop.endsWith(QLatin1String("*X")) ? 0 : prop.endsWith(QLatin1String("*Y")) ? 1 : prop.endsWith(QLatin1String("*Z")) ? 2 : -1;
        if (get) {
            if (vector) {
                const auto x = getVec(vEl, 3);
                if (axis >= 0)
                    return ok(fmt::shortFloat(x[size_t(axis)]));
                return ok(fmt::fixedList({x[0], x[1], x[2]}));
            }
            if (cls == 3)
                return ok(QString::number(getU8(vEl)));
            if (cls == 29)
                return ok(QString::number(qint32(getU32(kid(key, 0x05D0)))));
            return ok(fmt::shortFloat(getF32(vEl)));
        }
        if (set && (cls == 24 || cls == 28))
            return fail(why::invalidCommand(v)); // whole-material keys are not edited here
        if (set) {
            Element *wk = nullptr, *wp = nullptr;
            ChannelRef w = writable(&wk, &wp);
            Element *wv = cls == 5 ? kid(wp, 0x0615) : vector ? path(wk, {0x05C7, 0x0001, 0x0670}) : kid(wk, 0x05C7);
            if (vector) {
                auto x = getVec(wv, 3);
                if (axis >= 0) {
                    QString why;
                    const auto f = parseFloat(c.args, &why);
                    if (!f)
                        return fail(why);
                    x[size_t(axis)] = *f;
                } else {
                    QList<float> vals;
                    for (const QString &a : c.args)
                        vals << float(fmt::number(a).value_or(0));
                    if (vals.isEmpty())
                        return fail(why::arguments());
                    while (vals.size() < 3)
                        vals << vals.last();
                    x = {vals[0], vals[1], vals[2], 0};
                }
                setVec(wv, x.data(), 3);
                if (cls == 5)
                    relayoutPath(w.channel);
            } else if (cls == 3) {
                setU8(wv, c.args.value(0) != QLatin1String("0"));
            } else if (cls == 29) {
                setU32(kid(wk, 0x05D0), quint32(c.args.value(0).toInt()));
            } else {
                QString why;
                const auto f = parseFloat(c.args, &why);
                if (!f)
                    return fail(why);
                setF32(wv, *f);
            }
            reevaluate();
            return ok();
        }
    }
    if (prop == QLatin1String("DIRECTION") && cls == 29) {
        // TL§1.5 [V]: NORMAL, REVERSE or BOTH; stored 1, 2 and 0 [I for BOTH].
        if (get)
            return ok(buttonKeyDirection(key));
        if (set) {
            const QString d = c.args.value(0).toUpper();
            const int code = d == QLatin1String("NORMAL") ? 1 : d == QLatin1String("REVERSE") ? 2 : d == QLatin1String("BOTH") ? 0 : -1;
            if (code < 0)
                return fail(why::invalidParameter());
            Element *wk = nullptr;
            writable(&wk, nullptr);
            setU32(kid(wk, 0x05D0), quint32(code));
            return ok();
        }
    }
    if (prop == QLatin1String("DISTANCE") && get)
        return ok(fmt::shortFloat(getF32(kid(key, 0x05C7))));
    if ((prop == QLatin1String("LOCK") || prop == QLatin1String("LOCKED"))) {
        const QString skey = QStringLiteral("KEY*%1*%2").arg(keyHandle).arg(prop);
        if (get)
            return ok(cls == 7 && prop == QLatin1String("LOCK") ? QString::number(getU32(kid(key, 0x0681))) : s.side.value(skey, QStringLiteral("1")));
        if (set) {
            s.side.insert(skey, c.args.value(0));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("INTERPOLATION_MODE") && set) {
        Element *wk = nullptr;
        writable(&wk, nullptr);
        if (cls == 6 || cls == 7)
            for (quint16 id : {0x05BA, 0x05BB, 0x05BC})
                applyPreset(curveHandle(wk, id), c.args.value(0));
        else
            applyPreset(path(wk, {0x0240, 0x0240}), c.args.value(0));
        return ok();
    }
    // Handles (A§5.7.1).
    const QString hname = steps.value(0);
    const bool isHandle = hname == QLatin1String("HANDLE") || hname == QLatin1String("SPEED_HANDLE") || hname.startsWith(QLatin1String("HANDLE_"));
    if (isHandle) {
        auto handleEl = [&](Element *kk, Element *pp) -> Element * {
            if (cls == 5 && hname == QLatin1String("HANDLE"))
                return pp; // the path handle lives in the path point (0616 … 0619)
            if (hname.startsWith(QLatin1String("HANDLE_"))) {
                const QChar a = hname.at(7);
                const quint16 id = a == u'X' || a == u'R' ? 0x05BA : a == u'Y' || a == u'G' ? 0x05BB : a == u'A' ? 0x05F9 : 0x05BC;
                return curveHandle(kk, id);
            }
            return path(kk, {0x0240, 0x0240});
        };
        Element *h = handleEl(key, pt);
        if (!h)
            return fail(why::invalidCommand(v));
        const QString field = steps.mid(1).join(u'*');
        const bool pathHandle = cls == 5 && hname == QLatin1String("HANDLE");
        if (field == QLatin1String("DATA") && get) {
            if (pathHandle)
                return ok(QStringLiteral("SMOOTH  %1 %2  SMOOTH  %3 %4  LOCKED")
                              .arg(fmt::shortFloat(float(getF64(kid(h, 0x0616)))), weightText(float(getF64(kid(h, 0x0618)))),
                                   fmt::shortFloat(float(getF64(kid(h, 0x0617)))), weightText(float(getF64(kid(h, 0x0619))))));
            return ok(handleData(h));
        }
        if (pathHandle) {
            // Bias and weight drive the tangents (pathTangent); the modes have no meaning on a path.
            static const struct {
                const char *name;
                quint16 id, mirror;
                bool weight;
            } pf[] = {{"LEFT_BIAS", 0x0616, 0x0617, false}, {"RIGHT_BIAS", 0x0617, 0x0616, false},
                      {"LEFT_WEIGHT", 0x0618, 0x0619, true}, {"RIGHT_WEIGHT", 0x0619, 0x0618, true}};
            for (const auto &f : pf) {
                if (field != QLatin1String(f.name))
                    continue;
                if (get)
                    return ok(f.weight ? weightText(float(getF64(kid(h, f.id)))) : fmt::shortFloat(float(getF64(kid(h, f.id)))));
                if (!set)
                    break;
                QString why;
                const auto val = parseFloat(c.args, &why);
                if (!val)
                    return fail(why);
                Element *wk = nullptr, *wp = nullptr;
                ChannelRef w = writable(&wk, &wp);
                Element *wh = handleEl(wk, wp);
                const double x = f.weight ? double(*val) / 100.0 : double(*val);
                setF64(kid(wh, f.id), x);
                setF64(kid(wh, f.mirror), f.weight ? x : -x); // collinear, like a locked handle
                relayoutPath(w.channel);
                return ok();
            }
            return set ? ok() : fail(why::invalidCommand(v));
        }
        static const QStringList modes{QStringLiteral("SMOOTH"), QStringLiteral("LINEAR"), QStringLiteral("JUMP")};
        static const QStringList locks{QStringLiteral("LOCKED"), QStringLiteral("SINGLE"), QStringLiteral("MIRROR")};
        struct HField {
            const char *name;
            quint16 id, mirror;
            int kind; // 0 mode, 1 bias, 2 weight, 3 lock
        };
        static const HField hf[] = {{"LEFT_MODE", 0x0242, 0x0246, 0}, {"RIGHT_MODE", 0x0246, 0x0242, 0}, {"LEFT_BIAS", 0x0241, 0x0245, 1},
                                    {"RIGHT_BIAS", 0x0245, 0x0241, 1}, {"LEFT_WEIGHT", 0x0243, 0x0247, 2}, {"RIGHT_WEIGHT", 0x0247, 0x0243, 2},
                                    {"LOCK_MODE", 0x0244, 0, 3}};
        for (const HField &f : hf) {
            if (field != QLatin1String(f.name))
                continue;
            if (get) {
                if (f.kind == 0)
                    return ok(modes.value(int(getU32(kid(h, f.id))), QStringLiteral("SMOOTH")));
                if (f.kind == 3)
                    return ok(locks.value(int(getU32(kid(h, f.id))), QStringLiteral("LOCKED")));
                if (f.kind == 1)
                    return ok(biasText(getF32(kid(h, f.id))));
                return ok(weightText(getF32(kid(h, f.id), 0.3f)));
            }
            if (set) {
                Element *wk = nullptr, *wp = nullptr;
                writable(&wk, &wp);
                Element *wh = handleEl(wk, wp);
                const bool locked = getU32(kid(wh, 0x0244)) == 0;
                if (f.kind == 0 || f.kind == 3) {
                    const int m = (f.kind == 0 ? modes : locks).indexOf(c.args.value(0));
                    setU32(kid(wh, f.id), quint32(std::max(0, m)));
                    // A JUMP or a different mode on one side unlocks the pair (A§5.7.1).
                    if (f.kind == 0 && m != int(getU32(kid(wh, f.mirror))))
                        setU32(kid(wh, 0x0244), 1);
                } else {
                    QString why;
                    const auto val = parseFloat(c.args, &why);
                    if (!val)
                        return fail(why);
                    const float x = f.kind == 2 ? *val / 100.0f : *val / kRadToDeg;
                    setF32(kid(wh, f.id), x);
                    if (locked)
                        setF32(kid(wh, f.mirror), f.kind == 1 ? -x : x);
                }
                return ok();
            }
        }
    }
    return fail(why::invalidCommand(v));
}

Reply Commands::setKey(Scene &s, ParsedCommand &c)
{
    // A§8 difference keying of the edited container [I in the details].
    if (s.edited.isEmpty())
        return ok();
    Container *k = m_rt.container(s.edited.first());
    if (!k)
        return ok();
    QList<DirNode> tree = stage::directors(s);
    if (tree.size() <= 1) {
        ParsedCommand add = ParsedCommand::parse(loc(s.handle) + QStringLiteral("*STAGE ADD Default"));
        stageObject(s, add, 1);
        tree = stage::directors(s);
    }
    const DirNode *d = stage::director(tree, s.currentDirector);
    if (!d)
        d = &tree[tree.first().children.value(0)];
    const double t = stage::directorTime(m_rt, s, d->handle) - stage::offsetChain(tree, *d);
    const QString snapKey = QStringLiteral("SET_KEY*") + loc(k->handle);
    struct Prop {
        QString owner, prop, name;
        QList<double> value;
    };
    QList<Prop> props;
    Element *ce = const_cast<Element *>(&k->get().el);
    Element *tf = model::transformation(ce);
    auto v3 = [](Element *e, float fb) {
        const auto v = getVec(e, 3, {fb, fb, fb, 0});
        return QList<double>{v[0], v[1], v[2]};
    };
    props.append({QStringLiteral("TRANSFORMATION"), QStringLiteral("POSITION"), QStringLiteral("Position"), v3(boxed(tf, 0x0650, 0x0650), 0)});
    props.append({QStringLiteral("TRANSFORMATION"), QStringLiteral("ROTATION"), QStringLiteral("Rotation"), v3(boxed(tf, 0x0670, 0x0670), 0)});
    props.append({QStringLiteral("TRANSFORMATION"), QStringLiteral("SCALING"), QStringLiteral("Scaling"), v3(path(tf, {0x0680, 0x0680, 0x0410}), 1)});
    if (model::has(ce, 0x0302))
        props.append({QStringLiteral("ALPHA"), QStringLiteral("ALPHA"), QStringLiteral("Alpha"), {getF32(path(ce, {0x0302, 0x0220, 0x0226}), 1) * 100.0}});
    auto encode = [](const QList<double> &v) {
        QStringList p;
        for (double x : v)
            p << QString::number(x, 'g', 9);
        return p.join(u',');
    };
    const bool first = !s.side.contains(snapKey + QStringLiteral("*POSITION"));
    if (first) {
        viewCommand(QStringLiteral("EDIT_CONTAINER {%1}").arg(loc(k->handle)));
    } else {
        const double prevT = s.side.value(snapKey + QStringLiteral("*TIME")).toDouble();
        for (const Prop &p : props) {
            const QString old = s.side.value(snapKey + u'*' + p.prop);
            if (old == encode(p.value))
                continue;
            Handle ch = 0;
            for (const ChannelRef &r : stage::channelsOf(m_rt, s, d->path))
                if (r.container == k && r.owner == p.owner && stage::channelName(r.channel) == p.name)
                    ch = r.id->handle;
            if (!ch) {
                const auto kind = kindFor(p.owner, p.prop);
                if (!kind)
                    continue;
                ChannelSpec sp{kind->classId, kind->body, p.name, p.prop};
                if (p.owner == QLatin1String("ALPHA")) {
                    sp.hasRange = true;
                    sp.max = 100;
                }
                ch = createChannel(*k, p.owner, sp, d->path);
                QList<double> oldv;
                for (const QString &x : old.split(u','))
                    oldv << x.toDouble();
                addKey(*k, p.owner, ch, prevT, oldv, true);
            }
            addKey(*k, p.owner, ch, t, p.value, true);
        }
    }
    for (const Prop &p : props)
        s.side.insert(snapKey + u'*' + p.prop, encode(p.value));
    s.side.insert(snapKey + QStringLiteral("*TIME"), QString::number(t, 'g', 17));
    if (!c.args.value(0).isEmpty()) {
        const double inc = c.args.value(0).toDouble() / m_rt.fieldRate;
        runDirector(s, d->handle, 0, stage::directorTime(m_rt, s, d->handle) + inc, false);
    }
    return ok();
}

} // namespace obc::native
