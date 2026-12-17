#include "TextTexture.h"

#include "codec/ClassicFont.h"

#include <QElapsedTimer>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace obc::render {

namespace {

constexpr int kCell = 16;        // cells are multiples of 16 texels (AD§5.4.3)
constexpr int kLogLength = 16;   // changed cells kept per page (their pixels too)
constexpr double kBaseMargin = 7; // scene units around the ink in a base font's cell (TE§5.2)

std::atomic<quint64> g_pageIds{1};

void gaussian(std::vector<float> &px, int w, int h, double sigma)
{
    const int r = std::max(1, int(std::ceil(sigma * 3)));
    std::vector<float> k(size_t(2 * r + 1));
    double sum = 0;
    for (int i = -r; i <= r; ++i)
        sum += k[size_t(i + r)] = float(std::exp(-0.5 * i * i / (sigma * sigma)));
    for (float &v : k)
        v = float(v / sum);
    std::vector<float> tmp(px.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float a = 0;
            for (int i = -r; i <= r; ++i)
                if (const int xx = x + i; xx >= 0 && xx < w)
                    a += k[size_t(i + r)] * px[size_t(y * w + xx)];
            tmp[size_t(y * w + x)] = a;
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float a = 0;
            for (int i = -r; i <= r; ++i)
                if (const int yy = y + i; yy >= 0 && yy < h)
                    a += k[size_t(i + r)] * tmp[size_t(yy * w + x)];
            px[size_t(y * w + x)] = a;
        }
}

} // namespace

GlyphBlur glyphBlurForLevel(double level)
{
    // TE§5.3, the power fit of 2026-12-14 on 16 glyphs of each stored variant
    // (vectors `measured_2026_12_14.variants.blur_fit`): level → σ (texels), γ, k; the margins are
    // those of the stored cells (TE§5.2). Between the measured levels the three values and the
    // margin are interpolated [U]; the map from level and white level is open (TE-Q2).
    struct Row {
        double level, sigma, gamma, gain, margin;
    };
    static const Row rows[] = {
        {0, 0, 1, 1, kBaseMargin},
        {10, 1.5, 1.22, 0.951, 10},
        {40, 3.0, 1.08, 1.021, 13},
        {50, 2.875, 0.52, 1.094, 20},
        {100, 4.5, 0.74, 1.134, 32},
    };
    GlyphBlur b;
    if (!(level > 0))
        return b;
    const Row *lo = &rows[0], *hi = &rows[std::size(rows) - 1];
    if (level >= hi->level)
        return {hi->sigma, hi->gain, hi->gamma, hi->margin};
    for (size_t i = 0; i + 1 < std::size(rows); ++i)
        if (level >= rows[i].level && level <= rows[i + 1].level) {
            lo = &rows[i];
            hi = &rows[i + 1];
            break;
        }
    const double f = (level - lo->level) / (hi->level - lo->level);
    b.sigma = lo->sigma + (hi->sigma - lo->sigma) * f;
    b.gamma = lo->gamma + (hi->gamma - lo->gamma) * f;
    b.gain = lo->gain + (hi->gain - lo->gain) * f;
    b.margin = lo->margin + (hi->margin - lo->margin) * f;
    return b;
}

