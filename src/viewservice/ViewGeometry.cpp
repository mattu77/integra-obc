#include "ViewGeometry.h"

#include <algorithm>
#include <cmath>

namespace obc::nativeview {

using render::CameraParams;
using render::Mat4d;
using render::Vec3d;

QRect frameRect(QSize view, QSize output, bool v4)
{
    if (view.isEmpty())
        return {};
    // Both pipelines keep the output frame's aspect (user report 2026-11-20: a classic view
    // stretched with the preview size changed the scene's aspect).
    Q_UNUSED(v4);
    if (output.isEmpty())
        return QRect(QPoint(0, 0), view);
    const double s = std::min(double(view.width()) / output.width(), double(view.height()) / output.height());
    const int w = std::max(1, int(std::lround(output.width() * s)));
    const int h = std::max(1, int(std::lround(output.height() * s)));
    return QRect((view.width() - w) / 2, (view.height() - h) / 2, w, h);
}

std::optional<QPointF> projectToView(const CameraParams &camera, QRect frame, const Vec3d &world)
{
    bool front = true;
    const Vec3d ndc = camera.projectNdc(world, &front);
    if (!front)
        return std::nullopt;
    const auto p = CameraParams::ndcToPixel(ndc, frame.width(), frame.height());
    return QPointF(frame.x() + p[0], frame.y() + p[1]);
}

bool viewRay(const CameraParams &camera, QRect frame, QPointF pixel, Vec3d *origin, Vec3d *direction)
{
    if (frame.isEmpty())
        return false;
    const double nx = (pixel.x() - frame.x()) / frame.width() * 2.0 - 1.0;
    const double ny = 1.0 - (pixel.y() - frame.y()) / frame.height() * 2.0;
    bool ok = false;
    const Mat4d inv = camera.viewProjection().inverted(&ok);
    if (!ok)
        return false;
    auto unproject = [&](double z) {
        const auto c = inv.mapPoint4({nx, ny, z});
        return c[3] != 0 ? Vec3d{c[0] / c[3], c[1] / c[3], c[2] / c[3]} : Vec3d{};
    };
    const Vec3d a = unproject(-1), b = unproject(1);
    *origin = a;
    *direction = (b - a).normalized();
    return direction->length() > 0;
}

namespace {

OverlayVertex vertex(QPointF p, const QColor &c)
{
    return {float(p.x()), float(p.y()), float(c.redF()), float(c.greenF()), float(c.blueF()), float(c.alphaF())};
}

// Clips a world segment against the camera's near plane, then projects it.
bool projectSegment(const CameraParams &cam, QRect frame, Vec3d a, Vec3d b, QPointF *pa, QPointF *pb)
{
    const Mat4d view = cam.viewMatrix();
    Vec3d ca = view.mapPoint(a), cb = view.mapPoint(b);
    if (cam.view != CameraParams::Orthogonal) {
        const double nz = -cam.nearPlane;
        if (ca.z > nz && cb.z > nz)
            return false;
        if (ca.z > nz || cb.z > nz) {
            const double t = (nz - ca.z) / (cb.z - ca.z);
            const Vec3d m = ca + (cb - ca) * t;
            (ca.z > nz ? ca : cb) = m;
        }
    }
    const Mat4d toWorld = cam.cameraToWorld();
    const auto p = projectToView(cam, frame, toWorld.mapPoint(ca));
    const auto q = projectToView(cam, frame, toWorld.mapPoint(cb));
    if (!p || !q)
        return false;
    *pa = *p;
    *pb = *q;
    return true;
}

void worldLine(OverlayGeometry &g, const CameraParams &cam, QRect frame, const Vec3d &a, const Vec3d &b, const QColor &c)
{
    QPointF pa, pb;
    if (projectSegment(cam, frame, a, b, &pa, &pb))
        g.line(pa, pb, c);
}

double distanceToSegment(QPointF p, QPointF a, QPointF b)
{
    const QPointF ab = b - a, ap = p - a;
    const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
    const double t = len2 > 0 ? std::clamp((ap.x() * ab.x() + ap.y() * ab.y()) / len2, 0.0, 1.0) : 0.0;
    const QPointF d = p - (a + ab * t);
    return std::hypot(d.x(), d.y());
}

const QColor &axisColour(int i)
{
    return i == 0 ? look::axisX : (i == 1 ? look::axisY : look::axisZ);
}

} // namespace

void OverlayGeometry::line(QPointF a, QPointF b, const QColor &c)
{
    lines.append(vertex(a, c));
    lines.append(vertex(b, c));
}

void OverlayGeometry::triangle(QPointF a, QPointF b, QPointF c, const QColor &col)
{
    triangles.append(vertex(a, col));
    triangles.append(vertex(b, col));
    triangles.append(vertex(c, col));
}

void OverlayGeometry::rect(const QRectF &r, const QColor &c)
{
    line(r.topLeft(), r.topRight(), c);
    line(r.topRight(), r.bottomRight(), c);
    line(r.bottomRight(), r.bottomLeft(), c);
    line(r.bottomLeft(), r.topLeft(), c);
}

void boxLines(OverlayGeometry &g, const CameraParams &cam, QRect frame, const Mat4d &world, const render::BoundingBox &box,
              const QColor &c)
{
    if (!box.valid)
        return;
    Vec3d p[8];
    for (int i = 0; i < 8; ++i)
        p[i] = world.mapPoint({(i & 1) ? box.max[0] : box.min[0], (i & 2) ? box.max[1] : box.min[1], (i & 4) ? box.max[2] : box.min[2]});
    static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto &e : edges)
        worldLine(g, cam, frame, p[e[0]], p[e[1]], c);
}

