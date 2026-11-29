#include "ImageDiff.h"

#include "Shading.h"

#include <QList>

#include <algorithm>
#include <cmath>

namespace obc::render {

FrameKind frameKindForSize(const QSize &size)
{
    if (size == QSize(960, 540))
        return FrameKind::V4SnapshotHalf;
    if (size == QSize(1475, 846))
        return FrameKind::V3Window;
    return FrameKind::V4Snapshot;
}

QSize renderSizeFor(FrameKind kind)
{
    return kind == FrameKind::V3Window ? QSize(1475, 846) : QSize(1920, 1080);
}

QImage toReferenceLayout(const QImage &rendered, FrameKind kind)
{
    const QImage src = rendered.convertToFormat(QImage::Format_RGBA8888);
    if (kind != FrameKind::V4SnapshotHalf)
        return src;
    // 2 × 2 box average of all four channels (vectors/frames, manifest "downscale").
    QImage out(src.width() / 2, src.height() / 2, QImage::Format_RGBA8888);
    for (int y = 0; y < out.height(); ++y) {
        const uchar *a = src.constScanLine(2 * y), *b = src.constScanLine(2 * y + 1);
        uchar *o = out.scanLine(y);
        for (int x = 0; x < out.width(); ++x)
            for (int k = 0; k < 4; ++k) {
                const int s = a[8 * x + k] + a[8 * x + 4 + k] + b[8 * x + k] + b[8 * x + 4 + k];
                o[4 * x + k] = uchar((s + 2) / 4);
            }
    }
    return out;
}

namespace {

// Overlay masks of README §4, in the coordinates of the frame kind.
bool masked(FrameKind kind, int x, int y)
{
    const double px = x + 0.5, py = y + 0.5;
    switch (kind) {
    case FrameKind::V3Window:
        return px >= 25 && px <= 75 && py >= 770 && py <= 820; // axis gizmo
    case FrameKind::V4Snapshot:
    case FrameKind::V4SnapshotHalf: {
        const double s = kind == FrameKind::V4SnapshotHalf ? 0.5 : 1.0; // watermark corners
        const bool inX = (px >= 90 * s && px <= 440 * s) || (px >= 1480 * s && px <= 1830 * s);
        const bool inY = (py >= 55 * s && py <= 105 * s) || (py >= 975 * s && py <= 1025 * s);
        return inX && inY;
    }
    }
    return false;
}

// Pixels next to a change of id (at the id image's resolution).
QList<bool> boundaries(const QImage &ids)
{
    const int w = ids.width(), h = ids.height();
    QList<bool> b(qsizetype(w) * h, false);
    auto id = [&](int x, int y) { return ids.pixel(x, y) & 0xffffff; };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const QRgb c = id(x, y);
            if ((x + 1 < w && id(x + 1, y) != c) || (y + 1 < h && id(x, y + 1) != c)) {
                b[qsizetype(y) * w + x] = true;
                if (x + 1 < w && id(x + 1, y) != c)
                    b[qsizetype(y) * w + x + 1] = true;
                if (y + 1 < h && id(x, y + 1) != c)
                    b[qsizetype(y + 1) * w + x] = true;
            }
        }
    return b;
}

// Colour discontinuities of an image (fallback without an id image).
QList<bool> discontinuities(const QImage &img)
{
    const int w = img.width(), h = img.height();
    QList<bool> b(qsizetype(w) * h, false);
    auto differs = [&](int x0, int y0, int x1, int y1) {
        const uchar *p = img.constScanLine(y0) + 4 * x0, *q = img.constScanLine(y1) + 4 * x1;
        for (int k = 0; k < 4; ++k)
            if (std::abs(int(p[k]) - int(q[k])) > 48)
                return true;
        return false;
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (x + 1 < w && differs(x, y, x + 1, y))
                b[qsizetype(y) * w + x] = b[qsizetype(y) * w + x + 1] = true;
            if (y + 1 < h && differs(x, y, x, y + 1))
                b[qsizetype(y) * w + x] = b[qsizetype(y + 1) * w + x] = true;
        }
    return b;
}

QList<bool> dilate(const QList<bool> &in, int w, int h, int r)
{
    if (r <= 0)
        return in;
    QList<bool> tmp(in.size(), false), out(in.size(), false);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (in[qsizetype(y) * w + x])
                for (int dx = -r; dx <= r; ++dx)
                    if (x + dx >= 0 && x + dx < w)
                        tmp[qsizetype(y) * w + x + dx] = true;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (tmp[qsizetype(y) * w + x])
                for (int dy = -r; dy <= r; ++dy)
                    if (y + dy >= 0 && y + dy < h)
                        out[qsizetype(y + dy) * w + x] = true;
    return out;
}

} // namespace

