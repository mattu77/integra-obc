#include "SharpText.h"

#include "Font.h"
#include "TextGeometry.h"

#include <QMutexLocker>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace obc::render {

namespace {

struct Curve {
    double x1, y1, x2, y2, x3, y3;
    double minX() const { return std::min({x1, x2, x3}); }
    double maxX() const { return std::max({x1, x2, x3}); }
    double minY() const { return std::min({y1, y2, y3}); }
    double maxY() const { return std::max({y1, y2, y3}); }
};

// A cubic as quadratic pieces: the quadratic whose control point is the mean of the two the
// cubic's ends suggest is within √3 / 36 · |p3 − 3 p2 + 3 p1 − p0| of it; halved until that
// is under `tolerance`. A cubic that is a raised quadratic (a TrueType curve through
// QPainterPath) comes back as that one quadratic.
void addCubic(QList<Curve> &out, QPointF p0, QPointF p1, QPointF p2, QPointF p3, double tolerance, int depth = 0)
{
    const QPointF d = p3 - 3 * p2 + 3 * p1 - p0;
    const double error = std::sqrt(3.0) / 36 * std::hypot(d.x(), d.y());
    if (error <= tolerance || depth >= 8) {
        const QPointF c = ((3 * p1 - p0) / 2 + (3 * p2 - p3) / 2) / 2;
        out.append({p0.x(), p0.y(), c.x(), c.y(), p3.x(), p3.y()});
        return;
    }
    const QPointF a = (p0 + p1) / 2, b = (p1 + p2) / 2, c = (p2 + p3) / 2;
    const QPointF ab = (a + b) / 2, bc = (b + c) / 2, mid = (ab + bc) / 2;
    addCubic(out, p0, a, ab, mid, tolerance, depth + 1);
    addCubic(out, mid, bc, c, p3, tolerance, depth + 1);
}

// The outline (font units, closed subpaths) as quadratic curves in em units.
QList<Curve> curvesOf(const QPainterPath &path, double upem)
{
    QList<Curve> out;
    const double k = 1 / upem;
    QPointF pen, start;
    const auto line = [&](QPointF a, QPointF b) {
        if (a != b)
            out.append({a.x(), a.y(), (a.x() + b.x()) / 2, (a.y() + b.y()) / 2, b.x(), b.y()});
    };
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element e = path.elementAt(i);
        const QPointF p(e.x * k, e.y * k);
        switch (e.type) {
        case QPainterPath::MoveToElement:
            line(pen, start); // an open subpath is closed
            pen = start = p;
            break;
        case QPainterPath::LineToElement:
            line(pen, p);
            pen = p;
            break;
        case QPainterPath::CurveToElement:
            if (i + 2 < path.elementCount()) {
                const QPainterPath::Element e2 = path.elementAt(i + 1), e3 = path.elementAt(i + 2);
                const QPointF c2(e2.x * k, e2.y * k), end(e3.x * k, e3.y * k);
                addCubic(out, pen, p, c2, end, 1.0 / 50000);
                pen = end;
                i += 2;
            }
            break;
        default:
            break;
        }
    }
    line(pen, start);
    return out;
}

// The root classes of a curve against the ray from the pixel (Lengyel 2017, §3): bit 0 the
// root t1 counts, bit 1 the root t2; from the signs of the three ordinates.
inline int rootCode(double y1, double y2, double y3)
{
    const int shift = (y1 > 0 ? 2 : 0) + (y2 > 0 ? 4 : 0) + (y3 > 0 ? 8 : 0);
    return (0x2E74 >> shift) & 3;
}

inline float clamp01(float v)
{
    return std::clamp(v, 0.0f, 1.0f);
}

} // namespace

SharpGlyphs::SharpGlyphs()
{
    m_data.assign(4, 0.0f); // texel 0: no glyph
}

SharpGlyphs &SharpGlyphs::instance()
{
    static SharpGlyphs s;
    return s;
}

qsizetype SharpGlyphs::texels() const
{
    QMutexLocker lock(&m_mutex);
    return qsizetype(m_data.size() / 4);
}

int SharpGlyphs::glyphCount() const
{
    QMutexLocker lock(&m_mutex);
    return m_glyphs;
}

QByteArray SharpGlyphs::rows(int first, int count) const
{
    QByteArray out(qsizetype(count) * Width * 16, '\0');
    QMutexLocker lock(&m_mutex);
    const size_t from = size_t(first) * Width * 4;
    if (from < m_data.size())
        std::memcpy(out.data(), m_data.data() + from, std::min(size_t(out.size()), (m_data.size() - from) * sizeof(float)));
    return out;
}