void gridLines(OverlayGeometry &g, const CameraParams &cam, QRect frame)
{
    constexpr int Half = 10;
    constexpr double Step = 100;
    for (int i = -Half; i <= Half; ++i) {
        worldLine(g, cam, frame, {i * Step, -Half * Step, 0}, {i * Step, Half * Step, 0}, look::grid);
        worldLine(g, cam, frame, {-Half * Step, i * Step, 0}, {Half * Step, i * Step, 0}, look::grid);
    }
}

void axisGizmo(OverlayGeometry &g, const CameraParams &cam, QSize view)
{
    // x ∈ [25, 75], centre 26 px + 25 px from the bottom (NV§3.2).
    const QPointF centre(50, view.height() - 51);
    const Mat4d v = cam.viewMatrix();
    const Vec3d axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int i = 0; i < 3; ++i) {
        const Vec3d d = v.mapVector(axes[i]);
        g.line(centre, centre + QPointF(d.x * 25, -d.y * 25), axisColour(i));
    }
}

void frameAreas(OverlayGeometry &g, QRect frame, bool title, bool safe)
{
    auto inset = [&](double f) {
        const double w = frame.width() * f, h = frame.height() * f;
        return QRectF(frame.x() + (frame.width() - w) / 2, frame.y() + (frame.height() - h) / 2, w, h);
    };
    if (title)
        g.rect(inset(0.8), look::titleArea);
    if (safe)
        g.rect(inset(0.9), look::safeArea);
}

void iconLines(OverlayGeometry &g, const CameraParams &cam, QRect frame, const Vec3d &pos, const Vec3d &dir, const QColor &c)
{
    const Vec3d d = dir.length() > 0 ? dir.normalized() : Vec3d{0, 0, -1};
    Vec3d up = std::abs(d.y) < 0.9 ? Vec3d{0, 1, 0} : Vec3d{1, 0, 0};
    const Vec3d side = render::cross(d, up).normalized();
    up = render::cross(side, d).normalized();
    constexpr double S = 20;
    const Vec3d tip = pos + d * (2 * S);
    const Vec3d corners[4] = {pos + (side + up) * S, pos + (side - up) * S, pos + (-side - up) * S, pos + (-side + up) * S};
    for (int i = 0; i < 4; ++i) {
        worldLine(g, cam, frame, corners[i], corners[(i + 1) % 4], c);
        worldLine(g, cam, frame, corners[i], tip, c);
    }
}