QByteArray rasterizeGlyph(const Font &font, quint32 index, double emUnits, double left, double top, QSizeF texel, QSize size,
                          const GlyphBlur &blur, QSizeF inset, double outline)
{
    // With an inset: four samples per texel and axis, eroded, then averaged.
    const bool thin = inset.width() > 0 || inset.height() > 0;
    const int ss = thin ? 4 : 1;
    const int w = size.width(), h = size.height();
    // The raster engine's own format (an 8-bit grey target takes its slow path); the coverage is
    // any colour channel of white on black.
    QImage img(w * ss, h * ss, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::black);
    QPainterPath path = outline > 0 ? font.outlineBand(index, outline * font.unitsPerEm() / emUnits) : font.outline(index);
    path.setFillRule(Qt::WindingFill);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        // Font units (y up) → texels (row 0 at `top`).
        const double s = emUnits / font.unitsPerEm();
        QTransform t;
        t.translate(-left / texel.width() * ss, top / texel.height() * ss);
        t.scale(s / texel.width() * ss, -s / texel.height() * ss);
        p.setTransform(t);
        p.fillPath(path, Qt::white);
    }
    std::vector<float> px(size_t(w) * size_t(h));
    if (thin) {
        const int W = w * ss, H = h * ss;
        const int rx = int(std::lround(inset.width() / texel.width() * ss)), ry = int(std::lround(inset.height() / texel.height() * ss));
        std::vector<uchar> a(size_t(W) * size_t(H)), b(a.size());
        for (int y = 0; y < H; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < W; ++x)
                a[size_t(y) * size_t(W) + size_t(x)] = uchar(qBlue(row[x]));
        }
        for (int y = 0; y < H; ++y) // the smallest coverage within the inset, along x then y
            for (int x = 0; x < W; ++x) {
                uchar m = 255;
                for (int i = std::max(0, x - rx); i <= std::min(W - 1, x + rx); ++i)
                    m = std::min(m, a[size_t(y) * size_t(W) + size_t(i)]);
                b[size_t(y) * size_t(W) + size_t(x)] = m;
            }
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                uchar m = 255;
                for (int i = std::max(0, y - ry); i <= std::min(H - 1, y + ry); ++i)
                    m = std::min(m, b[size_t(i) * size_t(W) + size_t(x)]);
                a[size_t(y) * size_t(W) + size_t(x)] = m;
            }
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                int sum = 0;
                for (int j = 0; j < ss; ++j)
                    for (int i = 0; i < ss; ++i)
                        sum += a[size_t(y * ss + j) * size_t(W) + size_t(x * ss + i)];
                px[size_t(y * w + x)] = float(sum) / float(255 * ss * ss);
            }
    } else {
        for (int y = 0; y < h; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < w; ++x)
                px[size_t(y * w + x)] = float(qBlue(row[x])) / 255.0f;
        }
    }
    if (blur.active())
        gaussian(px, w, h, blur.sigma);
    QByteArray out(qsizetype(w) * h, '\0');
    for (size_t i = 0; i < px.size(); ++i) {
        double v = std::clamp(double(px[i]), 0.0, 1.0);
        if (blur.active())
            v = blur.gain * (blur.gamma == 1 ? v : std::pow(v, blur.gamma));
        out[qsizetype(i)] = char(uchar(std::lround(std::clamp(v, 0.0, 1.0) * 255)));
    }
    return out;
}

namespace {

// Where the largest value of each column (`rows` false) or row of a cell of `atlas` first and
// last crosses half coverage, in texels from the cell's start (centres at i + 0.5).
bool halfCoverage(const QByteArray &atlas, int stride, QRect cell, bool rows, double *first, double *last)
{
    const int n = rows ? cell.height() : cell.width();
    std::vector<double> p(size_t(n), 0.0);
    for (int y = 0; y < cell.height(); ++y)
        for (int x = 0; x < cell.width(); ++x) {
            const double a = uchar(atlas[qsizetype(cell.y() + y) * stride + cell.x() + x]) / 255.0;
            double &m = p[size_t(rows ? y : x)];
            m = std::max(m, a);
        }
    int a = -1, b = -1;
    for (int i = 0; i < n; ++i)
        if (p[size_t(i)] >= 0.5) {
            if (a < 0)
                a = i;
            b = i;
        }
    if (a < 0)
        return false;
    *first = a > 0 ? a - 0.5 + (0.5 - p[size_t(a - 1)]) / (p[size_t(a)] - p[size_t(a - 1)]) : 0.0;
    *last = b + 1 < n ? b + 0.5 + (p[size_t(b)] - 0.5) / (p[size_t(b)] - p[size_t(b + 1)]) : double(n);
    return true;
}

} // namespace

