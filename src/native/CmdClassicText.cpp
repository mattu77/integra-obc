// Classic text effects (specs/render/text-effects.md, cited TE§n): the `#c*GEOM*…`
// properties of the drop shadow (§2.1), the text type (§3.1), colour and lighting (§4.1),
// underline / fixed pitch / glyph size / detail (§6), the per-character `PROP*…` (§7.2) and
// the Special tab (§8), with the replies, defaults and clamps of
// specs/render/vectors/text/text_effects.json. Spacing, text box, TEXT, ORIENTATION and
// FONT stay in CmdPlugin.cpp.
#include "ClassicText.h"
#include "Commands.h"
#include "Elements.h"
#include "Format.h"
#include "Model.h"
#include "Props.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace obc::native {

using namespace el;

namespace {

// `SET 1`, `SET 0` (a number; anything else is off).
bool truthy(const QString &s)
{
    return s.toDouble() != 0;
}

QString g6(double v)
{
    return QString::number(v, 'g', 6);
}

// A stored colour channel is a byte: 0.5 comes back as 0.498039 (TE§1.2).
float quantized(float v)
{
    return float(std::floor(double(std::clamp(v, 0.0f, 1.0f)) * 255.0 + 1e-6) / 255.0);
}

// A channel as DROP_SHADOW*DATA and FONT_STYLE*DATA print it: `0.49803922`, `0.8`, `1`.
QString g8(float v)
{
    return QString::number(std::round(double(v) * 255.0) / 255.0, 'g', 8);
}

std::array<float, 4> colorOf(const Element *leaf)
{
    return getVec(leaf, 4, {1, 1, 1, 1});
}

void setColor(Element *leaf, const std::array<float, 4> &c)
{
    if (leaf)
        leaf->setPayload(f32Bytes({c[0], c[1], c[2], c[3]}));
}

// `<line>.<column>` (TE§7.1); anything else is the position 1.0 (TE vectors pk_size, pk_alpha).
struct TextPosition {
    int line = 1, column = 0;
};
TextPosition positionOf(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("^(\\d+)\\.(\\d+)$"));
    const auto m = re.match(s);
    if (!m.hasMatch())
        return {};
    return {m.captured(1).toInt(), m.captured(2).toInt()};
}

struct EnumNames {
    const char *names; // space separated, the first has the value `base`
    quint32 base;
};
QString enumName(const EnumNames &e, quint32 value)
{
    const QStringList names = QString::fromLatin1(e.names).split(u' ');
    return value >= e.base && value - e.base < quint32(names.size()) ? names[int(value - e.base)] : QStringLiteral("-1");
}
// An unknown word is accepted and reads back −1 (TE§2.1 for the text type; the same for the other names [I]).
quint32 enumValue(const EnumNames &e, const QString &word)
{
    const int i = int(QString::fromLatin1(e.names).split(u' ').indexOf(word));
    return i < 0 ? 0xFFFFFFFF : e.base + quint32(i);
}

constexpr EnumNames kTextType{"NONE T PATH VECTTEX", 0};
constexpr EnumNames kQuality{"NORMAL HIGH", 0};
constexpr EnumNames kDirection{"LEFT_TO_RIGHT RIGHT_TO_LEFT TOP_TO_BOTTOM BOTTOM_TO_TOP", 0};
constexpr EnumNames kUnderlineType{"INCLUDE_SPACE EXCLUDE_SPACE", 1};
constexpr EnumNames kBboxMethod{"OLD NEW", 0};
constexpr EnumNames kComplexScript{"GLOBAL ENABLE DISABLE", 1};

// The shadow colour before it was ever set reads 0.8 grey although the file holds white (TE§2.1).
constexpr std::array<float, 4> kShadowGrey{0.8f, 0.8f, 0.8f, 1};

} // namespace

