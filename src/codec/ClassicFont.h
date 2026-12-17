// A classic FONT asset's `Data` (type 51; specs/format/asset-data.md §5.4.1–5.4.3, cited
// AD§n): the style flags, the font box, the texture quad of every prebuilt glyph, the
// 1024 × 1024 alpha atlas pages they sample, the underline strip, the filled triangles of
// each glyph per detail level and the modifier list (Blur, OutLine). The glyph contours are
// not read here.
#pragma once

#include "ElementStream.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>

#include <array>
#include <optional>

namespace obc::codec {

// One prebuilt glyph (AD§5.4.2, §5.4.3), in scene units at container scaling 1, relative to
// the pen origin on the baseline.
// The filled triangles of a glyph at one detail level (AD§5.4.2 `0527` entries 0 … 5).
struct ClassicFontMesh {
    QList<float> xy;          // x0 y0 x1 y1 …, scene units relative to the pen origin
    QList<quint32> triangles; // three indices into xy / 2 per triangle
    // What STATISTICS counts for the glyph (AD§3.2): the vertices and the primitive groups of
    // the level's draw buffer `0752`; −1 when the buffer could not be read.
    int vertices = -1, primitives = -1;
    bool empty() const { return triangles.isEmpty(); }
};

struct ClassicFontGlyph {
    quint32 index = 0; // the glyph index of the base font
    // Low 16 bits: the font's style flags again; high 16 bits: the atlas page of the texture
    // quad (AD§5.4.1; only the Blur-4 variant has a second page).
    quint32 flags = 7;
    int page() const { return int(flags >> 16); }
    bool hasBox = false;
    std::array<float, 6> box{}; // 0501: min xyz, max xyz
    // The texture quad: bottom-left, bottom-right, top-right, top-left. `uv` × the atlas size is
    // the cell; v is the stored row index over the height, so the top vertices carry the smaller v.
    bool hasQuad = false;
    std::array<std::array<float, 3>, 4> position{};
    std::array<std::array<float, 2>, 4> uv{};
    // Detail level 1 … 6 (index 0 … 5); empty when the font stores none for the glyph.
    std::array<ClassicFontMesh, 6> levels;
};

// An entry of the modifier list `04A2` (AD§5.4.1): `Blur` (`m_fLevel`, `m_fBlurWhiteLevel`),
// `OutLine` (`m_fLevel`).
struct ClassicFontModifier {
    QString name;
    bool active = true;
    QHash<QString, float> values;
};

struct ClassicFontData {
    static constexpr quint32 StyleBlur = 0x20, StyleOutline = 0x40; // 0495 modifier marks
    static constexpr quint32 GlAlpha = 0x1906;

    quint32 styleFlags = 7; // 0495
    bool hasBox = false;
    std::array<float, 4> box{}; // 0483: x min, y min, x max, y max
    quint16 glyphCount = 0;     // 0487: glyphs of the base font
    QList<ClassicFontGlyph> glyphs;
    // The atlas pages `04B0` (AD§5.4.1), by page number: one byte per texel, row 0 first
    // (v = 0). Empty: the font stores none. A page the font does not hold is an empty array.
    int atlasWidth = 0, atlasHeight = 0;
    QList<QByteArray> atlasPages;
    // The underline strip `04AE` (AD§5.4.1): a quad of page 0 as the glyph quads are —
    // bottom-left, bottom-right, top-right, top-left; centred on y = 0, four underline
    // thicknesses high.
    bool hasStrip = false;
    std::array<std::array<float, 2>, 4> stripPosition{};
    std::array<std::array<float, 2>, 4> stripUv{};
    QList<ClassicFontModifier> modifiers;

    const ClassicFontModifier *modifier(const QString &name) const;

    // `root`: the stream root of the `Data` unit, or its `0480` element.
    static std::optional<ClassicFontData> decode(const Element &root);
    // The `0480` element with the fields above (a font OBC writes: no contour or triangle
    // meshes, which the engine keeps per detail level).
    Element encode() const;
};

} // namespace obc::codec
