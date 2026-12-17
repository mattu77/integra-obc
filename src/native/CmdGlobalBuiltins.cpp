// B4f global container built-ins (specs/plugins/b4f.md, cited PB4F§n): Glow,
// Clipper target (and the six scene clipper planes), Look-At, Z-Sort
// Priority, Window Mask, Projector Source / Target (container objects after
// their flag field, S§3.1), Instancing, Instancing Producer and Virtual Window
// (V4 property slots, S§6.2), and Key's 05A0 file fields (PB4F§5). They are
// native built-ins, not modules on the plugin ABI (PB4F§0 "Model").
#include "Commands.h"
#include "Elements.h"
#include "Format.h"
#include "Model.h"
#include "Props.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace obc::native {

using namespace el;

namespace {

// The anim-base trailer of an object (ES§6.6): 2101 › 2004, 3FFB, 3FFC › 2003 › 2004.
void appendTrailer(Element &o)
{
    Element a(0x2101);
    a.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    o.appendChild(std::move(a));
    o.appendChild(Element::leaf(0x3FFB, QByteArray(1, '\0')));
    Element b(0x3FFC);
    Element b2(0x2003);
    b2.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    b.appendChild(std::move(b2));
    o.appendChild(std::move(b));
}

Element u8Leaf(quint16 id, quint8 v) { return Element::leaf(id, QByteArray(1, char(v))); }
Element u32Leaf(quint16 id, quint32 v) { return Element::leaf(id, u32Bytes(v)); }
Element f32Leaf(quint16 id, float v) { return Element::leaf(id, f32Bytes({v})); }
Element boxedLeaf(quint16 outer, quint16 inner, std::initializer_list<float> v)
{
    Element o(outer);
    Element b(0x0001);
    b.appendChild(Element::leaf(inner, f32Bytes(v)));
    o.appendChild(std::move(b));
    return o;
}
Element tableEntryOf(quint32 key, Element value)
{
    Element e(0x0007);
    e.setPayload(u32Bytes(key));
    e.appendChild(std::move(value));
    return e;
}
Element valueOf(const QByteArray &bytes) { return Element::leaf(0x0410, bytes); }
Element emptyObjectValue()
{
    Element v(0x0410);
    v.appendChild(Element::leaf(0x0006, QByteArray(6, '\0')));
    return v;
}
Element slotHeader(quint32 cls)
{
    QByteArray h(2, '\0');
    h += u32Bytes(cls);
    return Element::leaf(0x0006, h);
}

// The classic material of the Glow colour (PB4F§1, S§9.1) [V bytes].
Element glowMaterial()
{
    Element m(0x0600);
    m.appendChild(boxedLeaf(0x0602, 0x0410, {0.2f, 0.2f, 0.2f, 1}));
    m.appendChild(boxedLeaf(0x0604, 0x0410, {0.8f, 0.8f, 0.8f, 1}));
    m.appendChild(boxedLeaf(0x0605, 0x0410, {0, 0, 0, 1}));
    m.appendChild(boxedLeaf(0x0608, 0x0410, {0.2f, 0.2f, 0.2f, 1}));
    m.appendChild(f32Leaf(0x0607, 25.6f));
    m.appendChild(boxedLeaf(0x0603, 0x0410, {0.8f, 0.8f, 0.8f, 1}));
    m.appendChild(f32Leaf(0x0601, 1));
    m.appendChild(u8Leaf(0x0606, 1));
    appendTrailer(m);
    return m;
}

// The V4 sampler record of the Virtual Window fallback texture (PB4F§10) [V].
QByteArray vwSamplerDefault()
{
    QByteArray b = u32Bytes(1);
    for (const auto &[key, v] : {std::pair<quint32, quint32>{3, 2}, {4, 2}, {5, 0}, {6, 2}, {7, 2}, {8, 2}}) {
        b += u32Bytes(key);
        b += u32Bytes(v);
    }
    b += u32Bytes(9);
    b += char(0);
    b += u32Bytes(10);
    b += f32Bytes({1.0f});
    b += u32Bytes(2);
    return b;
}
constexpr int SamplerAnisoOn = 4 + 6 * 8 + 4; // the u8 of key 9
constexpr int SamplerAniso = SamplerAnisoOn + 1 + 4; // the f32 of key 10
int samplerOffset(quint32 key) { return 4 + 8 * int(key - 3) + 4; }

struct Classic {
    const char *kind, *objectType;
    quint16 flag, object, inner;
};
const Classic kClassic[] = {
    {"GLOW", "CGlowPlugin", 0x0346, 0x0345, 0x0C00},
    {"CLIPPER_TARGET", "ClipperTarget", 0x032E, 0x032F, 0x0810},
    {"LOOK_AT", "CVLookAt", 0x0329, 0x0328, 0x0830},
    {"PRIORITY", "CVPriority", 0x031A, 0x0319, 0x0658},
    {"WINDOW_MASK", "CVWindowMask", 0x0332, 0x0331, 0x0A00},
    {"PROJECTOR", "CVProjector", 0x031D, 0x031C, 0x0664},
    {"PROJECTION_TARGET", "CVProjectionTarget", 0x031B, 0x0327, 0x0660},
};

struct SlotKind {
    const char *kind, *objectType;
    quint32 key, cls;
    quint16 table;
};
const SlotKind kSlots[] = {
    {"INSTANCING_PLUGIN", "InstancingPlugin", 0x13, 0x0152, 0x202B},
    {"INSTANCING_PRODUCER_PLUGIN", "InstancingProducerPlugin", 0x15, 0x0151, 0x202A},
    {"VIRTUAL_WINDOW", "VirtualWindowPlugin", 0x1F, 0x017A, 0x2033},
};

// The object at its defaults (PB4F§1–§10) [V layouts of b4f_builtins.json].
Element classicDefault(const Classic &b)
{
    Element o(b.object);
    Element in(b.inner);
    switch (b.object) {
    case 0x0345:
        in.appendChild(f32Leaf(0x0C01, 17));
        in.appendChild(f32Leaf(0x0C02, 1));
        in.appendChild(f32Leaf(0x0C03, 0));
        in.appendChild(u32Leaf(0x0C04, 0));
        in.appendChild(u32Leaf(0x0C05, 0));
        in.appendChild(u32Leaf(0x0C06, 0));
        {
            Element col(0x0C07);
            col.appendChild(glowMaterial());
            in.appendChild(std::move(col));
        }
        in.appendChild(u32Leaf(0x0C08, 0));
        appendTrailer(in);
        break;
    case 0x032F:
        in.appendChild(u32Leaf(0x0811, 1));
        break;
    case 0x0328:
        in.appendChild(u32Leaf(0x0831, 0));
        in.appendChild(u32Leaf(0x0832, 2));
        in.appendChild(u8Leaf(0x0833, 0));
        in.appendChild(u8Leaf(0x0834, 0));
        appendTrailer(in);
        break;
    case 0x0319:
        in.appendChild(u8Leaf(0x0001, 1));
        break;
    case 0x0331:
        in.appendChild(f32Leaf(0x0A01, 0));
        in.appendChild(f32Leaf(0x0A02, 0));
        in.appendChild(f32Leaf(0x0A03, 10));
        in.appendChild(f32Leaf(0x0A04, 10));
        in.appendChild(u8Leaf(0x0A06, 0));
        in.appendChild(tableEntryOf(1, valueOf(u32Bytes(3))));
        appendTrailer(in);
        break;
    case 0x031C:
        in.appendChild(u32Leaf(0x0666, 0xFF));
        in.appendChild(f32Leaf(0x0665, 45));
        in.appendChild(u8Leaf(0x0667, 1));
        break;
    case 0x0327:
        in.appendChild(u32Leaf(0x0663, 1));
        in.appendChild(u8Leaf(0x0668, 1));
        break;
    default:
        break;
    }
    o.appendChild(std::move(in));
    return o;
}

Element slotDefault(const SlotKind &s)
{
    Element t(s.table);
    if (s.key == 0x13) {
        t.appendChild(tableEntryOf(1, valueOf(stringBytes(QString()))));
        t.appendChild(tableEntryOf(2, valueOf(QByteArray(1, '\0'))));
    } else if (s.key == 0x1F) {
        t.appendChild(tableEntryOf(1, valueOf(u32Bytes(0))));
        t.appendChild(tableEntryOf(2, valueOf(u32Bytes(1))));
        t.appendChild(tableEntryOf(3, valueOf(f32Bytes({0, 0}))));
        t.appendChild(tableEntryOf(4, valueOf(f32Bytes({100, 100}))));
        t.appendChild(tableEntryOf(5, emptyObjectValue()));
        t.appendChild(tableEntryOf(6, emptyObjectValue()));
        t.appendChild(tableEntryOf(7, valueOf(f32Bytes({50}))));
        t.appendChild(tableEntryOf(8, valueOf(vwSamplerDefault())));
    }
    appendTrailer(t);
    return t;
}

// BOOL read-back class (PB4F§0): 1, ON, TRUE → 1; anything else → 0, no error.
bool boolArg(const QStringList &args)
{
    const QString a = args.value(0);
    return a == QLatin1String("1") || a.compare(QLatin1String("ON"), Qt::CaseInsensitive) == 0
           || a.compare(QLatin1String("TRUE"), Qt::CaseInsensitive) == 0;
}

// Layer / plane lists (PB4F§0): valid numbers 1…max only, sorted, duplicates
// removed, everything else dropped silently.
quint32 bitsArg(const QStringList &args, int max)
{
    quint32 bits = 0;
    for (const QString &a : args) {
        bool okNum = false;
        const int n = a.toInt(&okNum);
        if (okNum && n >= 1 && n <= max)
            bits |= 1u << (n - 1);
    }
    return bits;
}
QString bitsText(quint32 bits, int max)
{
    QStringList out;
    for (int i = 0; i < max; ++i)
        if (bits & (1u << i))
            out << QString::number(i + 1);
    return out.join(u' ');
}

struct EnumItem {
    const char *name;
    quint32 value;
};
template<size_t N> QString enumName(const EnumItem (&items)[N], quint32 v)
{
    for (const EnumItem &e : items)
        if (e.value == v)
            return QString::fromLatin1(e.name);
    return QString::number(qint32(v));
}
template<size_t N> std::optional<quint32> enumArg(const EnumItem (&items)[N], const QString &a)
{
    for (const EnumItem &e : items)
        if (a == QLatin1String(e.name))
            return e.value;
    return std::nullopt;
}

const EnumItem kAutoRotation[] = {{"NONE", 0}, {"BILLBOARD", 1}, {"FOLLOW_PATH", 2}};
const EnumItem kBillboardAxis[] = {{"X", 0}, {"Y", 1}, {"XY_SCREEN", 2}, {"XY_CAMERA", 3}};
const EnumItem kOrigin[] = {{"PREVIOUS", 0}, {"NEXT", 1}, {"FIRSTCHILD", 2}, {"CUSTOM", 3}};
const EnumItem kProjectionSource[] = {{"GFX", 0}, {"CAMERA", 1}, {"UNREAL", 2}};
const EnumItem kFilterMinMag[] = {{"NEAREST", 1}, {"LINEAR", 2}};
const EnumItem kFilterMip[] = {{"NONE", 0}, {"NEAREST", 1}, {"LINEAR", 2}};
const EnumItem kWrap[] = {{"REPEAT", 0}, {"CLAMP", 2}, {"CLAMP_TO_BORDER", 3}};
const EnumItem kKeyRenderMode[] = {{"ADD", 0},  {"BLEND", 1}, {"SUBTRACT", 2}, {"REV_SUBTRACT", 3},
                                   {"ONE_MINUS_SRC_ALPHA", 4}, {"MIN", 5}, {"MAX", 6}};

const QString kArgsInvalid = QStringLiteral("provided arguments invalid");

} // namespace

