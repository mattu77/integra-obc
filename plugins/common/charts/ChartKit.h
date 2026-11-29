// The common data pipeline and mesh pieces of the VisualDataTools charts (specs/plugins/b4m.md
// PB4M§3, §15): the data string parsed with its delimiter and number format, the per-axis Fit /
// AutoScale, the horizontal alignment, and the prisms / ribbons / fans the charts are built from.
// No Qt.
#pragma once

#include <GeomKit.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace obc::charts {

using obc::geomkit::MeshOut;
using obc::geomkit::Pt;

// The data string (PB4M§3 [V]): split at `delim` (`,` when empty), surrounding blanks ignored, an
// empty item is a slot with the value 0; a string without any number (`""`, `abc`) has no data.
// `custom` (NumberFormat Custom): `decimal` (DecimalPoint, at most 2 characters) is the decimal
// separator. System Locale reads `.` (OBC decision [I], PB4M-Q3: the engine host's Polish locale
// truncated `1.5` to 1). An item that is not a number counts 0 [I].
std::vector<double> parseData(std::string_view text, std::string_view delim, bool custom, std::string_view decimal);

// One axis' Fit block (PB4M§3 [V]): without `fit` the values are unchanged; `fit`: v·scale + offset;
// `fit` + `autoScale`: start + (v − lo)/(hi − lo)·(stop − start) with lo = min(0, min v), hi =
// max(0, max v), or the actual limits with `detect`. `FitSize` Current = Total for static data [V];
// `LimitThreshold` is not used (not probed).
struct Fit {
    bool fit = false;
    double scale = 1, offset = 0;
    bool autoScale = false, detect = false;
    double start = 0, stop = 100;
};
std::vector<double> applyFit(std::vector<double> v, const Fit &f);

// The x shift of HAlignment Left / Center / Right over a chart of total width `total` (0, −T/2, −T).
double alignShift(int alignment, double total);

// The minimum / maximum of the values (0 / 0 without data): the render-written DataMin / DataMax.
std::pair<double, double> limits(const std::vector<double> &v);

// --- mesh pieces -------------------------------------------------------------------------------

using Rgba = std::array<float, 4>;

// An axis-aligned box (6 quads as strips; without the two x faces when !sides) with an optional
// vertex colour.
void box(MeshOut &m, double x0, double x1, double y0, double y1, double z0, double z1, const Rgba *color = nullptr, bool sides = true);
// A prism: the convex outline (counter-clockwise in xy) between z0 and z1 (caps as fans, sides as a
// strip); z0 == z1 draws the front cap only.
void prism(MeshOut &m, const std::vector<Pt> &outline, double z0, double z1, const Rgba *color = nullptr);
// The region between y = 0 and the polyline (x ascending) as one strip per sign run (split at the
// zero crossings), extruded to z1 when z1 != 0 (front at z1, back at 0).
void area(MeshOut &m, const std::vector<Pt> &line, double z1);
// PB4N§2: the band between the polylines `lower` and `upper` (the same x values, ascending) as one
// strip in the z = 0 plane (a stacked area chart).
void band(MeshOut &m, const std::vector<Pt> &lower, const std::vector<Pt> &upper);
// A ribbon of thickness `width` along the polyline: one quad per segment, perpendicular ends; the
// inner joins offset by width/2 along the averaged normal (`miter`: by width/2 / cos, the constant
// thickness join); extruded toward +z by `depth` (front at z = depth).
void ribbon(MeshOut &m, const std::vector<Pt> &line, double width, bool miter, double depth);

// Catmull-Rom through the points (x stays monotone for monotone input), `segments` pieces per span.
std::vector<Pt> spline(const std::vector<Pt> &points, int segments);
// The part of the polyline with x in [x0, x1] (end points interpolated).
std::vector<Pt> clipX(const std::vector<Pt> &line, double x0, double x1);

} // namespace obc::charts

