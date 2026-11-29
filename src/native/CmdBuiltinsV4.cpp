// R2h container built-ins (render/v4/r2h.md R4H§4.2, §8–10; scene-data.md
// S§6.1, §6.2, §13.6): Shadow Caster / Shadow Receiver (container objects
// 031E / 0320 with their flags 031F / 0321) and the V4 property-slot plugins
// Light Layer (slot 0x0D), Masking (0x0F) and Texture Slot (0x1B).
#include "Commands.h"
#include "Elements.h"
#include "Format.h"
#include "Model.h"
#include "Props.h"

#include <cmath>

namespace obc::native {

using namespace el;

namespace {

Element entry(quint32 key, Element value)
{
    Element e(0x0007);
    e.setPayload(u32Bytes(key));
    e.appendChild(std::move(value));
    return e;
}
Element valueLeaf(const QByteArray &bytes) { return Element::leaf(0x0410, bytes); }
Element header(quint32 cls)
{
    QByteArray h(2, '\0');
    h += u32Bytes(cls);
    return Element::leaf(0x0006, h);
}
Element emptyTexture()
{
    Element v(0x0410);
    v.appendChild(Element::leaf(0x0006, QByteArray(6, '\0')));
    return v;
}

// A layer / light list "1 2 3 " (each followed by a space, R4H§4.2) ↔ bit n−1.
QString bitList(quint32 bits)
{
    QString s;
    for (int i = 0; i < 32; ++i)
        if (bits & (1u << i))
            s += QString::number(i + 1) + u' ';
    return s;
}
std::optional<quint32> parseBitList(const QStringList &args)
{
    quint32 bits = 0;
    for (const QString &a : args) {
        bool ok = false;
        const double v = a.toDouble(&ok);
        if (!ok)
            return std::nullopt;
        const int n = int(v);
        if (n >= 1 && n <= 32)
            bits |= 1u << (n - 1);
    }
    return bits;
}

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

// --- Texture Slot (specs/plugins/ts.md PTS) -----------------------------------------
// Enums are names only (PTS§3); the numbers are the file values (PTS§4).
const char *const kBlendColor[] = {"KEEP", "REPLACE", "ADD", "AVERAGE", "COLORBURN", "COLORDODGE", "DARKEN",
                                   "DIFFERENCE", "EXCLUSION", "GLOW", "HARDLIGHT", "HARDMIX", "LIGHTEN", "LINEARBURN",
                                   "LINEARDODGE", "LINEARLIGHT", "MULTIPLY", "NEGATION", "NORMAL", "OVERLAY", "PHOENIX",
                                   "PINLIGHT", "REFLECT", "SCREEN", "SOFTLIGHT", "SUBTRACT", "VIVIDLIGHT", "DECAL"};
const char *const kBlendAlpha[] = {"KEEP", "REPLACE", "MULTIPLY", "ADD", "SUBTRACT", "REVERSE_SUBTRACT", "NEGATE"};
const char *const kTarget[] = {"BASE_COLOR", "EMISSIVE"};
const char *const kTexGen[] = {"VERTEX", "SPHERICAL", "REFLECTION", "LINEAR"};
const char *const kSwizzle[] = {"R", "G", "B", "A", "ZERO", "ONE"};
const char *const kFilter[] = {"NONE", "NEAREST", "LINEAR"};
const char *const kWrap[] = {"REPEAT", nullptr, "CLAMP", "CLAMP_TO_BORDER"}; // 1 unused [?]

template<size_t N> QString enumText(const char *const (&names)[N], quint32 v)
{
    return v < N && names[v] ? QString::fromLatin1(names[v]) : QString::number(v); // out of range: the number (PTS§4)
}
template<size_t N> std::optional<quint32> enumValue(const char *const (&names)[N], const QString &a)
{
    for (size_t i = 0; i < N; ++i)
        if (names[i] && a == QLatin1String(names[i]))
            return quint32(i);
    return std::nullopt;
}

// The 69-byte sampler of key 3 (PTS§7): u32 1, pairs (3 MIN, 4 MAG, 5 MIP,
// 6 WRAP_U, 7 WRAP_V, 8 ?), id 9 with a u8, id 0x0A with the f32 anisotropy, u32 2.
constexpr int kSamplerSize = 69;
QByteArray defaultSampler()
{
    QByteArray b = u32Bytes(1);
    for (quint32 id = 3; id <= 8; ++id)
        b += u32Bytes(id) + u32Bytes(id <= 5 ? 2 : 0);
    b += u32Bytes(9) + QByteArray(1, '\1');
    b += u32Bytes(0x0A) + f32Bytes({8.0f});
    b += u32Bytes(2);
    return b;
}
// Byte offsets of the values in the block.
int samplerOffset(const QString &field)
{
    if (field == QLatin1String("TEXTURE*FILTER_MIN"))
        return 8;
    if (field == QLatin1String("TEXTURE*FILTER_MAG"))
        return 16;
    if (field == QLatin1String("TEXTURE*FILTER_MIP"))
        return 24;
    if (field == QLatin1String("TEXTURE*WRAP_U"))
        return 32;
    if (field == QLatin1String("TEXTURE*WRAP_V"))
        return 40;
    return -1;
}
constexpr int kAnisoOffset = 61;

// The 202D table of a new slot: every key, in the engine's order, with the
// PTS§3 defaults, then the object trailer (PTS§7).
Element slotTable(const QString &name)
{
    Element t(0x202D);
    t.appendChild(Element::leaf(0x3FFE, u32Bytes(1)));
    auto u8v = [](quint8 v) { return valueLeaf(QByteArray(1, char(v))); };
    auto u32v = [](quint32 v) { return valueLeaf(u32Bytes(v)); };
    auto f2 = [](float a, float b) { return valueLeaf(f32Bytes({a, b})); };
    auto f1 = [](float a) { return valueLeaf(f32Bytes({a})); };
    t.appendChild(entry(2, emptyTexture()));
    t.appendChild(entry(1, valueLeaf(stringBytes(name))));
    t.appendChild(entry(4, u32v(0)));
    t.appendChild(entry(3, valueLeaf(defaultSampler())));
    t.appendChild(entry(5, f1(1)));
    t.appendChild(entry(0x19, f2(0, 0)));
    t.appendChild(entry(7, f2(0, 0)));
    t.appendChild(entry(0x17, f2(1, 1)));
    t.appendChild(entry(0x18, f2(0.5f, 0.5f)));
    t.appendChild(entry(8, f2(1, 1)));
    t.appendChild(entry(9, f2(0.5f, 0.5f)));
    t.appendChild(entry(0x0A, f2(0.5f, 0.5f)));
    t.appendChild(entry(6, f1(0)));
    t.appendChild(entry(0x13, f1(0)));
    t.appendChild(entry(0x14, f1(0)));
    t.appendChild(entry(0x15, u8v(0)));
    t.appendChild(entry(0x0B, u32v(0)));
    t.appendChild(entry(0x0C, u32v(18)));
    t.appendChild(entry(0x0D, u32v(2)));
    for (quint32 k = 0; k < 4; ++k)
        t.appendChild(entry(0x0E + k, u32v(k)));
    t.appendChild(entry(0x12, u8v(1)));
    t.appendChild(entry(0x16, u8v(1)));
    t.appendChild(entry(0x1A, u8v(1)));
    appendTrailer(t);
    return t;
}

// The slot list value (202C key 1): <0410 <2004 [n, 0]> <2005 n × (<0006 cls 0x016B> <202D>)>.
Element *slotListValue(Element *c) { return tableValue(kid(tableValue(c, 0x1B), 0x202C), 1); }
const Element *slotListValue(const Element *c) { return tableValue(kid(tableValue(c, 0x1B), 0x202C), 1); }

// The slot tables in stored order. Lists written by OBC before PTS
// (<0001 <0006> <202D>> items) are read too.
QList<const Element *> slotTables(const Element *c)
{
    QList<const Element *> out;
    const Element *list = slotListValue(c);
    if (!list)
        return out;
    if (const Element *pairs = kid(list, 0x2005)) {
        for (const Element &e : pairs->children)
            if (e.id == 0x202D)
                out << &e;
    } else {
        for (const Element &it : list->children)
            if (it.id == 0x0001)
                if (const Element *t = kid(&it, 0x202D))
                    out << t;
    }
    return out;
}
QString slotName(const Element *t) { return getString(tableValue(t, 1)); }
int slotIndex(const Element *c, const QString &name)
{
    const QList<const Element *> ts = slotTables(c);
    for (int i = 0; i < ts.size(); ++i)
        if (slotName(ts[i]) == name)
            return i;
    return -1;
}

// Rewrites the list from (header, table) pairs: the count form of PTS§7.
void writeSlotList(Element *list, std::vector<std::pair<Element, Element>> pairs)
{
    list->children.clear();
    list->parts.clear();
    list->appendChild(Element::leaf(0x2004, u32Bytes(quint32(pairs.size())) + u32Bytes(0)));
    Element body(0x2005);
    for (auto &p : pairs) {
        body.appendChild(std::move(p.first));
        body.appendChild(std::move(p.second));
    }
    list->appendChild(std::move(body));
}
std::vector<std::pair<Element, Element>> slotPairs(const Element *list)
{
    std::vector<std::pair<Element, Element>> out;
    if (!list)
        return out;
    if (const Element *pairs = kid(list, 0x2005)) {
        for (size_t i = 0; i < pairs->children.size(); ++i)
            if (pairs->children[i].id == 0x202D)
                out.emplace_back(header(0x016B), pairs->children[i]);
    } else {
        for (const Element &it : list->children)
            if (it.id == 0x0001)
                if (const Element *t = kid(&it, 0x202D))
                    out.emplace_back(header(0x016B), *t);
    }
    return out;
}
// The writable table of slot `index`, upgrading an old list first.
Element *slotTableMut(Element *c, int index)
{
    Element *list = slotListValue(c);
    if (!list)
        return nullptr;
    if (!kid(list, 0x2005))
        writeSlotList(list, slotPairs(list));
    Element *pairs = kid(list, 0x2005);
    int n = 0;
    for (Element &e : pairs->children)
        if (e.id == 0x202D && n++ == index)
            return &e;
    return nullptr;
}
// A value of the slot table, added (with the trailer kept last) when an old slot lacks it.
Element *slotValue(Element *t, quint32 key, const Element &fallback)
{
    if (Element *v = tableValue(t, key))
        return v;
    const int trailer = t->childIndex(0x2101);
    if (trailer >= 0)
        t->insertChild(t->partOfChild(trailer), entry(key, fallback));
    else
        t->appendChild(entry(key, fallback));
    return tableValue(t, key);
}
const Element *slotDefault(quint32 key)
{
    static const Element defaults = slotTable(QString());
    return tableValue(&defaults, key);
}

// The plugin value (container key 0x1B) of a fresh Texture Slot plugin: Slot1 (PTS§1).
Element texturePluginTable()
{
    Element t(0x202C);
    Element list(0x0410);
    std::vector<std::pair<Element, Element>> pairs;
    pairs.emplace_back(header(0x016B), slotTable(QStringLiteral("Slot1")));
    writeSlotList(&list, std::move(pairs));
    t.appendChild(entry(1, std::move(list)));
    appendTrailer(t);
    return t;
}

QString quotedName(const QString &n) { return n.contains(u' ') ? u'"' + n + u'"' : n; }

} // namespace

Reply Commands::v4BuiltIn(Container &k, const QString &kind, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first + 1);
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *rd = const_cast<Element *>(&k.get().el);
    const QString C = loc(k.handle);
    auto changed = [&] { m_rt.containerChanged(k); };
    const QString prop = steps.join(u'*');
    auto parseNumber = [&](double *out) -> std::optional<Reply> {
        QString r;
        const auto n = parseFloat(c.args, &r);
        if (!n)
            return fail(r);
        *out = *n;
        return std::nullopt;
    };