struct TextureFont::Private {
    mutable QMutex mutex;
    std::function<std::shared_ptr<const codec::ClassicFontData>()> loader;
    std::shared_ptr<const QHash<quint32, quint32>> storedIndex;
    bool loaded = false;
    QHash<quint32, TextureGlyph> stored; // by glyph index of the base font
    double storedUnitsPerTexel = 0;      // measured on the stored quads (0: none)
    double storedMargin = -1;
    QSizeF storedInset{0, 0};            // the stored glyphs' ink against their boxes, per side
    std::optional<std::array<float, 4>> storedBox; // 0483
    GlyphBlur blur;
    double outline = 0;                  // the OutLine modifier's width in scene units (TE§5.4)
    QHash<quint32, std::array<codec::ClassicFontMesh, 6>> storedMeshes; // by glyph index of the base font
    std::optional<TextureGlyph> strip;   // the underline strip: stored (04AE) or made
    double stripInk = 0;                 // the length of its ink
    struct PageData {
        QImage image;
        quint64 id = 0, revision = 0, base = 0;
        QList<QRect> changed;
        QList<QImage> cells;
        std::shared_ptr<const TextureStream> stream;
        // The packer: one bit per block of 16 × 16 texels, set when the block is taken (by a
        // stored glyph, by anything else the stored atlas holds, by a glyph made here).
        std::array<quint64, PageSize / kCell> taken{};
        bool place(int w, int h, QPoint *at)
        {
            const int bw = w / kCell, bh = h / kCell, blocks = PageSize / kCell;
            if (bw < 1 || bh < 1 || bw > blocks || bh > blocks)
                return false;
            const quint64 run = bw >= 64 ? ~quint64(0) : (quint64(1) << bw) - 1;
            for (int y = 0; y + bh <= blocks; ++y)
                for (int x = 0; x + bw <= blocks; ++x) {
                    const quint64 mask = run << x;
                    bool free = true;
                    for (int r = 0; r < bh && free; ++r)
                        free = !(taken[size_t(y + r)] & mask);
                    if (!free)
                        continue;
                    for (int r = 0; r < bh; ++r)
                        taken[size_t(y + r)] |= mask;
                    *at = {x * kCell, y * kCell};
                    return true;
                }
            return false;
        }
    };
    std::weak_ptr<Private> self;
    void publish(int index)
    {
        PageData &page = pages[index];
        auto s = std::make_shared<TextureStream>();
        s->id = page.id;
        s->revision = page.revision;
        s->base = page.base;
        s->size = page.image.size();
        s->changed = page.changed;
        s->cells = page.cells;
        // The whole page on demand (a renderer's first sight of it): a copy made then, so that
        // adding cells never copies the page.
        s->whole = [weak = self, index](quint64 *revision) -> QImage {
            const auto d = weak.lock();
            if (!d)
                return {};
            QMutexLocker lock(&d->mutex);
            if (index >= d->pages.size())
                return {};
            if (revision)
                *revision = d->pages[index].revision;
            return d->pages[index].image.copy();
        };
        page.stream = std::move(s);
    }
    QList<PageData> pages;
    struct Key {
        const Font *font;
        quint32 index;
        bool operator==(const Key &o) const = default;
    };
    friend size_t qHash(const Key &k, size_t seed = 0) { return qHashMulti(seed, quintptr(k.font), k.index); }
    QHash<Key, std::optional<TextureGlyph>> generated;
    QList<std::shared_ptr<Font>> keep; // the fonts of `generated` stay alive
    qint64 generationNs = 0;

