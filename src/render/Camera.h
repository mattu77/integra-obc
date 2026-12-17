// Camera and projection (specs/render/camera.md, cited RC§n).
#pragma once

#include "RenderMath.h"

#include <array>

namespace obc::codec {
struct SceneCamera;
struct SceneGlobals;
} // namespace obc::codec

namespace obc::render {

struct CameraParams {
    enum View { Perspective = 0, Orthogonal = 2 };

    Vec3d position{0, 0, 500};
    double tilt = 0, pan = 0, twist = 0; // degrees (file 0275 = tilt, pan, twist)
    double fovy = 45;                    // ZOOM: vertical full field of view (RC§3)
    int view = Perspective;
    std::array<double, 4> frustum{-500, 500, -500, 500}; // l r b t (0285)
    double shiftX = 0, shiftY = 0;       // CENTER_SHIFT_X/Y (0286), percent of the half frame
    double nearPlane = 50, farPlane = 20000;
    double aspect = 16.0 / 9.0;          // frame aspect A (RC§2), independent of the viewport
    // Depth of field (render/v4/r2h.md R4H§6; camera fields S§13.6), used
    // when the scene's DEFOCUS_MODE is ACTIVE (V4Settings::defocus).
    struct Defocus {
        int kernel = 6; // BLUR_KERNEL K<n> as its tap count n
        double cocScaleNear = 1, cocScaleFar = 1, focusOffset = 0, focusRange = 0;
        bool fstopOverride = false, focalLengthOverride = false;
        double fstop = 40, focalLength = 30; // FSTOP, FOCAL_LENGTH (mm)
        double focalPlane = 500;             // FOCAL_PLANE_INTERNAL (world units)
        double focalFStop = 5.6;             // FOCAL_F_STOP (no file field: its GET default)
    } defocus;

    // From the file: camera fields plus the scene's near/far (RC§3).
    static CameraParams fromScene(const codec::SceneCamera &camera, const codec::SceneGlobals &globals);

    // R_cam = Ry(pan)·Rx(tilt)·Rz(−twist) with the camera position (RC§4.1).
    Mat4d cameraToWorld() const;
    Mat4d viewMatrix() const; // world → camera space
    // OpenGL-convention clip space (z/w ∈ [−1, 1]) with the off-axis shift (RC§4.2–§5).
    Mat4d projectionMatrix() const;
    Mat4d viewProjection() const { return projectionMatrix() * viewMatrix(); }

    // NDC of a world point; *inFront is false behind a perspective camera.
    Vec3d projectNdc(const Vec3d &world, bool *inFront = nullptr) const;
    // Continuous pixel coordinates (origin top-left) in a W × H viewport (RC§2).
    static std::array<double, 2> ndcToPixel(const Vec3d &ndc, double width, double height);

    // The scene's CAMERA_ASPECT (render/render-sequence.md RQ§3): `aspect` the frustum aspect A
    // (0: the configured / output format's — ASPECT_CONFIG, ASPECT_FORMAT), `verticalCut` the
    // vertical field of view reduced to 2·atan(tan(fovy/2)·3/4) (ASPECT_16X9_VERTICAL).
    struct SceneAspect {
        double aspect = 0;
        bool verticalCut = false;
    };
    static SceneAspect sceneAspect(const codec::SceneGlobals &globals);
    static double cutFovy(double fovy);
};

} // namespace obc::render