quint32 SharpGlyphs::glyph(const Font &font, quint32 index, bool *full)
{
    if (full)
        *full = false;
    quint64 key = 0;
    {
        QMutexLocker lock(&m_mutex);
        quint32 &id = m_fontIds[&font]; // fonts live as long as the process (Font's registry)
        if (!id)
            id = ++m_nextId;
        key = quint64(id) << 32 | index;
        if (const auto it = m_locations.constFind(key); it != m_locations.cend())
            return *it;
    }
    // Outside the lock: the outline and its bands.
    return record(key, curvesOf(font.outline(index), font.unitsPerEm()), full);
}

quint32 SharpGlyphs::boldGlyph(const Font &font, quint32 index, double boldX, double boldY, bool *full)
{
    if (boldX == 0 && boldY == 0)
        return glyph(font, index, full);
    if (full)
        *full = false;
    quint64 key = 0;
    {
        const Font *f = &font;
        QByteArray variant(sizeof(f) + 2 * sizeof(double), '\0');
        std::memcpy(variant.data(), &f, sizeof(f));
        std::memcpy(variant.data() + sizeof(f), &boldX, sizeof(double));
        std::memcpy(variant.data() + sizeof(f) + sizeof(double), &boldY, sizeof(double));
        QMutexLocker lock(&m_mutex);
        quint32 &id = m_boldIds[variant];
        if (!id)
            id = ++m_nextId;
        key = quint64(id) << 32 | index;
        if (const auto it = m_locations.constFind(key); it != m_locations.cend())
            return *it;
    }
    return record(key, curvesOf(font.boldOutline(index, boldX, boldY), font.unitsPerEm()), full);
}

std::array<float, 4> SharpGlyphs::box(quint32 location) const
{
    QMutexLocker lock(&m_mutex);
    const size_t at = size_t(location) * 4;
    if (!location || at + 4 > m_data.size())
        return {0, 0, 0, 0};
    return {m_data[at], m_data[at + 1], m_data[at + 2], m_data[at + 3]};
}

quint32 SharpGlyphs::unitSquare(bool *full)
{
    if (full)
        *full = false;
    const quint64 key = 1; // font id 0 is no font's
    {
        QMutexLocker lock(&m_mutex);
        if (const auto it = m_locations.constFind(key); it != m_locations.cend())
            return *it;
    }
    QPainterPath square;
    square.addRect(0, 0, 1, 1);
    return record(key, curvesOf(square, 1), full);
}

// The record of an outline's curves, stored under `key`.
template <typename Curves> quint32 SharpGlyphs::record(quint64 key, const Curves &curves, bool *full)
{
    std::vector<float> record;
    if (!curves.isEmpty()) {
        double x0 = curves[0].x1, x1 = x0, y0 = curves[0].y1, y1 = y0;
        for (const Curve &c : curves) {
            x0 = std::min(x0, c.minX());
            x1 = std::max(x1, c.maxX());
            y0 = std::min(y0, c.minY());
            y1 = std::max(y1, c.maxY());
        }
        const int bandsH = std::clamp(int(std::ceil(curves.size() / 4.0)), 1, 16), bandsV = bandsH;
        const auto texel = [&](double a, double b, double c, double d) {
            record.insert(record.end(), {float(a), float(b), float(c), float(d)});
        };
        texel(x0, y0, x1, y1);
        texel(bandsH, bandsV, 0, 0);
        const size_t table = record.size();
        record.resize(record.size() + size_t(bandsH + bandsV) * 4, 0.0f);
        for (int axis = 0; axis < 2; ++axis) {
            const int bands = axis == 0 ? bandsH : bandsV;
            const double lo = axis == 0 ? y0 : x0, hi = axis == 0 ? y1 : x1;
            const double slice = (hi - lo) / bands, slack = (hi - lo) * 1e-4 + 1e-7;
            for (int b = 0; b < bands; ++b) {
                const double from = lo + b * slice - slack, to = lo + (b + 1) * slice + slack;
                QList<const Curve *> list;
                for (const Curve &c : curves) {
                    const double cMin = axis == 0 ? c.minY() : c.minX(), cMax = axis == 0 ? c.maxY() : c.maxX();
                    if (cMax < from || cMin > to)
                        continue;
                    // A line along the ray never crosses it.
                    if (axis == 0 ? (c.y1 == c.y2 && c.y2 == c.y3) : (c.x1 == c.x2 && c.x2 == c.x3))
                        continue;
                    list.append(&c);
                }
                std::stable_sort(list.begin(), list.end(), [axis](const Curve *a, const Curve *c) {
                    return axis == 0 ? a->maxX() > c->maxX() : a->maxY() > c->maxY();
                });
                const size_t entry = table + size_t((axis == 0 ? 0 : bandsH) + b) * 4;
                record[entry] = float(record.size() / 4);
                record[entry + 1] = float(list.size());
                for (const Curve *c : std::as_const(list)) {
                    texel(c->x1, c->y1, c->x2, c->y2);
                    texel(c->x3, c->y3, 0, 0);
                }
            }
        }
    }
    QMutexLocker lock(&m_mutex);
    if (const auto it = m_locations.constFind(key); it != m_locations.cend())
        return *it; // another thread made it meanwhile
    if (record.empty()) {
        m_locations.insert(key, 0);
        return 0;
    }
    if (m_data.size() + record.size() > size_t(Width) * MaxRows * 4) {
        if (full)
            *full = true;
        return 0;
    }
    const quint32 location = quint32(m_data.size() / 4);
    m_data.insert(m_data.end(), record.begin(), record.end());
    m_locations.insert(key, location);
    if (key >> 32)
        ++m_glyphs;
    return location;
}

