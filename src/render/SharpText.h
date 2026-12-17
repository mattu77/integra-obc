// The Sharp method of V4 text (specs/render/text-v4.md TV§7.1; the command value is RAZOR):
// a text is one quad per glyph, and the fragment shader finds each pixel's coverage from the
// glyph's outline curves themselves, so the edges do not depend on the font size or on the
// container's scale. The curves of every glyph drawn so far are kept once, process-wide, in
// the curve store (SharpGlyphs); a renderer mirrors it in one float texture and uploads only
// the rows added since its last frame. A text's own data is its quads (SharpMesh).
//
// The coverage rule follows Eric Lengyel, "GPU-Centered Font Rendering Directly from Glyph
// Outlines" (JCGT 6(2), 2017): rays along the two em axes through the pixel, the crossings of
// the quadratic curves classified by the signs of their control points, each crossing counted
// by its distance to the pixel (the exact coverage along the ray); the curves of a glyph are
// sorted into bands so that a pixel visits only those near it. OBC's own part: SharpGlyphs::Rays
// rays per axis, evenly spread over the pixel, each measured against the chord it cuts from
// the pixel — the pixel as the parallelogram it is in the glyph's plane, so a rotated or
// tilted text is filtered over its own pixel — and summed by chord length. With one ray per
// axis the error against the true area was above that of 16 samples per pixel at small sizes;
// with four it is about a quarter of it at every size (tst_text_v4_sharp).
#pragma once

#include "Geometry.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMutex>

#include <array>
#include <atomic>
#include <vector>

namespace obc::render {

class Font;
struct TextGeometry;

// The curve store. A glyph's record starts at its location L, a texel index (texel i is at
// column i mod Width, row i / Width; four floats each), all coordinates in em units:
//   L          x min, y min, x max, y max of the outline
//   L + 1      H: the number of horizontal bands, V: of vertical bands
//   L + 2 …    per horizontal band (equal slices of the y range, bottom first): the offset of
//              its curve list from L, its curve count; then the same per vertical band
//   …          the curve lists: two texels per quadratic curve (x1 y1 x2 y2) (x3 y3 – –).
// A horizontal band lists the curves that reach into its slice, without horizontal lines,
// by falling largest x; a vertical band likewise by falling largest y. Cubic outlines (CFF)
// are stored as quadratic pieces within 1 / 50000 em of the cubic.
class SharpGlyphs
{
public:
    static constexpr int Rays = 4; // rays per axis and pixel; SHARP_RAYS of shaders/scene.frag
    static constexpr int Width = 1024;
    static constexpr int MaxRows = 8192; // 8 M texels; a full store sends further glyphs back to triangles
    static SharpGlyphs &instance();

    // The location of the record of a glyph, made on first use. 0: the glyph has no outline,
    // or (`full` set) the store is full.
    quint32 glyph(const Font &font, quint32 index, bool *full = nullptr);
    // The record of a glyph grown by a Bold font effect (TV§8; Font::boldOutline, the amounts
    // in font units). Both amounts 0: glyph().
    quint32 boldGlyph(const Font &font, quint32 index, double boldX, double boldY, bool *full = nullptr);
    // The outline's box of the record at `location`, em units: x min, y min, x max, y max.
    std::array<float, 4> box(quint32 location) const;
    // The record of the unit square (0, 0) … (1, 1): a filled rectangle is drawn as its quad
    // with one "em" per side (the underline bars of a text, TV§6).
    quint32 unitSquare(bool *full = nullptr);
    // Texels in use; the store only grows.
    qsizetype texels() const;
    // Rows [first, first + count) as RGBA32F bytes; texels past the end are zero.
    QByteArray rows(int first, int count) const;
    // The shader's rule on the CPU (tests, and the reference of its numbers): the coverage of
    // the pixel centred on (x, y) em of the glyph at `location`; (ax, ay) is one pixel step
    // along the screen's x in em units, (bx, by) one along its y — the pixel is their
    // parallelogram.
    double coverage(quint32 location, double x, double y, double ax, double ay, double bx, double by) const;
    // Glyph records made so far (tests, benchmarks).
    int glyphCount() const;

private:
    SharpGlyphs();
    template <typename Curves> quint32 record(quint64 key, const Curves &curves, bool *full);
    mutable QMutex m_mutex;
    std::vector<float> m_data; // four floats per texel
    QHash<quint64, quint32> m_locations; // by font and glyph index → location (0: no outline)
    QHash<const Font *, quint32> m_fontIds;
    QHash<QByteArray, quint32> m_boldIds; // by font and the two amounts of a Bold effect: an id like a font's
    quint32 m_nextId = 0;
    int m_glyphs = 0;
};

// One corner of a glyph's quad. `ex` / `ey`: the object-space vectors of one em along the
// glyph's x and y axes (through any per-character transform), `cornerX` / `cornerY` (±1)
// which corner of the outline's box this is: the vertex shader moves the corner outwards
// along them by about a pixel and a half (at most one em), so that the pixels of the edge's
// antialiasing are inside the quad at any size.
struct SharpVertex {
    float px = 0, py = 0, pz = 0;
    float nx = 0, ny = 0, nz = 1;
    float u = 0, v = 0;
    float r = 1, g = 1, b = 1, a = 1;
    float emX = 0, emY = 0, column = 0, row = 0; // the glyph's record: location = row · Width + column
    float exX = 0, exY = 0, exZ = 0, cornerX = 0;
    float eyX = 0, eyY = 0, eyZ = 0, cornerY = 0;
};
static_assert(sizeof(SharpVertex) == 24 * sizeof(float), "the Sharp vertex layout of Renderer.cpp and scene.vert");

// The quads of a text: four vertices per glyph (bottom left, bottom right, top left, top
// right), drawn as the triangles 0 1 2, 2 1 3.
struct SharpMesh {
    QList<SharpVertex> vertices;
    QList<int> vertexChar;     // per vertex: the index of its character (TextGeometry::chars)
    bool vertexTint = false;   // the vertex colour multiplies the material (a character's colour)
    bool vertexAlpha = false;  // some vertex alpha < 1
    int quadCount() const { return int(vertices.size() / 4); }
    quint64 contentKey() const;
    mutable std::atomic<quint64> cachedKey{0};
    SharpMesh() = default;
    SharpMesh(const SharpMesh &o) : vertices(o.vertices), vertexChar(o.vertexChar), vertexTint(o.vertexTint), vertexAlpha(o.vertexAlpha) {}
    SharpMesh &operator=(const SharpMesh &o)
    {
        vertices = o.vertices;
        vertexChar = o.vertexChar;
        vertexTint = o.vertexTint;
        vertexAlpha = o.vertexAlpha;
        cachedKey = 0;
        return *this;
    }
};

// The quads of a laid-out text: its glyphs, then its underline bars. `complete` false: a glyph
// could not be stored (the curve store is full) and the text has to be drawn from its triangles.
SharpMesh sharpQuads(const TextGeometry &text, bool *complete);

} // namespace obc::render