Reply Commands::assignClassicShadowFont(Handle kh, const codec::AssetId &id)
{
    Container *k = m_rt.container(kh);
    Scene *s = k ? m_rt.scene(k->scene) : nullptr;
    const auto e = m_rt.assets.constFind(id);
    if (!k || !s || e == m_rt.assets.cend() || !e->item || e->item->type != 51)
        return fail(QStringLiteral("parameter is invalid location"));
    Element *body = path(model::geometryObject(&k->mut().el), {0x0500, ctext::Body});
    if (!body)
        return fail(why::invalidCommand(QStringLiteral("SET")));
    // The text's own font: slot 0 (TE§2.1).
    Element *slotList = body->child(ctext::FontSlots);
    Element *own = nullptr, *shadow = nullptr;
    if (slotList)
        for (Element &x : slotList->children) {
            if (x.id != 0x0001 || x.payloadSize() < 8)
                continue;
            (u32(x.payload().left(4)) == 0 ? own : shadow) = &x;
        }
    const quint32 ownRef = own ? u32(own->payload().mid(4, 4)) : 0xFFFFFFFF;
    const bool same = ownRef < quint32(s->references.size()) && s->references[int(ownRef)] == id;
    if (same) {
        // Back to the text's font: the second slot goes, the records name slot 0 again.
        if (shadow)
            slotList->removeChild(int(shadow - slotList->children.data()));
    } else {
        for (const codec::AssetId &dep : e->item->referenceIds()) { // the base font travels with the scene (text-fix.md, load closure)
            const auto de = m_rt.assets.constFind(dep);
            bool have = false;
            for (const codec::AssetItem &it : s->assets)
                have = have || it.id == dep;
            if (!have && de != m_rt.assets.cend() && de->item)
                s->assets.append(*de->item);
        }
        const QByteArray entry = u32Bytes(1) + u32Bytes(quint32(referenceIndex(*s, id)));
        if (shadow) {
            shadow->setPayload(entry);
        } else {
            if (!slotList) {
                // No slot list yet (a text without a font): after the cursor record and the own material.
                const int after = std::max(body->childIndex(ctext::OwnMaterial), body->childIndex(ctext::CursorRecord));
                Element fresh(ctext::FontSlots);
                slotList = after >= 0 && after + 1 < int(body->children.size()) ? &body->insertChild(body->partOfChild(after + 1), std::move(fresh))
                                                                             : &body->appendChild(std::move(fresh));
            }
            slotList->appendChild(Element::leaf(0x0001, entry));
        }
    }
    const ctext::Records recs = ctext::records(body);
    const auto mark = [&](Element *rec) { setU8(ctext::entryField(rec, 1, ctext::EntryFontSlot), same ? 0 : 1); };
    if (recs.cursor)
        mark(recs.cursor);
    for (Element *r : recs.chars)
        mark(r);
    m_rt.containerChanged(*k);
    return ok();
}

