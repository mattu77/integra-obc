// "Draw as Texture" of the Sharp method of V4 text (specs/render/text-v4.md TV§7.1;
// RENDERING*RAZOR*OFFSCREEN*ENABLE / LOD / BLUR): the text is drawn into a picture first —
// its glyph outlines and underline bars filled by area coverage — the picture is blurred, and
// the scene draws it on one rectangle. The original's units are not measured (TV§14.1 H);
// OBC's rules: the picture has LOD texels per object unit of the text, and BLUR is the
// standard deviation of a Gaussian blur in object units.
#pragma once

#include "Geometry.h"

#include <QImage>
#include <QList>

#include <array>

namespace obc::render {

struct TextGeometry;

struct OffscreenTextPicture {
    QImage image;                // RGBA8888, top-down, straight alpha; null: nothing to draw
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0; // the rectangle of the text's plane the picture covers (object units)
    double texelsPerUnit = 0;    // what the picture was drawn with (LOD, lowered where the picture would be too large)
    bool coloured = false;       // the characters' colours are in the picture (they differ); else it is white
};

// The largest side of a picture in texels, and its largest area.
inline constexpr int kOffscreenTextMaxSide = 4096;
inline constexpr qint64 kOffscreenTextMaxTexels = 8 * 1024 * 1024;

// The picture of a laid-out text. `charColours`: the colours of the characters by their index
// in the text (TextChar::source), straight RGBA; empty, or all the same: the picture is white
// with the coverage as its alpha, and the caller colours the rectangle.
OffscreenTextPicture drawOffscreenText(const TextGeometry &text, double lod, double blur, const QList<std::array<float, 4>> &charColours);

// The rectangle of a picture as a mesh: two triangles facing +z, the picture's bottom left
// corner at uv (0, 0).
Mesh offscreenTextQuad(const OffscreenTextPicture &picture);

} // namespace obc::render
