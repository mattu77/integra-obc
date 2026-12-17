// Text geometry (specs/render/text.md, cited RX§n): the text laid out with a
// real font (Font.h: the hub's FONT_FILE / BASE_FONT file, or a system font of
// the same family as a stand-in) by the classic rules of RX§1.4, the glyph
// outlines tessellated into a flat mesh in the XY plane facing +z, optionally
// extruded towards −z. The container's material and texture apply as for any
// geometry.
#pragma once

#include "Font.h"
#include "Geometry.h"
#include "TextTexture.h"

#include <QString>

#include <functional>
#include <memory>
#include <optional>

namespace obc::render {

// The record of one character of a V4 text as the layout needs it (TV§2.2, §6).
struct V4CharStyle {
    std::shared_ptr<Font> font; // the character's face; null: TextLayoutOptions::font
    double size = 1;            // its font size against the text's (TextLayoutOptions::emUnits)
    quint8 modifier = 0;        // 0 none, 1 SUBSCRIPT, 2 SUPERSCRIPT
    bool underline = false;
    double underlineThickness = 0, underlineOffset = 0; // object units: REL · em + ABS of the record
    quint32 underlineGroup = 0; // characters of different groups are not joined by one bar (their colour)
};

// The font effect of one face of a V4 text (TV§8): `font` null: the text's own font.
struct V4FaceEffect {
    std::shared_ptr<Font> font;
    V4FontEffect fx;
};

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
    // V4 RENDERING*BOUNDING_BOX*TYPE (0x3002, TV§5.9): what measureTextBox answers — 0 TYPOGRAPHIC
    // the block, 1 GEOMETRIC the ink, 2 TEXT_BOX the box.
    int v4BoxType = 0;
    // V4 letter spacing SCALE (record key 0x2001, TV§5.4): the factor of a character's own
    // advance and of the pair kerning after it; `charAdvanceScale`: per character of the
    // laid-out text where the records differ (a missing entry: `advanceScale`). The other two
    // terms are `tracking` and `charKerning`.
    double advanceScale = 1;
    QList<double> charAdvanceScale;
    // V4 per-character formatting (TV§6, M7), all three by the character's index **in the
    // text** (a wrapped text drops spaces and gains line breaks; TextChar::source maps back).
    // `charSpacing`: the letter spacing extension REL · em + ABS of each record (a missing
    // entry: `tracking`). `v4Chars`: the records where they differ in face, size, modifier or
    // underline; empty: every character has the text's font and size. `charAdvanceScale`
    // above is by the same index.
    QList<double> charSpacing;
    QList<V4CharStyle> v4Chars;
    // V4 font effects (TV§8), one per face that has one that is not neutral: they change the
    // glyphs' shapes and the ink, never an advance or the typographic box.
    QList<V4FaceEffect> v4Effects;
    // UNDERLINE*POSITIONING (0x5002): where the top edge of an underline bar is — 1 DESCENDER
    // (−D), 4 BASELINE (0), 5 HALF_DESCENDER (−D / 2) — before the record's offset (TV§14.1 G).
    int v4UnderlinePosition = 5;
    // V4 tabs (TV§5.7; WHITESPACE*TAB_MODE 0x1301, TAB_STOP_WIDTH 0x1302): 1 GLYPH the font's
    // own glyph for the tab character, 2 SPACE a tab is a space for width and wrapping,
    // 3 TAB_STOP the pen jumps to the next multiple of `v4TabStop` (object units) from the
    // line's start. 0: not a V4 text (a tab is a character like any other).
    int v4TabMode = 0;
    double v4TabStop = 240;
    // V4 orientation and direction (TV§5.8). `v4Columns`: LAYOUT VERTICAL — the characters run
    // top to bottom, each line is a column as wide as the line pitch; `v4ColumnsRtl`:
    // COLUMN_PROGRESSION RIGHT_TO_LEFT, each new column to the left of the one before.
    // `v4Rtl`: SCRIPT_DIRECTION RIGHT_TO_LEFT, the paragraph direction of horizontal text.
    bool v4Columns = false, v4ColumnsRtl = true;
    bool v4Rtl = false;
    double lineScale = 1;      // the font's line pitch × this (V4 LINE_HEIGHT*SCALE, RTS§5.5)
    double lineSpacing = 0;    // LINE_SPACING: units added per line break (RX§1.4.7)
    double wordSpacing = 0;    // WORD_SPACING: units added per space (RX§1.4.8)
    double tracking = 0;       // KERNING (the command's name): units added to every character's advance (PB4D§5)
    bool bboxOld = false;      // BBOX_METHOD OLD (RX§1.4.6)
    bool kerning = true;       // pair kerning, rounded to upem/32 (RX§1.4.3)
    double extrusion = 0;      // > 0: extruded to z = −extrusion with side walls [I, R-X4]
    // Off: laid out only, without the triangle mesh (a text drawn from its glyph texture, TE§3.2).
    bool tessellate = true;
    // Per character of the laid-out text (the index into TextGeometry::chars; a missing entry
    // is neutral), the classic records' 055E and 055F (TE§1.2, §7.2): the size factor of the
    // glyph, its advance and its line box, about the pen origin; the extra advance after it.
    QList<double> charSize, charKerning;
    // A classic FONT's own metrics (AD§5.4.1, §5.3). `lineBox`: the line box is the font box's
    // `0483` y min … y max (scene units) instead of the font file's descender and tallest
    // ASCII glyph; a taller glyph used still raises the top (RX§1.4.5). `advanceStep` > 0: the
    // pen advances are whole internal units of the base font (1 / `0496` scene units) [I: the
    // measured widths are multiples of 1/80, TE vectors].
    bool lineBox = false;
    double lineBottom = 0, lineTop = 0;
    double advanceStep = 0;
    // The FONT box's x min and x max (`0483`[0], [2]; `fontBox`: known): the left edge of
    // BBOX_METHOD OLD and the width ORIENTATION uses for a vertical text (TE§8).
    bool fontBox = false;
    double fontBoxLeft = 0, fontBoxRight = 0;
    // TE§8: TEXT_DIRECTION `0554` — 0 left to right, 1 right to left (the characters of a line
    // in reverse order), 2 top to bottom, 3 bottom to top (one upright character per row, the
    // baselines one em apart). `justifyChar`: the character of ORIENTATION CHAR (horizontal 7),
    // whose last occurrence in a line is put at x = 0.
    int direction = 0;
    char32_t justifyChar = 0;
    // TE§6 fixed pitch: > 0, every character advances by this cell (scene units at size 1)
    // and keeps its own bearings at the start of it; no pair kerning.
    double fixedCell = 0;
    // An Outline font variant (TE§5.4): the ring's width in scene units. The ink boxes grow by
    // it, and glyphs the FONT does not store are the band around the font file's outline.
    double outline = 0;
    // The glyph triangles a FONT stores (AD§5.4.2), drawn in place of the font file's where it
    // has them, at detail level 1 … 6 (TE§3.2: AUTO draws level 1). Null: none.
    std::shared_ptr<TextureFont> glyphs;
    int detail = 1;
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
    double sx = 1;          // x factor of the glyph about the pen position (SCALE_JUSTIFIED, RTS§4.4)
    double size = 1;        // the size factor the glyph, its advance and `ink` were laid out with (055E, TE§7.2)
    // V4: the character's index in the text (its record, TV§2.2); −1: a line break made by
    // wrapping. Classic text: the index in `chars`.
    int source = -1;
};

