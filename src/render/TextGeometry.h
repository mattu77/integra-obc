// Text geometry (specs/render/text.md, cited RX§n): the text laid out with a
// real font (Font.h: the hub's FONT_FILE / BASE_FONT file, or a system font of
// the same family as a stand-in) by the classic rules of RX§1.4, the glyph
// outlines tessellated into a flat mesh in the XY plane facing +z, optionally
// extruded towards −z. The container's material and texture apply as for any
// geometry.
#pragma once

#include "Font.h"
#include "Geometry.h"

#include <QString>

#include <memory>
#include <optional>

namespace obc::render {

struct TextLayoutOptions {
    QString text;              // lines separated by '\n'; a trailing '\n' is ignored
    std::shared_ptr<Font> font; // null: the system font of fontFamily / fontStyle
    QString fontFamily;        // stand-in family when `font` is null (empty: Arial, then sans-serif)
    QString fontStyle;
    double emUnits = 62.41;    // one em in object units: upem·k/80 for classic fonts (RX§1.4.1)
    int horizontal = 1;        // 0557: 1 LEFT, 2 RIGHT, 3 CENTER (others: LEFT)
    int vertical = 6;          // 0557: 4 TOP, 5 BOTTOM, 3 CENTER, 6 FIRST_LINE (text-fix.md §3)
    // V4 rules (text-fix.md §1.1): v4Vertical 1 TOP / 2 MIDDLE / 3 BOTTOM on the line box block
    // (0x2004; 0 = the classic `vertical` rules); `horizontal` as above (0x2003 mapped).
    int v4Vertical = 0;
    int v4Adjustment = 2;      // V4 TEXT_BOX*ADJUSTMENT (0x1003): 3 FIRST_LINE aligns the baselines, 2 ALIGNMENT the block, 1 NONE inside the box
    double boxWidth = 0, boxHeight = 0; // V4 TEXT_BOX (0x1001 / 0x1002): the height keeps whole lines while wrapping (TF§1.1)
    int wrap = 1;              // V4 WRAPPING*MODE (0x1101): 1 NONE, 2 WORD, 3 SPACE, 4 ANY (at boxWidth > 0)
    // Classic text box active (RTS§4): > 0 wraps at this width, keeps the lines that fit wrapHeight,
    // justifies (horizontal 8, 9); the box never moves the text.
    double wrapWidth = 0, wrapHeight = 0;
    double frameWidth = 0, frameHeight = 0; // the text box outline (TextGeometry::frame); 0 = none on that axis
    double lineScale = 1;      // the font's line pitch × this (V4 LINE_HEIGHT*SCALE, RTS§5.5)
    double lineSpacing = 0;    // LINE_SPACING: units added per line break (RX§1.4.7)
    double wordSpacing = 0;    // WORD_SPACING: units added per space (RX§1.4.8)
    double tracking = 0;       // KERNING (the command's name): units added to every character's advance (PB4D§5)
    bool bboxOld = false;      // BBOX_METHOD OLD (RX§1.4.6)
    bool kerning = true;       // pair kerning, rounded to upem/32 (RX§1.4.3)
    double extrusion = 0;      // > 0: extruded to z = −extrusion with side walls [I, R-X4]
};

// One character of a laid-out text (every character of the text including line
// breaks, without the trailing newline): the per-character effects of the TFx
// plugins (specs/plugins/b4a.md PB4A§2) address these.
struct TextChar {
    char32_t code = 0;
    int line = 0;
    double x = 0, y = 0;    // pen position on the baseline after alignment (object units)
    double advance = 0;
    BoundingBox ink;        // glyph ink box relative to (x, y); invalid: no outline
};

struct TextGeometry {
    Mesh mesh;              // object space; one triangle list
    QList<TextChar> chars;  // the characters (TextChar)
    QList<int> vertexChar;  // per vertex of `mesh`: the index into `chars`
    BoundingBox box;        // the layout box (RX§1.4.4–6), z 0 … −extrusion
    BoundingBox frame;      // the text box outline in object space, invalid without a text box
    bool approximate = false; // drawn with a stand-in font (no font file of the asset)
    QString fontName;       // "family style" of the font used
};

// Null for an empty text or when no font is available at all.
std::optional<TextGeometry> buildText(const TextLayoutOptions &options);
// buildText through a process-wide cache keyed by the options (a text that
// many containers or frames repeat — counters, lists — is built once).
std::shared_ptr<const TextGeometry> sharedText(const TextLayoutOptions &options);

// The layout box only (no tessellation), for bounding-box queries. Invalid
// for an empty text.
BoundingBox measureText(const TextLayoutOptions &options);

} // namespace obc::render
