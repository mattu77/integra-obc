// Fonts of the renderer (R2k): a TTF/OTF file — a FONT_FILE's or a
// BASE_FONT's `Original` unit (specs/format/asset-data.md §5, cited AD§5), or a
// system font found by family name — read with FreeType (Qt's QRawFont when
// the build has no FreeType). Metrics, advances, kerning and outlines are in
// font units (y up); layout is in TextGeometry (specs/render/text.md §1.4).
#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QPainterPath>
#include <QString>

#include <memory>

namespace obc::render {

struct GlyphInfo {
    quint32 index = 0;
    int advance = 0;                          // hmtx advance width
    int xMin = 0, yMin = 0, xMax = 0, yMax = 0; // control box of the outline
    bool hasOutline = false;
};

// A glyph's outline tessellated (font units): triangles, and the flattened
// contours for the side walls of extruded text.
struct GlyphMesh {
    QList<float> xy;          // x0 y0 x1 y1 …
    QList<quint32> triangles; // indices into xy / 2, three per triangle
    QList<QList<QPointF>> contours; // closed, in outline order (TrueType: outer clockwise)
};

// The font effect of one face of a V4 text (specs/render/text-v4.md TV§8 [V 14.1 H]), in em,
// applied to the glyph before it is placed: Bold moves the ink's right edge (x) and top edge
// (y) out, the left and bottom edges stay; then p' = (scaleX · x + shearX · y + offsetX,
// shearY · x + scaleY · y + offsetY). The advance is not changed. The stored order is
// bold x, bold y, scale x, shear x, shear y, scale y, offset x, offset y.
struct V4FontEffect {
    double boldX = 0, boldY = 0;
    double scaleX = 1, shearX = 0, shearY = 0, scaleY = 1;
    double offsetX = 0, offsetY = 0;
    bool bold() const { return boldX != 0 || boldY != 0; }
    bool neutral() const { return !bold() && scaleX == 1 && shearX == 0 && shearY == 0 && scaleY == 1 && offsetX == 0 && offsetY == 0; }
    double determinant() const { return scaleX * scaleY - shearX * shearY; }
    bool operator==(const V4FontEffect &o) const = default;
};

// One glyph of a shaped line (Font::shape): its advance and its offset from the pen in font
// units, unrounded, and the index in the line of the first character of its cluster — a
// ligature is one glyph for several characters, a mark shares the cluster of its base.
class Font;
struct ShapedGlyph {
    quint32 index = 0;
    int cluster = 0;
    double advance = 0, xOffset = 0, yOffset = 0;
    const Font *font = nullptr; // Font::shapeRuns: the glyph's font (shape(): null, the font shaped with)
};

class Font
{
public:
    ~Font();
    Font(const Font &) = delete;
    Font &operator=(const Font &) = delete;

    // The font of `data` (face `faceIndex`), shared process-wide by content so
    // the "glyphs used so far" state of text.md §1.4.5 is per font. Null when
    // the data is no font.
    static std::shared_ptr<Font> fromData(const QByteArray &data, int faceIndex = 0, QString *error = nullptr);
    static std::shared_ptr<Font> fromFile(const QString &path, int faceIndex = 0, QString *error = nullptr);
    // The faces of a font file (a .ttc holds several): family and style per face.
    struct FaceName {
        QString family, style;
    };
    static QList<FaceName> faces(const QByteArray &data);
    // A system font by family (and style) name, through fontconfig where the
    // build has it, else the first font file in the standard font folders whose
    // family matches; `family` empty: the default sans-serif. Null when none.
    static std::shared_ptr<Font> system(const QString &family, const QString &style = {});

    QString family() const { return m_family; }
    QString style() const { return m_style; }
    QString source() const { return m_source; } // file path or "data"
    int unitsPerEm() const { return m_upem; }
    int ascender() const { return m_ascender; }   // hhea
    int descender() const { return m_descender; } // hhea, negative
    int lineHeight() const { return m_height; }   // ascender − descender + line gap
    // The vertical numbers of the `OS/2` table (font units; the descents as stored: the typo
    // descender negative, the win descent positive). `present` false: the font has no such table.
    struct Os2 {
        bool present = false;
        int typoAscender = 0, typoDescender = 0, typoLineGap = 0;
        int winAscent = 0, winDescent = 0;
        bool useTypoMetrics = false; // fsSelection bit 7
    };
    const Os2 &os2() const { return m_os2; }
    // Printable ASCII (0x20–0x7E): the largest glyph yMax and the smallest xMin.
    int asciiYMax() const { return m_asciiYMax; }
    int asciiXMin() const { return m_asciiXMin; }

