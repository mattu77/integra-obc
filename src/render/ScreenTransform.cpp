#include "ScreenTransform.h"

#include <algorithm>
#include <cmath>

namespace obc::render {

ScreenFrame::Pixel ScreenFrame::project(const Vec3d &world) const
{
    Pixel p;
    bool front = true;
    const Vec3d ndc = camera.projectNdc(world, &front);
    // ST§4.1: behind a perspective camera (q.z ≥ 0) is invalid [I].
    if (camera.view != CameraParams::Orthogonal && !front)
        return p;
    const double hw = halfW(), hh = halfH();
    p.px = ndc.x * hw + hw;
    p.pyUp = ndc.y * hh + hh;
    p.ndcZ = ndc.z;
    p.valid = std::isfinite(p.px) && std::isfinite(p.pyUp);
    return p;
}

Vec3d ScreenFrame::unproject(double px, double pyUp, double ndcZ) const
{
    const double hw = halfW(), hh = halfH();
    const Vec3d ndc{hw > 0 ? (px - hw) / hw : 0, hh > 0 ? (pyUp - hh) / hh : 0, ndcZ};
    // Constant NDC depth is constant camera depth for both projections.
    return camera.viewProjection().inverted().mapPoint(ndc);
}

ScreenBox screenBox(const ScreenFrame &frame, const Mat4d &world, const BoundingBox &box, const Vec3d &pivot)
{
    ScreenBox s;
    if (!box.valid)
        return s;
    const auto &lo = box.min, &hi = box.max;
    // ST§4.2: three corners of the front face (z = max.z) in the box's space.
    s.corner = world.mapPoint({lo[0], hi[1], hi[2]});
    const ScreenFrame::Pixel a = frame.project(world.mapPoint({hi[0], hi[1], hi[2]}));
    const ScreenFrame::Pixel b = frame.project(world.mapPoint({hi[0], lo[1], hi[2]}));
    const ScreenFrame::Pixel c = frame.project(s.corner);
    const ScreenFrame::Pixel p = frame.project(pivot);
    s.pivot = pivot;
    if (!a.valid || !b.valid || !c.valid || !p.valid)
        return s;
    if (std::fabs(a.px - b.px) > 0.5 || std::fabs(c.pyUp - a.pyUp) > 0.5)
        return s; // not facing the camera
    const double w = std::fabs(c.px - a.px), h = std::fabs(b.pyUp - a.pyUp);
    if (w == 0 || h == 0)
        return s;
    s.valid = true;
    s.w = w;
    s.h = h;
    s.x = c.px;
    s.y = frame.height - c.pyUp;
    s.pivotX = p.px; // ST§4.3
    s.pivotY = frame.height - p.pyUp;
    return s;
}

bool solveScreenPosition(const ScreenFrame &frame, const std::function<ScreenBox(const Vec3d &)> &measure, double tx, double ty,
                         bool pivotX, bool pivotY, Vec3d *delta)
{
    // ST§4.4: at most 20 steps, success within 0.001 px.
    Vec3d total;
    for (int i = 0; i < 20; ++i) {
        const ScreenBox b = measure(total);
        if (!b.valid) {
            if (i == 0)
                return false;
            break;
        }
        const double x = pivotX ? b.pivotX : b.x, y = pivotY ? b.pivotY : b.y;
        if (std::fabs(x - tx) < 0.001 && std::fabs(y - ty) < 0.001)
            break;
        const Vec3d ref = (pivotX || pivotY) ? b.pivot : b.corner;
        const ScreenFrame::Pixel r = frame.project(ref);
        if (!r.valid)
            break;
        const Vec3d w0 = frame.unproject(x, frame.height - y, r.ndcZ);
        const Vec3d w1 = frame.unproject(tx, frame.height - ty, r.ndcZ);
        total += w1 - w0;
    }
    *delta = total;
    return true;
}

Vec3d eulerFromRotation(const Mat4d &r, RotationOrder order)
{
    // R = R_i(α)·R_j(β)·R_k(γ) for the order "ijk" (RG§1).
    int i = 0, j = 1, k = 2;
    switch (order) {
    case RotationOrder::XYZ: i = 0, j = 1, k = 2; break;
    case RotationOrder::ZYX: i = 2, j = 1, k = 0; break;
    case RotationOrder::ZXY: i = 2, j = 0, k = 1; break;
    case RotationOrder::YXZ: i = 1, j = 0, k = 2; break;
    case RotationOrder::YZX: i = 1, j = 2, k = 0; break;
    case RotationOrder::XZY: i = 0, j = 2, k = 1; break;
    }
    const bool even = (j == (i + 1) % 3); // a cyclic order (XYZ, YZX, ZXY)
    const double s = even ? 1.0 : -1.0;
    const double sb = std::clamp(s * r.at(i, k), -1.0, 1.0);
    double a = 0, b = std::asin(sb), c = 0;
    if (std::fabs(sb) < 1.0 - 1e-12) {
        a = std::atan2(-s * r.at(j, k), r.at(k, k));
        c = std::atan2(-s * r.at(i, j), r.at(i, i));
    } else {
        // Gimbal lock: γ = 0, α from the j column.
        a = std::atan2(s * r.at(k, j), r.at(j, j));
    }
    double out[3] = {0, 0, 0};
    out[i] = degrees(a);
    out[j] = degrees(b);
    out[k] = degrees(c);
    for (double &v : out)
        if (v == 0)
            v = 0; // no −0
    return {out[0], out[1], out[2]};
}

Mat4d rotationPart(const Mat4d &m)
{
    Mat4d r = Mat4d::identity();
    for (int col = 0; col < 3; ++col) {
        const Vec3d v = Vec3d{m.at(0, col), m.at(1, col), m.at(2, col)}.normalized();
        r.at(0, col) = v.x;
        r.at(1, col) = v.y;
        r.at(2, col) = v.z;
    }
    return r;
}

Vec3d faceCameraRotation(const CameraParams &camera, const Mat4d &parentWorld, RotationOrder order)
{
    Mat4d cam = Mat4d::rotationY(camera.pan) * Mat4d::rotationX(camera.tilt) * Mat4d::rotationZ(-camera.twist);
    const Mat4d local = rotationPart(parentWorld).transposed() * cam;
    return eulerFromRotation(local, order);
}

Vec3d centerToCameraPosition(const CameraParams &camera, const Mat4d &parentWorld, const Vec3d &p)
{
    const Mat4d cam = Mat4d::rotationY(camera.pan) * Mat4d::rotationX(camera.tilt) * Mat4d::rotationZ(-camera.twist);
    const Vec3d d = cam.mapVector({0, 0, -1});
    double dd = dot(d, d);
    if (std::fabs(dd) < 1e-12)
        dd = 1;
    const double t = dot(d, p - camera.position) / dd;
    const Vec3d q = camera.position + d * t;
    return parentWorld.inverted().mapPoint(q);
}

} // namespace obc::render
