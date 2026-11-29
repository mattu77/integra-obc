// A Position path animation of the evaluated scene (specs/plugins/b4e.md PB4E§11; SCEN v4,
// SKA§17): the path points, the value keys (time in seconds, percent along the path) and the
// spline. v(t) interpolates the keys with the default ease (a cubic Bézier with flat value
// handles and time handles at 0.3 / 0.7 of each key interval [V within 0.03 %]); the position is
// the point at arc-length fraction v / 100 of the spline (linear or Catmull-Rom through the points,
// [V] for linear, [I] for the smooth levels, PB4E-Q1). The same model is the PathFinder kit's
// (plugins/common/containerfx); tst_plugin_b4e checks both against the vectors.
#pragma once

#include "RenderMath.h"

#include <vector>

namespace obc::render {

struct PathAnimation {
    std::vector<Vec3d> points;
    std::vector<std::pair<double, double>> keys; // (time, percent), times increasing
    bool smooth = true;                          // Catmull-Rom; false: the polyline

    // Builds the arc-length table (call after filling points / smooth).
    void prepare();
    double value(double t) const;          // percent at time t (clamped to the first / last key)
    Vec3d pointAt(double fraction) const;  // the point at an arc-length fraction 0 … 1 (clamped)
    Vec3d at(double t) const { return pointAt(value(t) / 100.0); }

private:
    std::vector<Vec3d> m_samples; // the spline sampled densely
    std::vector<double> m_cum;    // arc length at each sample
};

} // namespace obc::render