bool Commands::isGlobalBuiltIn(const QString &kind)
{
    for (const Classic &b : kClassic)
        if (kind == QLatin1String(b.kind))
            return true;
    for (const SlotKind &s : kSlots)
        if (kind == QLatin1String(s.kind))
            return true;
    return false;
}

Reply Commands::globalBuiltIn(Container &k, const QString &kind, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first + 1);
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    const Element *rd = &k.get().el;
    const QString C = loc(k.handle);
    const QString prop = steps.join(u'*');
    auto changed = [&] {
        m_rt.containerChanged(k);
        return ok();
    };

    const Classic *cb = nullptr;
    for (const Classic &b : kClassic)
        if (kind == QLatin1String(b.kind))
            cb = &b;
    const SlotKind *sk = nullptr;
    for (const SlotKind &s : kSlots)
        if (kind == QLatin1String(s.kind))
            sk = &s;

    // The object's field holder for reading / writing (null: not present).
    auto holder = [&](bool write) -> Element * {
        Element *c0 = write ? &k.mut().el : const_cast<Element *>(rd);
        if (cb)
            return path(c0, {cb->object, cb->inner});
        Element *val = tableValue(c0, sk->key);
        return val && slotClass(val) == sk->cls ? kid(val, sk->table) : nullptr;
    };
    const bool present = holder(false) != nullptr;

    // --- add / remove / presence -----------------------------------------------------
    if (steps.isEmpty()) {
        if (cb) {
            // Window Mask (PWM§2 [V]): the location decides — `SET`, `SET abc` and the id all add
            // it, and adding one that is there keeps it and its values.
            const bool anyArgument = kind == QLatin1String("WINDOW_MASK");
            if (set && anyArgument && present)
                return ok();
            if (set && (anyArgument || c.args.value(0) == QStringLiteral("%1*%1").arg(kind))) {
                Element *c0 = &k.mut().el;
                removeChildren(c0, cb->object);
                if (!kid(c0, cb->flag))
                    c0->appendChild(u8Leaf(cb->flag, 0));
                const int f = c0->childIndex(cb->flag);
                if (f >= 0 && f + 1 < int(c0->children.size()))
                    c0->insertChild(c0->partOfChild(f + 1), classicDefault(*cb));
                else
                    c0->appendChild(classicDefault(*cb));
                setU8(kid(c0, cb->flag), 1);
                k.mut().side.remove(kind + QStringLiteral("*TEX_BIAS"));
                k.mut().side.remove(kind + QStringLiteral("*TEX_SCALE"));
                return changed();
            }
            if (set)
                return fail(why::invalidParameter());
            if (v == QLatin1String("DELETE")) {
                Element *c0 = &k.mut().el;
                removeChildren(c0, cb->object);
                setU8(kid(c0, cb->flag), 0);
                return changed();
            }
        } else {
            if (v == QLatin1String("CREATE")) {
                Element *val = writableSlot(m_rt, k, sk->key);
                if (!val)
                    return fail(why::notAvailable()); // a container without the slot table
                val->children.clear();
                val->parts.clear();
                val->appendChild(slotHeader(sk->cls));
                val->appendChild(slotDefault(*sk));
                setU8(writableSlot(m_rt, k, sk->key + 1), 1);
                return changed();
            }
            if (set)
                return fail(QStringLiteral("parameter is invalid location")); // PB4F§0 add form (no trailing space)
            if (v == QLatin1String("DELETE")) {
                Element *c0 = &k.mut().el;
                if (Element *val = tableValue(c0, sk->key)) {
                    val->children.clear();
                    val->parts.clear();
                    val->appendChild(Element::leaf(0x0006, QByteArray(6, '\0')));
                }
                setU8(tableValue(c0, sk->key + 1), 0);
                return changed();
            }
        }
        if (get)
            return present ? ok(C + u'*' + kind) : ok();
        return fail(why::invalidCommand(v));
    }
    if (!present) {
        // PWM§2 [V]: without the built-in ACTIVE answers 0 and a SET of it does nothing;
        // every other property is the location error.
        if (kind == QLatin1String("WINDOW_MASK") && prop == QLatin1String("ACTIVE") && (get || set))
            return get ? ok(QStringLiteral("0")) : ok();
        return fail(why::atLocation(kind));
    }
    const bool windowMask = kind == QLatin1String("WINDOW_MASK");
    // A location without a verb is answered with the location (PWM§2 [V]).
    if (windowMask && v.isEmpty())
        return fail(why::invalidCommand(c.location));

    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QString::fromLatin1(cb ? cb->objectType : sk->objectType));
    if (prop == QLatin1String("ACTIVE")) {
        auto flagEl = [&](bool write) {
            Element *c0 = write ? &k.mut().el : const_cast<Element *>(rd);
            return cb ? kid(c0, cb->flag) : tableValue(c0, sk->key + 1);
        };
        if (get)
            return ok(getU8(flagEl(false), 1) ? QStringLiteral("1") : QStringLiteral("0"));
        if (set) {
            if (windowMask && c.args.isEmpty())
                return fail(why::arguments()); // PWM§2 [V]
            setU8(flagEl(true), boolArg(c.args) ? 1 : 0);
            return changed();
        }
        return fail(why::invalidCommand(v));
    }

    // Field accessors on the holder.
    auto child = [&](bool write, quint16 id) { return kid(holder(write), id); };
    auto entry = [&](bool write, quint32 key) { return tableValue(holder(write), key); };
    auto boolField = [&](Element *r, const std::function<Element *()> &w, quint8 def) -> Reply {
        if (get)
            return ok(getU8(r, def) ? QStringLiteral("1") : QStringLiteral("0"));
        if (!set)
            return fail(why::invalidCommand(v));
        setU8(w(), boolArg(c.args) ? 1 : 0);
        return changed();
    };
    auto floatField = [&](Element *r, const std::function<Element *()> &w, float def, double lo, double hi, int component = 0) -> Reply {
        if (get)
            return ok(fmt::shortFloat(getF32(r, def, component)));
        if (!set)
            return fail(why::invalidCommand(v));
        QString why;
        const auto f = parseFloat(c.args, &why);
        if (!f)
            return fail(why);
        const float x = float(std::clamp(double(*f), lo, hi));
        Element *e = w();
        if (component == 0 && (!e || e->payloadSize() <= 4)) {
            setF32(e, x);
        } else if (e) {
            QByteArray b = e->payload();
            std::memcpy(b.data() + 4 * component, &x, 4);
            e->setPayload(b);
        }
        return changed();
    };
    auto intField = [&](Element *r, const std::function<Element *()> &w, qint32 def) -> Reply {
        if (get)
            return ok(QString::number(r ? qint32(getU32(r)) : def));
        if (!set)
            return fail(why::invalidCommand(v));
        QString why;
        const auto f = parseFloat(c.args, &why);
        if (!f)
            return fail(why);
        setU32(w(), quint32(qint32(std::trunc(double(*f)))));
        return changed();
    };
    auto vec2Field = [&](Element *r, const std::function<Element *()> &w, std::array<float, 2> def) -> Reply {
        if (get)
            return ok(fmt::fixedList({getF32(r, def[0], 0), getF32(r, def[1], 1)}));
        if (!set)
            return fail(why::invalidCommand(v));
        QString why;
        const auto f = parseFloats(c.args, 2, &why);
        if (!f)
            return fail(why);
        if (Element *e = w())
            e->setPayload(f32Bytes({(*f)[0], (*f)[1]}));
        return changed();
    };
    auto bitsField = [&](Element *r, const std::function<Element *()> &w, quint32 def, int max) -> Reply {
        if (get)
            return ok(bitsText(r ? getU32(r) : def, max));
        if (!set)
            return fail(why::invalidCommand(v));
        setU32(w(), bitsArg(c.args, max));
        return changed();
    };
    // Enums: `minusOne` stores −1 for anything but a name (Look-At, Key);
    // else a number or unknown name is refused (Window Mask, Virtual Window).
    auto enumField = [&](const auto &items, Element *r, const std::function<Element *()> &w, quint32 def, bool minusOne) -> Reply {
        if (get)
            return ok(enumName(items, r ? getU32(r) : def));
        if (!set)
            return fail(why::invalidCommand(v));
        const auto e = enumArg(items, c.args.value(0));
        if (!e && !minusOne)
            return fail(kArgsInvalid);
        setU32(w(), e ? *e : 0xFFFFFFFFu);
        return changed();
    };
