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
    // The outline in font units, y up, winding fill (TrueType / CFF contours as
    // stored: on-curve points and quadratic / cubic control points).
    QPainterPath outline(quint32 index) const;
    std::shared_ptr<const GlyphMesh> mesh(quint32 index) const;

    // text.md §1.4.5: the largest yMax of the glyphs laid out so far
    // (initially asciiYMax()); grows when a taller glyph is used.
    int usedTop() const;
    void markUsed(int yMax);

private:
    Font();
    struct Impl;
    std::unique_ptr<Impl> d;
    QString m_family, m_style, m_source;
    int m_upem = 1000, m_ascender = 800, m_descender = -200, m_height = 1000;
    int m_asciiYMax = 0, m_asciiXMin = 0;
};

} // namespace obc::render