namespace obc::charts {

// The parameter indices of one Fit block (Data<A>Fit … Data<A>Stop).
struct FitIndex {
    uint32_t fit, scale, offset, autoScale, detect, start, stop;
};
inline Fit fitOf(const obc::Params &p, const FitIndex &i)
{
    Fit f;
    f.fit = p.b(i.fit);
    f.scale = p.f(i.scale);
    f.offset = p.f(i.offset);
    f.autoScale = p.b(i.autoScale);
    f.detect = p.b(i.detect);
    f.start = p.f(i.start);
    f.stop = p.f(i.stop);
    return f;
}

// The (x, y) points of a Line / Area / Scatter chart (PB4M§5, §6, §10 [V]): y = DataY after its
// Fit; x = DataX (when `specify` and DataX has values; missing y = 0) or i·length / (n − 1) (i·length
// with `perItem`), then the X Fit.
struct XY {
    std::vector<double> rawY;
    std::vector<Pt> points;
};
inline XY xyPoints(const obc::Params &p, uint32_t dataX, uint32_t dataY, uint32_t delim, uint32_t numberFormat, uint32_t decimal, bool specify,
                   const FitIndex &fx, const FitIndex &fy, double length, bool perItem)
{
    XY r;
    const bool custom = p.i(numberFormat) == 1;
    r.rawY = parseData(p.str(dataY), p.str(delim), custom, p.str(decimal));
    std::vector<double> xs = specify ? parseData(p.str(dataX), p.str(delim), custom, p.str(decimal)) : std::vector<double>{};
    const std::vector<double> y = applyFit(r.rawY, fitOf(p, fy));
    const size_t n = xs.empty() ? y.size() : xs.size();
    if (xs.empty())
        for (size_t i = 0; i < n; ++i)
            xs.push_back(perItem ? double(i) * length : n > 1 ? double(i) * length / double(n - 1) : 0.0);
    xs = applyFit(xs, fitOf(p, fx));
    for (size_t i = 0; i < n; ++i)
        r.points.push_back({xs[i], i < y.size() ? y[i] : 0.0});
    return r;
}

// The x window of Start a / Stop b (PB4M§5, §6 [V]): Selection Relative — percent of the x range,
// Absolute — x units from the first point, ID — from point a to point b (interpolated).
inline std::pair<double, double> progressWindow(const std::vector<Pt> &pts, int selection, double a, double b)
{
    if (pts.empty())
        return {0, 0};
    const double x0 = pts.front().x, x1 = pts.back().x, T = x1 - x0;
    auto atId = [&](double k) {
        k = std::clamp(k, 0.0, double(pts.size() - 1));
        const size_t i = size_t(std::floor(k));
        if (i + 1 >= pts.size())
            return pts.back().x;
        return pts[i].x + (k - double(i)) * (pts[i + 1].x - pts[i].x);
    };
    switch (selection) {
    case 1: return {x0 + a, x0 + b};
    case 2: return {atId(a), atId(b)};
    default: return {x0 + a / 100 * T, x0 + b / 100 * T};
    }
}

} // namespace obc::charts

namespace obc::charts {

// --- stacked charts (specs/plugins/b4n.md PB4N§2) ---------------------------------------------------

// The values of a chart of one class from its parameter block: the raw parsed data (`fitted` false) or
// after the chart's own Fit (true); Y for Line / Area.
using ValuesFn = std::vector<double> (*)(const obc::Params &p, bool fitted);

// A chart managed by a stack manager on its parent container (`manager` = BarStackMgr /
// AreaStackMgr / LineStackMgr): the stacking siblings are the parent's children carrying the same
// chart class (`chart`), in tree order; the last is the bottom. base(j) = Σ of the fitted values of
// the siblings after this one at data index j (a shorter sibling counts 0) [V]; cumMin / cumMax = the
// minimum / maximum of the raw cumulative values over this chart's own items (the stored DataMin /
// DataMax, PB4N§2 [V]).
struct Stack {
    bool managed = false;
    std::vector<double> base;
    double cumMin = 0, cumMax = 0;
};
Stack stackOf(const obc::Context &ctx, OBCNode self, std::string_view manager, std::string_view chart, ValuesFn values);
// The stacking siblings of a managed chart (self included), tree order; empty when not managed.
std::vector<OBCNode> stackSiblings(const obc::Context &ctx, OBCNode self, std::string_view manager, std::string_view chart);
// After a change of one stacked chart: every sibling's cumulative DataMin / DataMax written (a lower
// chart's data moves the ones above it; their meshes are rebuilt by that write).
void restack(const obc::Context &ctx, OBCNode self, std::string_view manager, std::string_view chart, ValuesFn values);

} // namespace obc::charts
