// Property tables (scene-runtime.md NR§2.3): one row per property path with
// its wire format, default, clamp and enum names. Rows without a known file
// field keep their value in the object's side table (NR§3.3); rows with a
// field are served by the group's own getter/setter and use the table only
// for parsing and formatting.
#pragma once

#include "Commands.h"

#include <QHash>
#include <QString>

#include <limits>

namespace obc::native {

struct Prop {
    enum Kind : quint8 {
        Float,    // single float, short form (P§1.1)
        Int,      // integer, SET truncates
        Bool,     // 0 / 1
        Enum,     // a name of `enums`; anything else stores -1 (P§1.3)
        String,   // engine string (P§1.5 parser 1)
        Raw,      // raw string: everything after SET (P§1.5 parser 2)
        Vec3,     // three %f
        Vec3Short,// three short floats
        Vec2Short,// two short floats (UV pairs)
        Color4,   // engine colour, %f × 4, clamped 0..1, alpha optional = 1
        Color3Short, // FOG*COLOR: three short floats
        ByteColor,// 0..255 × 4 on SET, short 0..1 on GET (BORDER_COLOR)
        Fixed4,   // %.4f × 4 (FRUSTUM)
        IntList,  // LIGHTS 1 2 3 (zeros dropped, empty → error)
        Text,     // free text as stored (GET only)
        One,      // u8 flag: 1 only for exactly 1 (LIGHT_GLARES*SWIRL: 0.5 and 2 read back 0, R4H§2)
    };
    const char *name;
    Kind kind;
    const char *def;
    double min = -std::numeric_limits<double>::infinity();
    double max = std::numeric_limits<double>::infinity();
    const char *enums = nullptr; // space-separated names
    bool readOnly = false;
    // A SET that answers a payload (GLOBAL_ILLUMINATION_FX*ENABLED, G-08).
    const char *setReply = nullptr;
};

// Finds a row by path ("SHADOW*INTENSITY").
const Prop *findProp(const Prop *table, int count, const QString &path);
template<int N> const Prop *findProp(const Prop (&table)[N], const QString &path) { return findProp(table, N, path); }

// Parses a SET argument by kind; nullopt + reason on error. The result is the
// canonical GET form of the value.
std::optional<QString> parseValue(const Prop &p, ParsedCommand &c, QString *reason);
// GET / SET of a row stored in a side table under `key`. `changed` reports a SET.
Reply sideProperty(const Prop &p, QHash<QString, QString> &side, const QString &key, ParsedCommand &c, bool *changed);

// Engine colour parsing (P§1.4): r g b [a], clamped, alpha 1 when missing.
std::optional<std::array<float, 4>> parseColor(const QStringList &args, QString *reason);
QString formatColor(const std::array<float, 4> &c);
// Byte colour (plugin COLOR, BORDER_COLOR): 0..255 × 4, alpha 0 when missing.
std::optional<std::array<float, 4>> parseByteColor(const QStringList &args, QString *reason);
// A float argument with the engine's errors (internal error / argument count).
std::optional<float> parseFloat(const QStringList &args, QString *reason);
std::optional<QList<float>> parseFloats(const QStringList &args, int n, QString *reason);

// Mask layer sets (render/masks.md RK§2.1): "1 3 8" → bit n-1 per layer n;
// parsing stops after the first token that is not a plain integer (`2,5` →
// 2, `1.5` → 1, `abc` → nothing); out-of-range numbers keep
// 1 << ((n-1) mod 32) (`0` → bit 31). The GET form lists bits 0 … 7.
quint32 parseLayerSet(const QStringList &args);
QString formatLayerSet(quint32 bits);

} // namespace obc::native
