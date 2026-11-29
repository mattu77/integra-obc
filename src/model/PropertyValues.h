// Value formats shared by every property editor
// (specs/protocol/property-commands.md §1): numbers in the C locale, the three
// colour conventions, enum tables, raw strings, and the numeric-field
// expression evaluator of ui/property-editors.md §1.4. Pure functions.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <optional>

namespace obc::pv {

// --- numbers (§1.1) --------------------------------------------------------

// Wire form of a number: C locale, never the UI locale ("2,5" would store 2).
// Integral values are sent without a fraction ("12", "-90").
QString num(double v);
// One number from a reply ("0", "-1e-07", "1.2345679", "60.000004"); also
// accepts a trailing '.' as the original GUI sends ("1.5."). C locale.
std::optional<double> parseNumber(QStringView text);
// Every whitespace-separated number of a reply, in order. Both the "%f" vector
// form and the short form are accepted. Returns nullopt if any token is not a
// number (e.g. an ERROR text).
std::optional<QList<double>> parseNumbers(QStringView text);
// Display text of a numeric field (ui §1.4): up to 6 decimals, trailing zeros
// dropped, at least one decimal for float fields ("0.0", "1.25", "111.0").
QString displayNumber(double v, bool isFloat);
// Simple arithmetic typed into a numeric field: + - * / ( ), unary minus,
// ',' accepted as a decimal point. "5+3*12" = 41. nullopt on a syntax error or
// a division by zero.
std::optional<double> evalExpression(const QString &text);

// --- colours (§1.4) --------------------------------------------------------

struct Rgba {
    double r = 0, g = 0, b = 0, a = 1;
    bool operator==(const Rgba &o) const;
};

// Engine colour (class Color): "r g b a", floats 0..1, clamped. With
// `withAlpha` false only "r g b" is sent (the engine then sets alpha to 1).
QString engineColorArgs(const Rgba &c, bool withAlpha = true);
// Byte colour (RGBA type, plugin COLOR parameters, sampler BORDER_COLOR):
// "R G B A" as 0..255 integers, always four values (a missing alpha would
// mean 0).
QString byteColorArgs(const Rgba &c);
// A colour GET: 3 or 4 numbers in 0..1 (both conventions read back as
// floats); a missing alpha reads as 1.
std::optional<Rgba> parseColor(QStringView text);
// Packed default of a plugin COLOR descriptor (unsigned 32-bit). The channel
// order is not verified; OBC assumes 0xAARRGGBB ([I], P§1.4).
Rgba fromPacked(quint64 packed);

// --- enums (§1.3) ----------------------------------------------------------

struct EnumItem {
    QString name;  // engine name sent with SET (or the index for plugin RADIOs)
    QString label; // UI label
};
using EnumItems = QList<EnumItem>;
// Index of `name` in the table, -1 if absent (also for the engine's "-1" =
// invalid value).
int enumIndex(const EnumItems &items, const QString &name);
// Builds items whose labels are the names made readable: "REV_SUBTRACT" ->
// "Rev Subtract", "ADV_HSLHUE" -> "Adv Hslhue".
EnumItems readableEnum(const QStringList &names);

// --- strings (§1.5) --------------------------------------------------------

// Raw string SET (plugin STRING/TEXT/FILE, V4 UTF8_TEXT): everything after
// "SET " is stored verbatim; an empty value is the bare "SET" (P§1.5). NUL
// characters cannot be framed and are stripped.
QString rawStringSet(const QString &location, const QString &value);
// Engine string SET (camera name, light name): a double-quoted argument whose
// quotes the engine removes. Embedded '"' cannot be represented and are
// dropped.
QString engineStringSet(const QString &location, const QString &value);
// Reply payload of a raw string GET: the payload exactly, without trimming,
// optionally without one trailing '\n' (classic text, P§10.2).
QString rawStringFromReply(const QString &payload, bool stripOneNewline = false);

// --- plugin labels (§11.3) -------------------------------------------------

// Leading spaces of a descriptor label are visual indentation.
int labelIndentSpaces(const QString &label);
QString labelText(const QString &label);

} // namespace obc::pv