    void load()
    {
        if (loaded)
            return;
        loaded = true;
        const auto data = loader ? loader() : nullptr;
        loader = nullptr;
        if (!data)
            return;
        if (const codec::ClassicFontModifier *m = data->modifier(QStringLiteral("Blur")))
            blur = glyphBlurForLevel(m->values.value(QStringLiteral("m_fLevel"), 0));
        if (const codec::ClassicFontModifier *m = data->modifier(QStringLiteral("OutLine")))
            outline = std::max(0.0, double(m->values.value(QStringLiteral("m_fLevel"), 0)) * 0.0375); // TE§5.4
        if (data->hasBox)
            storedBox = data->box;
        for (const codec::ClassicFontGlyph &g : data->glyphs)
            if (std::any_of(g.levels.cbegin(), g.levels.cend(), [](const codec::ClassicFontMesh &m) { return !m.empty(); }))
                storedMeshes.insert(g.index, g.levels);
        if (data->atlasPages.isEmpty() || data->atlasPages.first().isEmpty() || data->atlasWidth != PageSize || data->atlasHeight != PageSize)
            return;
        // The stored pages (AD§5.4.1: one, two for a font with large cells).
        for (const QByteArray &atlas : data->atlasPages) {
            PageData page;
            page.image = QImage(PageSize, PageSize, QImage::Format_RGBA8888);
            if (atlas.isEmpty())
                page.image.fill(qRgba(255, 255, 255, 0));
            for (int y = 0; y < PageSize && !atlas.isEmpty(); ++y) {
                const uchar *src = reinterpret_cast<const uchar *>(atlas.constData()) + qsizetype(y) * PageSize;
                uchar *dst = page.image.scanLine(y);
                for (int x = 0; x < PageSize; ++x, dst += 4) {
                    dst[0] = dst[1] = dst[2] = 255;
                    dst[3] = src[x];
                    // What the stored atlas holds stays where it is: every block with a texel of
                    // coverage (the glyph cells, the underline strip of AD§5.4.1 `04AE`).
                    if (src[x])
                        page.taken[size_t(y / kCell)] |= quint64(1) << (x / kCell);
                }
            }
            page.id = g_pageIds++;
            page.revision = page.base = 1;
            pages.append(std::move(page));
        }
        const auto pageOf = [&](const codec::ClassicFontGlyph &g) { return g.page() < pages.size() && !data->atlasPages[g.page()].isEmpty() ? g.page() : -1; };
        const auto takeCell = [&](PageData &page, const std::array<std::array<float, 2>, 4> &uv) { // every block of a stored cell
            const int x0 = std::clamp(int(std::floor(double(uv[3][0]) * PageSize + 0.5)), 0, PageSize), x1 = std::clamp(int(std::floor(double(uv[2][0]) * PageSize + 0.5)), 0, PageSize);
            const int y0 = std::clamp(int(std::floor(double(uv[3][1]) * PageSize + 0.5)), 0, PageSize), y1 = std::clamp(int(std::floor(double(uv[0][1]) * PageSize + 0.5)), 0, PageSize);
            for (int by = y0 / kCell; by < (y1 + kCell - 1) / kCell; ++by)
                for (int bx = x0 / kCell; bx < (x1 + kCell - 1) / kCell; ++bx)
                    page.taken[size_t(by)] |= quint64(1) << bx;
        };
        for (const codec::ClassicFontGlyph &g : data->glyphs)
            if (g.hasQuad && pageOf(g) >= 0)
                takeCell(pages[pageOf(g)], g.uv);
        if (data->hasStrip) {
            TextureGlyph t;
            t.position = data->stripPosition;
            t.uv = data->stripUv;
            // The ink starts at the pen origin: the quad's margin is what lies left of x = 0, and
            // as much on the right (base font: x −6.4 … 57.6 for one em of ink).
            stripInk = double(t.position[1][0]) + double(t.position[0][0]);
            strip = t;
            takeCell(pages[0], data->stripUv);
        }
        for (int i = 0; i < pages.size(); ++i)
            publish(i);
        QList<double> density, margins, insetX, insetY;
        for (const codec::ClassicFontGlyph &g : data->glyphs) {
            if (!g.hasQuad)
                continue;
            const int gp = pageOf(g);
            if (gp < 0)
                continue;
            const QByteArray &atlas = data->atlasPages[gp];
            TextureGlyph t;
            t.page = gp;
            for (size_t i = 0; i < 4; ++i) {
                t.position[i] = {g.position[i][0], g.position[i][1]};
                t.uv[i] = g.uv[i];
            }
            stored.insert(g.index, t);
            const double rows = std::abs(double(g.uv[0][1]) - g.uv[3][1]) * PageSize;
            const double columns = std::abs(double(g.uv[1][0]) - g.uv[0][0]) * PageSize;
            if (rows >= 1)
                density << std::abs(double(g.position[3][1]) - g.position[0][1]) / rows;
            if (!g.hasBox)
                continue;
            margins << double(g.box[0]) - g.position[0][0];
            // The stored coverage against the glyph's box: the engine draws its atlas glyphs a
            // little thinner than the outline (about half a texel per side in the store's fonts).
            const QRect cell(int(std::lround(double(g.uv[3][0]) * PageSize)), int(std::lround(double(g.uv[3][1]) * PageSize)),
                             int(std::lround(columns)), int(std::lround(rows)));
            if (blur.active() || rows < 1 || columns < 1 || !QRect(0, 0, PageSize, PageSize).contains(cell))
                continue;
            const double tx = (double(g.position[1][0]) - g.position[0][0]) / columns, ty = (double(g.position[3][1]) - g.position[0][1]) / rows;
            double a = 0, b = 0;
            if (outline > 0) // a ring: its inner edge is not the box's
                continue;
            if (halfCoverage(atlas, PageSize, cell, false, &a, &b))
                insetX << ((g.position[0][0] + a * tx - g.box[0]) + (g.box[3] - (g.position[0][0] + b * tx))) / 2;
            if (halfCoverage(atlas, PageSize, cell, true, &a, &b))
                insetY << ((g.box[4] - (g.position[3][1] - a * ty)) + ((g.position[3][1] - b * ty) - g.box[1])) / 2;
        }
        if (stored.isEmpty()) {
            pages.clear(); // an atlas without quads: every glyph is generated
            strip.reset();
            return;
        }
        const auto median = [](QList<double> v) {
            std::sort(v.begin(), v.end());
            return v.isEmpty() ? 0.0 : v[v.size() / 2];
        };
        storedUnitsPerTexel = median(density);
        if (!margins.isEmpty())
            storedMargin = median(margins);
        // At most one texel: a measure of the rasteriser's convention, not of a font's weight.
        storedInset = QSizeF(std::clamp(median(insetX), 0.0, storedUnitsPerTexel), std::clamp(median(insetY), 0.0, storedUnitsPerTexel));
    }

