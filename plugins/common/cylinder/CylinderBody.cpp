#include "CylinderBody.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace obc::geomkit {

void cylinder(const CylinderInput &p, bool v3, MeshOut &m)
{
    const double height = p.height, diameter = p.diameter;
    const double rotation = p.rotation, angle = std::clamp(p.angle, 0.0, 360.0);
    const int corners = std::max(3, int(p.corners));
    const double hole = std::max(0.0, p.hole);
    const int center = int(p.center);
    const double bevel = std::max(0.0, p.bevel);
    const bool showTop = p.showTop, showBottom = p.showBottom;
    const bool showOuter = !v3 || p.showOuter;
    const bool showInner = !v3 || p.showInner;
    const bool showCaps = !v3 || p.showCaps;
    // Cylinder opens like Cylinder3's default (CCW) (geo_cyl_hole_*) [I].
    const int opmode = v3 ? int(p.opmode) : 1;
    const double R = diameter / 2, r = hole / 2;
    const double y0 = center == 1 ? 0 : (center == 2 ? -height : -height / 2), y1 = y0 + height;
    const bool full = angle >= 360.0;
    const int seg = full ? corners : std::max(1, roundInt(corners * angle / 360.0));
    // φ is measured from +z towards +x (x = r·sin φ, z = r·cos φ). Opening
    // direction by opmode: CW [rotation, +angle], CCW [−angle, rotation],
    // centred around −z (bounding boxes of cyl3_*, RP§7) [I].
    double start = rotation;
    if (opmode == 1)
        start = rotation - angle;
    else if (opmode == 2)
        start = 180.0 - angle / 2 + rotation;
    auto phi = [&](int k) { return radians(start + angle * k / seg); };
    auto at = [](double rad, double ph, double y) { return Vec3d{rad * std::sin(ph), y, rad * std::cos(ph)}; };

    // The bevel: a chamfer on the outer edges and, with inner_bevel, on the inner ones (RP§7.1).
    // Cylinder: the inner chamfers stay at hole 0 and end on the axis, a conical pit in each cap
    // (7 strips of 2(seg + 1), 1134 / 7). Cylinder3: only with a hole (geo_cyl3_user: 4 sides,
    // 4 chamfer strips, two octagonal cut faces = 864 / 10) [I: layout].
    const double bo = std::min({bevel, height / 2, (R - r) / 2});
    const double bi = (r > 0 || !v3) && p.innerBevel ? bo : 0.0;
    // Cylinder: only the outer wall is mapped, over the inset wall; the rest shows one colour (RP§7, §7.2).
    const double wall0 = v3 ? y0 : y0 + bo, wallHeight = v3 ? height : std::max(1e-9, height - 2 * bo);

    auto putv = [&m](const Vec3d &pos, const Vec3d &n, double u, double v) { m.add(vtx(pos.x, pos.y, pos.z, u, v, n)); };
    // Strips are counter-clockwise seen from the normal side (PRX§1.5): whether the first
    // triangle (a0, b0, a1) of a strip of (a, b) pairs is, else the pairs are emitted (b, a).
    auto ccw = [](const Vec3d &a0, const Vec3d &b0, const Vec3d &a1, const Vec3d &n) {
        const Vec3d e1 = b0 - a0, e2 = a1 - a0;
        return dot(Vec3d{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x}, n) >= 0;
    };
    auto side = [&](double rad, bool outward, double ya, double yb) {
        const bool flat = !outward && !v3;
        const double first = outward ? yb : ya, second = outward ? ya : yb; // the inside faces the axis
        m.beginPrimitive(P::TriangleStrip);
        for (int k = 0; k <= seg; ++k) {
            const double ph = phi(k);
            Vec3d n{std::sin(ph), 0, std::cos(ph)};
            if (!outward)
                n = -n;
            const double u = flat ? 0.5 : double(k) / seg;
            putv(at(rad, ph, first), n, u, flat ? 0.5 : (first - wall0) / wallHeight);
            putv(at(rad, ph, second), n, u, flat ? 0.5 : (second - wall0) / wallHeight);
        }
        m.endPrimitive();
    };
    // A chamfer strip from (ra, ya) to (rb, yb) in the radial/height plane.
    auto chamfer = [&](double ra, double ya, double rb, double yb, double radialSign, double ySign) {
        auto normal = [&](double ph) { return (Vec3d{std::sin(ph), 0, std::cos(ph)} * radialSign + Vec3d{0, ySign, 0}).normalized(); };
        // At r = 0 (the pit's apex) a0 = a1: the strip's second triangle tells the winding.
        const bool forward = ra > 0 ? ccw(at(ra, phi(0), ya), at(rb, phi(0), yb), at(ra, phi(1), ya), normal(phi(0)))
                                    : ccw(at(ra, phi(1), ya), at(rb, phi(0), yb), at(rb, phi(1), yb), normal(phi(0)));
        if (!forward) {
            std::swap(ra, rb);
            std::swap(ya, yb);
        }
        m.beginPrimitive(P::TriangleStrip);
        for (int k = 0; k <= seg; ++k) {
            const double ph = phi(k);
            const Vec3d n = normal(ph);
            putv(at(ra, ph, ya), n, v3 ? double(k) / seg : 0.5, v3 ? (ya - y0) / height : 0.5);
            putv(at(rb, ph, yb), n, v3 ? double(k) / seg : 0.5, v3 ? (yb - y0) / height : 0.5);
        }
        m.endPrimitive();
    };
    auto capUv = [&](const Vec3d &pos) {
        return v3 ? std::pair{pos.x / diameter + 0.5, -pos.z / diameter + 0.5} : std::pair{0.5, 0.5};
    };
    auto cap = [&](double y, const Vec3d &n) {
        const double outer = R - bo, inner = r + bi;
        if (r > 0 || (!v3 && bo > 0)) { // an annulus; no fans with a bevel (RP§7.1)
            const bool outerFirst = ccw(at(outer, phi(0), y), at(inner, phi(0), y), at(outer, phi(1), y), n);
            m.beginPrimitive(P::TriangleStrip);
            for (int k = 0; k <= seg; ++k)
                for (double rad : {outerFirst ? outer : inner, outerFirst ? inner : outer}) {
                    const Vec3d pos = at(rad, phi(k), y);
                    // Cylinder3 rings: u along the arc, v across the ring (geo_cyl3_user_t) [I].
                    const auto uv = v3 ? std::pair{double(k) / seg, (rad - r) / (R - r)} : capUv(pos);
                    putv(pos, n, uv.first, uv.second);
                }
            m.endPrimitive();
            return;
        }
        // A fan; Cylinder3 caps carry twice the rim points (488 vertices for the default) [I].
        const int rim = v3 ? 2 * (seg + 1) : seg + 1;
        auto rimPhi = [&](int k) { return radians(start + angle * k / (rim - 1)); };
        const bool forward = ccw({0, y, 0}, at(outer, rimPhi(0), y), at(outer, rimPhi(1), y), n);
        m.beginPrimitive(P::TriangleFan);
        putv({0, y, 0}, n, 0.5, 0.5);
        for (int j = 0; j < rim; ++j) {
            const int k = forward ? j : rim - 1 - j;
            const double ph = rimPhi(k);
            const Vec3d pos = at(outer, ph, y);
            const auto uv = capUv(pos);
            putv(pos, n, uv.first, uv.second);
        }
        m.endPrimitive();
    };
    if (showOuter)
        side(R, true, y0 + bo, y1 - bo);
    if (r > 0 && showInner)
        side(r, false, y0 + bi, y1 - bi);
    if (showTop)
        cap(y1, {0, 1, 0});
    if (showBottom)
        cap(y0, {0, -1, 0});
    if (bo > 0) {
        chamfer(R, y1 - bo, R - bo, y1, 1, 1);
        chamfer(R, y0 + bo, R - bo, y0, 1, -1);
    }
    if (bi > 0) {
        chamfer(r, y1 - bi, r + bi, y1, -1, 1);
        chamfer(r, y0 + bi, r + bi, y0, -1, -1);
    }
    if (!full && showCaps) {
        // The cut face outline (radius, height) around the face, chamfered where bevelled.
        std::vector<std::pair<double, double>> outline;
        auto corner = [&outline](std::pair<double, double> a, std::pair<double, double> b, bool bevelled,
                                 std::pair<double, double> sharp) {
            if (bevelled) {
                outline.push_back(a);
                outline.push_back(b);
            } else {
                outline.push_back(sharp);
            }
        };
        corner({r, y0 + bi}, {r + bi, y0}, bi > 0, {r, y0});
        corner({R - bo, y0}, {R, y0 + bo}, bo > 0, {R, y0});
        corner({R, y1 - bo}, {R - bo, y1}, bo > 0, {R, y1});
        corner({r + bi, y1}, {r, y1 - bi}, bi > 0, {r, y1});
        for (int end = 0; end < 2; ++end) {
            const double ph = phi(end == 0 ? 0 : seg);
            // Normal of the cut plane, pointing away from the solid (the solid
            // lies at increasing φ after the start, at decreasing φ before the end).
            Vec3d n{-std::cos(ph), 0, std::sin(ph)};
            if (end == 1)
                n = -n;
            // Cylinder: one colour (RP§7); Cylinder3 maps the image over the face [?].
            auto putOutline = [&](ptrdiff_t i) {
                const auto [rad, y] = outline[size_t(i)];
                putv(at(rad, ph, y), n, v3 ? (rad - r) / std::max(1e-9, R - r) : 0.5, v3 ? (y - y0) / height : 0.5);
            };
            // A convex outline as one strip, zigzagging from both ends (from the other end
            // first where that is the counter-clockwise order).
            const ptrdiff_t last = ptrdiff_t(outline.size()) - 1;
            auto point = [&](ptrdiff_t i) { return at(outline[size_t(i)].first, ph, outline[size_t(i)].second); };
            const bool aFirst = ccw(point(0), point(last), point(1), n);
            m.beginPrimitive(P::TriangleStrip);
            for (ptrdiff_t a = 0, b = last; a <= b; ++a, --b) {
                putOutline(aFirst ? a : b);
                if (a != b)
                    putOutline(aFirst ? b : a);
            }
            m.endPrimitive();
        }
    }
    if (v3 && (r <= 0 || bevel > 0)) {
        m.layoutKnown = false;
        m.note = "Cylinder3 layout inferred from counts (R-I11)";
    }
}

} // namespace obc::geomkit