QString DiffMetrics::summary() const
{
    return QStringLiteral("MAE %1/255, within 3: %2 %, within 6: %9 %, within 8: %3 %, max %4, %5 px (masked %6, edge %7) → %8")
        .arg(meanAbs, 0, 'f', 2)
        .arg(100 * within3, 0, 'f', 2)
        .arg(100 * within8, 0, 'f', 2)
        .arg(maxDiff)
        .arg(pixels)
        .arg(masked)
        .arg(edge)
        .arg(pass ? QStringLiteral("pass") : QStringLiteral("FAIL"))
        .arg(100 * within6, 0, 'f', 2);
}

DiffMetrics compareFrames(const QImage &oursIn, const QImage &refIn, const DiffOptions &o)
{
    DiffMetrics m;
    const QImage ours = oursIn.convertToFormat(QImage::Format_RGBA8888);
    const QImage ref = refIn.convertToFormat(QImage::Format_RGBA8888);
    if (ours.size() != ref.size())
        return m;
    const int w = ref.width(), h = ref.height();
    const bool v3 = o.kind == FrameKind::V3Window;
    const bool lab = o.gate == Gate::R2Lab || o.gate == Gate::R2Ibl || o.gate == Gate::R2Area;
    const int channels = v3 || lab || !refIn.hasAlphaChannel() ? 3 : 4; // V3 window captures are opaque RGB; R4X§2 compares RGB
    const int band = o.edgeBand >= 0 ? o.edgeBand : (v3 ? 2 : 1);

    // Edge bands from the id image (scaled to the reference) or from our image.
    QList<bool> edges;
    if (!o.ids.isNull()) {
        const QList<bool> b = boundaries(o.ids);
        const int fx = std::max(1, o.ids.width() / w), fy = std::max(1, o.ids.height() / h);
        edges = QList<bool>(qsizetype(w) * h, false);
        for (int y = 0; y < o.ids.height(); ++y)
            for (int x = 0; x < o.ids.width(); ++x)
                if (b[qsizetype(y) * o.ids.width() + x] && x / fx < w && y / fy < h)
                    edges[qsizetype(y / fy) * w + x / fx] = true;
        edges = dilate(edges, w, h, band - 1);
    } else {
        edges = dilate(discontinuities(ours), w, h, band - 1);
    }

    m.diff = QImage(w, h, QImage::Format_RGB888);
    double sum = 0;
    qint64 in3 = 0, in6 = 0, in8 = 0;
    for (int y = 0; y < h; ++y) {
        const uchar *a = ours.constScanLine(y), *b = ref.constScanLine(y);
        uchar *d = m.diff.scanLine(y);
        for (int x = 0; x < w; ++x) {
            if (masked(o.kind, x, y)) {
                ++m.masked;
                d[3 * x] = 0, d[3 * x + 1] = 0, d[3 * x + 2] = 96;
                continue;
            }
            if (edges[qsizetype(y) * w + x]) {
                ++m.edge;
                d[3 * x] = d[3 * x + 1] = d[3 * x + 2] = 40;
                continue;
            }
            if (lab && (b[4 * x + 3] != 255 || (!o.region.isNull() && !o.region.contains(x, y)))) {
                d[3 * x] = d[3 * x + 1] = d[3 * x + 2] = 0; // not an object pixel (R4X§3.1)
                continue;
            }
            int worst = 0;
            for (int k = 0; k < channels; ++k) {
                int diff = std::abs(int(a[4 * x + k]) - int(b[4 * x + k]));
                if (lab && b[4 * x + k] == 255 && a[4 * x + k] >= 254)
                    diff = 0; // saturated in the reference
                worst = std::max(worst, diff);
                sum += diff;
            }
            ++m.pixels;
            m.maxDiff = std::max(m.maxDiff, worst);
            in3 += worst <= 3;
            in6 += worst <= 6;
            in8 += worst <= 8;
            for (int k = 0; k < 3; ++k)
                d[3 * x + k] = uchar(std::min(255, 4 * std::abs(int(a[4 * x + k]) - int(b[4 * x + k]))));
        }
    }
    if (m.pixels > 0) {
        m.meanAbs = sum / (double(m.pixels) * channels);
        m.within3 = double(in3) / m.pixels;
        m.within6 = double(in6) / m.pixels;
        m.within8 = double(in8) / m.pixels;
    }
    // README §6.2: flat unlit ≥ 99 % within 3; lit / textured MAE ≤ 3 and ≥ 95 % within 8.
    // R4X§3.1 lab vectors: MAE ≤ 1, ≥ 99 % within 3, max ≤ 8.
    // R4X§3.1 image-based lighting: MAE ≤ 2 (4 for the r = 1 metal), ≥ 97 % within 6.
    // R4X§3.1 area lights: MAE ≤ 2, max ≤ 6.
    if (o.gate == Gate::R2Ibl)
        m.pass = m.pixels > 0 && m.meanAbs <= o.iblMeanLimit && m.within6 >= 0.97;
    else if (o.gate == Gate::R2Area)
        m.pass = m.pixels > 0 && m.meanAbs <= 2.0 && m.maxDiff <= 6;
    else if (lab)
        m.pass = m.pixels > 0 && m.meanAbs <= 1.0 && m.within3 >= 0.99 && m.maxDiff <= 8;
    else if (o.content == ContentClass::Flat)
        m.pass = m.pixels > 0 && m.within3 >= 0.99;
    else
        m.pass = m.pixels > 0 && m.meanAbs <= 3.0 && m.within8 >= 0.95;
    return m;
}