    // --- Shadow Caster / Shadow Receiver (container objects) ------------------------
    if (kind == QLatin1String("SHADOW_CASTER") || kind == QLatin1String("SHADOW_RECEIVER")) {
        const bool caster = kind == QLatin1String("SHADOW_CASTER");
        const quint16 object = caster ? 0x031E : 0x0320, flag = caster ? 0x031F : 0x0321;
        const bool present = model::has(rd, object);
        if (steps.isEmpty()) {
            if (set && c.args.value(0) == QStringLiteral("%1*%1").arg(kind)) {
                // A fresh object with the defaults (R4H§4.2) [V values, I layout].
                Element holder;
                Element &o = holder.appendChild(Element(object));
                if (caster) {
                    o.appendChild(Element::leaf(0x0711, QByteArray(1, '\1')));
                    o.appendChild(Element::leaf(0x0712, f32Bytes({0, 0, 0, 0.3f})));
                    o.appendChild(Element::leaf(0x0713, u32Bytes(0xFF)));
                    o.appendChild(Element::leaf(0x0714, u32Bytes(1)));
                    Element clip(0x071D);
                    clip.appendChild(entry(1, valueLeaf(f32Bytes({1.0f}))));
                    clip.appendChild(entry(2, valueLeaf(f32Bytes({1000.0f}))));
                    o.appendChild(std::move(clip));
                } else {
                    o.appendChild(Element::leaf(0x0716, f32Bytes({1.0f})));
                    o.appendChild(Element::leaf(0x0717, QByteArray(1, '\1')));
                    o.appendChild(Element::leaf(0x0718, QByteArray(1, '\1')));
                    o.appendChild(Element::leaf(0x0719, QByteArray(1, '\0')));
                    o.appendChild(Element::leaf(0x071A, f32Bytes({1.0f})));
                    o.appendChild(Element::leaf(0x071B, u32Bytes(1)));
                    o.appendChild(Element::leaf(0x071C, QByteArray(1, '\1')));
                }
                Element *c0 = &k.mut().el;
                removeChildren(c0, object);
                if (!kid(c0, flag))
                    c0->appendChild(Element::leaf(flag, QByteArray(1, '\0')));
                const int f = c0->childIndex(flag);
                if (f >= 0 && f + 1 < int(c0->children.size()))
                    c0->insertChild(c0->partOfChild(f + 1), *holder.child(object));
                else
                    c0->appendChild(*holder.child(object));
                setU8(kid(c0, flag), 1);
                changed();
                return ok();
            }
            if (set)
                return fail(why::invalidParameter());
            if (v == QLatin1String("DELETE")) {
                Element *c0 = &k.mut().el;
                removeChildren(c0, object);
                setU8(kid(c0, flag), 0);
                changed();
                return ok();
            }
            if (get)
                return present ? ok(C + u'*' + kind) : ok();
            return fail(why::invalidCommand(v));
        }
        if (!present)
            return fail(why::atLocation(kind));
        auto el = [&](bool write, quint16 id) { return write ? path(&k.mut().el, {object, id}) : path(rd, {object, id}); };
        if (prop == QLatin1String("OBJECT_TYPE") && get)
            return ok(caster ? QStringLiteral("CShadowCaster") : QStringLiteral("CShadowReceiver"));
        if (prop == QLatin1String("ACTIVE")) {
            if (get)
                return ok(QString::number(getU8(kid(rd, flag), 1) != 0 ? 1 : 0));
            if (set) {
                double n = 0;
                if (auto r = parseNumber(&n))
                    return *r;
                setU8(kid(&k.mut().el, flag), n != 0);
                changed();
                return ok();
            }
            return fail(why::invalidCommand(v));
        }
        // Percent fields stored / 100 (caster ALPHA in 0712's A, receiver ALPHA 0716, KEY_VALUE 071A).
        auto percent = [&](quint16 id, int component) -> Reply {
            if (get)
                return ok(fmt::shortFloat(getF32(el(false, id), 1, component) * 100.0f));
            if (!set)
                return fail(why::invalidCommand(v));
            double n = 0;
            if (auto r = parseNumber(&n))
                return *r;
            const float x = float(std::clamp(n, 0.0, 100.0) / 100.0); // [I] clamp
            Element *e = el(true, id);
            if (component == 0)
                setF32(e, x);
            else {
                std::array<float, 4> col = getVec(e, 4, {0, 0, 0, 0.3f});
                col[size_t(component)] = x;
                setVec(e, col.data(), 4);
            }
            changed();
            return ok();
        };
        auto flagField = [&](quint16 id, quint8 def) -> Reply {
            if (get)
                return ok(QString::number(getU8(el(false, id), def) != 0 ? 1 : 0));
            if (!set)
                return fail(why::invalidCommand(v));
            double n = 0;
            if (auto r = parseNumber(&n))
                return *r;
            setU8(el(true, id), n != 0);
            changed();
            return ok();
        };
        auto bitsField = [&](quint16 id, quint32 def) -> Reply {
            if (get)
                return ok(bitList(getU32(el(false, id), def)));
            if (!set)
                return fail(why::invalidCommand(v));
            const auto bits = parseBitList(c.args);
            if (!bits)
                return fail(why::invalidParameter());
            setU32(el(true, id), *bits);
            changed();
            return ok();
        };
        if (caster) {
            if (prop == QLatin1String("ALPHA"))
                return percent(0x0712, 3);
            if (prop == QLatin1String("COLOR")) {
                const std::array<float, 4> col = getVec(el(false, 0x0712), 4, {0, 0, 0, 0.3f});
                if (get)
                    return ok(fmt::shortList({col[0], col[1], col[2]}));
                if (!set)
                    return fail(why::invalidCommand(v));
                QString r;
                const auto f = parseFloats(c.args, 3, &r);
                if (!f)
                    return fail(r);
                std::array<float, 4> w = col;
                for (int i = 0; i < 3; ++i)
                    w[size_t(i)] = std::clamp((*f)[i], 0.0f, 1.0f);
                setVec(el(true, 0x0712), w.data(), 4);
                changed();
                return ok();
            }
            if (prop == QLatin1String("AUTO_FADING"))
                return flagField(0x0711, 1);
            if (prop == QLatin1String("LAYER"))
                return bitsField(0x0713, 0xFF);
            if (prop == QLatin1String("LIGHTS"))
                return bitsField(0x0714, 1);
            if (prop == QLatin1String("CLIPPING")) {
                const Element *t = el(false, 0x071D);
                if (get)
                    return ok(QStringLiteral("{%1 %2}").arg(fmt::fixedN(getF32(tableValue(t, 1), 1), 6), fmt::fixedN(getF32(tableValue(t, 2), 1000), 6)));
                if (!set)
                    return fail(why::invalidCommand(v));
                QString r;
                const auto f = parseFloats(c.args, 2, &r);
                if (!f)
                    return fail(r);
                Element *w = el(true, 0x071D);
                setF32(tableValue(w, 1), (*f)[0]);
                setF32(tableValue(w, 2), (*f)[1]);
                changed();
                return ok();
            }
        } else {
            if (prop == QLatin1String("ALPHA"))
                return percent(0x0716, 0);
            if (prop == QLatin1String("KEY_VALUE"))
                return percent(0x071A, 0);
            if (prop == QLatin1String("CLIPPING"))
                return flagField(0x0717, 1);
            if (prop == QLatin1String("CULLING"))
                return flagField(0x0718, 1);
            if (prop == QLatin1String("DRAW_KEY"))
                return flagField(0x0719, 0);
            if (prop == QLatin1String("SHOW"))
                return flagField(0x071C, 1);
            if (prop == QLatin1String("LAYER"))
                return bitsField(0x071B, 1);
        }
        return fail(why::invalidCommand(v));
    }

