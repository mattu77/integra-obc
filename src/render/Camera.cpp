#include "Camera.h"

#include "codec/SceneData.h"

#include <algorithm>

namespace obc::render {

CameraParams CameraParams::fromScene(const codec::SceneCamera &c, const codec::SceneGlobals &g)
{
    CameraParams p;
    if (c.position.present())
        p.position = {c.position.value[0], c.position.value[1], c.position.value[2]};
    if (c.rotation.present()) {
        p.tilt = c.rotation.value[0];
        p.pan = c.rotation.value[1];
        p.twist = c.rotation.value[2];
    }
    // 0278[0] is a derived horizontal value (ignored, RC§3); [1] is ZOOM.
    if (c.fov.present())
        p.fovy = std::clamp(double(c.fov.value[1]), 0.0001, 179.999);
    if (c.view.present())
        p.view = c.view.value == Orthogonal ? Orthogonal : Perspective;
    if (c.orthoFrustum.present())
        for (int i = 0; i < 4; ++i)
            p.frustum[size_t(i)] = c.orthoFrustum.value[size_t(i)];
    if (c.centerShift.present()) {
        p.shiftX = c.centerShift.value[0];
        p.shiftY = c.centerShift.value[1];
    }
    // Per-camera clipping fields are not identified (R-C3): the scene's planes.
    if (g.cameraNear.present())
        p.nearPlane = g.cameraNear.value;
    if (g.cameraFar.present())
        p.farPlane = g.cameraFar.value;
    // The scene's camera aspect (RQ§3).
    if (const SceneAspect a = sceneAspect(g); a.aspect > 0) {
        p.aspect = a.aspect;
        if (a.verticalCut)
            p.fovy = cutFovy(p.fovy);
    }
    auto num = [&](const char *prop, double def) {
        const codec::SceneSetting *s = c.setting(QString::fromLatin1(prop));
        return s ? s->value[0] : def;
    };
    Defocus &d = p.defocus;
    static const int kTaps[] = {6, 8, 12, 16, 24, 32};
    const int k = int(num("DEFOCUS*BLUR_KERNEL", 0));
    d.kernel = kTaps[std::clamp(k, 0, 5)];
    d.cocScaleNear = num("DEFOCUS*COC_SCALE_NEAR", 1);
    d.cocScaleFar = num("DEFOCUS*COC_SCALE_FAR", 1);
    d.focusOffset = num("DEFOCUS*FOCUS_OFFSET", 0);
    d.focusRange = num("DEFOCUS*FOCUS_RANGE", 0);
    d.fstopOverride = num("DEFOCUS*FSTOP_OVERRIDE", 0) != 0;
    d.fstop = num("DEFOCUS*FSTOP", 40);
    d.focalLengthOverride = num("DEFOCUS*FOCAL_LENGTH_OVERRIDE", 0) != 0;
    d.focalLength = num("DEFOCUS*FOCAL_LENGTH", 30);
    d.focalPlane = num("FOCAL_PLANE_INTERNAL", 500);
    return p;
}

Mat4d CameraParams::cameraToWorld() const
{
    return Mat4d::translation(position) * Mat4d::rotationY(pan) * Mat4d::rotationX(tilt) * Mat4d::rotationZ(-twist);
}

CameraParams::SceneAspect CameraParams::sceneAspect(const codec::SceneGlobals &g)
{
    SceneAspect a;
    const codec::SceneSetting *mode = g.setting(QStringLiteral("CAMERA_ASPECT"));
    switch (mode ? int(mode->value[0]) : 0) {
    case 1: a.aspect = 4.0 / 3.0; break;                   // ASPECT_4X3
    case 2: a.aspect = 16.0 / 9.0; break;                  // ASPECT_16X9_HORIZONTAL
    case 3: a.aspect = 16.0 / 9.0, a.verticalCut = true; break; // ASPECT_16X9_VERTICAL
    case 4: {                                              // ASPECT_USER
        const codec::SceneSetting *user = g.setting(QStringLiteral("USER_ASPECT"));
        const double v = user ? user->value[0] : (g.aspect.present() ? double(g.aspect.value) : 4.0 / 3.0);
        a.aspect = v > 0 && std::isfinite(v) ? v : 4.0 / 3.0;
        break;
    }
    default: break; // ASPECT_CONFIG, ASPECT_FORMAT: the format's (16:9 measured)
    }
    return a;
}

double CameraParams::cutFovy(double fovy)
{
    return 2.0 * std::atan(std::tan(radians(fovy) / 2.0) * 0.75) * 180.0 / M_PI;
}

Mat4d CameraParams::viewMatrix() const
{
    return cameraToWorld().inverted();
}

Mat4d CameraParams::projectionMatrix() const
{
    const double n = nearPlane, f = farPlane;
    const double sx = shiftX / 100.0, sy = shiftY / 100.0; // RC§4.3
    Mat4d p;
    if (view == Orthogonal) {
        // RC§5: the stored frustum, stretched to the viewport.
        const double l = frustum[0], r = frustum[1], b = frustum[2], t = frustum[3];
        p.at(0, 0) = 2.0 / (r - l);
        p.at(0, 3) = -(r + l) / (r - l) + sx;
        p.at(1, 1) = 2.0 / (t - b);
        p.at(1, 3) = -(t + b) / (t - b) + sy;
        p.at(2, 2) = -2.0 / (f - n);
        p.at(2, 3) = -(f + n) / (f - n);
        p.at(3, 3) = 1;
        return p;
    }
    const double tanHalf = std::tan(radians(fovy) / 2.0);
    p.at(0, 0) = 1.0 / (tanHalf * aspect);
    p.at(0, 2) = -sx; // x_clip = x/(tA) + sx·w with w = −z
    p.at(1, 1) = 1.0 / tanHalf;
    p.at(1, 2) = -sy;
    p.at(2, 2) = (f + n) / (n - f);
    p.at(2, 3) = 2.0 * f * n / (n - f);
    p.at(3, 2) = -1;
    return p;
}

Vec3d CameraParams::projectNdc(const Vec3d &world, bool *inFront) const
{
    const auto c = viewProjection().mapPoint4(world);
    if (inFront)
        *inFront = c[3] > 0;
    if (c[3] == 0)
        return {};
    return {c[0] / c[3], c[1] / c[3], c[2] / c[3]};
}

std::array<double, 2> CameraParams::ndcToPixel(const Vec3d &ndc, double width, double height)
{
    return {(ndc.x + 1.0) / 2.0 * width, (1.0 - ndc.y) / 2.0 * height};
}

} // namespace obc::render
