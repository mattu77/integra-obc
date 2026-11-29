// Comparison of a rendered frame with a reference frame, with the masks and
// metrics of specs/render/README.md §4 and §6.
#pragma once

#include <QImage>
#include <QRect>
#include <QString>

namespace obc::render {

enum class FrameKind {
    V4Snapshot,     // 1920 × 1080 RGBA snapshot (premultiplied, encoded)
    V4SnapshotHalf, // the 960 × 540 2 × 2 box average of a snapshot (vectors/frames)
    V3Window,       // 1475 × 846 window capture of the scene editor (opaque RGB)
};

// Frame kind of a reference image by its size (README §5).
FrameKind frameKindForSize(const QSize &size);
// Our render size for a frame kind: V3 renders straight into the window size
// (the editor stretches the 16:9 frustum over 1475 × 846); V4 renders the
// snapshot size, halved afterwards for the vector frames.
QSize renderSizeFor(FrameKind kind);
// Brings a rendered image to the reference layout (2 × 2 box average for the half frames).
QImage toReferenceLayout(const QImage &rendered, FrameKind kind);

enum class ContentClass { Flat, LitOrTextured };

// Which pass rule applies (specs/render/README.md §6.2 for the R1 vectors;
// v4/testing.md R4X§3.1 for the R2 lab vectors).
// R2Ibl: the image-based-lighting rows of R4X§3.1 on the same object pixels
// as R2Lab (meanAbs ≤ iblMeanLimit, within6 ≥ 97 %). R2Area: the area-light
// rows (meanAbs ≤ 2, maxDiff ≤ 6).
enum class Gate { R1, R2Lab, R2Ibl, R2Area };

struct DiffOptions {
    FrameKind kind = FrameKind::V4SnapshotHalf;
    ContentClass content = ContentClass::LitOrTextured;
    int edgeBand = -1;  // pixels excluded on each side of an edge; -1: 1 (V4) or 2 (V3)
    QImage ids;         // per-item id image at render resolution (geometric edges); null: edges from `ours`
    // R2Lab (R4X§3.1): object pixels only (reference alpha 255), RGB compared,
    // a channel saturated in the reference passes when ours is ≥ 254;
    // pass = meanAbs ≤ 1, within3 ≥ 99 %, maxDiff ≤ 8. A rectangle restricts
    // the region further (null: the whole frame).
    Gate gate = Gate::R1;
    double iblMeanLimit = 2; // R2Ibl: 2, or 4 for the r = 1 metal (R2-9)
    QRect region;
};

struct DiffMetrics {
    int pixels = 0;      // compared pixels
    int masked = 0;      // overlay masks (watermark, axis gizmo)
    int edge = 0;        // edge bands
    double meanAbs = 0;  // mean absolute difference over channels, 0..255
    double within3 = 0;  // fraction of pixels whose largest channel difference is ≤ 3
    double within6 = 0;
    double within8 = 0;
    int maxDiff = 0;
    bool pass = false;   // by the content class (README §6.2)
    QImage diff;         // visualisation: |diff| × 4, masks blue, edges grey
    QString summary() const;
};

DiffMetrics compareFrames(const QImage &ours, const QImage &reference, const DiffOptions &options);

// The SSAO gate of R4X§3.1 (`ssaossr_ao*`, R2e): the AO ratio maps
// ours / ours_off and ref / ref_off (linear, of the mean over RGB) on the
// object pixels (reference alpha 255 in both, watermark and the id edge band
// out, the off frame not black); mean |Δratio| ≤ 0.03 and SSIM of the ratio
// maps (11 × 11 Gaussian, σ 1.5, K1 0.01, K2 0.03, range 1) ≥ 0.95.
struct AoRatioMetrics {
    int pixels = 0;
    double meanAbs = 0;  // mean |Δratio|
    double ssim = 0;     // mean SSIM over the compared pixels
    double minOurs = 1, minRef = 1; // smallest ratios
    double meanAbsDark = 0;         // mean |Δratio| where either ratio is < 0.95 (the occluded region)
    int darkPixels = 0;
    bool pass = false;
    QImage ours, reference; // the ratio maps (grey, ratio × 255), compared pixels only
    QString summary() const;
};
AoRatioMetrics compareAoRatio(const QImage &ours, const QImage &oursOff, const QImage &reference, const QImage &referenceOff,
                              const QImage &ids, FrameKind kind = FrameKind::V4SnapshotHalf);

// The SSR gate of README §6 (`ssaossr_ssr*`, R2f): ours against the reference
// on the floor (the item under the bottom centre of the id image; watermark,
// id edges and reference alpha < 255 out): mean |Δ| over RGB ≤ 3/255 and SSIM
// of the grey frames (as compareAoRatio, range 1) ≥ 0.95. Also measured: the
// reflection itself, the floor pixels where the reference differs from its
// frame without SSR (`refBase`) by more than 8 in a channel.
struct SsrFloorMetrics {
    int pixels = 0, reflectionPixels = 0;
    double meanAbs = 0, ssim = 0, meanAbsReflection = 0;
    bool pass = false;
    QString summary() const;
};
SsrFloorMetrics compareSsrFloor(const QImage &ours, const QImage &reference, const QImage &referenceBase, const QImage &ids,
                                FrameKind kind = FrameKind::V4SnapshotHalf);

} // namespace obc::render