QString AoRatioMetrics::summary() const
{
    return QStringLiteral("AO ratio: mean |d| %1, SSIM %2, min ours %3 ref %4, %5 px, occluded %7 px mean |d| %8 → %6")
        .arg(meanAbs, 0, 'f', 4)
        .arg(ssim, 0, 'f', 4)
        .arg(minOurs, 0, 'f', 2)
        .arg(minRef, 0, 'f', 2)
        .arg(pixels)
        .arg(pass ? QStringLiteral("pass") : QStringLiteral("FAIL"))
        .arg(darkPixels)
        .arg(meanAbsDark, 0, 'f', 4);
}

// The mean SSIM (Wang et al. 2004; 11 × 11 Gaussian, σ 1.5, K1 0.01, K2 0.03,
// range 1) of two maps over the pixels `in`.
static double meanSsim(const QList<double> &ra, const QList<double> &rb, const QList<bool> &in, int w, int h)
{
    constexpr int R = 5;
    double g[2 * R + 1], gs = 0;
    for (int k = -R; k <= R; ++k)
        gs += g[k + R] = std::exp(-k * k / (2 * 1.5 * 1.5));
    for (double &v : g)
        v /= gs;
    auto blur = [&](const QList<double> &src) {
        QList<double> tmp(src.size()), out(src.size());
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                double a = 0;
                for (int k = -R; k <= R; ++k)
                    a += g[k + R] * src[qsizetype(y) * w + std::clamp(x + k, 0, w - 1)];
                tmp[qsizetype(y) * w + x] = a;
            }
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                double a = 0;
                for (int k = -R; k <= R; ++k)
                    a += g[k + R] * tmp[qsizetype(std::clamp(y + k, 0, h - 1)) * w + x];
                out[qsizetype(y) * w + x] = a;
            }
        return out;
    };
    QList<double> aa(ra.size()), bb(ra.size()), ab(ra.size());
    for (qsizetype i = 0; i < ra.size(); ++i)
        aa[i] = ra[i] * ra[i], bb[i] = rb[i] * rb[i], ab[i] = ra[i] * rb[i];
    const QList<double> mu1 = blur(ra), mu2 = blur(rb), s11 = blur(aa), s22 = blur(bb), s12 = blur(ab);
    constexpr double C1 = 0.01 * 0.01, C2 = 0.03 * 0.03; // range 1
    double ssim = 0;
    int n = 0;
    for (qsizetype i = 0; i < ra.size(); ++i) {
        if (!in[i])
            continue;
        const double v1 = s11[i] - mu1[i] * mu1[i], v2 = s22[i] - mu2[i] * mu2[i], c12 = s12[i] - mu1[i] * mu2[i];
        ssim += ((2 * mu1[i] * mu2[i] + C1) * (2 * c12 + C2)) / ((mu1[i] * mu1[i] + mu2[i] * mu2[i] + C1) * (v1 + v2 + C2));
        ++n;
    }
    return n > 0 ? ssim / n : 0;
}

