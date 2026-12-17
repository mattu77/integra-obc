// Texture text of the classic pipeline (specs/render/text-effects.md TE§3.3, §5.2, §5.5,
// cited TE§n; the FONT format is specs/format/asset-data.md AD§5.4.3): the glyph quads of a
// FONT asset and the pages of its alpha atlas. The stored atlas is page 0; a glyph the font
// does not store (anything outside printable ASCII, and every glyph of a font OBC imported)
// is rasterised from the font file at the stored texel density, with the font's Blur or
// OutLine modifier applied, into the free room of the stored pages and then into further
// pages of the same size. The same object hands out what else the FONT stores per glyph: the
// filled triangles of the detail levels (TE§3.2) and the underline strip (TE§6).
//
// A page is an RGBA image, white with the coverage as alpha, so the classic texture path
// of the renderer draws it (MODULATE). Pages only grow: a page keeps its identity and tells
// the renderer which rectangles changed (TextureStream), so a new character uploads its
// cell and not the atlas.
#pragma once

#include "Font.h"

#include <QHash>
#include <QImage>
#include <QList>
#include <QMutex>
#include <QRect>
#include <QSize>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace obc::codec {
struct ClassicFontData;
struct ClassicFontMesh;
}

namespace obc::render {

// The identity and change log of an image that is edited in place, as one revision of it sees
// them. `changed[i]` is the rectangle of revision `base + 1 + i` and `cells[i]` its pixels
// (RGBA8888); a holder of a revision at or before `base` takes the whole image from `whole()`
// — the image as it is then, with the revision it has (null when the image is gone). Nothing
// here copies the image when a cell is added.
struct TextureStream {
    quint64 id = 0;
    quint64 revision = 0;
    quint64 base = 0;
    QSize size;
    QList<QRect> changed;
    QList<QImage> cells;
    std::function<QImage(quint64 *revision)> whole;
};

// A glyph's quad in scene units at container scaling 1, relative to the pen origin on the
// baseline: bottom-left, bottom-right, top-right, top-left; `uv` with v from the first row
// of the page (the top vertices carry the smaller v).
struct TextureGlyph {
    int page = 0;
    std::array<std::array<float, 2>, 4> position{};
    std::array<std::array<float, 2>, 4> uv{};
};

// Blur of a generated glyph (TE§5.3, the fit of 2026-12-14 on the stored atlases):
// out = gain · (Gaussian of `sigma` atlas texels ⊛ coverage) ^ gamma, clipped at 1.
struct GlyphBlur {
    double sigma = 0, gain = 1, gamma = 1;
    double margin = 0; // scene units the cell grows by on each side
    bool active() const { return sigma > 0; }
};
// The Blur modifier's level (`m_fLevel`: 10, 40, 50, 100 for Blur-1 … 4) as a kernel.
GlyphBlur glyphBlurForLevel(double level);

class TextureFont
{
public:
    static constexpr int PageSize = 1024;
    // TE§3.3: about 65 texels per em in the stored atlases (Texture Quality Normal).
    static constexpr double TexelsPerEm = 65.0;

    // `stored`: reads the FONT's data when the font is first drawn as texture (null result:
    // nothing stored). `storedIndex`: character → glyph index of the base font (BASE_FONT
    // `0484`); null: the font file's own character map.
    TextureFont(std::function<std::shared_ptr<const codec::ClassicFontData>()> stored,
                std::shared_ptr<const QHash<quint32, quint32>> storedIndex);
    ~TextureFont();

    // The quad of `code`: the stored one, else one made from `font` (the font file of this
    // asset or its stand-in), else from `fallback` (characters `font` lacks). `emUnits`: one
    // em of `font` in scene units. Nullopt: the character draws nothing (a space).
    std::optional<TextureGlyph> glyph(char32_t code, const std::shared_ptr<Font> &font, const std::shared_ptr<Font> &fallback,
                                      double emUnits);

    // A page (RGBA8888, PageSize²: white, alpha = coverage) as the renderer takes it: its
    // identity, and the cells added since any earlier revision.
    std::shared_ptr<const TextureStream> page(int index) const;
    // The whole page as it is now (tests, tools; the renderer uses page()).
    QImage pageImage(int index) const;
    int pageCount() const;
    // Whether the font stores glyph quads and an atlas (false: every glyph is generated).
    bool hasStoredAtlas();
    // Scene units per atlas texel of the generated glyphs for a font of `emUnits`.
    double unitsPerTexel(double emUnits);
    GlyphBlur blur();
    // How much thinner than their outlines the stored glyphs are drawn, per side, in scene
    // units (measured on the stored atlas; 0 without one). Generated glyphs are drawn alike.
    QSizeF storedInset();
    // The FONT's own box `0483` (AD§5.4.1: x min, y min, x max, y max in scene units; y min and
    // y max are the line box of classic text). Nullopt: the font stores none.
    std::optional<std::array<float, 4>> storedBox();
    // The width of the OutLine modifier's ring in scene units (TE§5.4: `m_fLevel` × 0.0375);
    // 0: not an Outline variant.
    double outlineWidth();
    // The filled triangles the FONT stores for `code` at detail `level` 1 … 6 (AD§5.4.2), in
    // scene units relative to the pen origin. False: none stored (the glyph is tessellated
    // from the font file). `font`: the font file, for a FONT without a BASE_FONT character map.
    bool storedMesh(char32_t code, const std::shared_ptr<Font> &font, int level, codec::ClassicFontMesh *out);
    // The underline strip of texture text (TE§6, AD§5.4.1 `04AE`): a quad centred on y = 0, four
    // underline thicknesses high, whose ink starts at x = 0 and is `*inkLength` long. The stored
    // one, else one made here for an underline of `thickness` scene units.
    std::optional<TextureGlyph> underlineStrip(double emUnits, double thickness, double *inkLength);
    int generatedGlyphs() const;
    // The time spent making them, in milliseconds (benchmarks).
    double generationMs() const;

private:
    struct Private;
    std::shared_ptr<Private> d;
};

// The coverage (0 … 255, row 0 at the top) of glyph `index` of `font` in a cell of
// `size` texels whose top-left corner is at (`left`, `top`) scene units from the pen origin,
// a texel being `texel` scene units wide and high, one em = `emUnits`. `inset`: the ink
// drawn thinner by that many scene units on every side (TextureFont: as the stored glyphs
// of the font are). With `blur`: blurred. `outline` > 0: the ring of an Outline variant, that
// many scene units wide, in place of the filled glyph (TE§5.4).
QByteArray rasterizeGlyph(const Font &font, quint32 index, double emUnits, double left, double top, QSizeF texel, QSize size,
                          const GlyphBlur &blur = {}, QSizeF inset = {}, double outline = 0);

} // namespace obc::render