Gizmo gizmoFor(const CameraParams &cam, QRect frame, const Mat4d &world, const Mat4d &parentWorld, GizmoMode mode)
{
    Gizmo gz;
    gz.worldOrigin = world.mapPoint({0, 0, 0});
    const auto o = projectToView(cam, frame, gz.worldOrigin);
    if (!o)
        return gz;
    gz.origin = *o;
    // World units per pixel at the origin, from a camera-space offset.
    const Mat4d toWorld = cam.cameraToWorld();
    const Vec3d right = toWorld.mapVector({1, 0, 0}).normalized();
    const auto o2 = projectToView(cam, frame, gz.worldOrigin + right);
    const double ppu = o2 ? std::hypot(o2->x() - o->x(), o2->y() - o->y()) : 0;
    if (ppu <= 1e-9)
        return gz;
    gz.unitsPerPixel = 1.0 / ppu;
    const double len = GizmoLengthPx * gz.unitsPerPixel;
    const Vec3d unit[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int i = 0; i < 3; ++i) {
        gz.axes[size_t(i)] = parentWorld.mapVector(unit[i]).normalized();
        if (gz.axes[size_t(i)].length() == 0)
            gz.axes[size_t(i)] = unit[i];
        const auto t = projectToView(cam, frame, gz.worldOrigin + gz.axes[size_t(i)] * len);
        gz.tips[size_t(i)] = t ? *t : gz.origin;
        if (mode == GizmoMode::Rotate) {
            // The circle in the plane normal to the axis.
            const Vec3d a = gz.axes[size_t((i + 1) % 3)], b = gz.axes[size_t((i + 2) % 3)];
            QList<QPointF> ring;
            for (int k = 0; k <= 48; ++k) {
                const double ang = 2 * render::Pi * k / 48;
                if (const auto p = projectToView(cam, frame, gz.worldOrigin + (a * std::cos(ang) + b * std::sin(ang)) * len))
                    ring.append(*p);
            }
            gz.rings[size_t(i)] = ring;
        }
    }
    gz.valid = true;
    return gz;
}

int gizmoHit(const Gizmo &g, GizmoMode mode, QPointF pixel, double tol)
{
    if (!g.valid)
        return -1;
    int best = -1;
    double bestD = tol;
    for (int i = 0; i < 3; ++i) {
        double d = 1e9;
        if (mode == GizmoMode::Rotate) {
            const auto &r = g.rings[size_t(i)];
            for (qsizetype k = 0; k + 1 < r.size(); ++k)
                d = std::min(d, distanceToSegment(pixel, r[k], r[k + 1]));
        } else {
            d = distanceToSegment(pixel, g.origin, g.tips[size_t(i)]);
        }
        if (d <= bestD) {
            bestD = d;
            best = i;
        }
    }
    return best;
}

void gizmoLines(OverlayGeometry &out, const Gizmo &g, GizmoMode mode, int active)
{
    if (!g.valid)
        return;
    for (int i = 0; i < 3; ++i) {
        const QColor &c = i == active ? look::axisActive : axisColour(i);
        if (mode == GizmoMode::Rotate) {
            const auto &r = g.rings[size_t(i)];
            for (qsizetype k = 0; k + 1 < r.size(); ++k)
                out.line(r[k], r[k + 1], c);
            continue;
        }
        const QPointF tip = g.tips[size_t(i)];
        out.line(g.origin, tip, c);
        QPointF d = tip - g.origin;
        const double l = std::hypot(d.x(), d.y());
        if (l < 1)
            continue;
        d /= l;
        const QPointF n(-d.y(), d.x());
        if (mode == GizmoMode::Move) {
            out.triangle(tip + d * 10, tip + n * 4, tip - n * 4, c); // arrow head
        } else {
            out.triangle(tip + (n + d) * 4, tip + (n - d) * 4, tip + (-n - d) * 4, c); // box end
            out.triangle(tip + (n + d) * 4, tip + (-n - d) * 4, tip + (-n + d) * 4, c);
        }
    }
}

} // namespace obc::nativeview
