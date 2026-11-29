#include "RibbonEdit.h"

#include <algorithm>
#include <cmath>

namespace obc::nativeview {

using render::Mat4d;
using render::Vec3d;

RibbonEdit RibbonEdit::read(const std::function<double(const QString &, double)> &number)
{
    RibbonEdit r;
    auto flag = [&](const char *name, bool fallback) { return number(QLatin1String(name), fallback ? 1 : 0) != 0; };
    auto integer = [&](const char *name, int fallback) { return int(std::lround(number(QLatin1String(name), fallback))); };
    r.interactive = flag("interactive", false);
    r.draw = flag("drawControlPoints", false);
    r.render = flag("render", true);
    r.slave = flag("slaveMode", false);
    r.constantWidth = flag("constantWidth", true);
    r.progress = flag("use_progress", false);
    r.single = flag("singlePointDispaly", false);
    r.globe = integer("GeomType", 0) == 1;
    r.mode = r.globe ? 0 : std::clamp(integer("workingMode", 0), 0, 2);
    r.closed = r.mode == 1 ? true : r.mode == 2 ? false : flag("periodic", false);
    r.resolution = std::clamp(integer("nofPolygons", 6), 1, 100);
    r.pointColor = integer("pointColor", 0);
    r.editingMode = std::clamp(integer("EditingMode", 2), 0, 2);
    r.progressMode = integer("progress_mode", 0);
    r.pointSize = number(QStringLiteral("pointSize"), 10);
    r.editingRange = number(QStringLiteral("EditingRange"), 50);
    r.progressLength = number(QStringLiteral("progress_length"), 100);
    r.progressPoints = number(QStringLiteral("progress_control_points"), 1);
    r.rho = number(QStringLiteral("GlobeRadius"), 50) + number(QStringLiteral("ZOffset"), 0.2);
    const int n = std::clamp(integer("nofControlPoints", 6), 2, ribbon::MaxPoints);
    for (int i = 1; i <= n; ++i) {
        ribbon::RibbonPoint p;
        p.x = number(QStringLiteral("controlPointX_%1").arg(i), -250 + 100.0 * (i - 1));
        p.y = number(QStringLiteral("controlPointY_%1").arg(i), 0);
        p.w = number(QStringLiteral("controlPointW_%1").arg(i), 50);
        r.points.push_back(p);
    }
    return r;
}

namespace {

// Longitude / latitude (degrees) on the sphere of radius rho (PRB§10).
Vec3d onSphere(double lon, double lat, double rho)
{
    const double lo = render::radians(lon), la = render::radians(lat);
    return {rho * std::cos(la) * std::sin(lo), rho * std::sin(la), rho * std::cos(la) * std::cos(lo)};
}

} // namespace

QList<RibbonMarker> ribbonMarkers(const RibbonEdit &r, int active, bool shift)
{
    QList<RibbonMarker> out;
    const int n = int(r.points.size());
    if (n < 2)
        return out;
    // With progress on, points beyond the progress end are not drawn.
    double end = -1;
    const ribbon::RibbonCurve curve = r.curve();
    const bool cut = r.progress && r.mode != 1;
    if (cut)
        end = ribbon::progressEnd(curve, r.progressMode, r.progressLength, r.progressPoints);
    const double h = r.pointSize / 2;
    for (int i = 0; i < n; ++i) {
        if (r.single && i > 0)
            break;
        if (cut && !r.single && curve.nodeLength(i) > end)
            continue;
        RibbonMarker m;
        m.point = i;
        m.color = i == active ? (shift ? look::ribbonActiveShift : look::ribbonActive) : (r.pointColor == 1 ? look::ribbonDark : look::ribbonLight);
        const ribbon::RibbonPoint &p = r.points[size_t(i)];
        if (r.globe) {
            // A square tangent to the sphere at the point.
            const double lo = render::radians(p.x), la = render::radians(p.y);
            const Vec3d c = onSphere(p.x, p.y, r.rho + 0.1);
            const Vec3d east{std::cos(lo), 0, -std::sin(lo)};
            const Vec3d north{-std::sin(la) * std::sin(lo), std::cos(la), -std::sin(la) * std::cos(lo)};
            m.corners = {c - east * h - north * h, c + east * h - north * h, c + east * h + north * h, c - east * h + north * h};
        } else {
            m.corners = {Vec3d{p.x - h, p.y - h, 0.1}, Vec3d{p.x + h, p.y - h, 0.1}, Vec3d{p.x + h, p.y + h, 0.1}, Vec3d{p.x - h, p.y + h, 0.1}};
        }
        out.append(m);
    }
    return out;
}

QList<Vec3d> ribbonCentreLine(const RibbonEdit &r)
{
    QList<Vec3d> out;
    const int n = int(r.points.size());
    if (r.render || r.mode == 1 || r.single || n < 2)
        return out;
    const ribbon::RibbonCurve curve = r.curve();
    const int res = curve.polyline() ? 1 : r.resolution;
    // The closing span of a closed curve and the very last node are left out.
    for (int i = 0; i < n - 1; ++i)
        for (int k = 0; k < res; ++k) {
            const ribbon::CurveSample s = curve.sample(i, double(k) / res);
            out.append(r.globe ? onSphere(s.x, s.y, r.rho) : Vec3d{s.x, s.y, 0});
        }
    return out;
}

void ribbonOverlay(OverlayGeometry &g, const render::CameraParams &camera, QRect frame, const Mat4d &world, const RibbonEdit &r, int active,
                   bool shift)
{
    // The dashed centre line: 5 pixels wide, white and black dashes of 8 pixels alternating
    // (the stipple patterns 0x5555 / 0xAAAA with factor 8).
    const QList<Vec3d> line = ribbonCentreLine(r);
    double along = 0;
    std::optional<QPointF> prev;
    for (const Vec3d &p : line) {
        const std::optional<QPointF> cur = projectToView(camera, frame, world.mapPoint(p));
        if (prev && cur) {
            const QPointF d = *cur - *prev;
            const double len = std::hypot(d.x(), d.y());
            if (len > 1e-6) {
                const QPointF dir = d / len, nrm(-dir.y() * 2.5, dir.x() * 2.5);
                double done = 0;
                while (done < len) {
                    const double dash = std::floor(along / 8);
                    const double step = std::min(len - done, (dash + 1) * 8 - along);
                    const QPointF a = *prev + dir * done, b = *prev + dir * (done + std::max(step, 1e-6));
                    const QColor c = int(dash) % 2 == 0 ? QColor(Qt::white) : QColor(Qt::black);
                    g.triangle(a - nrm, b - nrm, b + nrm, c);
                    g.triangle(a - nrm, b + nrm, a + nrm, c);
                    done += std::max(step, 1e-6);
                    along += std::max(step, 1e-6);
                }
            }
        }
        prev = cur;
    }
    for (const RibbonMarker &m : ribbonMarkers(r, active, shift)) {
        std::array<QPointF, 4> px;
        bool visible = true;
        for (int k = 0; k < 4 && visible; ++k) {
            const std::optional<QPointF> q = projectToView(camera, frame, world.mapPoint(m.corners[size_t(k)]));
            visible = q.has_value();
            if (q)
                px[size_t(k)] = *q;
        }
        if (!visible)
            continue;
        g.triangle(px[0], px[1], px[2], m.color);
        g.triangle(px[0], px[2], px[3], m.color);
    }
}

bool ribbonLocalPoint(const render::CameraParams &camera, QRect frame, const Mat4d &world, const RibbonEdit &r, QPointF pixel, double out[2])
{
    Vec3d origin, direction;
    if (!viewRay(camera, frame, pixel, &origin, &direction))
        return false;
    bool ok = false;
    const Mat4d inv = world.inverted(&ok);
    if (!ok)
        return false;
    const Vec3d o = inv.mapPoint(origin), d = inv.mapVector(direction);
    if (r.globe) {
        // The near side of the sphere of radius GlobeRadius + ZOffset.
        const double a = render::dot(d, d), b = 2 * render::dot(o, d), c = render::dot(o, o) - r.rho * r.rho;
        const double disc = b * b - 4 * a * c;
        if (a <= 0 || disc < 0)
            return false;
        const double t = (-b - std::sqrt(disc)) / (2 * a);
        if (t <= 0)
            return false;
        const Vec3d p = o + d * t;
        out[0] = std::atan2(p.x, p.z) * 180.0 / M_PI;
        out[1] = std::asin(std::clamp(p.y / r.rho, -1.0, 1.0)) * 180.0 / M_PI;
        return true;
    }
    if (std::abs(d.z) < 1e-12)
        return false;
    const double t = -o.z / d.z;
    if (t <= 0)
        return false;
    out[0] = o.x + d.x * t;
    out[1] = o.y + d.y * t;
    return true;
}

int ribbonNearestPoint(const RibbonEdit &r, double x, double y)
{
    int best = -1;
    double bestDistance = 99999; // PRB§8.3: anything nearer than this
    for (int i = 0; i < int(r.points.size()); ++i) {
        const double d = std::abs(r.points[size_t(i)].x - x) + std::abs(r.points[size_t(i)].y - y);
        if (d < bestDistance) {
            bestDistance = d;
            best = i;
        }
    }
    return best;
}

QList<int> ribbonMove(RibbonEdit &r, int active, double dx, double dy, bool shift, bool all)
{
    QList<int> changed;
    const int n = int(r.points.size());
    if (active < 0 || active >= n)
        return changed;
    std::vector<double> w(size_t(n), 0.0);
    if (all)
        std::fill(w.begin(), w.end(), 1.0);
    else if (shift)
        w = ribbon::neighbourWeights(r.curve(), active, r.editingRange, r.editingMode);
    w[size_t(active)] = 1;
    for (int i = 0; i < n; ++i) {
        if (w[size_t(i)] == 0)
            continue;
        r.points[size_t(i)].x += w[size_t(i)] * dx;
        r.points[size_t(i)].y += w[size_t(i)] * dy;
        changed.append(i);
    }
    return changed;
}

QList<int> ribbonWidth(RibbonEdit &r, int active, double dw, bool shift)
{
    QList<int> changed;
    const int n = int(r.points.size());
    if (active < 0 || active >= n)
        return changed;
    if (r.constantWidth) {
        // The one width of the ribbon is point 1's, whichever point is active.
        r.points[0].w = std::max(0.0, r.points[0].w + dw);
        changed.append(0);
        return changed;
    }
    std::vector<double> w(size_t(n), 0.0);
    if (shift)
        w = ribbon::neighbourWeights(r.curve(), active, r.editingRange, r.editingMode);
    w[size_t(active)] = 1;
    for (int i = 0; i < n; ++i) {
        if (w[size_t(i)] == 0)
            continue;
        r.points[size_t(i)].w = std::max(0.0, r.points[size_t(i)].w + w[size_t(i)] * dw);
        changed.append(i);
    }
    return changed;
}

} // namespace obc::nativeview
