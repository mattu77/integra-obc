// The number and value formatting rules of VizScript (language.md VL§5.3) and
// the conversions of VL§5.2. Every byte matters for the differential corpus.
#pragma once

#include "Value.h"

#include <QByteArray>

namespace obc::vs {

// F-CSTR: CStr(), (String) of a Variant, map serialisation. Doubles as C
// "%.18g" with the engine's C runtime spellings of NaN and infinity.
QByteArray fcstr(double d);
QByteArray fcstr(const Value &v); // Int, Double, Bool (1/0), Vertex (x_y_z), String; others ""
// F-CAT: the & operator and the typed-Dim initializer. Doubles "%.4f",
// Booleans true/false, vertices "(x, y, z)".
QByteArray fcat(double d);
QByteArray fcat(const Value &v);
// "%.18g" of a vertex component (an f32 widened to double).
QByteArray g18(double d);
// printf with the engine's NaN / inf spellings ("%.4f", "%*.*f", "%g", …).
QByteArray cformat(const char *fmt, double d);
QByteArray cformat(const char *fmt, int width, int prec, double d);

// The value of a shared-memory element as GET_ELEMENT prints it (VC§6):
// numbers F-CSTR, Booleans 1/0, vertices x_y_z, colours r_g_b_a, strings with
// every byte outside [A-Za-z0-9.+-] escaped as $HH; objects their VizId.
QByteArray mapSerialize(const Value &v);
// GET_STRING_ELEMENT: the same without escaping.
QByteArray mapString(const Value &v);
// SET_ELEMENT's $HH decoding.
QByteArray mapUnescape(const QByteArray &s);

// C library conversions of VL§5.2.
qint32 cAtoi(const QByteArray &s);   // atoi: whitespace, sign, digits
double cStrtod(const QByteArray &s, bool *parsed = nullptr); // strtod in the "C" locale, prefix parse
qint32 truncToInt(double d);         // toward zero; out of range / NaN → INT_MIN

// The canonical NaN of the engine's maths ("-nan(ind)").
double indefinite();

} // namespace obc::vs