AoRatioMetrics compareAoRatio(const QImage &oursIn, const QImage &oursOffIn, const QImage &refIn, const QImage &refOffIn,
                              const QImage &ids, FrameKind kind)
{
    AoRatioMetrics m;
    const QImage ours = oursIn.convertToFormat(QImage::Format_RGBA8888), oursOff = oursOffIn.convertToFormat(QImage::Format_RGBA8888);
    const QImage ref = refIn.convertToFormat(QImage::Format_RGBA8888), refOff = refOffIn.convertToFormat(QImage::Format_RGBA8888);
    const QSize sz = ref.size();
    if (ours.size() != sz || oursOff.size() != sz || refOff.size() != sz)
        return m;
    const int w = sz.width(), h = sz.height();
    QList<bool> edges(qsizetype(w) * h, false);
    if (!ids.isNull()) {
        const QList<bool> b = boundaries(ids);
        const int fx = std::max(1, ids.width() / w), fy = std::max(1, ids.height() / h);
        for (int y = 0; y < ids.height(); ++y)
            for (int x = 0; x < ids.width(); ++x)
                if (b[qsizetype(y) * ids.width() + x] && x / fx < w && y / fy < h)
                    edges[qsizetype(y / fy) * w + x / fx] = true;
    }
    double table[256];
    for (int i = 0; i < 256; ++i)
        table[i] = v4Decode(i / 255.0);
    auto lum = [&](const QImage &img, int x, int y) {
        const uchar *p = img.constScanLine(y) + 4 * x;
        return (table[p[0]] + table[p[1]] + table[p[2]]) / 3;
    };
    // Ratio maps; 1 outside the compared set (it does not disturb the SSIM windows).
    constexpr double MinOff = 0.005; // linear: darker off pixels give no meaningful ratio
    QList<double> ra(qsizetype(w) * h, 1.0), rb(qsizetype(w) * h, 1.0);
    QList<bool> in(qsizetype(w) * h, false);
    m.ours = QImage(w, h, QImage::Format_Grayscale8);
    m.reference = QImage(w, h, QImage::Format_Grayscale8);
    m.ours.fill(0);
    m.reference.fill(0);
    double sum = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const qsizetype i = qsizetype(y) * w + x;
            if (masked(kind, x, y) || edges[i] || ref.constScanLine(y)[4 * x + 3] != 255 || refOff.constScanLine(y)[4 * x + 3] != 255)
                continue;
            const double offA = lum(oursOff, x, y), offB = lum(refOff, x, y);
            if (offA < MinOff || offB < MinOff)
                continue;
            ra[i] = std::min(lum(ours, x, y) / offA, 1.5);
            rb[i] = std::min(lum(ref, x, y) / offB, 1.5);
            in[i] = true;
            ++m.pixels;
            sum += std::fabs(ra[i] - rb[i]);
            if (ra[i] < 0.95 || rb[i] < 0.95) {
                m.meanAbsDark += std::fabs(ra[i] - rb[i]);
                ++m.darkPixels;
            }
            m.minOurs = std::min(m.minOurs, ra[i]);
            m.minRef = std::min(m.minRef, rb[i]);
            m.ours.scanLine(y)[x] = uchar(std::lround(255 * std::clamp(ra[i], 0.0, 1.0)));
            m.reference.scanLine(y)[x] = uchar(std::lround(255 * std::clamp(rb[i], 0.0, 1.0)));
        }
    if (m.pixels == 0)
        return m;
    m.meanAbs = sum / m.pixels;
    if (m.darkPixels > 0)
        m.meanAbsDark /= m.darkPixels;
    m.ssim = meanSsim(ra, rb, in, w, h);
    m.pass = m.meanAbs <= 0.03 && m.ssim >= 0.95;
    return m;
}