namespace {

struct RayResult {
    float coverage = 0, weight = 0;
};

// sharpRay() of shaders/scene.frag: one ray along x (`vertical` false) or y through `o` (the
// middle of the pixel's chord on the ray; given as along, across), the curves of one band,
// `scale` = 1 / the chord's length.
RayResult castRay(const float *L, int band, float oAlong, float oAcross, float scale, bool vertical)
{
    const float *entry = L + size_t(2 + band) * 4;
    const float *c = L + size_t(entry[0] + 0.5f) * 4;
    const int count = int(entry[1] + 0.5f);
    RayResult r;
    for (int i = 0; i < count; ++i, c += 8) {
        const float q1x = vertical ? c[1] : c[0], q1y = vertical ? c[0] : c[1];
        const float q2x = vertical ? c[3] : c[2], q2y = vertical ? c[2] : c[3];
        const float q3x = vertical ? c[5] : c[4], q3y = vertical ? c[4] : c[5];
        const float x1 = q1x - oAlong, y1 = q1y - oAcross, x2 = q2x - oAlong, y2 = q2y - oAcross, x3 = q3x - oAlong, y3 = q3y - oAcross;
        if (std::max({x1, x2, x3}) * scale < -0.5f)
            break;
        const int code = rootCode(y1, y2, y3);
        if (!code)
            continue;
        const float ax = q1x - 2 * q2x + q3x, ay = q1y - 2 * q2y + q3y;
        const float bx = q1x - q2x, by = q1y - q2y;
        float t1, t2;
        if (std::abs(ay) < 1.0f / 65536) {
            t1 = t2 = y1 * 0.5f / by;
        } else {
            const float d = std::sqrt(std::max(by * by - ay * y1, 0.0f)), ra = 1 / ay;
            t1 = (by - d) * ra;
            t2 = (by + d) * ra;
        }
        const float r1 = ((ax * t1 - bx * 2) * t1 + x1) * scale, r2 = ((ax * t2 - bx * 2) * t2 + x1) * scale;
        if (code & 1) {
            r.coverage += clamp01(r1 + 0.5f);
            r.weight = std::max(r.weight, clamp01(1 - std::abs(r1) * 2));
        }
        if (code > 1) {
            r.coverage -= clamp01(r2 + 0.5f);
            r.weight = std::max(r.weight, clamp01(1 - std::abs(r2) * 2));
        }
    }
    if (vertical)
        r.coverage = -r.coverage; // seen along y the outline turns the other way
    return r;
}

// sharpChord() of shaders/scene.frag: the pixel is the parallelogram of a (one pixel step in
// x) and b (one in y) about its centre, here as (along, across) the ray's axis. The ray
// `across` from the centre meets it in a chord: its middle along the axis and its length
// (0: the ray misses the pixel).
void chord(float aAlong, float aAcross, float bAlong, float bAcross, float across, float *middle, float *length)
{
    // The points u·a + v·b, |u|, |v| ≤ ½, with u·aAcross + v·bAcross = across: u = u0 + t·bAcross,
    // v = v0 − t·aAcross.
    const float n = std::max(aAcross * aAcross + bAcross * bAcross, 1e-30f);
    const float u0 = across * aAcross / n, v0 = across * bAcross / n;
    float t0 = -1e30f, t1 = 1e30f;
    if (std::abs(bAcross) > 1e-30f) {
        const float lo = (-0.5f - u0) / bAcross, hi = (0.5f - u0) / bAcross;
        t0 = std::max(t0, std::min(lo, hi));
        t1 = std::min(t1, std::max(lo, hi));
    } else if (std::abs(u0) > 0.5f) {
        t1 = t0;
    }
    if (std::abs(aAcross) > 1e-30f) {
        const float lo = (-0.5f - v0) / -aAcross, hi = (0.5f - v0) / -aAcross;
        t0 = std::max(t0, std::min(lo, hi));
        t1 = std::min(t1, std::max(lo, hi));
    } else if (std::abs(v0) > 0.5f) {
        t1 = t0;
    }
    const float det = bAcross * aAlong - aAcross * bAlong; // d(along) / dt
    const float base = u0 * aAlong + v0 * bAlong;
    *length = t1 > t0 ? std::abs(det) * (t1 - t0) : 0.0f;
    *middle = base + det * (t0 + t1) * 0.5f;
}

} // namespace

