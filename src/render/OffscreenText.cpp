#include "OffscreenText.h"

#include "Font.h"
#include "TextGeometry.h"

#include <QPainter>
#include <QPainterPath>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <vector>

namespace obc::render {

namespace {

// The glyph's outline in the text's plane (object units): its font effect (TV§8) applied,
// placed at the glyph's origin.
QPainterPath glyphPath(const TextGeometry &text, const TextGlyph &g)
{
    if (!g.font)
        return {};
    const double upem = g.font->unitsPerEm();
    const V4FontEffect *fx = g.fx >= 0 && g.fx < text.effects.size() ? &text.effects[g.fx] : nullptr;
    QPainterPath path = fx && fx->bold() ? g.font->boldOutline(g.index, fx->boldX * upem, fx->boldY * upem) : g.font->outline(g.index);
    if (path.isEmpty())
        return {};
    path.setFillRule(Qt::WindingFill);
    QTransform m; // font units → object units
    if (fx)
        m = QTransform(fx->scaleX, fx->shearY, fx->shearX, fx->scaleY, fx->offsetX * upem, fx->offsetY * upem);
    m *= QTransform(g.scale * g.sx, 0, 0, g.scale, g.x, g.y);
    return m.map(path);
}

// One pass of a box blur of radius `r` over rows of `stride` (clamped ends: the picture's
// border is empty, so the outside counts as 0).
void boxBlur(std::vector<float> &plane, int width, int height, int r, bool horizontal)
{
    if (r <= 0)
        return;
    const int n = horizontal ? width : height, lines = horizontal ? height : width;
    const int step = horizontal ? 1 : width;
    std::vector<float> line(static_cast<size_t>(n));
    const float norm = 1.0f / float(2 * r + 1);
    for (int l = 0; l < lines; ++l) {
        float *p = plane.data() + (horizontal ? size_t(l) * size_t(width) : size_t(l));
        for (int i = 0; i < n; ++i)
            line[size_t(i)] = p[size_t(i) * size_t(step)];
        double sum = 0;
        for (int i = 0; i <= r && i < n; ++i)
            sum += line[size_t(i)];
        for (int i = 0; i < n; ++i) {
            p[size_t(i) * size_t(step)] = float(sum) * norm;
            if (i + r + 1 < n)
                sum += line[size_t(i + r + 1)];
            if (i - r >= 0)
                sum -= line[size_t(i - r)];
        }
    }
}

// A Gaussian blur of standard deviation `sigma` texels as three box blurs (the widths of
// Kovesi's "Fast Almost-Gaussian Filtering": their variances add up to sigma²).
void gaussianBlur(std::vector<float> &plane, int width, int height, double sigma)
{
    if (!(sigma > 0))
        return;
    const double ideal = std::sqrt(12 * sigma * sigma / 3 + 1);
    int lower = int(std::floor(ideal));
    if (lower % 2 == 0)
        --lower;
    lower = std::max(lower, 1);
    const int upper = lower + 2;
    const int m = int(std::lround((12 * sigma * sigma - 3 * double(lower) * lower - 12.0 * lower - 9) / (-4.0 * lower - 4)));
    for (int pass = 0; pass < 3; ++pass) {
        const int w = pass < m ? lower : upper;
        boxBlur(plane, width, height, (w - 1) / 2, true);
        boxBlur(plane, width, height, (w - 1) / 2, false);
    }
}

} // namespace

OffscreenTextPicture drawOffscreenText(const TextGeometry &text, double lod, double blur, const QList<std::array<float, 4>> &charColours)
{
    OffscreenTextPicture out;
    // The ink: the outlines where they are drawn, and the bars.
    QList<QPainterPath> paths;
    paths.reserve(text.glyphs.size());
    QRectF ink;
    for (const TextGlyph &g : text.glyphs) {
        paths.append(glyphPath(text, g));
        if (!paths.last().isEmpty())
            ink = ink.united(paths.last().boundingRect());
    }
    for (const TextBar &b : text.bars)
        ink = ink.united(QRectF(QPointF(b.x0, b.y0), QPointF(b.x1, b.y1)).normalized());
    if (!ink.isValid() || ink.isEmpty())
        return out;
    blur = std::isfinite(blur) ? std::max(blur, 0.0) : 0.0;
    double density = std::isfinite(lod) ? std::clamp(lod, 0.01, 64.0) : 4.0;
    // A border for the blur (three standard deviations) and one texel of the filter's reach.
    const auto sized = [&](double r, int *w, int *h, double *margin) {
        *margin = 3 * blur + 1.5 / r;
        *w = int(std::ceil((ink.width() + 2 * *margin) * r));
        *h = int(std::ceil((ink.height() + 2 * *margin) * r));
    };
    int w = 0, h = 0;
    double margin = 0;
    sized(density, &w, &h, &margin);
    for (int guard = 0; guard < 8 && (w > kOffscreenTextMaxSide || h > kOffscreenTextMaxSide || qint64(w) * h > kOffscreenTextMaxTexels); ++guard) {
        // Too large: fewer texels per unit, so that the whole text still fits one picture.
        const double side = double(kOffscreenTextMaxSide) / std::max(w, h);
        const double area = std::sqrt(double(kOffscreenTextMaxTexels) / (double(w) * h));
        density *= std::min({side, area, 1.0}) * 0.999;
        sized(density, &w, &h, &margin);
    }
    w = std::max(w, 1);
    h = std::max(h, 1);
    out.texelsPerUnit = density;
    out.x0 = ink.left() - margin;
    out.y1 = ink.bottom() + margin; // QRectF::bottom is the larger y: the picture's top row
    out.x1 = out.x0 + w / density;
    out.y0 = out.y1 - h / density;

    // One colour for the whole text: the picture is white, the coverage its alpha.
    const auto colourOf = [&](int ch) -> std::array<float, 4> {
        const int source = ch >= 0 && ch < text.chars.size() ? text.chars[ch].source : -1;
        return source >= 0 && source < charColours.size() ? charColours[source] : std::array<float, 4>{1, 1, 1, 1};
    };
    bool coloured = false;
    {
        bool first = true;
        std::array<float, 4> one{1, 1, 1, 1};
        const auto see = [&](int ch) {
            const std::array<float, 4> c = colourOf(ch);
            if (first)
                one = c;
            first = false;
            coloured = coloured || c != one;
        };
        for (const TextGlyph &g : text.glyphs)
            see(g.ch);
        for (const TextBar &b : text.bars)
            see(b.ch);
    }
    out.coloured = coloured;

    QImage picture(w, h, QImage::Format_RGBA8888_Premultiplied);
    picture.fill(Qt::transparent);
    {
        QPainter p(&picture);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        // Object units (y up) → texels (y down).
        p.setTransform(QTransform(density, 0, 0, -density, -out.x0 * density, out.y1 * density));
        const auto brush = [&](int ch) {
            if (!coloured)
                return QColor(Qt::white);
            const std::array<float, 4> c = colourOf(ch);
            return QColor::fromRgbF(std::clamp(c[0], 0.0f, 1.0f), std::clamp(c[1], 0.0f, 1.0f), std::clamp(c[2], 0.0f, 1.0f), std::clamp(c[3], 0.0f, 1.0f));
        };
        for (qsizetype i = 0; i < paths.size(); ++i)
            if (!paths[i].isEmpty())
                p.fillPath(paths[i], brush(text.glyphs[i].ch));
        for (const TextBar &b : text.bars)
            p.fillRect(QRectF(QPointF(b.x0, b.y0), QPointF(b.x1, b.y1)).normalized(), brush(b.ch));
    }

    // The blur, on the premultiplied channels (the coverage alone for a white picture).
    const double sigma = blur * density;
    const int channels = coloured ? 4 : 1;
    std::vector<std::vector<float>> planes(static_cast<size_t>(channels), std::vector<float>(size_t(w) * size_t(h)));
    for (int y = 0; y < h; ++y) {
        const uchar *row = picture.constScanLine(y);
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < channels; ++c)
                planes[size_t(c)][size_t(y) * size_t(w) + size_t(x)] = row[4 * x + (coloured ? c : 3)] / 255.0f;
    }
    for (auto &plane : planes)
        gaussianBlur(plane, w, h, sigma);
    QImage image(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        uchar *row = image.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const size_t at = size_t(y) * size_t(w) + size_t(x);
            const float a = std::clamp(planes[size_t(channels - 1)][at], 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c) {
                // Straight colour; a texel without coverage is white, so that the filter of the
                // texture does not darken the edge.
                float v = 1;
                if (coloured && a > 1.0f / 1024)
                    v = std::clamp(planes[size_t(c)][at] / a, 0.0f, 1.0f);
                row[4 * x + c] = uchar(std::lround(v * 255));
            }
            row[4 * x + 3] = uchar(std::lround(a * 255));
        }
    }
    out.image = image;
    return out;
}

Mesh offscreenTextQuad(const OffscreenTextPicture &p)
{
    Mesh m;
    if (p.image.isNull())
        return m;
    const double corner[6][2] = {{p.x0, p.y0}, {p.x1, p.y0}, {p.x1, p.y1}, {p.x0, p.y0}, {p.x1, p.y1}, {p.x0, p.y1}};
    m.beginPrimitive(MeshPrimitive::Triangles);
    for (const auto &c : corner) {
        MeshVertex v;
        v.px = float(c[0]);
        v.py = float(c[1]);
        v.nz = 1;
        v.u = c[0] == p.x0 ? 0.0f : 1.0f;
        v.v = c[1] == p.y0 ? 0.0f : 1.0f;
        m.add(v);
    }
    m.endPrimitive();
    m.layoutKnown = false;
    return m;
}

} // namespace obc::render
