// Screen Transformations maths (specs/protocol/screen-transformations.md,
// cited ST§n): output-pixel projection with integer halves, the projected
// bounding box and its facing test, the pivot on screen, the iterative
// screen-position solve, Face camera and Center to camera. Pure maths on
// the camera model of RC (Camera.h) and the transforms of RG (RenderMath.h).
#pragma once

#include "Camera.h"
#include "Geometry.h"
#include "RenderMath.h"

#include <functional>

namespace obc::render {

// The output frame a camera projects onto (ST§4, §4.1).
struct ScreenFrame {
    CameraParams camera; // its aspect = the output frame's display aspect (RC§2)
    double width = 1920, height = 1080;

    double halfW() const { return std::floor(width / 2); }
    double halfH() const { return std::floor(height / 2); }

    struct Pixel {
        double px = 0, pyUp = 0; // bottom-up y (internal); top-down = height − pyUp
        double ndcZ = 0;
        bool valid = false;      // false behind a perspective camera
    };
    Pixel project(const Vec3d &world) const;
    // The world point at pixel (px, pyUp) on the plane of constant camera
    // depth given by an NDC depth (ST§4.4 step 2).
    Vec3d unproject(double px, double pyUp, double ndcZ) const;
};

// The projected box of a container (ST§4.2, §4.3).
struct ScreenBox {
    bool valid = false;
    double x = 0, y = 0;           // bounding-box screen position (top-down)
    double w = 0, h = 0;           // screen size
    double pivotX = 0, pivotY = 0; // pivot screen position (top-down)
    Vec3d corner;                  // world point of the box reference corner (min.x, max.y, max.z)
    Vec3d pivot;                   // world point of the pivot
};

// `world` = M (maps the box space to world), `box` in that space, `pivot`
// the pivot's world point (M_world(parent) · position).
ScreenBox screenBox(const ScreenFrame &frame, const Mat4d &world, const BoundingBox &box, const Vec3d &pivot);

// ST§4.4: the world translation that brings the reference points to the
// target (top-down pixels). `measure(delta)` returns the box after the
// container has moved by the world vector `delta` (from the start); the
// reference of each axis is the box corner or the pivot. Returns the total
// world delta; false when the box is (or becomes) invalid.
bool solveScreenPosition(const ScreenFrame &frame, const std::function<ScreenBox(const Vec3d &delta)> &measure, double tx,
                         double ty, bool pivotX, bool pivotY, Vec3d *delta);

// Euler angles (degrees) of a pure rotation for a rotation order, so that
// rotationMatrix(result, order) reproduces it (ST§4.7).
Vec3d eulerFromRotation(const Mat4d &rotation, RotationOrder order);

// The parent's world rotation with the scale removed (columns normalised).
Mat4d rotationPart(const Mat4d &m);

// ST§4.7: the local Euler rotation that makes the container's world
// orientation equal the camera's.
Vec3d faceCameraRotation(const CameraParams &camera, const Mat4d &parentWorld, RotationOrder order);

// ST§4.8: the new local position putting the pivot on the camera's optical axis.
Vec3d centerToCameraPosition(const CameraParams &camera, const Mat4d &parentWorld, const Vec3d &pivotWorld);

} // namespace obc::render
