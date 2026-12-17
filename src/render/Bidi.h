// Bidirectional text (specs/render/text-v4.md TV§5.8): the embedding levels of the
// characters of one line by the Unicode Bidirectional Algorithm (UAX #9) with the paragraph
// direction given (V4 `SCRIPT_DIRECTION`), and the visual order that follows from them. Own
// implementation on the character classes of Qt's Unicode data (QChar::direction); no
// shaping here (Font::shape shapes each run of one level).
#pragma once

#include <QList>

namespace obc::render {

// Whether a left-to-right line needs the algorithm at all: it holds a right-to-left
// character (Hebrew, Arabic …), an Arabic number, or a right-to-left embedding, override or
// isolate. Without one every character of a left-to-right paragraph is at level 0.
bool bidiNeeded(const QList<uint> &line);

// The resolved level of every character of `line` (rules P–I and L1 of UAX #9; the paragraph
// level is 1 with `rightToLeft`, else 0 — rules P2 and P3 are not applied, the direction is a
// property of the text). Even: left to right, odd: right to left.
QList<quint8> bidiLevels(const QList<uint> &line, bool rightToLeft);

// Rule L2 for any sequence of levels (characters or runs): the logical index of what stands
// at each visual place, from left to right.
QList<int> bidiVisualOrder(const QList<quint8> &levels);

} // namespace obc::render
