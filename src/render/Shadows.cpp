// V4 shadow-map planning (Shadows.h).
#include "Shadows.h"

#include <algorithm>
#include <cmath>

namespace obc::render {

namespace {

// World → light view (right-handed, looking along −z) for an eye and a forward direction.
Mat4d lookAlong(const Vec3d &eye, const Vec3d &forward)
{
    const Vec3d f = forward.normalized();
    const Vec3d up = std::abs(f.y) < 0.99 ? Vec3d{0, 1, 0} : Vec3d{1, 0, 0};
    const Vec3d r = cross(f, up).normalized();
    const Vec3d u = cross(r, f);
    Mat4d m = Mat4d::identity();
    const Vec3d rows[3] = {r, u, -f};
    for (int i = 0; i < 3; ++i) {
        m.at(i, 0) = rows[i].x;
        m.at(i, 1) = rows[i].y;
        m.at(i, 2) = rows[i].z;
        m.at(i, 3) = -dot(rows[i], eye);
    }
    return m;
}

Mat4d ortho(double l, double r, double b, double t, double n, double f)
{
    Mat4d p;
    p.at(0, 0) = 2 / (r - l);
    p.at(0, 3) = -(r + l) / (r - l);
    p.at(1, 1) = 2 / (t - b);
    p.at(1, 3) = -(t + b) / (t - b);
    p.at(2, 2) = -2 / (f - n);
    p.at(2, 3) = -(f + n) / (f - n);
    p.at(3, 3) = 1;
    return p;
}

Mat4d perspective(double fovDeg, double n, double f)
{
    Mat4d p;
    const double c = 1 / std::tan(radians(fovDeg) / 2);
    p.at(0, 0) = c;
    p.at(1, 1) = c;
    p.at(2, 2) = (f + n) / (n - f);
    p.at(2, 3) = 2 * f * n / (n - f);
    p.at(3, 2) = -1;
    return p;
}

// The world-space corners of an item's mesh bounds.
bool corners(const DrawItem &item, std::array<Vec3d, 8> *out)
{
    const BoundingBox b = item.bounds.valid ? item.bounds : item.mesh ? item.mesh->bounds() : BoundingBox{}; // evaluated once per item
    if (!b.valid)
        return false;
    for (int i = 0; i < 8; ++i)
        (*out)[size_t(i)] = item.world.mapPoint({i & 1 ? b.max[0] : b.min[0], i & 2 ? b.max[1] : b.min[1], i & 4 ? b.max[2] : b.min[2]});
    return true;
}

bool casts(const DrawItem &item) { return item.castsShadow && !item.maskSource && !item.wireframe; }

} // namespace

bool shadowsActive(const EvaluatedScene &scene)
{
    if (scene.engine != RenderEngine::V4 || !scene.v4.shadows)
        return false;
    bool light = false;
    for (const V4LightInfo &l : scene.v4Lights)
        light = light || (l.shadow && l.type != V4LightInfo::Area);
    if (!light)
        return false;
    for (const DrawItem &item : scene.items)
        if (casts(item))
            return true;
    return false;
}

std::array<double, 5> cascadeSplits(double n, double f, int count, double lambda)
{
    std::array<double, 5> s{n, f, f, f, f};
    count = std::clamp(count, 1, 4);
    n = std::max(n, 1e-3);
    f = std::max(f, n * 1.0001);
    for (int i = 1; i < count; ++i) {
        const double t = double(i) / count;
        s[size_t(i)] = lambda * n * std::pow(f / n, t) + (1 - lambda) * (n + (f - n) * t);
    }
    s[0] = n;
    s[size_t(count)] = f;
    for (int i = count + 1; i < 5; ++i)
        s[size_t(i)] = f;
    return s;
}

ShadowPlan planShadows(const EvaluatedScene &scene, const QList<int> &uniformIndex, int maxTextureSize)
{
    ShadowPlan plan;
    if (!shadowsActive(scene))
        return plan;
    const CameraParams &cam = scene.camera;
    const Mat4d view = cam.viewMatrix(), camToWorld = cam.cameraToWorld();
    // The casters' corners, and the view-depth extent of everything drawn
    // (the cascades cover [near, the farthest item] rather than the far plane).
    QList<Vec3d> casterPts;
    double maxDepth = cam.nearPlane;
    for (const DrawItem &item : scene.items) {
        std::array<Vec3d, 8> c;
        if (!corners(item, &c))
            continue;
        for (const Vec3d &p : c) {
            if (casts(item))
                casterPts.append(p);
            maxDepth = std::max(maxDepth, -view.mapPoint(p).z);
        }
    }
    const double nearDepth = cam.nearPlane, farDepth = std::clamp(maxDepth + 1, nearDepth + 1, cam.farPlane);

    int bit = 0;
    for (int i = 0; i < scene.v4Lights.size() && plan.lights.size() < MaxShadowLights; ++i) {
        const V4LightInfo &l = scene.v4Lights[i];
        if (!l.shadow || l.type == V4LightInfo::Area)
            continue;
        const int b = bit++;
        if (i >= uniformIndex.size() || uniformIndex[i] < 0)
            continue;
        ShadowLightPlan sl;
        sl.light = i;
        sl.uniform = uniformIndex[i];
        sl.first = int(plan.maps.size());
        sl.bit = b;
        auto add = [&](const ShadowMapPlan &m) {
            ShadowMapPlan x = m;
            x.light = i;
            x.offsetFactor = l.offsetFactor;
            x.offsetUnits = l.offsetUnits;
            plan.maps.append(x);
        };
        if (l.type == V4LightInfo::Directional) {
            const std::array<double, 5> split = cascadeSplits(nearDepth, farDepth, l.cascades, l.lambda);
            const Mat4d lv = lookAlong({0, 0, 0}, l.direction);
            const double tanH = std::tan(radians(cam.fovy) / 2);
            for (int k = 0; k < l.cascades; ++k) {
                double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300, minD = 1e300, maxD = -1e300;
                for (int j = 0; j < 8; ++j) {
                    const double z = split[size_t(k + ((j & 4) ? 1 : 0))];
                    double x, y;
                    if (cam.view == CameraParams::Orthogonal) {
                        x = j & 1 ? cam.frustum[1] : cam.frustum[0];
                        y = j & 2 ? cam.frustum[3] : cam.frustum[2];
                    } else {
                        x = (j & 1 ? 1 : -1) * z * tanH * cam.aspect;
                        y = (j & 2 ? 1 : -1) * z * tanH;
                    }
                    const Vec3d p = lv.mapPoint(camToWorld.mapPoint({x, y, -z}));
                    minX = std::min(minX, p.x);
                    maxX = std::max(maxX, p.x);
                    minY = std::min(minY, p.y);
                    maxY = std::max(maxY, p.y);
                    minD = std::min(minD, -p.z);
                    maxD = std::max(maxD, -p.z);
                }
                // Casters between the light and the slice count too.
                for (const Vec3d &w : casterPts) {
                    const Vec3d p = lv.mapPoint(w);
                    if (p.x >= minX && p.x <= maxX && p.y >= minY && p.y <= maxY)
                        minD = std::min(minD, -p.z);
                }
                const double pad = std::max(1.0, (maxD - minD) * 1e-3);
                ShadowMapPlan m;
                m.nearPlane = minD - pad;
                m.farPlane = maxD + pad;
                m.viewProj = ortho(minX, maxX, minY, maxY, m.nearPlane, m.farPlane) * lv;
                m.splitFar = split[size_t(k + 1)];
                add(m);
            }
        } else {
            const double n = std::max(0.5, l.radius / 4000), f = std::max(l.radius, n * 2);
            if (l.type == V4LightInfo::Spot) {
                ShadowMapPlan m;
                m.perspective = true;
                m.nearPlane = n;
                m.farPlane = f;
                m.viewProj = perspective(std::clamp(l.outerCone, 1.0, 170.0), n, f) * lookAlong(l.position, l.direction);
                add(m);
            } else {
                // Point: six 90° faces +X −X +Y −Y +Z −Z (the shader picks the major axis).
                static const Vec3d dirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
                for (const Vec3d &d : dirs) {
                    ShadowMapPlan m;
                    m.perspective = true;
                    m.nearPlane = n;
                    m.farPlane = f;
                    m.viewProj = perspective(90, n, f) * lookAlong(l.position, d);
                    add(m);
                }
            }
        }
        sl.count = int(plan.maps.size()) - sl.first;
        plan.lights.append(sl);
    }
    if (plan.maps.isEmpty())
        return plan;
    const int n = int(plan.maps.size());
    const int cols = int(std::ceil(std::sqrt(double(n))));
    const int rows = (n + cols - 1) / cols;
    int s = 1 << std::clamp(scene.v4.shadowResolution, 7, 12);
    const int limit = std::max(maxTextureSize, 256);
    while (s > 64 && (cols * s > limit || rows * s > limit))
        s /= 2;
    plan.tileSize = s;
    plan.atlas = QSize(cols * s, rows * s);
    for (int i = 0; i < n; ++i)
        plan.maps[i].tile = QRect((i % cols) * s, (i / cols) * s, s, s);
    return plan;
}

} // namespace obc::render