    double texel(double emUnits) const { return storedUnitsPerTexel > 0 ? storedUnitsPerTexel : emUnits / TexelsPerEm; }
    double margin() const { return storedMargin > 0 ? storedMargin : blur.active() ? blur.margin : kBaseMargin; }

    // A free cell of w × h texels: the page and its top-left corner. The free room of the stored
    // page goes first, so that a string of stored and made glyphs is one draw.
    int place(int w, int h, QPoint *at)
    {
        for (int i = 0; i < pages.size(); ++i)
            if (pages[i].place(w, h, at))
                return i;
        PageData page;
        page.image = QImage(PageSize, PageSize, QImage::Format_RGBA8888);
        page.image.fill(qRgba(255, 255, 255, 0));
        page.id = g_pageIds++;
        page.revision = page.base = 1;
        page.place(w, h, at);
        pages.append(std::move(page));
        return int(pages.size()) - 1;
    }

    std::optional<TextureGlyph> generate(const std::shared_ptr<Font> &font, quint32 index, double emUnits)
    {
        const GlyphInfo info = font->glyph(index);
        if (!info.hasOutline)
            return std::nullopt;
        const double s = emUnits / font->unitsPerEm(), upt = texel(emUnits), m = margin();
        // An Outline variant's ink is the ring, `outline` wider than the glyph on every side (TE§5.4).
        const double inkW = (info.xMax - info.xMin) * s + 2 * outline, inkH = (info.yMax - info.yMin) * s + 2 * outline;
        const auto cell = [&](double ink) { return std::max(kCell, int(std::ceil((ink + 2 * m) / upt / kCell)) * kCell); };
        const int w = cell(inkW), h = cell(inkH);
        if (w > PageSize || h > PageSize)
            return std::nullopt;
        // The ink centred in its cell.
        const double left = info.xMin * s - outline - (w * upt - inkW) / 2, top = info.yMax * s + outline + (h * upt - inkH) / 2;
        const QByteArray coverage = rasterizeGlyph(*font, index, emUnits, left, top, QSizeF(upt, upt), QSize(w, h), blur,
                                                   outline > 0 ? QSizeF() : storedInset, outline);
        return put(coverage, w, h, left, top, upt);
    }

