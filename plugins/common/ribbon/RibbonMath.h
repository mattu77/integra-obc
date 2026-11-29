// The 2DRibbon curve (specs/plugins/2dribbon.md, cited PRB§n): the natural
// cubic spline through the control points in (x, y, w) with a uniform
// parameter (PRB§3.2), the mitred polyline of Resolution 1 (PRB§3.4), the
// arc-length table both use, and the interactive falloff (PRB§8.4).
//
// Standard C++ only (no SDK, no Qt): the geometry plugin, 2DFollow and the
// editor view's control-point overlay / interactive mode (src/viewservice/
// RibbonEdit) compile this one source.
#pragma once

#include <array>
#include <vector>

namespace obc::ribbon {

constexpr int MaxPoints = 300; // nofControlPoints' range

struct RibbonPoint {
    double x = 0, y = 0, w = 50;
};

// One point of the curve: position, width (the third coordinate) and the
// derivative's x, y (not normalised; zero where the curve stands still).
struct CurveSample {
    double x = 0, y = 0, w = 0;
    double dx = 0, dy = 0;
};

// A node of the Resolution 1 polyline (PRB§3.4): its tangent and miter factor.
struct MiterNode {
    double tx = 0, ty = 0; // unit, or zero
    double m = 1;          // 1 … 5
};

class RibbonCurve
{
public:
    RibbonCurve() = default;
    // `resolution` = nofPolygons: 1 gives the polyline, anything above the
    // spline with 5·resolution chords per span in the length table.
    RibbonCurve(std::vector<RibbonPoint> points, bool closed, bool constantWidth, int resolution = 6);

    bool valid() const { return m_pts.size() >= 2; }
    bool closed() const { return m_closed; }
    bool polyline() const { return m_res == 1; }
    int resolution() const { return m_res; }
    int spans() const { return int(m_closed ? m_pts.size() : m_pts.size() - 1); }
    // The control points as given (their own widths, also with constant width).
    const std::vector<RibbonPoint> &points() const { return m_pts; }

    // At the parameter u ∈ [0, spans] (span i covers [i, i + 1]).
    CurveSample sample(int span, double u) const; // u ∈ [0, 1] within the span
    std::array<double, 2> point(double u) const;
    std::array<double, 2> tangent(double u) const; // unit; never zero (a cusp looks further along)
    double width(double u) const;

    // The arc-length table (PRB§3.2): t_0 = 0 … t_spans = T.
    double length() const { return m_len.empty() ? 0 : m_len.back(); }
    double nodeLength(int i) const { return m_len.empty() ? 0 : m_len[size_t(i < 0 ? 0 : i >= int(m_len.size()) ? int(m_len.size()) - 1 : i)]; }
    // The parameter of a length: its span, linear inside it.
    double paramAtLength(double s) const;
    double paramAtFraction(double f) const { return paramAtLength((f < 0 ? 0 : f > 1 ? 1 : f) * length()); }

    // Resolution 1: node i = 0 … spans (the copy node of a closed line included).
    MiterNode miter(int node) const;

private:
    double value(int coord, int span, double u, int derivative) const;

    std::vector<RibbonPoint> m_pts;
    bool m_closed = false, m_constantWidth = true;
    int m_res = 6;
    std::vector<std::array<double, 3>> m_p; // node values (x, y, w), the copy node included
    std::vector<std::array<double, 3>> m_d; // node derivatives
    std::vector<double> m_len;
};

// The control points laid along `curve` at equal arc-length steps (a changed
// nofControlPoints, PRB§9.2).
std::vector<RibbonPoint> redistribute(const RibbonCurve &curve, int count);

// PRB§8.4: the weight of a neighbour at the fraction f = s / R of the editing
// range (mode 0 Constant, 1 Linear, 2 Exponential); 0 outside the range.
double falloffWeight(int editingMode, double f);
// The weights of every control point for a gesture on `active` (0-based) with
// Shift held: 1 for the active point, 0 for points that do not follow (the
// ends of an open curve, points at or beyond the range R = T·editingRange/100).
std::vector<double> neighbourWeights(const RibbonCurve &curve, int active, double editingRangePercent, int editingMode);

// PRB§3.5: the progress end length, or a negative number when nothing is built.
// progressMode 0: By Length (progressLength %), 1: By Control Points (a 1-based number).
double progressEnd(const RibbonCurve &curve, int progressMode, double progressLength, double progressControlPoints);

} // namespace obc::ribbon