std::optional<Reply> Commands::classicText(Container &k, ParsedCommand &c, const QStringList &steps)
{
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET"), set = v == QLatin1String("SET"), add = v == QLatin1String("ADD");
    Scene *scene = m_rt.scene(k.scene);
    const Element *geo = model::geometryObject(const_cast<Element *>(&k.get().el));
    const Element *body = path(geo, {0x0500, ctext::Body});
    if (!body || !scene)
        return std::nullopt;
    const Element *cursor = path(body, {ctext::CursorRecord, ctext::Record});
    const auto writable = [&]() -> Element * {
        m_rt.containerChanged(k);
        return path(model::geometryObject(&k.mut().el), {0x0500, ctext::Body});
    };
    const QString text = [&] {
        QString t = getString(body->child(ctext::Text));
        if (t.endsWith(u'\n'))
            t.chop(1);
        return t;
    }();
    const quint32 flags = getU32(kid(cursor, ctext::Flags), 0);
    const QHash<QString, QString> &side = k.get().side;
    const auto sideKey = [](const QString &p) { return QStringLiteral("GEOM*") + p; };
    // Every record, the cursor's first (TE§1.2: text-wide values are in all of them).
    const auto eachRecord = [](Element *b, const std::function<void(Element *, bool terminator)> &f) {
        const ctext::Records recs = ctext::records(b);
        if (recs.cursor)
            f(recs.cursor, false);
        for (qsizetype i = 0; i < recs.chars.size(); ++i)
            f(recs.chars[i], i + 1 == recs.chars.size());
    };
    const auto setFlag = [&](quint32 bit, bool on) {
        eachRecord(writable(), [&](Element *rec, bool) {
            Element *f = ctext::recordField(rec, ctext::Flags);
            setU32(f, on ? getU32(f) | bit : getU32(f) & ~bit);
        });
    };
    const auto oneArg = [&]() -> std::optional<Reply> {
        if (c.args.isEmpty())
            return fail(why::arguments());
        return std::nullopt;
    };
    const auto fontLocation = [&](int slot) -> QString {
        const Element *slotList = body->child(ctext::FontSlots);
        if (!slotList)
            return {};
        quint32 own = 0xFFFFFFFF, other = 0xFFFFFFFF;
        for (const Element &x : slotList->children)
            if (x.id == 0x0001 && x.payloadSize() >= 8)
                (u32(x.payload().left(4)) == 0 ? own : other) = u32(x.payload().mid(4, 4));
        const quint32 i = slot == 1 && other != 0xFFFFFFFF ? other : own;
        return i < quint32(scene->references.size()) ? loc(fontHandle(*scene, scene->references[int(i)])) : QString();
    };

    // --- flags of every record -------------------------------------------------------------
    struct FlagProp {
        const char *name;
        quint32 bit;
    };
    static const FlagProp flagProps[] = {
        {"DROP_SHADOW", ctext::ShadowOn},
        {"MATERIAL*COLOR_ENABLE", ctext::ColorEnabled},
        {"DROP_SHADOW*MATERIAL*COLOR_ENABLE", ctext::ShadowColorEnabled},
        {"USEUNDER_LINE", ctext::Underline},
        {"USEFIXED", ctext::FixedPitch},
    };
    // The shadow colour is written at its 0.8 grey by the first SET of a shadow material value (TE§2.1).
    const auto settleShadowColor = [&](Element *b) {
        eachRecord(b, [&](Element *rec, bool) {
            Element *leaf = ctext::entryColor(rec, 1);
            if (!(getU32(kid(rec, ctext::Flags)) & ctext::ShadowColorEnabled) && colorOf(leaf) == std::array<float, 4>{1, 1, 1, 1})
                setColor(leaf, kShadowGrey);
        });
    };
    for (const FlagProp &p : flagProps) {
        if (prop != QLatin1String(p.name))
            continue;
        if (get) {
            bool on = flags & p.bit;
            if (p.bit == ctext::Underline) // FONT_STYLE*UNDERLINE shows here too, without being stored (TE vectors fs_underline)
                on = on || side.value(sideKey(QStringLiteral("FONT_STYLE*UNDERLINE"))) == QLatin1String("1");
            return ok(on ? QStringLiteral("1") : QStringLiteral("0"));
        }
        if (!set)
            return std::nullopt;
        if (auto r = oneArg())
            return r;
        const bool on = truthy(c.args[0]);
        Element *b = writable();
        if (p.bit == ctext::ShadowColorEnabled)
            settleShadowColor(b);
        eachRecord(b, [&](Element *rec, bool) {
            Element *f = ctext::recordField(rec, ctext::Flags);
            quint32 bits = getU32(f) & ~p.bit;
            if (p.bit == ctext::ShadowOn) {
                bits &= ~quint32(ctext::ShadowGlyph);
                if (on && (bits & ctext::FontAssigned)) // 0x10 → 0x70, the terminator's 0 → 0x40 (TE vectors sh_on)
                    bits |= ctext::ShadowGlyph;
            }
            setU32(f, on ? bits | p.bit : bits);
        });
        return ok();
    }
    if (prop == QLatin1String("QUALITY") || prop == QLatin1String("DROP_SHADOW*QUALITY")) {
        const quint32 bit = prop == QLatin1String("QUALITY") ? ctext::QualityHigh : ctext::ShadowQualityHigh;
        if (get)
            return ok(flags & bit ? QStringLiteral("HIGH") : QStringLiteral("NORMAL"));
        if (!set)
            return std::nullopt;
        if (auto r = oneArg())
            return r;
        setFlag(bit, c.args[0] == QLatin1String("HIGH"));
        return ok();
    }

    // --- shadow vector 0564 ----------------------------------------------------------------
    static const char *const shadowParts[] = {"DROP_SHADOW*DIRECTION", "DROP_SHADOW*DISTANCE", "DROP_SHADOW*Z_OFFSET"};
    for (int i = 0; i < 3; ++i) {
        if (prop != QLatin1String(shadowParts[i]))
            continue;
        const std::array<float, 4> stored = getVec(kid(cursor, ctext::Shadow), 3, {320, 10, -0.5f, 0});
        if (get)
            return ok(g6(stored[size_t(i)]));
        if (!set)
            return std::nullopt;
        QString why;
        const auto f = parseFloat(c.args.mid(0, 1), &why);
        if (!f)
            return fail(why);
        const float value = i == 0 ? std::clamp(*f, 0.0f, 360.0f) : i == 1 ? std::max(*f, 0.0f) : *f; // TE§2.1
        eachRecord(writable(), [&](Element *rec, bool) {
            Element *e = ctext::recordField(rec, ctext::Shadow);
            std::array<float, 4> s = getVec(e, 3, {320, 10, -0.5f, 0});
            s[size_t(i)] = value;
            setVec(e, s.data(), 3);
        });
        return ok();
    }

    // --- text type -------------------------------------------------------------------------
    const bool shadowType = prop == QLatin1String("DROP_SHADOW*TEXT_TYPE") || prop == QLatin1String("DROP_SHADOW*STYLE");
    if (shadowType || prop == QLatin1String("TEXT_TYPE") || prop == QLatin1String("STYLE")) {
        const int entry = shadowType ? 1 : 0;
        if (get)
            return ok(enumName(kTextType, getU32(ctext::entryField(cursor, entry, ctext::EntryType), 0)));
        if (!set)
            return std::nullopt;
        if (auto r = oneArg())
            return r;
        const quint32 value = enumValue(kTextType, c.args[0]);
        eachRecord(writable(), [&](Element *rec, bool) { setU32(ctext::entryField(rec, entry, ctext::EntryType), value); });
        return ok();
    }
    if (get && prop == QLatin1String("TEXT_TYPE*CAPABILITY"))
        return ok(QStringLiteral("NONE T  PATH  VECTTEX"));
    if (get && (prop == QLatin1String("TEXT_TYPE*PATH*CAPABILITY") || prop == QLatin1String("STYLE*PATH*CAPABILITY")
                || prop == QLatin1String("DROP_SHADOW*TEXT_TYPE*PATH*CAPABILITY") || prop == QLatin1String("DROP_SHADOW*STYLE*PATH*CAPABILITY")))
        return ok(QStringLiteral("1"));
    if (get && prop == QLatin1String("EXTRUDED"))
        return ok(QStringLiteral("0"));

    // --- body values -----------------------------------------------------------------------
    struct BodyFloat {
        const char *name;
        quint16 id;
        float def;
    };
    static const BodyFloat bodyFloats[] = {
        {"SHARPEN", ctext::Sharpen, 0},
        {"DROP_SHADOW*SHARPEN", ctext::ShadowSharpen, 0},
        {"ANISOTROPY", ctext::Anisotropy, 4},
        {"DROP_SHADOW*ANISOTROPY", ctext::ShadowAnisotropy, 4},
        {"UNDERLINE", ctext::UnderlinePosition, 0},
        {"UNDERLINE_SIZE", ctext::UnderlineSize, 1},
    };
    for (const BodyFloat &p : bodyFloats) {
        if (prop != QLatin1String(p.name))
            continue;
        if (get)
            return ok(g6(getF32(body->child(p.id), p.def)));
        if (!set)
            return std::nullopt;
        QString why;
        const auto f = parseFloat(c.args.mid(0, 1), &why);
        if (!f)
            return fail(why);
        // TE§6 [V 2026-12-14]: the underline's thickness factor is at least 0.1 (`SET 0` and `SET -1` read back `0.1`).
        setF32(ctext::bodyField(writable(), p.id), p.id == ctext::UnderlineSize ? std::max(*f, 0.1f) : *f);
        return ok();
    }
    struct BodyEnum {
        const char *name;
        quint16 id;
        const EnumNames *names;
        bool byte;
        quint32 def;
    };
    static const BodyEnum bodyEnums[] = {
        {"TEXT_DIRECTION", ctext::Direction, &kDirection, true, 0},
        {"UNDERLINE_TYPE", ctext::UnderlineType, &kUnderlineType, false, 2},
        {"BBOX_METHOD", ctext::BboxMethod, &kBboxMethod, false, 1},
        {"USE_COMPLEX_SCRIPT", ctext::ComplexScript, &kComplexScript, false, 1},
    };
    for (const BodyEnum &p : bodyEnums) {
        if (prop != QLatin1String(p.name))
            continue;
        const Element *e = body->child(p.id);
        if (get)
            return ok(enumName(*p.names, p.byte ? (e && getU8(e, quint8(p.def)) == 0xFF ? 0xFFFFFFFF : getU8(e, quint8(p.def))) : getU32(e, p.def)));
        if (!set)
            return std::nullopt;
        if (auto r = oneArg())
            return r;
        QString word = c.args[0];
        if (p.id == ctext::ComplexScript && (word == QLatin1String("ENABLED") || word == QLatin1String("DISABLED")))
            word.chop(1); // the two spellings of TE§8
        const quint32 value = enumValue(*p.names, word);
        Element *w = ctext::bodyField(writable(), p.id);
        if (p.byte)
            setU8(w, quint8(value));
        else
            setU32(w, value);
        return ok();
    }
    if (prop == QLatin1String("CHAR")) {
        if (get) {
            const char ch = char(getU8(body->child(ctext::JustifyChar), '.'));
            return ok(QString::fromLatin1(&ch, 1));
        }
        if (!set)
            return std::nullopt;
        const QByteArray bytes = c.raw.trimmed().toLatin1();
        if (bytes.isEmpty())
            return fail(why::arguments());
        setU8(ctext::bodyField(writable(), ctext::JustifyChar), quint8(bytes[0]));
        return ok();
    }
    if (prop == QLatin1String("DETAIL")) {
        // On the geometry object (TE§1.1): 999 AUTO, level n as n − 1.
        const quint32 stored = getU32(kid(geo, 0x051D), 999);
        if (get)
            return ok(stored == 999 ? QStringLiteral("AUTO") : QString::number(stored + 1));
        if (!set)
            return std::nullopt;
        if (auto r = oneArg())
            return r;
        const int level = c.args[0].toInt();
        m_rt.containerChanged(k);
        Element *wgeo = model::geometryObject(&k.mut().el);
        const quint32 value = c.args[0] == QLatin1String("AUTO") || level < 1 ? 999 : quint32(std::min(level, 6) - 1);
        if (Element *e = wgeo->child(0x051D))
            setU32(e, value);
        else
            wgeo->appendChild(Element::leaf(0x051D, u32Bytes(value)));
        return ok();
    }

    // --- colour and lighting (TE§4.1, §2.1) ------------------------------------------------
    const bool shadowMaterial = prop.startsWith(QLatin1String("DROP_SHADOW*MATERIAL*"));
    const int entry = shadowMaterial ? 1 : 0;
    const QString material = shadowMaterial ? prop.mid(21) : prop.startsWith(QLatin1String("MATERIAL*")) ? prop.mid(9) : QString();
    const bool lit = getU8(ctext::entryField(cursor, 0, ctext::EntryLit), 0) != 0;
    const bool shadowLit = getU8(ctext::entryField(cursor, 1, ctext::EntryLit), 0) != 0;
    // What the colour commands answer: a text with its colour off shows white (lit: its own
    // material's diffuse) with the stored alpha; a shadow never set shows the 0.8 grey.
    const auto shownColor = [&](int e) {
        std::array<float, 4> col = colorOf(ctext::entryColor(cursor, e));
        if (e == 1) {
            if (!(flags & ctext::ShadowColorEnabled) && col == std::array<float, 4>{1, 1, 1, 1})
                col = kShadowGrey;
        } else if (!(flags & ctext::ColorEnabled)) {
            std::array<float, 4> base{1, 1, 1, 1};
            if (lit)
                base = getVec(path(body, {ctext::OwnMaterial, 0x0001, 0x0600, 0x0604, 0x0001, 0x0410}), 4, {0.8f, 0.8f, 0.8f, 1});
            col = {base[0], base[1], base[2], col[3]};
        }
        return col;
    };
    if (material == QLatin1String("COLOR")) {
        if (get)
            return ok(formatColor(shownColor(entry)));
        if (!set)
            return std::nullopt;
        QString why;
        const auto col = parseColor(c.args, &why);
        if (!col)
            return fail(why);
        const std::array<float, 4> q{quantized((*col)[0]), quantized((*col)[1]), quantized((*col)[2]), quantized((*col)[3])};
        eachRecord(writable(), [&](Element *rec, bool) { setColor(ctext::entryColor(rec, entry), q); });
        return ok();
    }
    if (material == QLatin1String("ALPHA")) {
        if (get)
            return ok(g6(double(shownColor(entry)[3]) * 100));
        if (!set)
            return std::nullopt;
        QString why;
        const auto f = parseFloat(c.args.mid(0, 1), &why);
        if (!f)
            return fail(why);
        Element *b = writable();
        if (entry == 1)
            settleShadowColor(b);
        eachRecord(b, [&](Element *rec, bool) {
            Element *leaf = ctext::entryColor(rec, entry);
            std::array<float, 4> col = colorOf(leaf);
            col[3] = quantized(*f / 100);
            setColor(leaf, col);
            if (entry == 1) { // the shadow's alpha also enables its colour (TE§2.1)
                Element *fl = ctext::recordField(rec, ctext::Flags);
                setU32(fl, getU32(fl) | ctext::ShadowColorEnabled);
            }
        });
        return ok();
    }
    if (material == QLatin1String("ENLIGHTED")) {
        if (get)
            return ok(QString::number(entry == 1 ? shadowLit : lit));
        if (!set)
            return std::nullopt;
        if (auto r = oneArg())
            return r;
        const bool on = truthy(c.args[0]);
        Element *b = writable();
        if (entry == 1)
            settleShadowColor(b);
        eachRecord(b, [&](Element *rec, bool) {
            setU8(ctext::entryField(rec, entry, ctext::EntryLit), on ? 1 : 0);
            if (entry == 0)
                setU8(ctext::entryField(rec, 0, ctext::EntryLitMark), on ? 0 : 0xFF); // 0560 follows (TE§1.2)
        });
        if (entry == 0) // the text's own material object becomes lit too (TE§4.1)
            setU8(path(b, {ctext::OwnMaterial, 0x0001, 0x0600, 0x0606}), on ? 1 : 0);
        return ok();
    }
    if (prop == QLatin1String("MATERIAL") && get) {
        const QString key = QStringLiteral("GEOM*MATERIAL*%1").arg(k.handle);
        Handle h = scene->fonts.value(key);
        if (!h) {
            h = m_rt.allocate(Obj::None, scene->handle, k.handle, QStringLiteral("GEOM*MATERIAL"));
            scene->fonts.insert(key, h);
        }
        return ok(QStringLiteral("MATERIAL*") + loc(h));
    }

    // --- shadow font and summaries ---------------------------------------------------------
    if (prop == QLatin1String("DROP_SHADOW*FONT")) {
        if (get)
            return ok(fontLocation(1));
        if (!set)
            return std::nullopt;
        QString arg = fmt::engineString(c.args.value(0));
        if (arg.startsWith(QLatin1String("FONT*")))
            arg = arg.mid(5);
        const auto id = arg.startsWith(u'<') ? assetIdOf(arg) : std::nullopt;
        if (!id)
            return fail(QStringLiteral("parameter is invalid location"));
        const Handle kh = k.handle;
        const codec::AssetId fid = *id;
        return withAssets({fid}, [kh, fid](Commands &cmd) -> Reply { return cmd.assignClassicShadowFont(kh, fid); });
    }
    const std::array<float, 4> shadow = getVec(kid(cursor, ctext::Shadow), 3, {320, 10, -0.5f, 0});
    if (prop == QLatin1String("DROP_SHADOW*DATA") && get) {
        const std::array<float, 4> col = shownColor(1);
        return ok(QStringLiteral("{  %1   %2   %3   %4   %5   %6   %7  }  {  %8 %9 %10 %11   %12  }")
                      .arg(fontLocation(1))
                      .arg(flags & ctext::ShadowOn ? 1 : 0)
                      .arg(g6(shadow[0]), g6(shadow[1]), g6(shadow[2]), g6(double(col[3]) * 100), g6(getF32(body->child(ctext::ShadowAnisotropy), 4)))
                      .arg(g8(col[0]), g8(col[1]), g8(col[2]), g8(col[3]))
                      .arg(shadowLit ? 1 : 0));
    }
    static const char *const styleNames[] = {"SUBSCRIPT", "SUPERSCRIPT", "UNDERLINE", "BOLD", "ITALIC"}; // the order of FONT_STYLE*DATA
    const auto styleOn = [&](int i) {
        if (i == 3)
            return false; // BOLD stays 0 with an empty selection (TE vectors fs_bold)
        if (i == 2 && (flags & ctext::Underline))
            return true;
        return side.value(sideKey(QStringLiteral("FONT_STYLE*") + QLatin1String(styleNames[i]))) == QLatin1String("1");
    };
    if (prop == QLatin1String("FONT_STYLE*DATA") && get) {
        const std::array<float, 4> col = shownColor(0);
        // The font: its handle digits, name and uuid.
        QString handle, name, uuid;
        if (const Element *slotList = body->child(ctext::FontSlots))
            for (const Element &x : slotList->children)
                if (x.id == 0x0001 && x.payloadSize() >= 8 && u32(x.payload().left(4)) == 0) {
                    const quint32 i = u32(x.payload().mid(4, 4));
                    if (i < quint32(scene->references.size())) {
                        const codec::AssetId id = scene->references[int(i)];
                        handle = QString::number(fontHandle(*scene, id));
                        uuid = id.toEngineString(true);
                        if (const auto a = m_rt.assets.constFind(id); a != m_rt.assets.cend() && a->item)
                            name = QString::fromUtf8(a->item->name);
                    }
                }
        return ok(QStringLiteral("{  %1   %2   %3   %4   %5  }  { # %6  \"%7\"  %8  }  {  %9 %10 %11 %12   %13   %14  }")
                      .arg(styleOn(0) ? 1 : 0)
                      .arg(styleOn(1) ? 1 : 0)
                      .arg(styleOn(2) ? 1 : 0)
                      .arg(styleOn(3) ? 1 : 0)
                      .arg(styleOn(4) ? 1 : 0)
                      .arg(handle, name, uuid)
                      .arg(g8(col[0]), g8(col[1]), g8(col[2]), g8(col[3]))
                      .arg(lit ? 1 : 0)
                      .arg(flags & ctext::ColorEnabled ? 1 : 0));
    }
    for (int i = 0; i < 5; ++i) {
        if (prop != QLatin1String("FONT_STYLE*") + QLatin1String(styleNames[i]))
            continue;
        // They style the selected range (TE§8); with the empty selection a SET is only remembered
        // for GET and nothing is stored.
        if (get)
            return ok(styleOn(i) ? QStringLiteral("1") : QStringLiteral("0"));
        if (!set)
            return std::nullopt;
        if (auto r = oneArg())
            return r;
        k.mut().side.insert(sideKey(prop), truthy(c.args[0]) ? QStringLiteral("1") : QStringLiteral("0"));
        return ok();
    }
    if (prop == QLatin1String("DATA") && get) {
        static const char *const horizontal[] = {"", "LEFT", "RIGHT", "CENTER", "", "", "", "CHAR", "JUSTIFIED", "SCALE_JUSTIFIED"};
        static const char *const vertical[] = {"", "", "", "CENTER", "TOP", "BOTTOM", "FIRST_LINE"};
        const QByteArray o = body->child(0x0557) ? body->child(0x0557)->payload() : QByteArray();
        const quint32 h = o.size() >= 8 ? u32(o.left(4)) : 1, vv = o.size() >= 8 ? u32(o.mid(4, 4)) : 6;
        const char ch = char(getU8(body->child(ctext::JustifyChar), '.'));
        return ok(QStringLiteral("{  %1   %2   %3   %4   %5   %6  }")
                      .arg(fontLocation(0), h < 10 && *horizontal[h] ? QLatin1String(horizontal[h]) : QLatin1String("-1"),
                           vv < 7 && *vertical[vv] ? QLatin1String(vertical[vv]) : QLatin1String("-1"),
                           enumName(kDirection, getU8(body->child(ctext::Direction), 0)), QString::fromLatin1(&ch, 1),
                           g6(getF32(body->child(ctext::Anisotropy), 4))));
    }
    if (prop == QLatin1String("SPECIAL_DATA") && get) {
        // Text box width, height, state, any-char, show, scaling, complex script (TE§8).
        return ok(QStringLiteral("{  %1   %2   %3   %4   %5   %6   %7  }")
                      .arg(g6(getF32(body->child(0x0504), 500)), g6(getF32(body->child(0x0502), 500)))
                      .arg(getU8(body->child(0x0503), 0) ? 1 : 0)
                      .arg(getU8(body->child(0x057B), 0) ? 1 : 0)
                      .arg(side.value(sideKey(QStringLiteral("TBOX*SHOW")), QStringLiteral("0")))
                      .arg(getU8(body->child(0x057F), 0) ? 0 : 1)
                      .arg(enumName(kComplexScript, getU32(body->child(ctext::ComplexScript), 1))));
    }

    // --- glyph size ------------------------------------------------------------------------
    if (prop == QLatin1String("GLYPH_SIZE") || prop == QLatin1String("FONT_SIZE")) {
        if (get)
            return ok(g6(getF32(kid(cursor, ctext::Size), 1)));
        if (!set)
            return std::nullopt;
        QString why;
        const auto f = parseFloat(c.args.mid(0, 1), &why);
        if (!f)
            return fail(why);
        if (prop == QLatin1String("GLYPH_SIZE")) // FONT_SIZE SET changes nothing (TE§6)
            eachRecord(writable(), [&](Element *rec, bool) { setF32(ctext::recordField(rec, ctext::Size), *f); });
        return ok();
    }

    // --- editor state and read-only values (TE§8, §10) ---------------------------------------
    if (prop == QLatin1String("SELECTION") || prop == QLatin1String("CURSORPOS")) {
        const bool selection = prop == QLatin1String("SELECTION");
        if (get)
            return ok(side.value(sideKey(prop), selection ? QStringLiteral("1.0:1.0") : QStringLiteral("1.0")));
        if (!set)
            return std::nullopt;
        if (auto r = oneArg())
            return r;
        k.mut().side.insert(sideKey(prop), c.args[0]);
        return ok();
    }
    if (get) {
        if (prop == QLatin1String("STATE"))
            return ok(QStringLiteral("FG"));
        if (prop == QLatin1String("TEXT_FROM_GUI"))
            return ok(u'"' + text + u'"');
        if (prop == QLatin1String("TEXT_AND_CLOCK_FROM_GUI"))
            return ok(text);
        if (prop == QLatin1String("CHAR_STYLE"))
            return ok();
        if (prop == QLatin1String("FONT_EDIT_MODE") || prop == QLatin1String("REMEMBER_SYSTEM_CLOCK") || prop == QLatin1String("CLOCK*USEFIXED"))
            return ok(QStringLiteral("0"));
        if (prop == QLatin1String("CLOCK*FIXED"))
            return ok(QStringLiteral("50"));
        if (prop == QLatin1String("CLOCK*DATA")) // the clock is not implemented (TE§10): the defaults
            return ok(QStringLiteral("{   {}    hh:mm:ss   0   50   0   DEPEND_NORMAL   1  }"));
        if (prop == QLatin1String("TYPE"))
            return ok(QStringLiteral("TEXT"));
    }

    // --- per-character properties (TE§7.2) --------------------------------------------------
    if (steps.value(0) != QLatin1String("PROP") || steps.size() != 2)
        return std::nullopt;
    const QString what = steps[1];
    if (what.startsWith(QLatin1String("USE_"))) {
        static const QStringList uses{QStringLiteral("USE_POSITION"), QStringLiteral("USE_ROTATION"), QStringLiteral("USE_SCALING"),
                                      QStringLiteral("USE_CENTER")};
        if (!uses.contains(what) || (!get && !set))
            return std::nullopt;
        return ok(); // GET answers empty, SET changes nothing (TE§7.2)
    }
    const bool kerning = what == QLatin1String("KERNING"), extKerning = what == QLatin1String("EXT_KERNING");
    if (kerning && v == QLatin1String("RESET")) {
        eachRecord(writable(), [&](Element *rec, bool) { setF32(ctext::recordField(rec, ctext::Kerning), 0); });
        return ok();
    }
    static const QStringList props{QStringLiteral("KERNING"),  QStringLiteral("EXT_KERNING"), QStringLiteral("SIZE"),   QStringLiteral("ALPHA"),
                                   QStringLiteral("COLOR"),    QStringLiteral("POSITION"),    QStringLiteral("ROTATION"), QStringLiteral("SCALING"),
                                   QStringLiteral("CENTER")};
    if (!props.contains(what) || (!get && !set && !add))
        return std::nullopt;
    if (c.args.isEmpty())
        return fail(why::arguments());
    const TextPosition pos = positionOf(c.args[0]);
    // A character property names the character; the kerning names the gap before the cursor,
    // which belongs to the record of the character before it. EXT_KERNING writes like KERNING
    // and reads by character (TE§7.1, §7.2).
    const bool gap = kerning || (extKerning && !get);
    const int index = ctext::recordIndex(text, pos.line, gap ? pos.column - 1 : pos.column);
    const QList<Element *> stored = ctext::records(const_cast<Element *>(body)).chars; // read only here
    const Element *rec = index >= 0 && index < stored.size() ? stored[index] : nullptr;
    const TextPosition cursorPos = positionOf(side.value(sideKey(QStringLiteral("CURSORPOS")), QStringLiteral("1.0")));
    const bool atCursor = index >= 0 && index == ctext::recordIndex(text, cursorPos.line, cursorPos.column);
    const quint32 recFlags = getU32(kid(rec, ctext::Flags), 0);
    struct Vec3Prop {
        const char *name;
        quint16 id, used;
        float neutral;
    };
    static const Vec3Prop vecProps[] = {
        {"POSITION", ctext::Position, ctext::PositionUsed, 0},
        {"ROTATION", ctext::Rotation, ctext::RotationUsed, 0},
        {"SCALING", ctext::Scaling, ctext::ScalingUsed, 1},
        {"CENTER", ctext::Center, ctext::CenterUsed, 0},
    };
    const Vec3Prop *vec = nullptr;
    for (const Vec3Prop &p : vecProps)
        if (what == QLatin1String(p.name))
            vec = &p;

    if (get) {
        if (kerning || extKerning)
            return ok(rec ? g6(getF32(kid(rec, ctext::Kerning), 0)) : (kerning ? QString() : QStringLiteral("0")));
        if (what == QLatin1String("SIZE"))
            return ok(g6(getF32(kid(rec, ctext::Size), 1)));
        if (what == QLatin1String("ALPHA"))
            return ok(recFlags & ctext::CharAlpha ? g6(getF32(ctext::entryField(rec, 0, ctext::EntryAlpha), 0)) : QStringLiteral("100"));
        if (what == QLatin1String("COLOR"))
            return ok(QStringLiteral("0 0 0")); // always (TE§7.2)
        const std::array<float, 4> x = getVec(kid(rec, vec->id), 3, {vec->neutral, vec->neutral, vec->neutral, 0});
        return ok(QStringLiteral("%1 %2 %3").arg(g6(x[0]), g6(x[1]), g6(x[2]))); // CENTER: the stored, negated values
    }

    // SET / ADD.
    const QStringList values = c.args.mid(1);
    const int need = vec || what == QLatin1String("COLOR") ? 3 : 1;
    QString why;
    const auto f = parseFloats(values.mid(0, need), need, &why);
    if (!f)
        return fail(why);
    if (!rec)
        return ok(); // outside the text: nothing to write
    Element *b = writable();
    const ctext::Records recs = ctext::records(b);
    QList<Element *> targets{recs.chars[index]};
    if (atCursor && recs.cursor)
        targets.append(recs.cursor); // 0555 is the record at the cursor (TE§1.2)
    for (Element *t : targets) {
        Element *fl = ctext::recordField(t, ctext::Flags);
        if (kerning || extKerning) {
            Element *e = ctext::recordField(t, ctext::Kerning);
            setF32(e, add ? getF32(e) + (*f)[0] : (*f)[0]);
        } else if (what == QLatin1String("SIZE")) {
            Element *e = ctext::recordField(t, ctext::Size);
            setF32(e, add ? getF32(e, 1) + (*f)[0] : (*f)[0]);
        } else if (what == QLatin1String("ALPHA")) {
            Element *e = ctext::entryField(t, 0, ctext::EntryAlpha);
            const float base = getU32(fl) & ctext::CharAlpha ? getF32(e) : 100;
            setF32(e, add ? base + (*f)[0] : (*f)[0]);
            setU32(fl, getU32(fl) | ctext::CharAlpha); // stays once set, also at 100 (TE§7.2)
        } else if (what == QLatin1String("COLOR")) {
            Element *leaf = ctext::entryColor(t, 0);
            std::array<float, 4> col = colorOf(leaf);
            for (size_t i = 0; i < 3; ++i)
                col[i] = quantized(add ? col[i] + (*f)[int(i)] : (*f)[int(i)]);
            setColor(leaf, col);
            setU32(fl, getU32(fl) | ctext::ColorEnabled);
        } else {
            Element *e = ctext::recordField(t, vec->id);
            std::array<float, 4> x = getVec(e, 3, {vec->neutral, vec->neutral, vec->neutral, 0});
            const bool center = vec->id == ctext::Center;
            for (size_t i = 0; i < 3; ++i) {
                const float in = center ? -(*f)[int(i)] : (*f)[int(i)]; // the centre is stored negated (TE§1.2)
                x[i] = add ? x[i] + in : in;
                if (x[i] == 0)
                    x[i] = 0; // no negative zero in the file
            }
            setVec(e, x.data(), 3);
            const bool neutral = x[0] == vec->neutral && x[1] == vec->neutral && x[2] == vec->neutral;
            setU32(ctext::recordField(t, vec->used), neutral ? 0 : 2);
            if (center && !neutral)
                setU32(ctext::recordField(t, ctext::ScalingUsed), 2); // a centre is a scaling pivot: 056A is marked too (TE vectors pk_ctr)
            bool any = false;
            for (const quint16 used : {ctext::PositionUsed, ctext::RotationUsed, ctext::ScalingUsed, ctext::CenterUsed})
                any = any || getU32(kid(t, used)) != 0;
            setU32(fl, any ? getU32(fl) | ctext::Transform : getU32(fl) & ~quint32(ctext::Transform));
        }
    }
    return ok();
}

} // namespace obc::native