    // A cell of `coverage` (w × h texels, a texel `upt` scene units, its top-left corner at
    // (left, top)) into a page, and its quad.
    TextureGlyph put(const QByteArray &coverage, int w, int h, double left, double top, double upt)
    {
        QPoint at;
        const int pi = place(w, h, &at);
        PageData &page = pages[pi];
        QImage pixels(w, h, QImage::Format_RGBA8888);
        for (int y = 0; y < h; ++y) {
            uchar *dst = page.image.scanLine(at.y() + y) + 4 * at.x(), *own = pixels.scanLine(y);
            const char *src = coverage.constData() + qsizetype(y) * w;
            for (int x = 0; x < w; ++x) {
                dst[4 * x + 3] = uchar(src[x]);
                own[4 * x] = own[4 * x + 1] = own[4 * x + 2] = 255;
                own[4 * x + 3] = uchar(src[x]);
            }
        }
        ++page.revision;
        page.changed.append(QRect(at, QSize(w, h)));
        page.cells.append(pixels);
        if (page.changed.size() > kLogLength) {
            page.changed.removeFirst();
            page.cells.removeFirst();
            ++page.base;
        }
        publish(pi);
        TextureGlyph g;
        g.page = pi;
        const float x0 = float(left), x1 = float(left + w * upt), y1 = float(top), y0 = float(top - h * upt);
        const float u0 = float(at.x()) / PageSize, u1 = float(at.x() + w) / PageSize;
        const float v0 = float(at.y()) / PageSize, v1 = float(at.y() + h) / PageSize;
        g.position = {{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}};
        g.uv = {{{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}}};
        return g;
    }
};

TextureFont::TextureFont(std::function<std::shared_ptr<const codec::ClassicFontData>()> stored,
                         std::shared_ptr<const QHash<quint32, quint32>> storedIndex)
    : d(std::make_shared<Private>())
{
    d->self = d;
    d->loader = std::move(stored);
    d->storedIndex = std::move(storedIndex);
}

TextureFont::~TextureFont() = default;

std::optional<TextureGlyph> TextureFont::glyph(char32_t code, const std::shared_ptr<Font> &font, const std::shared_ptr<Font> &fallback,
                                               double emUnits)
{
    QMutexLocker lock(&d->mutex);
    d->load();
    std::shared_ptr<Font> shape = font;
    quint32 index = font ? font->glyphIndex(code) : 0;
    if (!d->stored.isEmpty()) {
        // The stored glyphs are keyed by the base font's glyph index.
        const quint32 si = d->storedIndex ? d->storedIndex->value(quint32(code), 0) : index;
        if (si)
            if (auto it = d->stored.constFind(si); it != d->stored.cend())
                return *it;
    }
    if (!index && code > 0x20 && fallback) {
        shape = fallback;
        index = fallback->glyphIndex(code);
    }
    if (!shape || !index)
        return std::nullopt;
    const Private::Key key{shape.get(), index};
    if (auto it = d->generated.constFind(key); it != d->generated.cend())
        return *it;
    if (!d->keep.contains(shape))
        d->keep.append(shape);
    QElapsedTimer timer;
    timer.start();
    const auto g = d->generate(shape, index, emUnits);
    d->generationNs += timer.nsecsElapsed();
    d->generated.insert(key, g);
    return g;
}

double TextureFont::outlineWidth()
{
    QMutexLocker lock(&d->mutex);
    d->load();
    return d->outline;
}

bool TextureFont::storedMesh(char32_t code, const std::shared_ptr<Font> &font, int level, codec::ClassicFontMesh *out)
{
    QMutexLocker lock(&d->mutex);
    d->load();
    if (d->storedMeshes.isEmpty() || level < 1 || level > 6)
        return false;
    const quint32 si = d->storedIndex ? d->storedIndex->value(quint32(code), 0) : font ? font->glyphIndex(code) : 0;
    const auto it = si ? d->storedMeshes.constFind(si) : d->storedMeshes.cend();
    if (it == d->storedMeshes.cend() || (*it)[size_t(level - 1)].empty())
        return false;
    *out = (*it)[size_t(level - 1)];
    return true;
}