    // --- V4 slot plugins ----------------------------------------------------------------
    struct SlotPlugin {
        const char *kind, *objectType;
        quint32 key, cls;
        quint16 table;
    };
    static const SlotPlugin plugins[] = {
        {"LIGHT_LAYER_PLUGIN", "LightLayerPlugin", 0x0D, 0x0132, 0x2021},
        {"MASKING_PLUGIN", "MaskingPlugin", 0x0F, 0x0133, 0x2022},
        {"TEXTURE_SLOT_PLUGIN", "TextureSlotPlugin", 0x1B, 0x016A, 0x202C},
    };
    const SlotPlugin *sp = nullptr;
    for (const SlotPlugin &p : plugins)
        if (kind == QLatin1String(p.kind))
            sp = &p;
    if (!sp)
        return fail(why::invalidCommand(v));
    auto table = [&](bool write) {
        Element *val = tableValue(write ? &k.mut().el : rd, sp->key);
        return val && slotClass(val) == sp->cls ? kid(val, sp->table) : nullptr;
    };
    const bool present = table(false) != nullptr;
    if (steps.isEmpty()) {
        if (v == QLatin1String("CREATE")) {
            const bool hasSlots = sp->key == 0x1B;
            if (hasSlots && present)
                return ok(); // a second CREATE keeps the slots [I, PTS§1 ?]
            Element *val = writableSlot(m_rt, k, sp->key);
            if (!val)
                return fail(why::notAvailable()); // a container without the V4 slot table
            val->children.clear();
            val->parts.clear();
            val->appendChild(header(sp->cls));
            Element t(sp->table);
            if (sp->key == 0x0D) {
                t.appendChild(entry(1, valueLeaf(u32Bytes(1))));
            } else if (sp->key == 0x0F) {
                t.appendChild(entry(1, valueLeaf(f32Bytes({0.0f}))));
                t.appendChild(entry(2, valueLeaf(f32Bytes({0.0f}))));
            } else {
                t = texturePluginTable(); // with Slot1 (PTS§1, §7)
            }
            val->appendChild(std::move(t));
            setU8(writableSlot(m_rt, k, sp->key + 1), 1);
            ContainerData &d = k.mut();
            for (auto it = d.side.begin(); it != d.side.end();)
                it = it.key().startsWith(kind + u'*') ? d.side.erase(it) : std::next(it);
            for (auto it = d.objects.begin(); it != d.objects.end();) {
                if (it.key().startsWith(kind + u'*')) {
                    m_rt.release(it.value());
                    it = d.objects.erase(it);
                } else {
                    ++it;
                }
            }
            if (hasSlots)
                renewObject(m_rt, k, kind + QStringLiteral("*SLOTS*Slot1"), Obj::BuiltInObject);
            changed();
            return ok();
        }
        if (set)
            return fail(QStringLiteral("parameter is invalid location ")); // the SET X*X form (R4H§8)
        if (v == QLatin1String("DELETE")) {
            Element *c0 = &k.mut().el;
            if (Element *val = tableValue(c0, sp->key)) {
                val->children.clear();
                val->parts.clear();
                val->appendChild(Element::leaf(0x0006, QByteArray(6, '\0')));
            }
            setU8(tableValue(c0, sp->key + 1), 0);
            ContainerData &d = k.mut();
            for (auto it = d.objects.begin(); it != d.objects.end();) {
                if (it.key().startsWith(kind + u'*')) {
                    m_rt.release(it.value());
                    it = d.objects.erase(it);
                } else {
                    ++it;
                }
            }
            changed();
            return ok();
        }
        if (get)
            return present ? ok(C + u'*' + kind) : ok();
        return fail(why::invalidCommand(v));
    }
    if (!present)
        return fail(why::atLocation(kind));
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QString::fromLatin1(sp->objectType));
    if (prop == QLatin1String("ACTIVE")) {
        if (get)
            return ok(QString::number(getU8(tableValue(rd, sp->key + 1), 1) != 0 ? 1 : 0));
        if (set) {
            double n = 0;
            if (auto r = parseNumber(&n))
                return *r;
            setU8(tableValue(&k.mut().el, sp->key + 1), n != 0);
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }

    if (sp->key == 0x0D) {
        // Light Layer (R4H§8) [V]: MASK u32 (GET default 1, -1 → 4294967295,
        // 2^32 → internal error); MASK*BIT SET <n> <0|1> (0-based).
        if (prop == QLatin1String("MASK")) {
            if (get)
                return ok(QString::number(getU32(tableValue(table(false), 1), 1)));
            if (!set)
                return fail(why::invalidCommand(v));
            double n = 0;
            if (auto r = parseNumber(&n))
                return *r;
            if (n >= 4294967296.0 || n < -2147483648.0)
                return fail(why::internal());
            setU32(tableValue(table(true), 1), n < 0 ? quint32(qint32(n)) : quint32(n));
            changed();
            return ok();
        }
        if (prop == QLatin1String("MASK*BIT") && set) {
            if (c.args.size() != 2)
                return fail(why::arguments());
            bool ok1 = false, ok2 = false;
            const int bit = c.args[0].toInt(&ok1);
            const double on = c.args[1].toDouble(&ok2);
            if (!ok1 || !ok2 || bit < 0 || bit > 31)
                return fail(why::invalidParameter()); // [I]
            Element *e = tableValue(table(true), 1);
            const quint32 m = getU32(e, 1);
            setU32(e, on != 0 ? (m | (1u << bit)) : (m & ~(1u << bit)));
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (sp->key == 0x0F) {
        // Masking (R4H§9) [V]: TONEMAP, GAMMA f32, fresh 0, not clamped.
        const quint32 key = prop == QLatin1String("TONEMAP") ? 1 : prop == QLatin1String("GAMMA") ? 2 : 0;
        if (!key)
            return fail(why::invalidCommand(v));
        if (get)
            return ok(fmt::shortFloat(getF32(tableValue(table(false), key), 0)));
        if (!set)
            return fail(why::invalidCommand(v));
        double n = 0;
        if (auto r = parseNumber(&n))
            return *r;
        setF32(tableValue(table(true), key), float(n));
        changed();
        return ok();
    }

    // Texture Slot (specs/plugins/ts.md PTS§1–3): SLOTS CREATE <name>,
    // SLOTS*<name>*… / SLOTS*$<name>*…; OBC extensions (PTS§8.2): SLOTS
    // DELETE <name>, SLOTS*<name> MOVE UP|DOWN, SLOTS GET.
    if (steps.first() != QLatin1String("SLOTS"))
        return fail(why::invalidCommand(v));
    const QString slotsKey = kind + QStringLiteral("*SLOTS*");
    if (steps.size() == 1) {
        const QString name = fmt::engineString(c.raw);
        if (v == QLatin1String("CREATE")) {
            if (c.raw.trimmed().isEmpty())
                return fail(why::arguments());
            if (name.isEmpty())
                return fail(why::invalidParameter()); // OBC: an unreachable slot is refused (PTS§2)
            if (slotIndex(rd, name) >= 0)
                return fail(name + QStringLiteral(" already exist!"));
            Element *list = slotListValue(&k.mut().el);
            if (!list)
                return fail(why::internal());
            auto pairs = slotPairs(list);
            pairs.emplace_back(header(0x016B), slotTable(name)); // appended: stored order = creation order (PTS§2)
            writeSlotList(list, std::move(pairs));
            renewObject(m_rt, k, slotsKey + name, Obj::BuiltInObject);
            changed();
            return ok(loc(k.get().objects.value(slotsKey + name)));
        }
        if (v == QLatin1String("DELETE")) {
            // OBC deviation (PTS§8.2): the engine answers "<x> does not exist!" for every name.
            if (c.raw.trimmed().isEmpty())
                return fail(why::arguments());
            const int i = slotIndex(rd, name);
            if (i < 0)
                return fail(name + QStringLiteral(" does not exist!"));
            Element *list = slotListValue(&k.mut().el);
            auto pairs = slotPairs(list);
            pairs.erase(pairs.begin() + i);
            writeSlotList(list, std::move(pairs));
            dropObject(m_rt, k, slotsKey + name);
            changed();
            return ok();
        }
        if (get) {
            // OBC extension (PTS§8.2): the names in stored order (the engine: invalid command GET).
            QStringList names;
            for (const Element *t : slotTables(rd))
                names << quotedName(slotName(t));
            return ok(names.join(u' '));
        }
        return fail(why::invalidCommand(v));
    }
    QString name = steps[1];
    if (name.startsWith(u'$'))
        name = name.mid(1);
    const int index = slotIndex(rd, name);
    if (index < 0)
        return fail(QStringLiteral("Property SLOTS*... has not been initialized yet with location: ") + name);
    const QString field = steps.mid(2).join(u'*');
    const Element *ro = slotTables(rd).value(index);
    auto wt = [&] { return slotTableMut(&k.mut().el, index); };
    if (field.isEmpty()) {
        if (v == QLatin1String("MOVE")) {
            // OBC extension (PTS§8.2): one step in stored order; UP = towards the
            // end of the list (the top of the editor's list), DOWN = towards Slot1.
            const QString dir = c.args.value(0).toUpper();
            if (c.args.size() != 1)
                return fail(why::arguments());
            if (dir != QLatin1String("UP") && dir != QLatin1String("DOWN"))
                return fail(why::invalidParameter());
            Element *list = slotListValue(&k.mut().el);
            auto pairs = slotPairs(list);
            const int to = dir == QLatin1String("UP") ? index + 1 : index - 1;
            if (to < 0 || to >= int(pairs.size()))
                return ok(); // already at the end
            std::swap(pairs[size_t(index)], pairs[size_t(to)]);
            writeSlotList(list, std::move(pairs));
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (field == QLatin1String("NAME")) {
        if (get)
            return ok(name);
        if (!set)
            return fail(why::invalidCommand(v));
        if (c.raw.trimmed().isEmpty())
            return fail(why::arguments());
        const QString to = fmt::engineString(c.raw);
        if (to.isEmpty())
            return fail(why::invalidParameter()); // OBC: the engine accepts "" and loses the slot (PTS§2)
        if (to == name)
            return ok();
        if (slotIndex(rd, to) >= 0)
            return fail(QStringLiteral("ERROR: Slot name already exists"));
        setString(slotValue(wt(), 1, *slotDefault(1)), to);
        dropObject(m_rt, k, slotsKey + name);
        renewObject(m_rt, k, slotsKey + to, Obj::BuiltInObject);
        changed();
        return ok();
    }
    // A value of the slot (read: the stored one or the default).
    auto rv = [&](quint32 key) -> const Element * {
        const Element *e = tableValue(ro, key);
        return e ? e : slotDefault(key);
    };
    auto wv = [&](quint32 key) { return slotValue(wt(), key, *slotDefault(key)); };
    auto enumField = [&](quint32 key, auto &names) -> Reply {
        if (get)
            return ok(enumText(names, getU32(rv(key))));
        if (!set)
            return fail(why::invalidCommand(v));
        if (c.args.isEmpty())
            return fail(why::arguments());
        const auto x = enumValue(names, c.args.value(0));
        if (!x || c.args.size() != 1)
            return fail(why::invalidParameter());
        setU32(wv(key), *x);
        changed();
        return ok();
    };
    auto boolField = [&](quint32 key) -> Reply {
        if (get)
            return ok(QString::number(getU8(rv(key)) != 0 ? 1 : 0));
        if (!set)
            return fail(why::invalidCommand(v));
        if (c.args.isEmpty())
            return fail(why::arguments());
        // PTS§3: 1 and true → 1; everything else (2, -1, abc) → 0, no error.
        const QString a = c.args.value(0);
        bool okNum = false;
        const double n = a.toDouble(&okNum);
        setU8(wv(key), (okNum && n == 1) || a.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0);
        changed();
        return ok();
    };
    // Numbers: a non-numeric argument → internal error, then the count (PTS§3).
    auto numbers = [&](int n, QList<double> *out) -> std::optional<Reply> {
        for (const QString &a : c.args) {
            const auto x = fmt::number(a);
            if (!x)
                return fail(why::internal());
            out->append(*x);
        }
        if (out->size() != n)
            return fail(why::arguments());
        return std::nullopt;
    };
    auto pair = [&](quint32 key) -> Reply {
        if (get)
            return ok(fmt::plainFloat(getF32(rv(key), 0, 0)) + u' ' + fmt::plainFloat(getF32(rv(key), 0, 1)));
        if (!set)
            return fail(why::invalidCommand(v));
        QList<double> x;
        if (auto r = numbers(2, &x))
            return *r;
        wv(key)->setPayload(f32Bytes({float(x[0]), float(x[1])}));
        changed();
        return ok();
    };
    // Degrees on the wire, radians in the file (PTS§3, §7).
    constexpr float toRad = float(M_PI / 180), toDeg = float(180 / M_PI);
    auto degrees = [&](const Element *e) { return fmt::plainFloat(getF32(e) * toDeg); };
    auto angle = [&](std::initializer_list<quint32> keys) -> Reply {
        if (get) {
            QStringList out;
            for (quint32 key : keys)
                out << degrees(rv(key));
            return ok(out.join(u' '));
        }
        if (!set)
            return fail(why::invalidCommand(v));
        QList<double> x;
        if (auto r = numbers(int(keys.size()), &x))
            return *r;
        int i = 0;
        for (quint32 key : keys)
            setF32(wv(key), float(x[i++]) * toRad);
        changed();
        return ok();
    };

    if (field == QLatin1String("TARGET"))
        return enumField(4, kTarget);
    if (field == QLatin1String("BLEND_MODE_COLOR"))
        return enumField(0x0C, kBlendColor);
    if (field == QLatin1String("BLEND_MODE_ALPHA"))
        return enumField(0x0D, kBlendAlpha);
    if (field == QLatin1String("TEXTURE_GEN"))
        return enumField(0x0B, kTexGen);
    for (quint32 i = 0; i < 4; ++i)
        if (field == QStringLiteral("SWIZZLE_") + QLatin1Char("RGBA"[i]))
            return enumField(0x0E + i, kSwizzle);
    if (field == QLatin1String("BLEND_FACTOR")) {
        // f32, not clamped (PTS§3); the renderer clamps.
        if (get)
            return ok(fmt::plainFloat(getF32(rv(5), 1)));
        if (!set)
            return fail(why::invalidCommand(v));
        QList<double> x;
        if (auto r = numbers(1, &x))
            return *r;
        setF32(wv(5), float(x[0]));
        changed();
        return ok();
    }
    if (field == QLatin1String("SRGB"))
        return boolField(0x12);
    if (field == QLatin1String("PREMULTIPLY_ALPHA"))
        return boolField(0x1A);
    if (field == QLatin1String("AUTO_SWIZZLE"))
        return boolField(0x16);
    if (field == QLatin1String("UV_PRESERVE_TEXTURE_ASPECT"))
        return boolField(0x15);
    if (field == QLatin1String("POSITION_UV"))
        return pair(0x19);
    if (field == QLatin1String("OFFSET_UV"))
        return pair(7);
    if (field == QLatin1String("SCALE_UV"))
        return pair(8);
    if (field == QLatin1String("POST_ROTATION_SCALE_UV"))
        return pair(0x17);
    if (field == QLatin1String("UV_SCALING_PIVOT"))
        return pair(9);
    if (field == QLatin1String("UV_ROTATION_PIVOT"))
        return pair(0x0A);
    if (field == QLatin1String("UV_POST_ROTATION_SCALING_PIVOT"))
        return pair(0x18);
    if (field == QLatin1String("ANGLE_UV"))
        return angle({6});
    if (field == QLatin1String("AXIS_ROTATION_UV"))
        return angle({0x13, 0x14});
    if (field == QLatin1String("AXIS_ROTATION_UV*U"))
        return angle({0x13});
    if (field == QLatin1String("AXIS_ROTATION_UV*V"))
        return angle({0x14});
    if (const int off = samplerOffset(field); off >= 0) {
        const bool wrap = field.contains(QLatin1String("WRAP"));
        const QByteArray p = rv(3)->payload();
        const quint32 cur = p.size() >= off + 4 ? qFromLittleEndian<quint32>(p.constData() + off) : 0;
        if (get)
            return ok(wrap ? enumText(kWrap, cur) : enumText(kFilter, cur));
        if (!set)
            return fail(why::invalidCommand(v));
        if (c.args.isEmpty())
            return fail(why::arguments());
        const auto x = wrap ? enumValue(kWrap, c.args.value(0)) : enumValue(kFilter, c.args.value(0));
        if (!x || c.args.size() != 1)
            return fail(why::invalidParameter());
        Element *e = wv(3);
        QByteArray w = e->payload();
        if (w.size() < kSamplerSize)
            w = defaultSampler();
        qToLittleEndian<quint32>(*x, w.data() + off);
        e->setPayload(w);
        changed();
        return ok();
    }
    if (field == QLatin1String("TEXTURE*ANISOTROPIC")) {
        // An integer clamped to [1, 16], kept as an f32 (PTS§3, §7).
        const QByteArray p = rv(3)->payload();
        if (get)
            return ok(QString::number(p.size() >= kAnisoOffset + 4 ? qRound(qFromLittleEndian<float>(p.constData() + kAnisoOffset)) : 8));
        if (!set)
            return fail(why::invalidCommand(v));
        QList<double> x;
        if (auto r = numbers(1, &x))
            return *r;
        Element *e = wv(3);
        QByteArray w = e->payload();
        if (w.size() < kSamplerSize)
            w = defaultSampler();
        qToLittleEndian<float>(float(std::clamp(std::trunc(x[0]), 1.0, 16.0)), w.data() + kAnisoOffset);
        e->setPayload(w);
        changed();
        return ok();
    }
    if (field == QLatin1String("TEXTURE")) {
        // The image: <0006 class 0x011B> <0770 <0777 <0004 [i]>>> as in a V4 material slot (S§9.7).
        if (get) {
            const Element *ref = path(rv(2), {0x0770, 0x0777, 0x0004});
            Scene *s = m_rt.scene(k.scene);
            if (!ref || !s)
                return ok();
            const int i = int(getU32(ref));
            return i < s->references.size() ? ok(QStringLiteral("TEXTURE_IMAGE*") + loc(imageHandle(*s, s->references[i]))) : ok();
        }
        if (!set)
            return fail(why::invalidCommand(v));
        if (c.raw.trimmed().isEmpty())
            return fail(why::arguments());
        const QString arg = fmt::engineString(c.raw);
        const auto id = arg == QLatin1String("NULL") ? std::nullopt : assetIdOf(arg);
        if (!id) {
            // "", NULL and an unknown path clear the slot, no error (PTS§3).
            *wv(2) = emptyTexture();
            changed();
            return ok();
        }
        const Handle kh = k.handle;
        const QString slot = name;
        return withAssets({*id}, [kh, id, slot](Commands &cmd) -> Reply {
            Runtime &rt = cmd.rt();
            Container *kk = rt.container(kh);
            Scene *s = kk ? rt.scene(kk->scene) : nullptr;
            const int i = kk ? slotIndex(&kk->get().el, slot) : -1;
            if (!kk || !s || i < 0)
                return ok();
            Element *t = slotTableMut(&kk->mut().el, i);
            Element *e = slotValue(t, 2, *slotDefault(2));
            if (!rt.assets.contains(*id)) {
                *e = emptyTexture();
                rt.containerChanged(*kk);
                return ok();
            }
            Element val(0x0410);
            val.appendChild(header(0x011B));
            Element tex(0x0770);
            Element r(0x0777);
            r.appendChild(Element::leaf(0x0004, u32Bytes(quint32(cmd.referenceIndex(*s, *id)))));
            tex.appendChild(std::move(r));
            val.appendChild(std::move(tex));
            *e = std::move(val);
            cmd.imageHandle(*s, *id);
            rt.containerChanged(*kk);
            cmd.loadingInformation(*id, "IMAGE");
            return ok();
        });
    }
    return fail(why::invalidCommand(v));
}

} // namespace obc::native