QString SsrFloorMetrics::summary() const
{
    return QStringLiteral("floor %1 px: mean %2/255, SSIM %3 → %4; reflection %5 px: mean %6/255")
        .arg(pixels)
        .arg(meanAbs, 0, 'f', 2)
        .arg(ssim, 0, 'f', 4)
        .arg(pass ? QStringLiteral("pass") : QStringLiteral("FAIL"))
        .arg(reflectionPixels)
        .arg(meanAbsReflection, 0, 'f', 2);
}

SsrFloorMetrics compareSsrFloor(const QImage &oursIn, const QImage &refIn, const QImage &refBaseIn, const QImage &ids, FrameKind kind)
{
    SsrFloorMetrics m;
    const QImage ours = oursIn.convertToFormat(QImage::Format_RGBA8888), ref = refIn.convertToFormat(QImage::Format_RGBA8888);
    const QImage refBase = refBaseIn.convertToFormat(QImage::Format_RGBA8888);
    const QImage idImg = ids.convertToFormat(QImage::Format_RGBA8888);
    const QSize sz = ref.size();
    if (ours.size() != sz || refBase.size() != sz || idImg.isNull())
        return m;
    const int w = sz.width(), h = sz.height();
    const int fx = std::max(1, idImg.width() / w), fy = std::max(1, idImg.height() / h);
    // The floor: the item under the bottom centre of the frame.
    const QRgb floorId = idImg.pixel(idImg.width() / 2, idImg.height() - 1 - fy);
    QList<bool> edges(qsizetype(w) * h, false);
    const QList<bool> b = boundaries(ids);
    for (int y = 0; y < idImg.height(); ++y)
        for (int x = 0; x < idImg.width(); ++x)
            if (b[qsizetype(y) * idImg.width() + x] && x / fx < w && y / fy < h)
                edges[qsizetype(y / fy) * w + x / fx] = true;
    QList<double> ga(qsizetype(w) * h, 0.0), gb(qsizetype(w) * h, 0.0);
    QList<bool> in(qsizetype(w) * h, false);
    double sum = 0, sumRefl = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const qsizetype i = qsizetype(y) * w + x;
            const uchar *po = ours.constScanLine(y) + 4 * x, *pr = ref.constScanLine(y) + 4 * x, *pb = refBase.constScanLine(y) + 4 * x;
            ga[i] = (po[0] + po[1] + po[2]) / (3 * 255.0);
            gb[i] = (pr[0] + pr[1] + pr[2]) / (3 * 255.0);
            if (masked(kind, x, y) || edges[i] || pr[3] != 255)
                continue;
            bool floor = true;
            for (int dy = 0; dy < fy && floor; ++dy)
                for (int dx = 0; dx < fx && floor; ++dx)
                    floor = idImg.pixel(x * fx + dx, y * fy + dy) == floorId;
            if (!floor)
                continue;
            in[i] = true;
            ++m.pixels;
            double d = 0;
            int refl = 0;
            for (int k = 0; k < 3; ++k) {
                d += std::abs(int(po[k]) - int(pr[k]));
                refl = std::max(refl, std::abs(int(pr[k]) - int(pb[k])));
            }
            sum += d / 3;
            if (refl > 8) {
                ++m.reflectionPixels;
                sumRefl += d / 3;
            }
        }
    if (m.pixels == 0)
        return m;
    m.meanAbs = sum / m.pixels;
    if (m.reflectionPixels > 0)
        m.meanAbsReflection = sumRefl / m.reflectionPixels;
    m.ssim = meanSsim(ga, gb, in, w, h);
    m.pass = m.meanAbs <= 3 && m.ssim >= 0.95;
    return m;
}

} // namespace obc::render