#define RD(id) child(false, id), [&] { return child(true, id); }
#define RT(key) entry(false, key), [&] { return entry(true, key); }

    // --- Glow (PB4F§1) ------------------------------------------------------------------
    if (kind == QLatin1String("GLOW")) {
        if (prop == QLatin1String("BLUR_WIDTH"))
            return floatField(RD(0x0C01), 17, -HUGE_VAL, HUGE_VAL);
        if (prop == QLatin1String("STRENGTH"))
            return floatField(RD(0x0C02), 1, -HUGE_VAL, HUGE_VAL);
        if (prop == QLatin1String("OBJECT_STRENGTH"))
            return floatField(RD(0x0C03), 0, -HUGE_VAL, HUGE_VAL);
        if (prop == QLatin1String("DRAW_TEXTURE"))
            return intField(RD(0x0C04), 0);
        if (prop == QLatin1String("USE_COLOR"))
            return intField(RD(0x0C06), 0);
        if (prop == QLatin1String("TEXTURED"))
            return intField(RD(0x0C08), 0);
        if (prop == QLatin1String("TEXTURE_UNIT")) {
            // Stored as unit − 1 (unit 3 → 2), read back as u32 (−1 → 4294967295).
            if (get)
                return ok(QString::number(quint32(getU32(child(false, 0x0C05), 0) + 1u)));
            if (!set)
                return fail(why::invalidCommand(v));
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            setU32(child(true, 0x0C05), quint32(qint32(std::trunc(double(*f)))) - 1u);
            return changed();
        }
        if (prop == QLatin1String("DATA") && get) {
            const Element *h = holder(false);
            const auto col = getVec(boxedColor(const_cast<Element *>(path(h, {0x0C07, 0x0600})), 0x0603), 4, {0.8f, 0.8f, 0.8f, 1});
            return ok(QStringLiteral("%1 %2 %3 %4 %5 %6 { %7 } %8")
                          .arg(fmt::fixed(getF32(kid(h, 0x0C01), 17)), fmt::fixed(getF32(kid(h, 0x0C02), 1)), fmt::fixed(getF32(kid(h, 0x0C03), 0)))
                          .arg(qint32(getU32(kid(h, 0x0C04))))
                          .arg(getU32(kid(h, 0x0C05)) + 1u)
                          .arg(qint32(getU32(kid(h, 0x0C08))))
                          .arg(fmt::fixedList({col[0], col[1], col[2]}))
                          .arg(qint32(getU32(kid(h, 0x0C06)))));
        }
        if (!steps.isEmpty() && steps.first() == QLatin1String("COLOR")) {
            // A classic material sub-object (PB4F§1); COLOR itself has no GET / SET.
            const QString sub = steps.mid(1).join(u'*');
            if (sub.isEmpty())
                return fail(why::invalidCommand(v));
            if (sub == QLatin1String("OBJECT_TYPE") && get)
                return ok(QStringLiteral("Material"));
            if (sub == QLatin1String("LIT") || sub == QLatin1String("BASE_COLOR"))
                return fail(why::invalidCommand(v));
            Element *m = get ? const_cast<Element *>(path(holder(false), {0x0C07, 0x0600})) : path(holder(true), {0x0C07, 0x0600});
            if (!m)
                return fail(why::invalidCommand(v));
            bool dirty = false;
            Reply r = classicMaterialProps(m, sub, c, &dirty);
            if (!get && !r.error)
                m_rt.containerChanged(k);
            return r;
        }
        return fail(why::invalidCommand(v));
    }

    // --- Clipper target (PB4F§2.1) ----------------------------------------------------------
    if (kind == QLatin1String("CLIPPER_TARGET")) {
        if (prop == QLatin1String("PLANES"))
            return bitsField(RD(0x0811), 1, 6);
        return fail(why::invalidCommand(v));
    }

    // --- Look-At (PB4F§3) -------------------------------------------------------------------
    if (kind == QLatin1String("LOOK_AT")) {
        if (prop == QLatin1String("AUTO_ROTATION"))
            return enumField(kAutoRotation, RD(0x0831), 0, true);
        if (prop == QLatin1String("BILLBOARD_AXIS"))
            return enumField(kBillboardAxis, RD(0x0832), 2, true);
        if (prop == QLatin1String("BILLBOARD_KEEP_SIZE"))
            return boolField(RD(0x0833), 0);
        return fail(why::invalidCommand(v));
    }

    // --- Z-Sort Priority (PB4F§4): ACTIVE only ----------------------------------------------
    if (kind == QLatin1String("PRIORITY"))
        return fail(why::invalidCommand(v));

    // --- Window Mask (PB4F§7) -------------------------------------------------------------
    if (kind == QLatin1String("WINDOW_MASK")) {
        if (prop == QLatin1String("POSITION") || prop == QLatin1String("SIZE")) {
            const bool pos = prop == QLatin1String("POSITION");
            const quint16 a = pos ? 0x0A01 : 0x0A03, b = pos ? 0x0A02 : 0x0A04;
            const float def = pos ? 0 : 10;
            if (get)
                return ok(fmt::fixedList({getF32(child(false, a), def), getF32(child(false, b), def)}));
            if (!set)
                return fail(why::invalidCommand(v));
            QString why;
            const auto f = parseFloats(c.args.mid(0, 2), 2, &why); // further numbers are ignored (PWM§2 [V])
            if (!f)
                return fail(why);
            setF32(child(true, a), (*f)[0]);
            setF32(child(true, b), (*f)[1]);
            return changed();
        }
        if (prop == QLatin1String("TRACK*ACTIVE")) {
            if (set && c.args.isEmpty())
                return fail(why::arguments());
            return boolField(RD(0x0A06), 0);
        }
        if (prop == QLatin1String("TRACK*OBJECT_ORIGIN")) {
            if (set && c.args.isEmpty())
                return fail(why::arguments());
            return enumField(kOrigin, RT(1), 3, false);
        }
        if (prop == QLatin1String("TRACK*OBJECT")) {
            // `CONTAINER|T0/<path>` in 0A07, present only when set (PB4F§7). GET answers the
            // handle, a space and the container's name; a SET that names no container of the
            // scene — nothing, a bare name, an unknown handle, text — clears it (PWM§2 [V]).
            if (get) {
                const QString ref = getString(child(false, 0x0A07));
                if (ref.isEmpty())
                    return ok();
                Scene *s = m_rt.scene(k.scene);
                Container *t = s ? m_rt.byPath(*s, ref.section(QLatin1String("T0/"), 1)) : nullptr;
                return ok(t ? loc(t->handle) + u' ' + getString(kid(&t->get().el, 0x0317)) : QString());
            }
            if (!set)
                return fail(why::invalidCommand(v));
            const QString t = c.raw.trimmed();
            Element *h = holder(true);
            // A container handle, or the scene's tree path `#s*TREE*$name` / `#s*TREE*/1/2`.
            Container *target = nullptr;
            Scene *own = m_rt.scene(k.scene);
            const QStringList parts = t.split(u'*');
            if (parts.size() == 1 && t.startsWith(u'#')) {
                target = containerOf(t);
            } else if (own && parts.size() == 3 && parts[1] == QLatin1String("TREE") && sceneOf(parts[0]) == own) {
                if (parts[2].startsWith(u'/')) {
                    target = m_rt.byPath(*own, parts[2].mid(1));
                } else if (parts[2].startsWith(u'$')) {
                    const QList<Container *> *level = &own->roots;
                    for (const QString &n : parts[2].mid(1).split(u'$')) {
                        std::function<Container *(const QList<Container *> &)> find = [&](const QList<Container *> &l) -> Container * {
                            for (Container *x : l) {
                                if (getString(kid(&x->get().el, 0x0317)) == n)
                                    return x;
                                if (Container *f = find(x->children))
                                    return f;
                            }
                            return nullptr;
                        };
                        target = find(*level);
                        if (!target)
                            break;
                        level = &target->children;
                    }
                }
            }
            if (target && target->scene != k.scene)
                target = nullptr;
            if (!target) {
                removeChildren(h, 0x0A07);
                return changed();
            }
            const QString ref = QStringLiteral("CONTAINER|T0/") + m_rt.pathOf(*target);
            if (Element *e = kid(h, 0x0A07))
                setString(e, ref);
            else
                setChild(h, Element::leaf(0x0A07, stringBytes(ref)), 0x0007);
            return changed();
        }
        return fail(why::invalidCommand(v));
    }

    // --- Projector Source / Target (PB4F§9) ---------------------------------------------------
    if (kind == QLatin1String("PROJECTOR")) {
        if (prop == QLatin1String("FOVY"))
            return floatField(RD(0x0665), 45, -HUGE_VAL, HUGE_VAL);
        if (prop == QLatin1String("LAYER"))
            return bitsField(RD(0x0666), 0xFF, 8);
        if (prop == QLatin1String("SHOW"))
            return boolField(RD(0x0667), 1);
        if (prop == QLatin1String("TEX_BIAS") || prop == QLatin1String("TEX_SCALE")) {
            // Read back but not stored in the file (PB4F§9): the side table.
            const QString key = kind + u'*' + prop;
            const QString def = prop == QLatin1String("TEX_BIAS") ? QStringLiteral("0 0 0 0") : QStringLiteral("1 1 1 1");
            if (get)
                return ok(k.get().side.value(key, def));
            if (!set)
                return fail(why::invalidCommand(v));
            QString why;
            const auto f = parseFloats(c.args, 4, &why);
            if (!f)
                return fail(why);
            k.mut().side.insert(key, fmt::shortList(*f));
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (kind == QLatin1String("PROJECTION_TARGET")) {
        if (prop == QLatin1String("APPLY_MATERIAL"))
            return boolField(RD(0x0668), 1);
        if (prop == QLatin1String("LAYER"))
            return bitsField(RD(0x0663), 1, 8);
        return fail(why::invalidCommand(v));
    }

    // --- Instancing (PB4F§8) -----------------------------------------------------------------
    if (kind == QLatin1String("INSTANCING_PLUGIN")) {
        if (prop == QLatin1String("PRODUCER*TRACK*OBJECT*ACTIVE"))
            return boolField(RT(2), 0);
        if (prop == QLatin1String("PRODUCER*TRACK*OBJECT")) {
            // Key 1: the producer's tree path without a prefix; setting it switches ACTIVE on.
            if (get) {
                const QString p = getString(entry(false, 1));
                Scene *s = m_rt.scene(k.scene);
                Container *t = s && !p.isEmpty() ? m_rt.byPath(*s, p) : nullptr;
                return ok(t ? loc(t->handle) : QString());
            }
            if (!set)
                return fail(why::invalidCommand(v));
            const QString t = c.raw.trimmed();
            if (t.isEmpty()) {
                setString(entry(true, 1), QString());
                return changed();
            }
            Container *target = containerOf(t);
            if (!target)
                return fail(why::invalidLocation());
            setString(entry(true, 1), m_rt.pathOf(*target));
            setU8(entry(true, 2), 1);
            return changed();
        }
        return fail(why::invalidCommand(v));
    }
    if (kind == QLatin1String("INSTANCING_PRODUCER_PLUGIN"))
        return fail(why::invalidCommand(v));

    // --- Virtual Window (PB4F§10) ----------------------------------------------------------
    if (prop == QLatin1String("PROJECTION_SOURCE"))
        return enumField(kProjectionSource, RT(1), 0, false);
    if (prop == QLatin1String("CAMERA"))
        return intField(RT(2), 1);
    if (prop == QLatin1String("SCREEN*POSITION"))
        return vec2Field(RT(3), {0, 0});
    if (prop == QLatin1String("SCREEN*DIMENSION"))
        return vec2Field(RT(4), {100, 100});
    if (prop == QLatin1String("SOFT_BORDER"))
        return floatField(RT(7), 50, 0, 100);
    if (prop == QLatin1String("PROJECTION_TEXTURE")) {
        // A GFX channel / texture name: no channels in OBC, a name reads back empty (PB4F§10).
        if (get)
            return ok();
        if (!set)
            return fail(why::invalidCommand(v));
        if (c.raw.trimmed().isEmpty())
            return fail(why::arguments());
        return ok();
    }
    if (prop == QLatin1String("FALLBACK_TEXTURE") && get)
        return ok(); // the fallback image (empty object slot 6)
    if (steps.first() == QLatin1String("FALLBACK_TEXTURE") && steps.size() == 2) {
        const QString f = steps[1];
        const Element *rec = entry(false, 8);
        auto recU32 = [&](int off, quint32 def) {
            const QByteArray b = rec ? rec->payload() : QByteArray();
            return b.size() >= off + 4 ? qFromLittleEndian<quint32>(b.constData() + off) : def;
        };
        auto writeRec = [&](int off, const QByteArray &bytes) {
            Element *e = entry(true, 8);
            QByteArray b = e ? e->payload() : QByteArray();
            if (b.size() < SamplerAniso + 8)
                b = vwSamplerDefault();
            std::memcpy(b.data() + off, bytes.constData(), size_t(bytes.size()));
            if (e)
                e->setPayload(b);
        };
        struct S {
            const char *name;
            quint32 key;
            int table; // 0 min/mag, 1 mip, 2 wrap
        };
        static const S fields[] = {{"FILTER_MIN", 3, 0}, {"FILTER_MAG", 4, 0}, {"FILTER_MIP", 5, 1}, {"WRAP_U", 6, 2}, {"WRAP_V", 7, 2}};
        for (const S &s : fields) {
            if (f != QLatin1String(s.name))
                continue;
            const quint32 cur = recU32(samplerOffset(s.key), s.table == 1 ? 0 : 2);
            if (get)
                return ok(s.table == 0 ? enumName(kFilterMinMag, cur) : s.table == 1 ? enumName(kFilterMip, cur) : enumName(kWrap, cur));
            if (!set)
                return fail(why::invalidCommand(v));
            const QString a = c.args.value(0);
            const auto e = s.table == 0 ? enumArg(kFilterMinMag, a) : s.table == 1 ? enumArg(kFilterMip, a) : enumArg(kWrap, a);
            if (!e)
                return fail(kArgsInvalid);
            writeRec(samplerOffset(s.key), u32Bytes(*e));
            return changed();
        }
        if (f == QLatin1String("ANISOTROPIC")) {
            const QByteArray b = rec ? rec->payload() : QByteArray();
            const float cur = b.size() >= SamplerAniso + 4 ? f32(b.mid(SamplerAniso, 4)) : 1.0f;
            if (get)
                return ok(fmt::shortFloat(cur));
            if (!set)
                return fail(why::invalidCommand(v));
            QString why;
            const auto x = parseFloat(c.args, &why);
            if (!x)
                return fail(why);
            const float a = std::clamp(*x, 1.0f, 16.0f);
            writeRec(SamplerAnisoOn, QByteArray(1, a > 1.0f ? '\1' : '\0'));
            writeRec(SamplerAniso, f32Bytes({a}));
            return changed();
        }
    }
#undef RD
#undef RT
    return fail(why::invalidCommand(v));
}

// Key (PB4F§5): the 05A0 fields of 0311 replace the side table.
Reply Commands::keyBuiltIn(Container &k, ParsedCommand &c, int first)
{
    const QString prop = c.steps.mid(first).join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    auto field = [&](bool write, quint16 id) {
        return write ? path(&k.mut().el, {0x0311, 0x05A0, id}) : const_cast<Element *>(path(&k.get().el, {0x0311, 0x05A0, id}));
    };
    auto changed = [&] {
        m_rt.containerChanged(k);
        return ok();
    };
    struct B {
        const char *name;
        quint16 id;
        quint8 def;
    };
    static const B bools[] = {{"DRAW_RGB", 0x05A5, 1}, {"DRAW_KEY", 0x05A4, 1}, {"AAKO", 0x05A1, 0}, {"AUTOMATIC_ALPHA", 0x05A3, 1},
                              {"SECOND_KEY", 0x05A7, 0}, {"COMBINE_WITH_BG_KEY", 0x05A8, 0}, {"DRAW_DEPTH_ONLY", 0x05A9, 0},
                              {"SEPARATE_DEPTH_PASS", 0x05AA, 0}};
    for (const B &b : bools) {
        if (prop != QLatin1String(b.name))
            continue;
        if (get)
            return ok(getU8(field(false, b.id), b.def) ? QStringLiteral("1") : QStringLiteral("0"));
        if (!set)
            return fail(why::invalidCommand(v));
        setU8(field(true, b.id), boolArg(c.args) ? 1 : 0);
        return changed();
    }
    if (prop == QLatin1String("ALPHA")) {
        if (get)
            return ok(fmt::shortFloat(getF32(field(false, 0x05A2), 1) * 100.0f));
        if (!set)
            return fail(why::invalidCommand(v));
        QString why;
        const auto f = parseFloat(c.args, &why);
        if (!f)
            return fail(why);
        setF32(field(true, 0x05A2), float(std::clamp(double(*f), 0.0, 100.0) / 100.0));
        return changed();
    }
    if (prop == QLatin1String("RENDER_MODE")) {
        if (get)
            return ok(enumName(kKeyRenderMode, getU32(field(false, 0x05A6), 0)));
        if (!set)
            return fail(why::invalidCommand(v));
        const auto e = enumArg(kKeyRenderMode, c.args.value(0));
        setU32(field(true, 0x05A6), e ? *e : 0xFFFFFFFFu); // a number stores −1 (PB4F§0)
        return changed();
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("KEY"));
    if (prop == QLatin1String("ACTIVE")) {
        if (get)
            return ok(getU8(kid(&k.get().el, 0x0312), 1) ? QStringLiteral("1") : QStringLiteral("0"));
        if (!set)
            return fail(why::invalidCommand(v));
        setU8(kid(&k.mut().el, 0x0312), boolArg(c.args) ? 1 : 0);
        return changed();
    }
    return fail(why::invalidCommand(v));
}

// The six scene clipper planes `<scene>*CLIPPER1` … `CLIPPER6` (PB4F§2.2):
// 0690 › 06AE › 06AE › 6 × 0812.
Reply Commands::sceneClipper(Scene &s, int n, ParsedCommand &c, int first)
{
    const QString prop = c.steps.mid(first).join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *plane = kid(path(s.document(), {0x06AE, 0x06AE}), 0x0812, n - 1);
    if (!plane)
        return fail(why::internal());
    auto changed = [&] {
        m_rt.globalsChanged(s);
        return ok();
    };
    if (prop.isEmpty())
        return get ? ok(loc(s.handle) + QStringLiteral("*CLIPPER") + QString::number(n)) : fail(why::invalidCommand(v));
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("Clipper"));
    struct B {
        const char *name;
        quint16 id;
    };
    static const B bools[] = {{"ACTIVE", 0x0815}, {"REVERSE", 0x0817}, {"SHOW", 0x0816}, {"TRACK*ACTIVE", 0x0814}};
    for (const B &b : bools) {
        if (prop != QLatin1String(b.name))
            continue;
        if (get)
            return ok(getU8(kid(plane, b.id)) ? QStringLiteral("1") : QStringLiteral("0"));
        if (!set)
            return fail(why::invalidCommand(v));
        setU8(kid(plane, b.id), boolArg(c.args) ? 1 : 0);
        return changed();
    }
    auto vec = [&](quint16 outer, quint16 inner) { return boxed(plane, outer, inner); };
    if (prop == QLatin1String("POSITION") || prop == QLatin1String("ROTATION")) {
        Element *e = prop == QLatin1String("POSITION") ? vec(0x0818, 0x0650) : vec(0x0819, 0x0670);
        if (get) {
            const auto a = getVec(e, 3);
            return ok(fmt::shortList({a[0], a[1], a[2]}));
        }
        if (!set)
            return fail(why::invalidCommand(v));
        QString why;
        const auto f = parseFloats(c.args, 3, &why);
        if (!f)
            return fail(why);
        setVec(e, f->constData(), 3);
        return changed();
    }
    if (prop == QLatin1String("DATA") && get) {
        // [I] order: ACTIVE, POSITION, ROTATION (seven values, PB4F§2.2).
        const auto p = getVec(vec(0x0818, 0x0650), 3), r = getVec(vec(0x0819, 0x0670), 3);
        return ok(QStringLiteral("%1 %2 %3").arg(getU8(kid(plane, 0x0815))).arg(fmt::shortList({p[0], p[1], p[2]}), fmt::shortList({r[0], r[1], r[2]})));
    }
    if (prop == QLatin1String("TRACK*OBJECT")) {
        // 0813: the container's tree path without a prefix, first in the plane, only when set.
        if (get) {
            const QString p = getString(kid(plane, 0x0813));
            Container *t = p.isEmpty() ? nullptr : m_rt.byPath(s, p);
            return ok(t ? loc(t->handle) + u' ' + getString(kid(&t->get().el, 0x0317)) : QString());
        }
        if (!set)
            return fail(why::invalidCommand(v));
        const QString t = c.raw.trimmed();
        if (t.isEmpty()) {
            removeChildren(plane, 0x0813);
            return changed();
        }
        Container *target = containerOf(t);
        if (!target)
            return fail(why::invalidLocation());
        if (Element *e = kid(plane, 0x0813))
            setString(e, m_rt.pathOf(*target));
        else
            plane->insertChild(plane->children.empty() ? 0 : plane->partOfChild(0), Element::leaf(0x0813, stringBytes(m_rt.pathOf(*target))));
        return changed();
    }
    return fail(why::invalidCommand(v));
}

} // namespace obc::native
