// Value formats of the engine's replies and the argument parsing of its
// commands (property-commands.md P§1, animation-commands.md A§1.1).
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace obc::native::fmt {

// A 32-bit float as a single-value GET prints it: the shortest digits that
// round-trip, at least 6 significant digits of %g (`1.2345679`, `89.4662`,
// `-1e-07`, `100000`, `0.33333334`) (P§1.1).
QString shortFloat(float v);
// The shortest digits of an f32 in positional notation (no exponent: 1000000000).
QString plainFloat(float v);
// A double the same way (`2.100000001490116`, director times).
QString shortDouble(double v);
// Fixed six decimals (`%f`): vectors and colours.
QString fixed(double v);
QString fixed3(const float v[3]);
QString fixedList(const QList<double> &v);
// Short form of a vector (`10 0 0`, `1 1`).
QString shortList(const QList<float> &v);
// `%.14f` / `%.16f` (key times, ANIMATOR SET_TIME).
QString fixedN(double v, int decimals);

// The engine's number parser (P§1.1): a C-locale prefix (`2,5` → 2,
// `1.000000.` → 1); nullopt when no digits are found (`abc`: internal error).
std::optional<double> number(const QString &token);
// Every argument token parsed; nullopt when one is not a number.
std::optional<QList<double>> numbers(const QStringList &tokens);

// Command arguments as the engine tokenizes them (L§): double-quoted strings
// with the quotes removed (a backslash-escaped quote stays a quote), other
// words split on spaces.
QStringList arguments(const QString &args);
// A string argument of an engine string property (P§1.5 parser 1): a quoted
// string without its quotes, else the remainder as it is.
QString engineString(const QString &raw);

// Container name rules (T§8, T-31): spaces and braces → `_`; nullopt when the
// name has a double quote (invalid parameter).
std::optional<QString> containerName(const QString &raw);

// A uuid in the engine's 8-4-4-16 form with brackets ("<…>"), or empty.
QString engineUuid(const QString &text);
inline const QString &nullUuid()
{
    static const QString u = QStringLiteral("<00000000-0000-0000-0000000000000000>");
    return u;
}

// Times (A§1.1): plain seconds or `f<n>` fields at `fieldRate`; invalid → 0.
double time(const QString &token, double fieldRate);

} // namespace obc::native::fmt
