// The editor side of the 2DRibbon plugin (specs/plugins/2dribbon.md, cited
// PRB§n): the control-point overlay of "Show Control Points" (PRB§7) and the
// gestures of the Interactive Mode (PRB§8), shared by the render thread (the
// overlay, from the view mirror's plugin instance) and the interpreter thread
// (the view controller, from the instance's parameters by command).
//
// Host side, keyed to the plugin's name: the plugin ABI has no draw / pointer
// hooks, and the state these need (the edited container, On Air, the Events
// mode, the active point, held keys) is the view's. The curve itself is the
// plugin's own source (plugins/common/ribbon/RibbonMath, compiled in here).
#pragma once

#include "ViewGeometry.h"

#include "ribbon/RibbonMath.h"

#include <QString>

#include <functional>
#include <vector>

namespace obc::nativeview {

// The 2DRibbon parameters the editor needs.
struct RibbonEdit {
    bool interactive = false, draw = false, render = true, slave = false;
    bool constantWidth = true, closed = false, progress = false, single = false, globe = false;
    int mode = 0, resolution = 6, pointColor = 0, editingMode = 2, progressMode = 0;
    double pointSize = 10, editingRange = 50, progressLength = 100, progressPoints = 1;
    double rho = 50.2; // GlobeRadius + ZOffset
    std::vector<ribbon::RibbonPoint> points;

    ribbon::RibbonCurve curve() const { return ribbon::RibbonCurve(points, closed, constantWidth, resolution); }
    // `number(name, fallback)`: a parameter's value (the fallback when it was never written).
    static RibbonEdit read(const std::function<double(const QString &, double)> &number);
};

// One control-point marker (PRB§7.2): a flat square of side pointSize in the container's
// space at z = 0.1 (tangent to the sphere in globe mode), corners counter-clockwise.
struct RibbonMarker {
    int point = 0; // 0-based
    std::array<render::Vec3d, 4> corners;
    QColor color;
};
// The markers drawn: none beyond the progress end; only point 1 with singlePointDispaly.
QList<RibbonMarker> ribbonMarkers(const RibbonEdit &r, int active, bool shift);
// The centre line drawn dashed while Show Spline is off (PRB§7.2): the samples k = 0 … r − 1
// of the spans 0 … n − 2, in the container's space; empty when it is not drawn.
QList<render::Vec3d> ribbonCentreLine(const RibbonEdit &r);
// The overlay of the edited ribbon (markers; the dashed centre line), in view pixels.
void ribbonOverlay(OverlayGeometry &g, const render::CameraParams &camera, QRect frame, const render::Mat4d &world, const RibbonEdit &r,
                   int active, bool shift);

namespace look {
inline const QColor ribbonLight = QColor::fromRgbF(0.8f, 0.8f, 0.8f);
inline const QColor ribbonDark = QColor::fromRgbF(0.2902f, 0.2902f, 0.2902f);
inline const QColor ribbonActive = QColor::fromRgbF(1, 1, 0);
inline const QColor ribbonActiveShift = QColor::fromRgbF(0, 1, 0);
} // namespace look

// PRB§8.3: the pointer on the container's local plane z = 0 (globe mode: longitude / latitude
// in degrees on the near side of the sphere); false when the ray misses.
bool ribbonLocalPoint(const render::CameraParams &camera, QRect frame, const render::Mat4d &world, const RibbonEdit &r, QPointF pixel,
                      double out[2]);
// The control point nearest by |dx| + |dy| (no pick radius); −1 without points.
int ribbonNearestPoint(const RibbonEdit &r, double x, double y);
// PRB§8.2, §8.4: moves the active point by (dx, dy); with `shift` its neighbours within the
// editing range by their weights; with `all` every point. Returns the points changed (0-based).
QList<int> ribbonMove(RibbonEdit &r, int active, double dx, double dy, bool shift, bool all);
// PRB§8.5: changes the width by dw: point 1's with constant width, else the active point's
// (with `shift` the neighbours' too). Returns the points changed.
QList<int> ribbonWidth(RibbonEdit &r, int active, double dw, bool shift);

} // namespace obc::nativeview