// The fragment shader's sharpCoverage() (shaders/scene.frag), in single precision as there.
double SharpGlyphs::coverage(quint32 location, double x, double y, double ax, double ay, double bx, double by) const
{
    QMutexLocker lock(&m_mutex);
    if (!location || size_t(location + 2) * 4 > m_data.size())
        return 0;
    const float *L = m_data.data() + size_t(location) * 4;
    const int bandsH = int(L[4] + 0.5f), bandsV = int(L[5] + 0.5f);
    const float w = std::max(L[2] - L[0], 1e-9f), h = std::max(L[3] - L[1], 1e-9f);
    const float px = float(x), py = float(y);
    const float a0 = float(ax), a1 = float(ay), b0 = float(bx), b1 = float(by);
    const float extentX = std::abs(a0) + std::abs(b0), extentY = std::abs(a1) + std::abs(b1); // the pixel's size along the em axes
    float xcov = 0, xwgt = 0, xsum = 0, ycov = 0, ywgt = 0, ysum = 0;
    for (int ray = 0; ray < Rays; ++ray) {
        const float offset = (float(ray) + 0.5f) / float(Rays) - 0.5f;
        float middle = 0, length = 0;
        // A ray along x, across the pixel's height.
        chord(a0, a1, b0, b1, offset * extentY, &middle, &length);
        if (length > 0) {
            const float ry = py + offset * extentY;
            const int band = std::clamp(int(std::floor((ry - L[1]) / h * float(bandsH))), 0, bandsH - 1);
            const RayResult r = castRay(L, band, px + middle, ry, 1 / length, false);
            xcov += r.coverage * length;
            xwgt += r.weight * length;
            xsum += length;
        }
        // A ray along y, across its width.
        chord(a1, a0, b1, b0, offset * extentX, &middle, &length);
        if (length > 0) {
            const float rx = px + offset * extentX;
            const int band = std::clamp(int(std::floor((rx - L[0]) / w * float(bandsV))), 0, bandsV - 1);
            const RayResult r = castRay(L, bandsH + band, py + middle, rx, 1 / length, true);
            ycov += r.coverage * length;
            ywgt += r.weight * length;
            ysum += length;
        }
    }
    xsum = std::max(xsum, 1e-30f);
    ysum = std::max(ysum, 1e-30f);
    xcov /= xsum;
    xwgt /= xsum;
    ycov /= ysum;
    ywgt /= ysum;
    const float cov = std::max(std::abs(xcov * xwgt + ycov * ywgt) / std::max(xwgt + ywgt, 1.0f / 65536), std::min(std::abs(xcov), std::abs(ycov)));
    return clamp01(cov);
}

quint64 SharpMesh::contentKey() const
{
    quint64 k = cachedKey.load(std::memory_order_relaxed);
    if (k)
        return k;
    k = qHashBits(vertices.constData(), size_t(vertices.size()) * sizeof(SharpVertex), 0x53686172u);
    k = (k << 1) ^ quint64(vertices.size()) ^ (vertexTint ? 0x8000000000000000ull : 0);
    if (!k)
        k = 1;
    cachedKey.store(k, std::memory_order_relaxed);
    return k;
}