// A filled rectangle of a laid-out text: the underline of a run of characters (TV§6).
// `ch`: the first character of the run (its colour is the bar's).
struct TextBar {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int ch = 0;
};

// One glyph of a laid-out text where it is drawn: its font (TextGeometry::font or
// fallbackFont) and index, the character it belongs to (the first of its cluster), the
// position of its origin and the object units per font unit (× `sx` in x).
struct TextGlyph {
    const Font *font = nullptr;
    quint32 index = 0;
    int ch = 0;
    double x = 0, y = 0;
    double scale = 0, sx = 1;
    int fx = -1; // the font effect of its face: an index into TextGeometry::effects; −1: none
};

struct TextGeometry {
    Mesh mesh;              // object space; one triangle list
    QList<TextChar> chars;  // the characters (TextChar)
    QList<TextGlyph> glyphs; // the glyphs with an outline, in drawing order
    QList<TextBar> bars;    // V4: the underline bars (in `mesh` as two triangles each)
    QList<V4FontEffect> effects; // V4: the font effects the glyphs name (TextGlyph::fx)
    QList<int> vertexChar;  // per vertex of `mesh`: the index into `chars`
    BoundingBox box;        // the layout box (RX§1.4.4–6), z 0 … −extrusion
    BoundingBox frame;      // the text box outline in object space, invalid without a text box
    bool approximate = false; // drawn with a stand-in font (no font file of the asset)
    int missingGlyphs = 0;  // V4 (TV§4.4): characters the face lacks, drawn as its `.notdef` glyph
    bool unshaped = false;  // V4 (TV§5.1): laid out without OpenType shaping (no shaper in the build, or a font without file data)
    bool tessellated = true; // false: laid out only, `mesh` is empty (TextLayoutOptions::tessellate)
    QString fontName;       // "family style" of the font used
    // The fonts of the layout: the text's (or its stand-in) and the one of the characters it
    // lacks (null: none needed); one em of both is `emUnits`.
    std::shared_ptr<Font> font, fallbackFont;
    double emUnits = 0;
    // The line box of a character of size 1 about its baseline (RX§1.4.5): a character's own
    // box is this × its size (TE§7.2), from its pen origin to its ink's right edge (TE§7.3).
    double lineBottom = 0, lineTop = 0;
    // The end of each line (TE§7.3): x = the pen after its last character (its start for a
    // right-to-left line), y = its line box, z = 0. With a character moved by its record the
    // text's box is the characters' boxes united with these.
    QList<BoundingBox> lineEnds;
    // What STATISTICS counts for the glyph triangles (TE§3.2): the vertices and primitives of
    // the FONT's stored meshes where the glyphs come from them (`statExact`: all of them),
    // else of OBC's own tessellation, one triangle list.
    int statVertices = 0, statPrimitives = 0;
    bool statExact = false;
    // The underline of the font file (TE§6): the bar's centre below the baseline (negative)
    // and its thickness, scene units at size 1; thickness 0: the font names none.
    double underlineCentre = 0, underlineThickness = 0;
};

