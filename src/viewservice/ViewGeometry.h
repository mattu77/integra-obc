// Pure geometry of the native Scene Editor view (specs/native/view.md, cited
// NV§n), shared by the render thread (overlays) and the GUI thread (gizmo
// hit tests, navigation): the frame placement in the view, projections of
// world points to view pixels, the transform manipulator's handles and the
// line lists of the overlays. No GPU, no widgets.
#pragma once

#include "render/Camera.h"
#include "render/Geometry.h"
#include "render/RenderMath.h"

#include <QColor>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSize>

#include <array>
#include <optional>

namespace obc::nativeview {

// NV§2 "Frame placement": V4 views show the output frame aspect-correct and
// centred (letterboxed, integer device pixels); V3 views stretch the frame
// over the whole view (RC§7, R-I7).
QRect frameRect(QSize viewPixels, QSize outputSize, bool v4);

// A world point → view device pixels (origin top-left) through the camera
// and the frame rectangle; nullopt behind a perspective camera.
std::optional<QPointF> projectToView(const render::CameraParams &camera, QRect frame, const render::Vec3d &world);
// The ray of a view pixel in world space (origin, normalized direction).
bool viewRay(const render::CameraParams &camera, QRect frame, QPointF pixel, render::Vec3d *origin, render::Vec3d *direction);

// One coloured 2-D primitive list in view device pixels.
struct OverlayVertex {
    float x = 0, y = 0;
    float r = 1, g = 1, b = 1, a = 1;
};
struct OverlayGeometry {
    QList<OverlayVertex> lines;     // pairs
    QList<OverlayVertex> triangles; // triples
    void line(QPointF a, QPointF b, const QColor &c);
    void triangle(QPointF a, QPointF b, QPointF c, const QColor &col);
    void rect(const QRectF &r, const QColor &c); // outline
    void clear()
    {
        lines.clear();
        triangles.clear();
    }
};

// The look of the overlays [I: N-Q7 until measured].
namespace look {
inline const QColor background{48, 48, 48};        // outside the frame
inline const QColor grid{128, 128, 128, 70};        // the z = 0 ground grid
inline const QColor selection{255, 200, 40};        // the primary / other selected boxes
inline const QColor selectionOther{200, 160, 60};
inline const QColor hover{90, 200, 255};            // DROP target
inline const QColor textBox{205, 120, 45};          // the text box outline of a selected text
inline const QColor titleArea{200, 200, 200, 150};
inline const QColor safeArea{230, 120, 120, 150};
inline const QColor icons{220, 220, 120};
inline const QColor rubberband{255, 255, 255, 200}; // Q / W rubberband zoom [I]
inline const QColor axisX{230, 60, 60}, axisY{60, 200, 60}, axisZ{70, 110, 240};
inline const QColor axisActive{255, 255, 0};
} // namespace look

// Draws the 12 edges of a box given in a container's space.
void boxLines(OverlayGeometry &g, const render::CameraParams &camera, QRect frame, const render::Mat4d &world,
              const render::BoundingBox &box, const QColor &c);
// The ground grid on the z = 0 plane (NV§3.1), 100-unit cells.
void gridLines(OverlayGeometry &g, const render::CameraParams &camera, QRect frame);
// The world-axis gizmo, about 50 × 50 px in the bottom-left corner of the view (NV§3.2).
void axisGizmo(OverlayGeometry &g, const render::CameraParams &camera, QSize viewPixels);
// Title (80 %) and safe (90 %) areas of the frame (NV§2).
void frameAreas(OverlayGeometry &g, QRect frame, bool title, bool safe);
// A camera / light icon: a small wire pyramid at `position` looking along `direction`.
void iconLines(OverlayGeometry &g, const render::CameraParams &camera, QRect frame, const render::Vec3d &position,
               const render::Vec3d &direction, const QColor &c);

// The transform manipulator (NV§4.2) of a container: origin = the container's
// world origin, axes = its parent's space (COORDINATE_SYSTEM PARENT).
enum class GizmoMode { Move = 0, Rotate = 1, Scale = 2 };
struct Gizmo {
    QPointF origin;                 // view pixels
    std::array<QPointF, 3> tips;    // the ends of the x, y, z handles (Move / Scale)
    std::array<QList<QPointF>, 3> rings; // Rotate: a circle per axis (closed polylines)
    std::array<render::Vec3d, 3> axes;   // world directions of the handles
    render::Vec3d worldOrigin;
    double unitsPerPixel = 1;       // world units per view pixel at the origin (drag scaling)
    bool valid = false;
};
constexpr double GizmoLengthPx = 80;
// A left press on the background of an orthogonal view turns into a pan past this distance
// (Manhattan, device pixels); below it the press is a click (NV§4.4) [I].
constexpr double BackgroundDragThresholdPx = 4;
Gizmo gizmoFor(const render::CameraParams &camera, QRect frame, const render::Mat4d &world, const render::Mat4d &parentWorld,
               GizmoMode mode);
// The handle under a pixel (0 x, 1 y, 2 z) or −1.
int gizmoHit(const Gizmo &g, GizmoMode mode, QPointF pixel, double tolerancePx = 6);
void gizmoLines(OverlayGeometry &out, const Gizmo &g, GizmoMode mode, int activeAxis);

} // namespace obc::nativeview