SharpMesh sharpQuads(const TextGeometry &text, bool *complete)
{
    SharpMesh m;
    *complete = true;
    SharpGlyphs &store = SharpGlyphs::instance();
    m.vertices.reserve(text.glyphs.size() * 4);
    m.vertexChar.reserve(text.glyphs.size() * 4);
    const double w = text.box.max[0] - text.box.min[0], h = text.box.max[1] - text.box.min[1];
    for (const TextGlyph &g : text.glyphs) {
        if (!g.font)
            continue;
        // A font effect of the glyph's face (TV§8): Bold is a record of its own, the grown
        // outline; scale, shear and offset place the quad and turn its two em axes.
        const V4FontEffect *fx = g.fx >= 0 && g.fx < text.effects.size() ? &text.effects[g.fx] : nullptr;
        const double upem = g.font->unitsPerEm();
        bool full = false;
        const quint32 location = fx && fx->bold() ? store.boldGlyph(*g.font, g.index, fx->boldX * upem, fx->boldY * upem, &full)
                                                  : store.glyph(*g.font, g.index, &full);
        if (full) {
            *complete = false;
            return {};
        }
        if (!location)
            continue;
        const GlyphInfo info = g.font->glyph(g.index);
        const double emX = upem * g.scale * g.sx, emY = upem * g.scale; // object units per em
        std::array<float, 4> box{float(info.xMin / upem), float(info.yMin / upem), float(info.xMax / upem), float(info.yMax / upem)};
        if (fx && fx->bold())
            box = store.box(location);
        // A mirroring effect turns the quad over: its corners are given in the other order, so
        // that it faces the viewer like the triangles of the Geometry method.
        const bool mirrored = fx && fx->determinant() < 0;
        for (int k = 0; k < 4; ++k) {
            const int corner = mirrored ? k ^ 1 : k;
            const bool right = corner & 1, top = corner & 2;
            SharpVertex v;
            v.emX = right ? box[2] : box[0];
            v.emY = top ? box[3] : box[1];
            double ax = v.emX, ay = v.emY; // em, after the effect
            if (fx) {
                ax = fx->scaleX * v.emX + fx->shearX * v.emY + fx->offsetX;
                ay = fx->shearY * v.emX + fx->scaleY * v.emY + fx->offsetY;
            }
            const double x = g.x + ax * emX, y = g.y + ay * emY;
            v.px = float(x);
            v.py = float(y);
            v.u = float(w > 0 ? (x - text.box.min[0]) / w : 0);
            v.v = float(h > 0 ? (y - text.box.min[1]) / h : 0);
            v.column = float(location % quint32(SharpGlyphs::Width));
            v.row = float(location / quint32(SharpGlyphs::Width));
            if (fx) {
                v.exX = float(emX * fx->scaleX);
                v.exY = float(emY * fx->shearY);
                v.eyX = float(emX * fx->shearX);
                v.eyY = float(emY * fx->scaleY);
            } else {
                v.exX = float(emX);
                v.eyY = float(emY);
            }
            v.cornerX = right ? 1 : -1;
            v.cornerY = top ? 1 : -1;
            m.vertices.append(v);
            m.vertexChar.append(g.ch);
        }
    }
    // The underline bars (TV§6): the unit square stretched over each rectangle.
    for (const TextBar &bar : text.bars) {
        bool full = false;
        const quint32 location = store.unitSquare(&full);
        if (full) {
            *complete = false;
            return {};
        }
        if (!location)
            continue;
        for (int corner = 0; corner < 4; ++corner) {
            const bool right = corner & 1, top = corner & 2;
            SharpVertex v;
            v.emX = right ? 1 : 0;
            v.emY = top ? 1 : 0;
            const double x = right ? bar.x1 : bar.x0, y = top ? bar.y1 : bar.y0;
            v.px = float(x);
            v.py = float(y);
            v.u = float(w > 0 ? (x - text.box.min[0]) / w : 0);
            v.v = float(h > 0 ? (y - text.box.min[1]) / h : 0);
            v.column = float(location % quint32(SharpGlyphs::Width));
            v.row = float(location / quint32(SharpGlyphs::Width));
            v.exX = float(bar.x1 - bar.x0);
            v.eyY = float(bar.y1 - bar.y0);
            v.cornerX = right ? 1 : -1;
            v.cornerY = top ? 1 : -1;
            m.vertices.append(v);
            m.vertexChar.append(bar.ch);
        }
    }
    return m;
}

} // namespace obc::render