std::optional<TextureGlyph> TextureFont::underlineStrip(double emUnits, double thickness, double *inkLength)
{
    QMutexLocker lock(&d->mutex);
    d->load();
    if (!d->strip && thickness > 0 && emUnits > 0) {
        // As the stored strips are (AD§5.4.1): a cell of 80 × 16 texels for a quad of one em and
        // a quarter by four thicknesses; the bar is one em by one thickness in its middle.
        constexpr int w = 80, h = 16;
        std::vector<float> px(size_t(w) * h, 0.0f);
        for (int y = 6; y < 10; ++y)
            for (int x = 8; x < w - 8; ++x)
                px[size_t(y * w + x)] = 1.0f;
        if (d->blur.active())
            gaussian(px, w, h, d->blur.sigma);
        QByteArray coverage(w * h, '\0');
        for (size_t i = 0; i < px.size(); ++i) {
            double v = std::clamp(double(px[i]), 0.0, 1.0);
            if (d->blur.active())
                v = d->blur.gain * std::pow(v, d->blur.gamma);
            coverage[qsizetype(i)] = char(uchar(std::lround(std::clamp(v, 0.0, 1.0) * 255)));
        }
        QPoint at;
        const int pi = d->place(w, h, &at);
        // The cell is not square in scene units: put() by hand.
        Private::PageData &page = d->pages[pi];
        QImage pixels(w, h, QImage::Format_RGBA8888);
        for (int y = 0; y < h; ++y) {
            uchar *dst = page.image.scanLine(at.y() + y) + 4 * at.x(), *own = pixels.scanLine(y);
            for (int x = 0; x < w; ++x) {
                const uchar c = uchar(coverage[qsizetype(y) * w + x]);
                dst[4 * x + 3] = c;
                own[4 * x] = own[4 * x + 1] = own[4 * x + 2] = 255;
                own[4 * x + 3] = c;
            }
        }
        ++page.revision;
        page.changed.append(QRect(at, QSize(w, h)));
        page.cells.append(pixels);
        if (page.changed.size() > kLogLength) {
            page.changed.removeFirst();
            page.cells.removeFirst();
            ++page.base;
        }
        d->publish(pi);
        TextureGlyph g;
        g.page = pi;
        const float x0 = float(-emUnits / 8), x1 = float(emUnits + emUnits / 8), y0 = float(-2 * thickness), y1 = float(2 * thickness);
        const float u0 = float(at.x()) / PageSize, u1 = float(at.x() + w) / PageSize;
        const float v0 = float(at.y()) / PageSize, v1 = float(at.y() + h) / PageSize;
        g.position = {{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}};
        g.uv = {{{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}}};
        d->strip = g;
        d->stripInk = emUnits;
    }
    if (d->strip && inkLength)
        *inkLength = d->stripInk;
    return d->strip;
}

std::shared_ptr<const TextureStream> TextureFont::page(int index) const
{
    QMutexLocker lock(&d->mutex);
    if (index < 0 || index >= d->pages.size())
        return nullptr;
    return d->pages[index].stream;
}

QImage TextureFont::pageImage(int index) const
{
    QMutexLocker lock(&d->mutex);
    return index < 0 || index >= d->pages.size() ? QImage() : d->pages[index].image.copy();
}

int TextureFont::pageCount() const
{
    QMutexLocker lock(&d->mutex);
    return int(d->pages.size());
}

std::optional<std::array<float, 4>> TextureFont::storedBox()
{
    QMutexLocker lock(&d->mutex);
    d->load();
    return d->storedBox;
}

bool TextureFont::hasStoredAtlas()
{
    QMutexLocker lock(&d->mutex);
    d->load();
    return !d->stored.isEmpty();
}

double TextureFont::unitsPerTexel(double emUnits)
{
    QMutexLocker lock(&d->mutex);
    d->load();
    return d->texel(emUnits);
}

QSizeF TextureFont::storedInset()
{
    QMutexLocker lock(&d->mutex);
    d->load();
    return d->storedInset;
}

GlyphBlur TextureFont::blur()
{
    QMutexLocker lock(&d->mutex);
    d->load();
    return d->blur;
}

double TextureFont::generationMs() const
{
    QMutexLocker lock(&d->mutex);
    return double(d->generationNs) / 1e6;
}

int TextureFont::generatedGlyphs() const
{
    QMutexLocker lock(&d->mutex);
    int n = 0;
    for (const auto &g : d->generated)
        n += g ? 1 : 0;
    return n;
}

} // namespace obc::render