    // The header values a classic font import stores (asset-data.md AD§5.3), font units.
    struct Header {
        int glyphCount = 0;
        int xMin = 0, yMin = 0, xMax = 0, yMax = 0;         // `head` bounding box
        int underlinePosition = 0, underlineThickness = 0; // FreeType's: the centre of the stem
        int maxAdvance = 0;                                 // `hhea` advanceWidthMax
        QString typographicFamily;                          // name 16, else the family
    };
    Header header() const;
    // The Unicode code points of the BMP the font maps, ascending, with their glyph index.
    QList<QPair<quint16, quint16>> characterMap() const;
    // The glyph's PostScript name; empty when the font has none.
    QString glyphName(quint32 index) const;

    // 0: the font has no glyph for the character (.notdef).
    quint32 glyphIndex(char32_t c) const;
    GlyphInfo glyph(quint32 index) const;
    // Pair kerning (the legacy `kern` table), font units.
    int kerning(quint32 left, quint32 right) const;
    // OpenType shaping (specs/render/text-v4.md TV§4.3, §5.1). `shaperAvailable`: the build
    // has the shaper (HarfBuzz); `canShape`: and this font was read from a font file's bytes.
    // shape(): the glyphs of one line in drawing order, left to right — `GSUB` and `GPOS` with
    // the features that are always on (abvm blwm ccmp locl mark mkmk rlig, and for horizontal
    // text calt clig curs dist kern liga rclt), one run per script, each in its script's
    // direction. Bidirectional text (TV§5.8, Bidi.h): `rightToLeft` is the paragraph's
    // direction (V4 SCRIPT_DIRECTION); a line with right-to-left characters, or of a
    // right-to-left paragraph, is cut into runs of one script and one level, each shaped in
    // the direction of its level, the runs in visual order. Empty when the font cannot shape.
    static bool shaperAvailable();
    bool canShape() const;
    QList<ShapedGlyph> shape(const QList<uint> &line, bool rightToLeft = false) const;
    // A line whose characters have several faces or sizes (TV§5.1 step 1, §6): `fonts[i]` is
    // the font of character i and `styles[i]` any number that differs where the style does
    // (face, size, modifier). A run is one style, one script and one level; it is shaped with
    // its font at one em = its units per em, so the advances are in the font units of
    // ShapedGlyph::font. A font that cannot shape gives its run one glyph per character with
    // the glyph's own advance.
    static QList<ShapedGlyph> shapeRuns(const QList<uint> &line, bool rightToLeft, const QList<const Font *> &fonts, const QList<quint32> &styles);
    // The vertical metrics of a glyph (TV§5.8), font units: the advance down the column and
    // the origin of vertical writing (the top centre of the glyph's cell) relative to the
    // glyph's own origin. False when the font has no `vmtx` table, or the build no shaper to
    // read it with: the caller advances by the line box.
    bool verticalMetrics(quint32 index, double *advance, double *originX, double *originY) const;
    // The outline in font units, y up, winding fill (TrueType / CFF contours as
    // stored: on-curve points and quadratic / cubic control points).
    QPainterPath outline(quint32 index) const;
    std::shared_ptr<const GlyphMesh> mesh(quint32 index) const;
    // The glyph of an Outline font variant (specs/render/text-effects.md TE§5.4): the band of
    // `width` font units around the glyph's contours, outside them, with mitred corners; the
    // inside of the letter is empty.
    QPainterPath outlineBand(quint32 index, double width) const;
    std::shared_ptr<const GlyphMesh> bandMesh(quint32 index, double width) const;
    // The glyph of a Bold font effect (TV§8): the outline grown by `boldX` to the right and
    // `boldY` upwards (font units; negative: shrunk), the left and bottom edges where they
    // were. Every point of the outline moves along the mitre of its two neighbours' normals,
    // by half the amount per side, and the whole by the other half.
    QPainterPath boldOutline(quint32 index, double boldX, double boldY) const;
    std::shared_ptr<const GlyphMesh> boldMesh(quint32 index, double boldX, double boldY) const;

    // text.md §1.4.5: the largest yMax of the glyphs laid out so far
    // (initially asciiYMax()); grows when a taller glyph is used.
    int usedTop() const;
    void markUsed(int yMax);

private:
    Font();
    Header readHeader() const;
    struct Impl;
    std::unique_ptr<Impl> d;
    QString m_family, m_style, m_source;
    int m_upem = 1000, m_ascender = 800, m_descender = -200, m_height = 1000;
    int m_asciiYMax = 0, m_asciiXMin = 0;
    Os2 m_os2;
};

} // namespace obc::render
