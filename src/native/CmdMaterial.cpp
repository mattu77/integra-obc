// NC§12.2 (V4 material definitions), §12.3 (classic texture), §13.1 (V4 container light).
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "Props.h"
#include "Templates.h"

#include <QLocale>

#include <algorithm>
#include <cmath>
#include <functional>
#include <span>

namespace obc::native {

using namespace el;

namespace {

const Prop kPhongProps[] = {
    {"BASE_COLOR_SRGB", Prop::Bool, "1"},
    {"AMBIENT_COLOR", Prop::Color4, "0.200000 0.200000 0.200000 1.000000"},
    {"AMBIENT_INTENSITY", Prop::Float, "1"},
    {"DIFFUSE_INTENSITY", Prop::Float, "1"},
    {"SPECULAR_COLOR", Prop::Color4, "0.200000 0.200000 0.200000 1.000000"},
    {"SPECULAR_INTENSITY", Prop::Float, "1"},
    {"EMISSIVE_COLOR", Prop::Color4, "0.000000 0.000000 0.000000 1.000000"},
    {"EMISSIVE_INTENSITY", Prop::Float, "1"},
    {"RENDERING_METHOD", Prop::Enum, "AUTO", -1e300, 1e300, "AUTO OPAQUE TRANSPARENT"},
    {"PREMULTIPLY_ALPHA", Prop::Bool, "0"},
    {"ALPHA_MASK*ENABLED", Prop::Bool, "0"},
    {"ALPHA_MASK*THRESHOLD", Prop::Float, "50"},
    {"UNLIT_SHADOWS", Prop::Bool, "0"},
    {"SHININESS", Prop::Float, "20"},
    {"REFLECTIVE", Prop::Bool, "0"},
    {"REFLECTIVITY", Prop::Float, "0.33"},
};

const Prop kPbrProps[] = {
    {"BASE_COLOR_SRGB", Prop::Bool, "1"},
    {"EMISSIVE_COLOR", Prop::Color4, "0.000000 0.000000 0.000000 1.000000"},
    {"EMISSIVE_INTENSITY", Prop::Float, "1"},
    {"NORMAL_MAP_INTENSITY", Prop::Float, "1"},
    {"ROUGHNESS_FACTOR", Prop::Float, "0.33333334", -1e300, 1},
    {"METALLIC_FACTOR", Prop::Float, "0"},
    {"AO_INTENSITY", Prop::Float, "1"},
    {"DEPTH", Prop::Float, "0"},
    {"ENVIRONMENT_ROTATION", Prop::Float, "0"},
    {"ENVIRONMENT_INTENSITY", Prop::Float, "100"},
    {"ROUGHNESS_OFFSET", Prop::Float, "0.33333334"},
    {"ROUGHNESS_SCALE", Prop::Float, "1"},
    {"METALLIC_OFFSET", Prop::Float, "0"},
    {"METALLIC_SCALE", Prop::Float, "1"},
    {"EMISSIVE_COLOR_FACTOR", Prop::Color4, "1.000000 1.000000 1.000000 1.000000"},
    {"RENDERING_METHOD", Prop::Enum, "AUTO", -1e300, 1e300, "AUTO OPAQUE TRANSPARENT"},
    {"PREMULTIPLY_ALPHA", Prop::Bool, "0"},
    {"ALPHA_MASK*ENABLED", Prop::Bool, "0"},
    {"ALPHA_MASK*THRESHOLD", Prop::Float, "50"},
    {"REFLECTIVE", Prop::Bool, "0"},
    {"REFRACTIVE_INDEX", Prop::Float, "0"},
    {"ALPHA_FRESNEL_POWER", Prop::Float, "0"},
    {"ALPHA_FRESNEL_RANGE", Prop::Vec2Short, "0 1"},
    {"SAA_SCALE", Prop::Float, "1"},
    {"SAA_EXPONENT", Prop::Float, "0.5"},
    {"SAA_BIAS", Prop::Float, "0"},
    {"SHADING_RATE", Prop::Int, "0"},
    {"TILING", Prop::Vec2Short, "1 1"},
};

// Texture coordinates of both classes (P§5.2); the mapped keys are in uvKey().
const Prop kUvProps[] = {
    {"TEX_GEN_MODE", Prop::Enum, "VERTEX", -1e300, 1e300, "VERTEX SPHERICAL REFLECTION LINEAR"},
    {"AXIS_ROTATION_UV*U", Prop::Float, "0"},
    {"AXIS_ROTATION_UV*V", Prop::Float, "0"},
    {"UV_ROTATION_PIVOT", Prop::Vec2Short, "0.5 0.5"},
    {"UV_POST_ROTATION_SCALING_PIVOT", Prop::Vec2Short, "0.5 0.5"},
    {"UV_SCALING_PIVOT", Prop::Vec2Short, "0.5 0.5"},
    {"UV_PRESERVE_TEXTURE_ASPECT", Prop::Bool, "0"},
    {"POSITION_UV", Prop::Vec2Short, "0 0"},
    {"OFFSET_UV", Prop::Vec2Short, "0 0"},
    {"SCALE_UV", Prop::Vec2Short, "1 1"},
    {"POST_ROTATION_SCALE_UV", Prop::Vec2Short, "1 1"},
};

// Phong keys mapped in the file (S§9.6; NP§2.5): vec2 UV keys.
int uvKey(const QString &name, bool phong)
{
    // PBR keys (render R2, R4M§4): 0x40 / 0x42 [V], 0x0E / 0x13 [I].
    if (name == QLatin1String("SCALE_UV"))
        return phong ? 7 : 0x0E;
    if (name == QLatin1String("POST_ROTATION_SCALE_UV"))
        return phong ? 42 : 0x40;
    if (name == QLatin1String("OFFSET_UV"))
        return phong ? 8 : 0x13;
    if (name == QLatin1String("POSITION_UV"))
        return phong ? 44 : 0x42;
    // Not a UV pair, but stored the same way: PBR ALPHA_FRESNEL_RANGE (R4M§4, 0x18 [I]).
    if (name == QLatin1String("ALPHA_FRESNEL_RANGE"))
        return phong ? 0 : 0x18;
    return 0;
}

// Lit-material parameters with a known file key (render R2, R4M§4 and
// scene-data.md §9.6): served from the material's key/value table instead of
// the side table, so that saved scenes carry them and loaded scenes answer
// them. `scale`: wire value = file value × scale.
struct FileKey {
    const char *prop;
    quint32 key;
    enum Kind : quint8 { F32, Color, U8, U32 } kind;
    float scale = 1;
};
const FileKey kPbrFileKeys[] = {
    {"EMISSIVE_INTENSITY", 0x08, FileKey::F32},   {"ROUGHNESS_FACTOR", 0x09, FileKey::F32},    {"ROUGHNESS_OFFSET", 0x09, FileKey::F32},
    {"METALLIC_FACTOR", 0x0A, FileKey::F32},      {"METALLIC_OFFSET", 0x0A, FileKey::F32},     {"ROUGHNESS_SCALE", 0x2A, FileKey::F32},
    {"METALLIC_SCALE", 0x2B, FileKey::F32},       {"NORMAL_MAP_INTENSITY", 0x15, FileKey::F32}, {"AO_INTENSITY", 0x30, FileKey::F32},
    // S§13.5 [V]: ENVIRONMENT_INTENSITY / 100 at 0x1A, ENVIRONMENT_ROTATION in
    // radians at 0x0F (R2a had taken 0x1A as AO_INTENSITY and 0x30 as the
    // intensity; AO_INTENSITY is now the remaining 0x30 [I]).
    {"ENVIRONMENT_INTENSITY", 0x1A, FileKey::F32, 100}, {"ENVIRONMENT_ROTATION", 0x0F, FileKey::F32, float(180.0 / M_PI)}, {"REFRACTIVE_INDEX", 0x16, FileKey::F32}, {"ALPHA_FRESNEL_POWER", 0x17, FileKey::F32},
    {"EMISSIVE_COLOR", 0x0C, FileKey::Color},     {"EMISSIVE_COLOR_FACTOR", 0x2C, FileKey::Color},
    {"BASE_COLOR_SRGB", 0x29, FileKey::U32},      {"REFLECTIVE", 0x1B, FileKey::U8},
};
const FileKey kPhongFileKeys[] = {
    {"SHININESS", 1, FileKey::F32},          {"AMBIENT_COLOR", 0x0F, FileKey::Color},  {"AMBIENT_INTENSITY", 0x10, FileKey::F32},
    {"DIFFUSE_INTENSITY", 0x14, FileKey::F32}, {"SPECULAR_COLOR", 0x17, FileKey::Color}, {"SPECULAR_INTENSITY", 0x18, FileKey::F32},
    {"EMISSIVE_COLOR", 0x1B, FileKey::Color}, {"EMISSIVE_INTENSITY", 0x1C, FileKey::F32}, {"BASE_COLOR_SRGB", 0x1D, FileKey::U8},
    {"REFLECTIVITY", 5, FileKey::F32},
};

// GET / SET of a FileKey row on a key/value table: `read` is the table for
// reading, `write()` yields the table for writing (copy-on-write). The Prop
// row parses and clamps the SET argument and gives the GET format; a table
// without the key falls back to the side value.
Reply fileProperty(const FileKey &fk, const Prop &p, const Element *read, const std::function<Element *()> &write,
                   QHash<QString, QString> &side, const QString &sideKey, ParsedCommand &c, bool *changed)
{
    const bool colour = fk.kind == FileKey::Color;
    const Element *e = colour ? path(tableValue(read, fk.key), {0x0001, 0x0410}) : tableValue(read, fk.key);
    if (!e)
        return sideProperty(p, side, sideKey, c, changed);
    if (c.verb == QLatin1String("GET")) {
        switch (fk.kind) {
        case FileKey::F32:
            return ok(p.kind == Prop::Int ? QString::number(qint64(getF32(e))) : fmt::shortFloat(getF32(e) * fk.scale));
        case FileKey::Color:
            return ok(formatColor(getVec(e, 4, {1, 1, 1, 1})));
        case FileKey::U8:
            return ok(QString::number(getU8(e)));
        case FileKey::U32:
            return ok(QString::number(getU32(e)));
        }
    }
    if (c.verb != QLatin1String("SET"))
        return sideProperty(p, side, sideKey, c, changed); // SET_RELATIVE and errors as for a side row
    QString reason;
    const auto v = parseValue(p, c, &reason);
    if (!v)
        return fail(reason);
    Element *w = colour ? path(tableValue(write(), fk.key), {0x0001, 0x0410}) : tableValue(write(), fk.key);
    switch (fk.kind) {
    case FileKey::F32:
        setF32(w, v->toFloat() / fk.scale);
        break;
    case FileKey::Color: {
        const auto col = parseColor(c.args, &reason);
        if (!col)
            return fail(reason);
        setVec(w, col->data(), 4);
        break;
    }
    case FileKey::U8:
        setU8(w, v->toInt() != 0);
        break;
    case FileKey::U32:
        setU32(w, quint32(v->toLongLong()));
        break;
    }
    side.remove(sideKey); // the file holds the value now
    if (changed)
        *changed = true;
    return ok(p.setReply ? QString::fromLatin1(p.setReply) : QString());
}

// Image slots: Phong keys (slot, sampler, border colour) [I beyond COLOR].
struct Slot {
    const char *map;
    quint32 key, sampler, border;
};
const Slot kPhongSlots[] = {{"COLOR", 10, 11, 33}, {"AMBIENT", 13, 14, 34}, {"DIFFUSE", 17, 18, 35}, {"SPECULAR", 21, 22, 36}, {"EMISSIVE", 25, 26, 37}};
// PBR slots (render R2, R4M§4): AO 0x01, COLOR 0x02, NORMAL 0x03, ROUGHNESS 0x04,
// EMISSIVE 0x0D, HEIGHT 0x14 [V]; METALLIC 0x05, ENVIRONMENT 0x06 (its template
// sampler clamps V), SPECULAR_MASK 0x1F [I]; samplers 0x20 … 0x28 and border
// colours 0x31 … 0x39 in that key order [I].
const Slot kPbrSlots[] = {{"AMBIENT_OCCLUSION", 0x01, 0x20, 0x31}, {"COLOR", 0x02, 0x21, 0x32},    {"NORMAL", 0x03, 0x22, 0x33},
                          {"ROUGHNESS", 0x04, 0x23, 0x34},         {"METALLIC", 0x05, 0x24, 0x35}, {"ENVIRONMENT", 0x06, 0x25, 0x36},
                          {"EMISSIVE", 0x0D, 0x26, 0x37},          {"HEIGHT", 0x14, 0x27, 0x38},   {"SPECULAR_MASK", 0x1F, 0x28, 0x39}};

quint32 samplerValue(const Element *sampler, quint32 id, quint32 fb)
{
    if (!sampler)
        return fb;
    const QByteArray p = sampler->payload();
    for (qsizetype off = 4; off + 8 <= p.size(); off += 8)
        if (u32(p.mid(off, 4)) == id)
            return u32(p.mid(off + 4, 4));
    return fb;
}

void setSamplerValue(Element *sampler, quint32 id, quint32 v)
{
    if (!sampler)
        return;
    QByteArray p = sampler->payload();
    for (qsizetype off = 4; off + 8 <= p.size(); off += 8)
        if (u32(p.mid(off, 4)) == id) {
            p.replace(off + 4, 4, u32Bytes(v));
            sampler->setPayload(p);
            return;
        }
}

const Element *lightTemplate(Runtime &rt)
{
    return rt.templates().partsContainer(QStringLiteral("parts_v4"), QStringLiteral("light"));
}

struct LightProp {
    Prop prop;
    const char *classes; // D P S A
};
const LightProp kLightProps[] = {
    {{"INTENSITY", Prop::Float, "1"}, "DPSA"},
    {{"DIFFUSE_INTENSITY", Prop::Float, "1"}, "DPSA"},
    {{"SPECULAR_INTENSITY", Prop::Float, "1"}, "DPSA"},
    {{"RADIUS", Prop::Float, "100"}, "PS"},
    {{"INNER_CONE_ANGLE", Prop::Float, "45"}, "S"},
    {{"OUTER_CONE_ANGLE", Prop::Float, "90"}, "S"},
    // R2h (render/v4/r2h.md R4H§4.1) [V]: LAYER 0 … 31 and SHADOW_LIGHT_MASK
    // 0 … 1 refuse other values (v4Light); the rest clamp.
    {{"LAYER", Prop::Int, "0", 0, 31}, "DPSA"},
    {{"IES_TEXTURE", Prop::Raw, ""}, "PS"},
    {{"SHADOW_ENABLED", Prop::Bool, "0"}, "DPS"},
    {{"SHADOW_POLYGON_OFFSET_FACTOR", Prop::Float, "5", 0}, "DPSA"},
    {{"SHADOW_POLYGON_OFFSET_UNITS", Prop::Float, "1", 0}, "DPSA"},
    {{"SHADOW_CASCADES", Prop::Int, "2", 1, 4}, "D"},
    {{"SHADOW_CASCADES_LAMBDA", Prop::Float, "0.5", 0, 1}, "D"},
    {{"PURE_SHADOW_LIGHT", Prop::Bool, "0"}, "DPSA"},
    {{"SHADOW_LIGHT_MASK", Prop::Float, "1", 0, 1}, "DPSA"},
    {{"GI*RADIOSITY_MULTIPLIER", Prop::Float, "1"}, "DPSA"},
    {{"GI*BAKE_ENABLED", Prop::Bool, "0"}, "DPSA"},
    {{"GI*REALTIME_RADIOSITY_MULTIPLIER", Prop::Float, "1"}, "DPSA"},
    {{"GI*DIRECTIONAL_SPREAD", Prop::Float, "0"}, "DPSA"},
    {{"GI*FALLOFF_COMPENSATION", Prop::Float, "0"}, "DPSA"},
    {{"LIGHT_TEXTURE", Prop::Raw, ""}, "A"},
    {{"LTC_ENABLED", Prop::Bool, "0"}, "A"},
};

// Render R2 (lights.md R4L§7): the light's class ids and the keys served from
// its table. Point and Area are verified saves, Spot is the parts template's
// light, Directional the remaining id [I] (QUESTIONS.md R2-4).
quint32 lightClassId(const QString &name)
{
    if (name == QLatin1String("DirectionalLight"))
        return 0x0120;
    if (name == QLatin1String("PointLight"))
        return 0x011F;
    if (name == QLatin1String("AreaLight"))
        return 0x0122;
    return 0x0121; // SpotLight
}
QString lightClassName(quint32 cls)
{
    switch (cls) {
    case 0x0120: return QStringLiteral("DirectionalLight");
    case 0x011F: return QStringLiteral("PointLight");
    case 0x0121: return QStringLiteral("SpotLight");
    case 0x0122: return QStringLiteral("AreaLight");
    default: return {};
    }
}
const FileKey kLightFileKeys[] = {
    {"INTENSITY", 2, FileKey::F32},         {"DIFFUSE_INTENSITY", 0x0A, FileKey::F32}, {"SPECULAR_INTENSITY", 0x0B, FileKey::F32},
    {"RADIUS", 4, FileKey::F32},            {"INNER_CONE_ANGLE", 6, FileKey::F32},     {"OUTER_CONE_ANGLE", 7, FileKey::F32},
    {"LTC_ENABLED", 0x0E, FileKey::U8},
    // R4H§4.1 [V]; 0x0E is SHADOW_ENABLED for the classes that have it.
    {"LAYER", 0x0C, FileKey::U32},          {"SHADOW_ENABLED", 0x0E, FileKey::U8},    {"SHADOW_CASCADES", 0x0F, FileKey::U32},
    {"SHADOW_POLYGON_OFFSET_FACTOR", 0x12, FileKey::F32}, {"SHADOW_POLYGON_OFFSET_UNITS", 0x13, FileKey::F32},
    {"SHADOW_CASCADES_LAMBDA", 0x14, FileKey::F32},       {"PURE_SHADOW_LIGHT", 0x18, FileKey::U8},
    {"SHADOW_LIGHT_MASK", 0x19, FileKey::F32},
};

// A fresh definition in slot 1 (CREATE, SET <class>): the side values of
// the previous one are dropped and the object handle is renewed (PIM§1).
bool setMaterialDefinitionValue(Runtime &rt, Container &k, Element value)
{
    Element *dst = writableSlot(rt, k, 1);
    if (!dst)
        return false;
    *dst = std::move(value);
    setU8(writableSlot(rt, k, 2), 1);
    ContainerData &d = k.mut();
    for (auto it = d.side.begin(); it != d.side.end();)
        it = it.key().startsWith(QLatin1String("MATERIAL_DEFINITION*")) ? d.side.erase(it) : std::next(it);
    renewObject(rt, k, QStringLiteral("MATERIAL_DEFINITION"), Obj::MaterialDefinition);
    rt.containerChanged(k);
    return true;
}

// The three properties of RenderSystemMaterialInvisible (PIM§2 [V]):
// REFLECTIVE (1 / true / on, anything else 0), ROUGHNESS (f32 clamped to
// [0, 1], extra values ignored), SHADOW_COLOR (r g b [a], each clamped,
// alpha 1 when three); RENDERABLE reads 1; every other name is refused.
Reply invisibleProperty(const Element *m, const std::function<Element *()> &write, const QString &prop, ParsedCommand &c)
{
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET"), set = v == QLatin1String("SET");
    if (prop == QLatin1String("RENDERABLE") && get)
        return ok(QStringLiteral("1"));
    if (prop == QLatin1String("REFLECTIVE")) {
        if (get)
            return ok(QString::number(getU8(tableValue(m, 2))));
        if (set) {
            if (c.args.isEmpty())
                return fail(why::arguments());
            const QString a = c.args.first().toLower();
            setU8(tableValue(write(), 2), a == QLatin1String("1") || a == QLatin1String("true") || a == QLatin1String("on"));
            return ok();
        }
    }
    if (prop == QLatin1String("ROUGHNESS")) {
        if (get)
            return ok(fmt::shortFloat(getF32(tableValue(m, 3))));
        if (set) {
            if (c.args.isEmpty())
                return fail(why::arguments());
            bool okF = false;
            const float f = c.args.first().toFloat(&okF);
            if (!okF || std::isnan(f))
                return fail(why::internal());
            setF32(tableValue(write(), 3), f > 0 ? std::min(f, 1.0f) : 0.0f); // -0 → 0
            return ok();
        }
    }
    if (prop == QLatin1String("SHADOW_COLOR")) {
        const auto valueOf = [](const Element *mm) { return path(tableValue(const_cast<Element *>(mm), 1), {0x0001, 0x0410}); };
        if (get)
            return ok(formatColor(getVec(valueOf(m), 4, {0, 0, 0, 1})));
        if (set) {
            // A non-numeric value fails before the count (`SET abc`: internal error).
            float col[4] = {0, 0, 0, 1};
            for (int i = 0; i < 4 && i < c.args.size(); ++i) {
                bool okF = false;
                const float f = c.args[i].toFloat(&okF);
                if (!okF || std::isnan(f))
                    return fail(why::internal());
                col[i] = f > 0 ? std::min(f, 1.0f) : 0.0f;
            }
            if (c.args.size() < 3)
                return fail(why::arguments());
            setVec(valueOf(write()), col, 4);
            return ok();
        }
    }
    return fail(why::invalidCommand(v));
}

// The multitexturing fields of a classic texture (render/multitexture.md MTX§2, format/scene-data.md
// S§9.2): 0783 unit − 1, 0784 inheritable, 0785 blend factor / 100, 0786 source unit − 1 (−1 ALL).
// A missing field is added after the fields that precede it in this order (after 078E).
Element *multitextureField(Element *t, quint16 id, const QByteArray &payload)
{
    if (Element *e = kid(t, id))
        return e;
    static const quint16 order[] = {0x078B, 0x078E, 0x0783, 0x0784, 0x0785, 0x0786};
    int after = -1;
    for (quint16 o : order) {
        if (o == id)
            break;
        after = std::max(after, t->childIndex(o));
    }
    int part = after >= 0 ? t->partOfChild(after) + 1 : -1;
    if (after < 0)
        if (const int trailer = t->childIndex(0x2101); trailer >= 0)
            part = t->partOfChild(trailer);
    return &t->insertChild(part, Element::leaf(id, payload));
}

// TEXTURE_UNIT / UNIT, INHERITABLE, BLEND_FACTOR, SOURCE_UNIT with the parsing of MTX§2; held in
// the side table while the container has no texture object. Empty: not one of them.
template<typename Writable>
std::optional<Reply> multitextureProperty(Container &k, const QString &prop, const ParsedCommand &c, const Element *t, Writable w, bool *changed)
{
    enum Kind { Unit, Inheritable, Factor, Source };
    Kind kind;
    quint16 id;
    if (prop == QLatin1String("TEXTURE_UNIT") || prop == QLatin1String("UNIT"))
        kind = Unit, id = 0x0783;
    else if (prop == QLatin1String("INHERITABLE"))
        kind = Inheritable, id = 0x0784;
    else if (prop == QLatin1String("BLEND_FACTOR"))
        kind = Factor, id = 0x0785;
    else if (prop == QLatin1String("SOURCE_UNIT"))
        kind = Source, id = 0x0786;
    else
        return std::nullopt;
    const bool get = c.verb == QLatin1String("GET"), set = c.verb == QLatin1String("SET");
    if (!get && !set)
        return fail(why::invalidCommand(c.verb));
    const QString sideKey = QStringLiteral("TEXTURE*") + (kind == Unit ? QStringLiteral("TEXTURE_UNIT") : prop);
    const Element *e = kid(t, id);
    // The current value in its stored form (unit − 1, 0 / 1, factor / 100, source − 1).
    double cur = kind == Source ? -1 : 0;
    if (e && kind == Unit)
        cur = getU32(e);
    else if (e && kind == Inheritable)
        cur = getU8(e);
    else if (e && kind == Factor)
        cur = getF32(e);
    else if (e && kind == Source)
        cur = qint32(getU32(e, 0xFFFFFFFF));
    else if (!t && k.get().side.contains(sideKey))
        cur = k.get().side.value(sideKey).toDouble();
    if (get) {
        switch (kind) {
        case Unit: return ok(QString::number(qint64(cur) + 1));
        case Inheritable: return ok(cur != 0 ? QStringLiteral("1") : QStringLiteral("0"));
        // The f32 as a double (33.3 → 33.30000042915344).
        case Factor: return ok(QString::number(double(float(cur)) * 100.0, 'g', QLocale::FloatingPointShortest));
        case Source: return ok(cur < 0 ? QStringLiteral("ALL") : QString::number(qint64(cur) + 1));
        }
    }
    const QString a = c.args.value(0);
    if (a.isEmpty())
        return fail(why::arguments());
    bool num = false;
    const double x = a.toDouble(&num);
    double value = cur;
    switch (kind) {
    case Unit:
        if (!num)
            return fail(why::internal());
        if (const double u = std::trunc(x); u >= 1 && u <= 4)
            value = u - 1;
        break; // 0, 5, −1: kept, empty reply
    case Inheritable:
        value = a == QLatin1String("1") || a.compare(QLatin1String("ON"), Qt::CaseInsensitive) == 0
                        || a.compare(QLatin1String("TRUE"), Qt::CaseInsensitive) == 0
                    ? 1
                    : 0;
        break;
    case Factor:
        if (!num)
            return fail(why::internal());
        value = double(float(std::clamp(x, 0.0, 100.0) / 100.0));
        break;
    case Source:
        if (a == QLatin1String("ALL"))
            value = -1;
        else if (const double u = std::trunc(x); num && u >= 1 && u <= 4)
            value = u - 1;
        break; // 0, 5, `all`, a word: kept
    }
    if (value == cur && (t ? e != nullptr : k.get().side.contains(sideKey)))
        return ok();
    if (!t) {
        k.mut().side.insert(sideKey, QString::number(value, 'g', 17));
        *changed = true;
        return ok();
    }
    Element *tw = w();
    switch (kind) {
    case Unit: setU32(multitextureField(tw, id, u32Bytes(0)), quint32(value)); break;
    case Inheritable: setU8(multitextureField(tw, id, QByteArray(1, '\0')), quint8(value)); break;
    case Factor: setF32(multitextureField(tw, id, f32Bytes({0})), float(value)); break;
    case Source: setU32(multitextureField(tw, id, u32Bytes(0xFFFFFFFF)), quint32(qint32(value))); break;
    }
    return ok();
}

} // namespace

QString v4LightClassName(quint32 classId)
{
    return lightClassName(classId);
}

Reply Commands::materialDefinition(Container &k, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *rd = const_cast<Element *>(&k.get().el);
    const QString C = loc(k.handle);
    if (steps.isEmpty()) {
        if (v == QLatin1String("CREATE")) {
            // P-09: a fresh material of the class from the parts templates (NP§4.3).
            const QString cls = c.args.value(0);
            const bool phong = cls == QLatin1String("RenderSystemMaterialPhong");
            // PIM§1 [V]: the class name is exact; the Invisible class has no
            // parts template, its defaults are PIM§3.1.
            const bool invisible = cls == QLatin1String("RenderSystemMaterialInvisible");
            if (invisible) {
                if (setMaterialDefinitionValue(m_rt, k, model::invisibleMaterialValue()))
                    return ok();
                return fail(why::notAvailable());
            }
            if (c.args.isEmpty())
                return fail(why::arguments());
            if (!phong && cls != QLatin1String("RenderSystemMaterialPBR"))
                return fail(QStringLiteral("Failed to create material for type '-1'")); // PIM§1 [V]
            const Element *tpl = m_rt.templates().partsContainer(QStringLiteral("parts_v4"), phong ? QStringLiteral("phong_img") : QStringLiteral("pbr"));
            Element *src = const_cast<Element *>(tableValue(tpl, 1));
            Element *dst = src ? writableSlot(m_rt, k, 1) : nullptr;
            if (!dst || !src)
                return fail(why::notAvailable());
            *dst = *src;
            setU8(writableSlot(m_rt, k, 2), 1);
            Element *m = kid(dst, 0x0600);
            const float white[4] = {1, 1, 1, 1}, grey[4] = {0.8f, 0.8f, 0.8f, 1};
            if (phong) {
                setVec(path(tableValue(m, 19), {0x0001, 0x0410}), grey, 4);
                setU8(tableValue(m, 2), 1);
                if (Element *slot = tableValue(m, 10)) {
                    slot->children.clear();
                    slot->parts.clear();
                    slot->appendChild(Element::leaf(0x0006, QByteArray(6, '\0')));
                }
            } else {
                setVec(path(tableValue(m, 11), {0x0001, 0x0410}), white, 4);
            }
            ContainerData &d = k.mut();
            for (auto it = d.side.begin(); it != d.side.end();)
                it = it.key().startsWith(QLatin1String("MATERIAL_DEFINITION*")) ? d.side.erase(it) : std::next(it);
            renewObject(m_rt, k, QStringLiteral("MATERIAL_DEFINITION"), Obj::MaterialDefinition);
            m_rt.containerChanged(k);
            return ok();
        }
        if (v == QLatin1String("DELETE")) {
            Element *w = &k.mut().el;
            if (Element *dst = tableValue(w, 1)) {
                dst->children.clear();
                dst->parts.clear();
                dst->appendChild(Element::leaf(0x0006, QByteArray(6, '\0')));
            }
            setU8(tableValue(w, 2), 0);
            dropObject(m_rt, k, QStringLiteral("MATERIAL_DEFINITION"));
            m_rt.containerChanged(k);
            return ok();
        }
        if (get)
            return model::hasMaterialDefinition(rd) ? ok(QStringLiteral("MATERIAL_DEFINITION*") + loc(k.get().objects.value(QStringLiteral("MATERIAL_DEFINITION"))))
                                                    : ok();
        if (v == QLatin1String("CREATE_ANIMATION_CHANNEL"))
            return fail(QStringLiteral("Invalid location: ") + c.args.value(0));
        if (set && c.args.value(0) == QLatin1String("RenderSystemMaterialInvisible")) {
            // PIM§1 [V]: SET with the class name makes a new object.
            if (setMaterialDefinitionValue(m_rt, k, model::invisibleMaterialValue()))
                return ok();
            return fail(why::notAvailable());
        }
        if (set && c.args.value(0).endsWith(QLatin1String("*MATERIAL_DEFINITION")))
            return fail(QStringLiteral("parameter is invalid location ")); // P-03 with a source that does not exist (the copy: Commands::copyProperty)
        if (set && !c.args.isEmpty()) {
            // [I] a material-definition asset (scene-tree drop, QUESTIONS "Material asset save").
            const auto aid = assetIdOf(c.args.value(0));
            if (!aid)
                return fail(why::invalidParameter());
            const Handle kh = k.handle;
            const codec::AssetId target = *aid;
            return withAssets({target}, [kh, target](Commands &cmd) -> Reply { return cmd.assignMaterialAsset(kh, target, true); });
        }
        if (v == QLatin1String("SAVE_AS")) // MA-3: only the pool form exists
            return fail(model::hasMaterialDefinition(rd) ? why::invalidCommand(v) : why::atLocation(QStringLiteral("MATERIAL_DEFINITION")));
        return fail(why::invalidCommand(v));
    }
    if (!model::hasMaterialDefinition(rd))
        return fail(why::atLocation(QStringLiteral("MATERIAL_DEFINITION")));
    // A renderer shader material (SKA§34.4): its plugin at `#m*RENDERER_SHADER_PLUGIN…` (particles.md §5.3 [V]).
    if (!steps.isEmpty() && steps.first() == QLatin1String("RENDERER_SHADER_PLUGIN"))
        return model::rendererShaderPlugin(rd) ? rendererShaderOfMaterial(k, c, first + 1) : fail(why::invalidCommand(v));
    const quint32 mdClass = model::slotObjectClass(rd, 1);
    const bool phong = mdClass == model::kMdPhong;
    const Handle md = k.get().objects.value(QStringLiteral("MATERIAL_DEFINITION"));
    Element *m = kid(tableValue(rd, 1), 0x0600);
    bool changed = false, icon = true;
    auto writeM = [&]() -> Element * {
        changed = true;
        return kid(tableValue(&k.mut().el, 1), 0x0600);
    };
    auto done = [&](Reply r) {
        if (changed && !r.error) {
            m_rt.containerChanged(k);
            if (icon)
                command(QStringLiteral("ICON_CHANGED #%1 MATERIAL_DEFINITION*#%1 %2*MATERIAL_DEFINITION").arg(md).arg(C));
        }
        return r;
    };
    const QString sideKey = QStringLiteral("MATERIAL_DEFINITION*") + prop;

    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(model::materialDefinitionClassName(mdClass));
    const QString link = k.get().side.value(QStringLiteral("MATERIAL_DEFINITION*@LINK"));
    if (prop == QLatin1String("UUID") && get)
        return ok(link.isEmpty() ? fmt::nullUuid() : link);
    if (prop == QLatin1String("LOCATION_PATH") && get && !link.isEmpty()) {
        bool okId = false;
        const codec::AssetId lid = codec::AssetId::parse(link, &okId);
        QString p = m_rt.assets.value(lid).path;
        if (mdClass == model::kMdInvisible) // PIM§3.2 [V]: no leading slash
            while (p.startsWith(u'/'))
                p.remove(0, 1);
        return ok((mdClass == model::kMdInvisible ? QStringLiteral("MATERIAL_DEFINITION*") : QStringLiteral("MATERIAL_DEFINITION*/")) + p);
    }
    if (prop == QLatin1String("LOCATION_PATH") && get && mdClass == model::kMdInvisible)
        return ok(QStringLiteral("MATERIAL_DEFINITION*") + loc(md)); // PIM§1 [V]: an inline object
    if (prop == QLatin1String("NAME") && get)
        return ok(link.isEmpty() ? loc(md) : m_rt.assets.value(codec::AssetId::parse(link)).name);
    if (prop == QLatin1String("POOL_LOCATION") && get)
        return ok(QStringLiteral("0"));
    if (mdClass == model::kMdInvisible && prop != QLatin1String("ACTIVE"))
        return done(invisibleProperty(m, writeM, prop, c));
    if (prop == QLatin1String("ACTIVE")) {
        if (get)
            return ok(QString::number(getU8(tableValue(rd, 2), 1)));
        if (set) {
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            setU8(tableValue(&k.mut().el, 2), *f != 0);
            m_rt.containerChanged(k);
            return ok();
        }
    }
    // Mapped colours (S§9.6): Phong 12 base, 19 diffuse; PBR 11 base.
    const quint32 colorKey = prop == QLatin1String("BASE_COLOR") ? (phong ? 12 : 11) : (prop == QLatin1String("DIFFUSE_COLOR") && phong ? 19 : 0);
    if (colorKey) {
        Element *e = path(tableValue(m, colorKey), {0x0001, 0x0410});
        if (get)
            return ok(formatColor(getVec(e, 4, {1, 1, 1, 1})));
        if (set) {
            QString why;
            const auto col = parseColor(c.args, &why);
            if (!col)
                return fail(why);
            setVec(path(tableValue(writeM(), colorKey), {0x0001, 0x0410}), col->data(), 4);
            return done(ok());
        }
    }
    if (prop == QLatin1String("LIT")) {
        if (!phong)
            return fail(why::invalidCommand(v));
        if (get)
            return ok(QString::number(getU8(tableValue(m, 2), 1)));
        if (set) {
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            setU8(tableValue(writeM(), 2), *f != 0);
            return done(ok());
        }
    }
    // Lit-material parameters with a file key (render R2).
    {
        const FileKey *fk = nullptr;
        for (const FileKey &f : phong ? std::span<const FileKey>(kPhongFileKeys) : std::span<const FileKey>(kPbrFileKeys))
            if (prop == QLatin1String(f.prop))
                fk = &f;
        if (fk) {
            const Prop *p = phong ? findProp(kPhongProps, prop) : findProp(kPbrProps, prop);
            if (!p)
                return fail(why::invalidCommand(v));
            return done(fileProperty(*fk, *p, m, writeM, k.mut().side, sideKey, c, &changed));
        }
    }
    if (prop == QLatin1String("ANGLE_UV")) {
        // Degrees on the wire, radians in the file (M-15); the PBR key is not
        // known (0x0F is ENVIRONMENT_ROTATION, S§13.5): the side table.
        const quint32 angleKey = phong ? 6 : 0xFFFFFFFFu;
        if (get)
            return ok(fmt::shortFloat(getF32(tableValue(m, angleKey), k.get().side.value(sideKey, QStringLiteral("0")).toFloat() * float(M_PI / 180)) * float(180.0 / M_PI))); // float maths (V:05: 30 → 30.000002)
        if (set) {
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            if (tableValue(m, angleKey))
                setF32(tableValue(writeM(), angleKey), *f * float(M_PI / 180.0));
            else {
                k.mut().side.insert(sideKey, fmt::shortFloat(*f));
                changed = true;
            }
            return done(ok());
        }
    }
    // UV pairs and their components.
    const QString uvBase = steps.size() == 2 && (steps[1] == QLatin1String("U") || steps[1] == QLatin1String("V")) ? steps[0] : prop;
    const Prop *vec2Prop = findProp(kUvProps, uvBase);
    if (!vec2Prop && !phong && tableValue(m, 0x18))
        vec2Prop = findProp(kPbrProps, uvBase); // ALPHA_FRESNEL_RANGE; without the key: the side table
    if (const Prop *p = vec2Prop; p && p->kind == Prop::Vec2Short && uvKey(uvBase, phong)) {
        const int key = uvKey(uvBase, phong);
        auto cur = getVec(tableValue(m, quint32(key)), 2);
        const int comp = uvBase == prop ? -1 : (steps[1] == QLatin1String("U") ? 0 : 1);
        if (get)
            return ok(comp < 0 ? fmt::shortList({cur[0], cur[1]}) : fmt::shortFloat(cur[size_t(comp)]));
        if (set) {
            QString why;
            if (comp < 0) {
                const auto f = parseFloats(c.args, 2, &why);
                if (!f)
                    return fail(why);
                cur = {(*f)[0], (*f)[1], 0, 0};
            } else {
                const auto f = parseFloat(c.args, &why);
                if (!f)
                    return fail(why);
                cur[size_t(comp)] = *f;
            }
            setVec(tableValue(writeM(), quint32(key)), cur.data(), 2);
            return done(ok());
        }
    }
    // Image slots and their samplers (M-16, M-17).
    const QString map = steps.first();
    const Slot *slot = nullptr;
    bool isMap = false;
    for (const Slot &s : phong ? std::span<const Slot>(kPhongSlots) : std::span<const Slot>(kPbrSlots))
        if (map == QLatin1String(s.map))
            slot = &s;
    isMap = slot != nullptr;
    if (isMap) {
        const QString sub = steps.mid(1).join(u'*');
        if (sub.isEmpty()) {
            if (v == QLatin1String("RESET") || v == QLatin1String("DELETE"))
                return fail(why::invalidCommand(v));
            if (get) {
                if (slot)
                    if (const int live = codec::mediaPictureOfImageName(codec::mediaAssetSlotName(tableValue(m, slot->key))))
                        return ok(loc(m_rt.liveImageHandle(live))); // a bare handle (LI§2.2 [V])
                if (slot) {
                    Element *ref = path(tableValue(m, slot->key), {0x0770, 0x0777, 0x0004});
                    Scene *s = m_rt.scene(k.scene);
                    if (!ref || !s)
                        return ok();
                    const int i = int(getU32(ref));
                    return i < s->references.size() ? ok(QStringLiteral("TEXTURE_IMAGE*") + loc(imageHandle(*s, s->references[i]))) : ok();
                }
                const QString u = k.get().side.value(sideKey);
                Scene *s = m_rt.scene(k.scene);
                bool okId = false;
                const codec::AssetId id = codec::AssetId::parse(u, &okId);
                return okId && s ? ok(QStringLiteral("TEXTURE_IMAGE*") + loc(imageHandle(*s, id))) : ok();
            }
            if (set) {
                const QString arg = fmt::engineString(c.raw);
                if (arg.isEmpty() || arg == QLatin1String("NULL")) {
                    if (slot) {
                        Element *sv = tableValue(writeM(), slot->key);
                        sv->children.clear();
                        sv->parts.clear();
                        sv->appendChild(Element::leaf(0x0006, QByteArray(6, '\0')));
                    } else {
                        k.mut().side.remove(sideKey);
                        changed = true;
                    }
                    return done(ok());
                }
                if (const int live = codec::mediaPictureOfImageName(arg); live && slot) {
                    // A Live channel in the slot (LI§2.1, §3.2): TARGET → TEXTURE.
                    bool refused = false;
                    Element *sv = tableValue(writeM(), slot->key);
                    if (!writeLiveSlot(k, sv, live, &refused))
                        return fail(refused ? QStringLiteral("Media asset is already used as DVE!") : why::notAvailable());
                    command(QStringLiteral("ICON_CHANGED #%1 MATERIAL_DEFINITION*#%1 %2*MATERIAL_DEFINITION").arg(md).arg(C));
                    return done(ok());
                }
                const auto id = assetIdOf(arg);
                if (!id)
                    return fail(why::invalidParameter());
                const Handle kh = k.handle;
                const QString mapName = map;
                const quint32 slotKey = slot ? slot->key : 0;
                return withAssets({*id}, [kh, id, slotKey, sideKey, md, C](Commands &cmd) -> Reply {
                    Runtime &rt = cmd.rt();
                    Container *kk = rt.container(kh);
                    Scene *s = kk ? rt.scene(kk->scene) : nullptr;
                    if (!kk || !s || !rt.assets.contains(*id))
                        return fail(QStringLiteral("could not load image"));
                    if (slotKey) {
                        Element *sv = tableValue(kid(tableValue(&kk->mut().el, 1), 0x0600), slotKey);
                        sv->children.clear();
                        sv->parts.clear();
                        // <0006 class 0x011B> <0770 <0777 <0004 [i]>>> (S§9.7).
                        QByteArray h(6, '\0');
                        h[2] = char(0x1B);
                        h[3] = char(0x01);
                        sv->appendChild(Element::leaf(0x0006, h));
                        Element t(0x0770);
                        Element r(0x0777);
                        r.appendChild(Element::leaf(0x0004, u32Bytes(quint32(cmd.referenceIndex(*s, *id)))));
                        t.appendChild(std::move(r));
                        sv->appendChild(std::move(t));
                    } else {
                        kk->mut().side.insert(sideKey, id->toEngineString(true));
                        cmd.referenceIndex(*s, *id);
                    }
                    cmd.imageHandle(*s, *id);
                    rt.containerChanged(*kk);
                    cmd.command(QStringLiteral("ICON_CHANGED #%1 MATERIAL_DEFINITION*#%1 %2*MATERIAL_DEFINITION").arg(md).arg(C));
                    cmd.loadingInformation(*id, "IMAGE");
                    return ok();
                });
            }
            return fail(why::invalidCommand(v));
        }
        // Sampler fields (exist without an image).
        Element *sampler = slot ? tableValue(m, slot->sampler) : nullptr;
        static const QStringList wraps{QStringLiteral("REPEAT"), QStringLiteral("CLAMP_TO_BORDER"), QStringLiteral("CLAMP")};
        static const QStringList filters{QStringLiteral("NONE"), QStringLiteral("NEAREST"), QStringLiteral("LINEAR")};
        const bool wrap = sub == QLatin1String("WRAP_U") || sub == QLatin1String("WRAP_V");
        const bool filter = sub == QLatin1String("FILTER_MIN") || sub == QLatin1String("FILTER_MAG") || sub == QLatin1String("FILTER_MIP");
        if (wrap || filter) {
            const quint32 id = sub == QLatin1String("WRAP_U") ? 6 : sub == QLatin1String("WRAP_V") ? 7 : sub == QLatin1String("FILTER_MAG") ? 3 : sub == QLatin1String("FILTER_MIN") ? 4 : 5;
            const QString def = wrap ? (!phong && map == QLatin1String("ENVIRONMENT") && sub == QLatin1String("WRAP_V") ? QStringLiteral("CLAMP") : QStringLiteral("REPEAT"))
                                     : QStringLiteral("LINEAR");
            if (get) {
                if (sampler) {
                    const quint32 x = samplerValue(sampler, id, wrap ? 0 : 2);
                    return ok((wrap ? wraps : filters).value(int(x), def));
                }
                return ok(k.get().side.value(sideKey, def));
            }
            if (set) {
                const QStringList &names = wrap ? wraps : filters;
                const int x = int(names.indexOf(c.args.value(0)));
                if (sampler)
                    setSamplerValue(tableValue(writeM(), slot->sampler), id, x < 0 ? 0 : quint32(x));
                else {
                    k.mut().side.insert(sideKey, x < 0 ? QStringLiteral("-1") : c.args.value(0));
                    changed = true;
                }
                return done(ok());
            }
        }
        if (sub == QLatin1String("ANISOTROPIC")) {
            const Prop p{"ANISOTROPIC", Prop::Float, "8"};
            Reply r = sideProperty(p, k.mut().side, sideKey, c, &changed);
            return done(r);
        }
        if (sub == QLatin1String("BORDER_COLOR")) {
            // V:05: no ICON_CHANGED for the border colour.
            icon = false;
            if (slot) {
                Element *e = tableValue(m, slot->border);
                if (get)
                    return ok(fmt::shortList({getF32(e, 0, 0), getF32(e, 0, 1), getF32(e, 0, 2), getF32(e, 0, 3)}));
                if (set) {
                    QString why;
                    const auto col = parseByteColor(c.args, &why);
                    if (!col)
                        return fail(why);
                    setVec(tableValue(writeM(), slot->border), col->data(), 4);
                    return done(ok());
                }
            }
            const Prop p{"BORDER_COLOR", Prop::ByteColor, "0 0 0 0"};
            return done(sideProperty(p, k.mut().side, sideKey, c, &changed));
        }
        return fail(why::invalidCommand(v));
    }
    const Prop *p = phong ? findProp(kPhongProps, prop) : findProp(kPbrProps, prop);
    if (!p)
        p = findProp(kUvProps, uvBase == prop ? prop : QString());
    if (p) {
        if (get)
            return ok(k.get().side.value(sideKey, QString::fromLatin1(p->def)));
        return done(sideProperty(*p, k.mut().side, sideKey, c, &changed));
    }
    if (uvBase != prop) {
        if (const Prop *pp = findProp(kUvProps, uvBase); pp && pp->kind == Prop::Vec2Short) {
            // Component of an unmapped pair.
            QStringList cur = k.get().side.value(QStringLiteral("MATERIAL_DEFINITION*") + uvBase, QString::fromLatin1(pp->def)).split(u' ');
            const int comp = steps[1] == QLatin1String("U") ? 0 : 1;
            if (get)
                return ok(cur.value(comp));
            if (set) {
                QString why;
                const auto f = parseFloat(c.args, &why);
                if (!f)
                    return fail(why);
                cur[comp] = fmt::shortFloat(*f);
                k.mut().side.insert(QStringLiteral("MATERIAL_DEFINITION*") + uvBase, cur.join(u' '));
                changed = true;
                return done(ok());
            }
        }
    }
    return fail(why::invalidCommand(v));
}

Reply Commands::classicTexture(Container &k, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *rd = const_cast<Element *>(&k.get().el);
    Element *t = path(rd, {0x0322, 0x0770});
    Scene *s = m_rt.scene(k.scene);
    bool changed = false;
    auto w = [&]() -> Element * {
        changed = true;
        return path(&k.mut().el, {0x0322, 0x0770});
    };
    auto done = [&](Reply r) {
        if (changed && !r.error)
            m_rt.containerChanged(k);
        return r;
    };
    const int ref = int(getU32(path(t, {0x078B, 0x0004}), 0xFFFFFFFF));
    const codec::AssetId imageId = s && ref >= 0 && ref < s->references.size() ? s->references[ref] : codec::AssetId();
    if ((steps.isEmpty() && v == QLatin1String("CREATE_ANIMATION_CHANNEL")) || steps.value(0) == QLatin1String("ANIMATION"))
        return animationOf(k, QStringLiteral("TEXTURE"), c, first);
    if (steps.isEmpty())
        return fail(why::invalidCommand(v));
    if (get)
        if (std::optional<Reply> r = liveTextureRead(k, prop)) // a Live channel (LI§2.2)
            return *r;
    if (prop == QLatin1String("IMAGE") && set)
        if (const int live = codec::mediaPictureOfImageName(fmt::engineString(c.raw)))
            return assignLiveTexture(k, live, false); // the image replaced, TARGET unchanged (LI§2.1)
    if (prop == QLatin1String("IMAGE") && set)
        if (const QString a = fmt::engineString(c.raw);
            a == QLatin1String("BUILT_IN*IMAGE*DYNAMIC_TEXTURE") || a == QLatin1String("BUILT_IN*IMAGE*DYNAMIC_SCENE"))
            return assignDynamicTexture(k, a.endsWith(QLatin1String("SCENE"))); // DT§1
    if (std::optional<Reply> r = dynamicTextureProps(k, prop, c)) // DT§2
        return *r;
    if (prop == QLatin1String("IMAGE")) {
        if (get) {
            // M-20: `IMAGE*<path without />`.
            const AssetEntry e = m_rt.assets.value(imageId);
            QString p = e.path.isEmpty() ? e.name : e.path;
            if (p.startsWith(u'/'))
                p.remove(0, 1);
            return imageId.isNull() ? ok() : ok(QStringLiteral("IMAGE*") + p);
        }
        if (set) {
            ParsedCommand a = c;
            return assignClassicTexture(k, a);
        }
        if (v == QLatin1String("RESET")) {
            if (Element *r = path(w(), {0x078B})) {
                removeChildren(r, 0x0004);
                removeChildren(r, 0x0778); // a media asset (LI§3.1)
            }
            return done(ok());
        }
    }
    if (prop == QLatin1String("IMAGE*OBJECT_ID") && get) {
        // The image object's handle (A9, live check: "#<image>").
        const Handle img = k.get().objects.value(QStringLiteral("IMAGE"));
        return imageId.isNull() || !img ? ok() : ok(loc(img));
    }
    if (prop == QLatin1String("IMAGE2")) {
        const QString key = QStringLiteral("TEXTURE*IMAGE2");
        if (get)
            return ok(k.get().side.value(key));
        if (set || v == QLatin1String("RESET")) {
            k.mut().side.insert(key, set ? c.args.value(0) : QString());
            changed = true;
            return done(ok());
        }
    }
    if (prop == QLatin1String("NAME") && get)
        return ok(m_rt.assets.value(imageId).name);
    if (prop == QLatin1String("INFO") && get) {
        const QSize sz = m_rt.assets.value(imageId).size;
        return ok(QStringLiteral("%1 %2 0").arg(sz.width()).arg(sz.height()));
    }
    if (prop == QLatin1String("ACTIVE")) {
        if (get)
            return ok(QString::number(getU8(kid(rd, 0x0323), 1)));
        if (set) {
            setU8(kid(&k.mut().el, 0x0323), c.args.value(0) != QLatin1String("0"));
            changed = true;
            return done(ok());
        }
    }
    struct EnumField {
        const char *name;
        quint16 id;
        QList<QPair<QString, quint32>> values;
        const char *def;
    };
    static const QList<EnumField> enums = {
        {"MAPPING", 0x077F, {{"LINEAR", 1}, {"VERTEX", 2}, {"SPHERE", 3}, {"SPHERIC", 4}, {"CYLINDRIC", 5}, {"CUBE", 6}}, "LINEAR"},
        {"WRAP", 0x0780, {{"REPEAT", 0x2901}, {"CLAMP", 0x2900}}, "REPEAT"},
        // RT§2.1 [V 2026-12-16]: all seven environments.
        {"ENVIRONMENT", 0x0776,
         {{"MODULATE", 0x2100}, {"DECAL", 0x2101}, {"BLEND", 0x0BE2}, {"ADD", 0x0104}, {"ADD_SIGNED", 0x0002}, {"REPLACE", 0x1E01},
          {"INTERPOLATE", 0x0001}},
         "MODULATE"},
        {"QUALITY", 0x077B, {{"PIXEL", 1}, {"LINEAR", 2}, {"MIPMAP", 3}, {"SHARPEN", 4}}, "MIPMAP"},
    };
    for (const EnumField &f : enums) {
        if (prop != QLatin1String(f.name))
            continue;
        if (get) {
            // An unknown value SET since the last known one: ENVIRONMENT answers -1 (RT§2.1,
            // MTX§2 [V]: INTERPOLATE then INTERPOL reads back -1).
            if (prop == QLatin1String("ENVIRONMENT") && k.get().side.contains(QStringLiteral("TEXTURE*") + prop))
                return ok(QStringLiteral("-1"));
            const quint32 x = getU32(kid(t, f.id), 0);
            for (const auto &p : f.values)
                if (p.second == x)
                    return ok(p.first);
            return ok(k.get().side.value(QStringLiteral("TEXTURE*") + prop, QString::fromLatin1(f.def)));
        }
        if (set) {
            const QString n = c.args.value(0);
            for (const auto &p : f.values)
                if (p.first == n) {
                    setU32(kid(w(), f.id), p.second);
                    k.mut().side.remove(QStringLiteral("TEXTURE*") + prop);
                    return done(ok());
                }
            k.mut().side.insert(QStringLiteral("TEXTURE*") + prop, n); // not mapped (NR§3.3)
            changed = true;
            return done(ok());
        }
    }
    struct VecField {
        const char *name;
        quint16 id;
        int n;
        float def;
    };
    static const VecField vecs[] = {{"POSITION", 0x077A, 2, 0}, {"CENTER", 0x0772, 2, 0}, {"ROTATION", 0x077C, 3, 0}, {"SCALING", 0x077D, 2, 1}};
    for (const VecField &f : vecs) {
        if (steps.first() == QLatin1String(f.name) && steps.size() == 1 && (get || set)) {
            // The whole vector (PCT§3.4 [V]: `TEXTURE*POSITION GET` → `0.5 0.25`).
            auto cur = getVec(kid(t, f.id), f.n, {f.def, f.def, f.def, f.def});
            if (get) {
                QList<float> l;
                for (int i = 0; i < f.n; ++i)
                    l << float(cur[size_t(i)]);
                return ok(fmt::shortList(l));
            }
            if (c.args.isEmpty())
                return fail(why::invalidParameter());
            for (int i = 0; i < f.n && i < c.args.size(); ++i) {
                bool okn = false;
                const double x = c.args[i].toDouble(&okn);
                if (!okn)
                    return fail(why::invalidParameter());
                cur[size_t(i)] = float(x);
            }
            setVec(kid(w(), f.id), cur.data(), f.n);
            return done(ok());
        }
        if (steps.first() != QLatin1String(f.name) || steps.size() != 2)
            continue;
        const int axis = steps[1] == QLatin1String("X") ? 0 : steps[1] == QLatin1String("Y") ? 1 : steps[1] == QLatin1String("Z") ? 2 : -1;
        if (axis < 0 || axis >= f.n)
            return fail(why::invalidCommand(v));
        auto cur = getVec(kid(t, f.id), f.n, {f.def, f.def, f.def, f.def});
        if (get)
            return ok(fmt::shortFloat(cur[size_t(axis)]));
        if (set) {
            QString why;
            const auto x = parseFloat(c.args, &why);
            if (!x)
                return fail(why);
            cur[size_t(axis)] = *x;
            setVec(kid(w(), f.id), cur.data(), f.n);
            return done(ok());
        }
    }
    if (prop == QLatin1String("CONSTANT_COLOR")) {
        Element *e = kid(t, 0x078E);
        if (get) {
            const auto col = getVec(e, 4, {1, 1, 1, 1});
            return ok(fmt::shortList({col[0], col[1], col[2], col[3]}));
        }
        if (set) {
            QString why;
            const auto col = parseColor(c.args, &why);
            if (!col)
                return fail(why);
            setVec(kid(w(), 0x078E), col->data(), 4);
            return done(ok());
        }
    }
    if (std::optional<Reply> r = multitextureProperty(k, prop, c, t, w, &changed)) // MTX§2
        return done(*r);
    static const Prop texProps[] = {
        {"COMBINE", Prop::Enum, "ALPHA", -1e300, 1e300, "ALPHA BLEND"},
        {"BLEND_VALUE", Prop::Float, "100"},
        {"DISPLAY_COMPONENT", Prop::Enum, "COLOR_ALPHA", -1e300, 1e300, "COLOR_ALPHA COLOR ALPHA"},
        {"GENMAP_POSITION", Prop::Vec3Short, "0 0 0"},
        {"GENMAP_ROTATION", Prop::Vec3Short, "0 0 0"},
        {"EFFECT_TYPE", Prop::Enum, "BLUR", -1e300, 1e300, "BLUR MOSAIC"},
        {"EFFECT_VALUE", Prop::Float, "0"},
        {"SHARPEN_VALUE", Prop::Float, "0"},
        {"ANISOTROPY", Prop::Float, "0"},
        {"COMPRESSION", Prop::Enum, "NONE", -1e300, 1e300, "NONE DXT1 DXT3 DXT5 DXTSMART"},
        {"OPTIMIZE", Prop::Enum, "QUALITY", -1e300, 1e300, "QUALITY SPEED"},
        {"STEREO_MODE", Prop::Enum, "NONE", -1e300, 1e300,
         "NONE CONFIG OVER_UNDER_LEFT_TOP OVER_UNDER_RIGHT_TOP SIDE_BY_SIDE_LEFT_FIRST SIDE_BY_SIDE_RIGHT_FIRST"},
        {"INVALID_BUTTONS", Prop::Text, ""},
    };
    if (const Prop *p = findProp(texProps, prop)) {
        if (get)
            return ok(k.get().side.value(QStringLiteral("TEXTURE*") + prop, QString::fromLatin1(p->def)));
        return done(sideProperty(*p, k.mut().side, QStringLiteral("TEXTURE*") + prop, c, &changed));
    }
    return fail(why::invalidCommand(v));
}

Reply Commands::v4Light(Container &k, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *rd = const_cast<Element *>(&k.get().el);
    static const QStringList classes{QStringLiteral("DirectionalLight"), QStringLiteral("PointLight"), QStringLiteral("SpotLight"),
                                     QStringLiteral("AreaLight")};
    if (steps.isEmpty()) {
        if (v == QLatin1String("CREATE")) {
            // P-12: add or replace; every field back to its default.
            if (c.args.isEmpty())
                return fail(why::arguments());
            if (!classes.contains(c.args.value(0)))
                return fail(QStringLiteral("Failed to create light for type '-1'"));
            const Element *tpl = lightTemplate(m_rt);
            const Element *src = tableValue(tpl, 3);
            Element *dst = src ? writableSlot(m_rt, k, 3) : nullptr;
            if (!dst || !src)
                return fail(why::notAvailable());
            *dst = *src;
            setU8(writableSlot(m_rt, k, 4), 1);
            const float white[4] = {1, 1, 1, 1};
            setVec(path(tableValue(kid(dst, 0x05E0), 1), {0x0001, 0x0410}), white, 4);
            // The type is the class id of the slot's 0006 header (S§11.2; render
            // R2): 0x0120 Directional [I], 0x011F Point [V], 0x0121 Spot (the
            // template's light) [V], 0x0122 Area [V].
            if (Element *hdr = kid(dst, 0x0006); hdr && hdr->payloadSize() == 6) {
                QByteArray h = hdr->payload();
                h.replace(2, 4, u32Bytes(lightClassId(c.args.value(0))));
                hdr->setPayload(h);
            }
            ContainerData &d = k.mut();
            for (auto it = d.side.begin(); it != d.side.end();)
                it = it.key().startsWith(QLatin1String("LIGHT*")) ? d.side.erase(it) : std::next(it);
            d.side.insert(QStringLiteral("LIGHT*OBJECT_TYPE"), c.args.value(0));
            renewObject(m_rt, k, QStringLiteral("LIGHT"), Obj::Light);
            m_rt.containerChanged(k);
            return ok();
        }
        if (set)
            return fail(QStringLiteral("parameter is invalid location "));
        if (v == QLatin1String("DELETE")) {
            Element *w = &k.mut().el;
            if (Element *dst = tableValue(w, 3)) {
                dst->children.clear();
                dst->parts.clear();
                dst->appendChild(Element::leaf(0x0006, QByteArray(6, '\0')));
            }
            setU8(tableValue(w, 4), 0);
            dropObject(m_rt, k, QStringLiteral("LIGHT"));
            m_rt.containerChanged(k);
            return ok();
        }
        if (get)
            return model::hasV4Light(rd) ? ok(loc(k.handle) + QStringLiteral("*LIGHT")) : ok();
        return fail(why::invalidCommand(v));
    }
    if (!model::hasV4Light(rd))
        return fail(why::atLocation(QStringLiteral("LIGHT")));
    // The type from the class id (a loaded scene); the side value for a light
    // whose header carries no known class.
    QString cls = lightClassName(model::slotObjectClass(rd, 3));
    if (cls.isEmpty())
        cls = k.get().side.value(QStringLiteral("LIGHT*OBJECT_TYPE"), QStringLiteral("SpotLight"));
    const QChar code = cls.at(0) == u'D' ? u'D' : cls.at(0) == u'P' ? u'P' : cls.at(0) == u'S' ? u'S' : u'A';
    Element *lt = kid(tableValue(rd, 3), 0x05E0); // the key/value table
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(cls);
    if (prop == QLatin1String("ACTIVE")) {
        if (get)
            return ok(QString::number(getU8(tableValue(rd, 4), 1)));
        if (set) {
            setU8(tableValue(&k.mut().el, 4), c.args.value(0) != QLatin1String("0"));
            m_rt.containerChanged(k);
            return ok();
        }
    }
    if (prop == QLatin1String("COLOR")) {
        // S§11.2: key 1, boxed colour.
        Element *e = path(tableValue(kid(tableValue(rd, 3), 0x05E0), 1), {0x0001, 0x0410});
        if (get)
            return ok(formatColor(getVec(e, 4, {1, 1, 1, 1})));
        if (set) {
            QString why;
            const auto col = parseColor(c.args, &why);
            if (!col)
                return fail(why);
            setVec(path(tableValue(kid(tableValue(&k.mut().el, 3), 0x05E0), 1), {0x0001, 0x0410}), col->data(), 4);
            m_rt.containerChanged(k);
            return ok();
        }
    }
    if (prop == QLatin1String("DATA") && get)
        return fail(why::notAvailable());
    for (const LightProp &lp : kLightProps) {
        if (prop != QLatin1String(lp.prop.name))
            continue;
        if (!QString::fromLatin1(lp.classes).contains(code))
            return fail(why::invalidCommand(v));
        if (set && (prop == QLatin1String("LAYER") || prop == QLatin1String("SHADOW_LIGHT_MASK"))) {
            // R4H§4.1 [V]: outside the range → `invalid parameter`, the value is kept.
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            if (*f < lp.prop.min || *f > lp.prop.max || (prop == QLatin1String("LAYER") && *f != std::trunc(*f)))
                return fail(why::invalidParameter());
        }
        bool changed = false;
        const QString sideKey = QStringLiteral("LIGHT*") + prop;
        Reply r;
        const FileKey *fk = nullptr;
        for (const FileKey &f : kLightFileKeys)
            if (prop == QLatin1String(f.prop))
                fk = &f;
        if (fk && lt) {
            // R4L§7: INTENSITY 2, DIFFUSE / SPECULAR 0x0A / 0x0B, RADIUS 4, cone
            // angles 6 / 7 in radians (degrees on the wire), LTC 0x0E [I].
            auto write = [&k]() { return kid(tableValue(&k.mut().el, 3), 0x05E0); };
            if (fk->key == 6 || fk->key == 7) {
                const Element *e = tableValue(lt, fk->key);
                if (get)
                    return ok(e ? fmt::shortFloat(getF32(e) * float(180.0 / M_PI)) : k.get().side.value(sideKey, QString::fromLatin1(lp.prop.def)));
                if (set && e) {
                    QString why;
                    const auto f = parseFloat(c.args, &why);
                    if (!f)
                        return fail(why);
                    setF32(tableValue(write(), fk->key), *f * float(M_PI / 180.0));
                    k.mut().side.remove(sideKey);
                    m_rt.containerChanged(k);
                    return ok();
                }
            }
            r = fileProperty(*fk, lp.prop, lt, write, k.mut().side, sideKey, c, &changed);
        } else {
            if (get)
                return ok(k.get().side.value(sideKey, QString::fromLatin1(lp.prop.def)));
            r = sideProperty(lp.prop, k.mut().side, sideKey, c, &changed);
        }
        if (changed)
            m_rt.containerChanged(k);
        return r;
    }
    return fail(why::invalidCommand(v));
}

} // namespace obc::native