// The glyph triangles of a laid-out text drawn with another font's shapes at the same pen
// positions (a Geometry drop shadow with its own font, TE§2.2); `vertexChar` as TextGeometry's.
// `glyphs`, `detail`, `outline`: as TextLayoutOptions, of the shapes' font; `statVertices` /
// `statPrimitives`: what STATISTICS counts for them.
Mesh textTriangles(const TextGeometry &text, const std::shared_ptr<Font> &shapes, double shapeEmUnits, QList<int> *vertexChar,
                   const std::shared_ptr<TextureFont> &glyphs = {}, int detail = 1, double outline = 0, int *statVertices = nullptr,
                   int *statPrimitives = nullptr);

// Null for an empty text or when no font is available at all.
std::optional<TextGeometry> buildText(const TextLayoutOptions &options);
// buildText through a process-wide cache keyed by the options (a text that
// many containers or frames repeat — counters, lists — is built once).
std::shared_ptr<const TextGeometry> sharedText(const TextLayoutOptions &options);

// The layout box only (no tessellation), for bounding-box queries. Invalid
// for an empty text.
BoundingBox measureText(const TextLayoutOptions &options);
// The box of a V4 text that its RENDERING*BOUNDING_BOX*TYPE selects (TV§5.9,
// TextLayoutOptions::v4BoxType): the typographic block (= measureText), the ink of the
// glyphs, or the text box as TEXT_BOX*ADJUSTMENT and the alignment place it (TF§1.1).
// Invalid for an empty text, and for the ink of a text without outlines.
BoundingBox measureTextBox(const TextLayoutOptions &options);

// TEXGEN*MODE CUBIC of a V4 text (TV§7.2 [D]; the mapping is OBC's rule, not measured): six
// projection planes, chosen per triangle by the largest component of its normal. `box` is the
// text's layout box; with the neutral values the faces towards +z keep the planar coordinates
// (the box → 0 … 1). A point is taken as X = (x − x min) / W, Y = (y − y min) / H and its
// depth behind the text's plane as −z / W on the faces towards ±x and −z / H on those towards
// ±y (the texture is as dense along the depth as across the face), each × `scaling` +
// `translation` of its axis. Faces towards +z: (X, Y), −z: (1 − X, Y); +x: (Z, Y), −x:
// (1 − Z, Y); +y: (X, Z), −y: (X, 1 − Z). Then the coordinates of a face are turned about
// (0.5, 0.5) by `rotation` (degrees, counter-clockwise) of the axis it faces. The mesh comes
// back as one list of triangles (strips and fans are taken apart: triangles that share a
// vertex may face different axes); `vertexGroups`, one number per vertex, follows it.
void cubicTextureCoordinates(Mesh &mesh, const BoundingBox &box, const std::array<double, 3> &scaling, const std::array<double, 3> &translation,
                             const std::array<double, 3> &rotation, QList<int> *vertexGroups = nullptr);

// V4 automatic font size (TV§5.6 [V 14.1 F]): whether the text laid out with these options
// fits its text box. Without wrapping: the widest line's advance within the box width and the
// lines' pitches together (n · p) within its height. With a wrapping mode: wrapped at the
// width (not trimmed), then n · p within the height only. A box side of 0 fits nothing. (A
// vertical text: the columns across the width, the longest column along the height.)
bool v4TextFits(const TextLayoutOptions &options);
// The largest integer font size (× 10) within `minSize` … `maxSize` whose text fits;
// `minSize` when none does. `sized(size)`: the options at that font size. The fit is not a
// threshold in the size, so the sizes are tried from the top. The answer is kept per text and
// box, so `sized` must be a pure function of the size.
int v4AutoFontSize(int minSize, int maxSize, const std::function<TextLayoutOptions(int)> &sized);

// The vertical metrics of a V4 text's font in font units (TV§5.2): ascent above and descent
// below the baseline (both positive), and the line gap, which lies between lines.
struct V4VerticalMetrics {
    double ascent = 0, descent = 0, lineGap = 0;
};
// TV§5.2 [V 14.1 B]: which table of the font gives the numbers. Os2 (measured): the `OS/2`
// table — sTypoAscender / −sTypoDescender / sTypoLineGap when fsSelection bit 7
// (USE_TYPO_METRICS) is set, else usWinAscent / usWinDescent and no gap; a font without that
// table falls back to `hhea` [OBC rule]. Hhea: the `hhea` ascender and descender, the gap not
// counted (the reading of TF§1.1 before TV; kept for tests that compare the two).
enum class V4MetricsSource { Os2, Hhea };
inline constexpr V4MetricsSource kV4MetricsSource = V4MetricsSource::Os2;
V4VerticalMetrics v4VerticalMetrics(const Font &font, V4MetricsSource source = kV4MetricsSource);

} // namespace obc::render
