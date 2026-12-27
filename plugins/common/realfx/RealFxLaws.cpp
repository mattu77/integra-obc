// The composable laws of the RealFX core (PRT§1.3.3 … §1.4): spawn shells, emission direction,
// built-in forces, the modifier fields and the collider contact.
#include "RealFxKit.h"

#include <algorithm>
#include <cmath>

namespace obc::rfx {

using obc::math::Pi;

Vec3 spawnPoint(const SpawnShape &s, Rng &rng)
{
    int axes[3];
    int n = 0;
    for (int i = 0; i < 3; ++i)
        if (s.half[i] > 0)
            axes[n++] = i;
    if (n == 0)
        return {};
    const double r = std::clamp(s.range, 0.0, 1.0);
    const double inner = std::pow(1.0 - r, n);
    const double m = std::pow(inner + rng.U() * (1.0 - inner), 1.0 / n); // shell radius in [1 − r, 1]
    double q[3] = {0, 0, 0};
    if (s.type == 1) { // Sphere: a uniform unit vector in n dimensions
        if (n == 1) {
            q[0] = rng.U() < 0.5 ? -1 : 1;
        } else if (n == 2) {
            const double a = 2 * Pi * rng.U();
            q[0] = std::cos(a);
            q[1] = std::sin(a);
        } else {
            const double z = rng.S(), a = 2 * Pi * rng.U(), rr = std::sqrt(std::max(0.0, 1 - z * z));
            q[0] = rr * std::cos(a);
            q[1] = rr * std::sin(a);
            q[2] = z;
        }
    } else { // Cube: a uniform point on the surface of the unit (Chebyshev) sphere
        const int face = std::min(int(rng.U() * n), n - 1);
        const double sign = rng.U() < 0.5 ? -1 : 1;
        for (int j = 0; j < n; ++j)
            q[j] = j == face ? sign : rng.S();
    }
    double out[3] = {0, 0, 0};
    for (int j = 0; j < n; ++j)
        out[axes[j]] = m * q[j] * s.half[axes[j]];
    return {out[0], out[1], out[2]};
}

Vec3 emitDirection(const Emission &e, const Vec3 &spawn, Rng &rng)
{
    const double alpha = obc::math::radians(e.halfAx * rng.S());
    const double beta = obc::math::radians(e.halfAz * rng.S());
    if (e.alignToCenter) {
        const double l = spawn.length();
        return l > 0 ? spawn / l : Vec3{0, 1, 0};
    }
    // R_x(β)·R_z(−α)·ŷ = (sin α, cos α·cos β, cos α·sin β), then R_x(rot_x)·R_z(rot_z)·R_y(twist).
    const double ca = std::cos(alpha);
    return e.orient.vector({std::sin(alpha), ca * std::cos(beta), ca * std::sin(beta)});
}

Vec3 windVelocity(double force, double rotX, double rotZ)
{
    // R_x(rx)·R_z(rz)·x̂ = (cos rz, sin rz·cos rx, sin rz·sin rx)
    const double rx = obc::math::radians(rotX), rz = obc::math::radians(rotZ);
    return Vec3{std::cos(rz), std::sin(rz) * std::cos(rx), std::sin(rz) * std::sin(rx)} * force;
}

double dragFactor(double k, double divisor) { return std::max(0.0, 1.0 - k / divisor); }

double relaxFactor(double dt, double tau) { return tau > 0 ? 1.0 - std::exp(-dt / tau) : 1.0; }

Vec3 magnetAccel(const MagnetLaw &m, const Vec3 &p)
{
    const Vec3 d = m.centre - p;
    const double r = d.length();
    if (r == 0)
        return {};
    return d * (m.amount * std::pow(std::max(r, m.minClamp), -m.power) / r);
}

Vec3 vortexTarget(const VortexLaw &v, const Vec3 &p)
{
    const Vec3 rel = p - v.centre;
    const Vec3 perp = rel - v.axis * obc::math::dot(rel, v.axis);
    const Vec3 t = obc::math::cross(v.axis, perp);
    const double l = t.length();
    return l > 1e-12 ? t * (v.amount / l) : Vec3{};
}

Vec3 turbTarget(const TurbLaw &t, const Vec3 &p)
{
    if (!t.noise || t.amount == 0)
        return {};
    return t.noise->eval(p.x * t.invWavelength, p.y * t.invWavelength, p.z * t.invWavelength, t.time) * t.amount;
}

ColliderShape colliderShape(const ColliderSource &src, const Affine &toSim)
{
    ColliderShape c;
    const Affine m = toSim * Affine::fromMat4(src.world);
    const Vec3 lo = src.boxMin, hi = src.boxMax;
    const Vec3 centre = (lo + hi) * 0.5;
    const Vec3 half{std::abs(hi.x - lo.x) * 0.5, std::abs(hi.y - lo.y) * 0.5, std::abs(hi.z - lo.z) * 0.5};
    c.sphere = src.params.ObjectType == 1 || (src.params.ObjectType == 0 && src.sphereGeometry);
    c.axisScale = {m.column(0).length(), m.column(1).length(), m.column(2).length()};
    c.bounce = src.params.Bounce / 100.0;
    c.random = src.params.Random / 100.0;
    c.mask = src.params.mask();
    if (c.sphere) {
        c.centre = m.point(centre);
        c.radius = std::max({half.x, half.y, half.z}) * std::max({c.axisScale.x, c.axisScale.y, c.axisScale.z});
        c.fadeSize = c.radius;
    } else {
        c.fromShape = m;
        c.toShape = m.inverse();
        c.boxCentre = centre;
        c.half = half;
        c.centre = m.point(centre);
        c.fadeSize = std::min({half.x * c.axisScale.x, half.y * c.axisScale.y, half.z * c.axisScale.z});
    }
    return c;
}

bool collide(const ColliderShape &c, Vec3 &p, Vec3 &v, uint64_t scatter, Vec3 *normal)
{
    Vec3 n;
    if (c.sphere) {
        const Vec3 d = p - c.centre;
        const double r = d.length();
        if (!(r < c.radius))
            return false;
        n = r > 0 ? d / r : Vec3{0, 1, 0};
        p = c.centre + n * c.radius;
    } else {
        Vec3 q = c.toShape.point(p) - c.boxCentre;
        double qa[3] = {q.x, q.y, q.z};
        const double ha[3] = {c.half.x, c.half.y, c.half.z};
        const double sa[3] = {c.axisScale.x, c.axisScale.y, c.axisScale.z};
        int best = -1;
        double bestDepth = 0;
        for (int i = 0; i < 3; ++i) {
            const double depth = ha[i] - std::abs(qa[i]);
            if (!(depth > 0))
                return false;
            const double d = depth * sa[i];
            if (best < 0 || d < bestDepth) {
                best = i;
                bestDepth = d;
            }
        }
        const double sign = qa[best] >= 0 ? 1 : -1;
        qa[best] = sign * ha[best];
        p = c.fromShape.point(Vec3{qa[0], qa[1], qa[2]} + c.boxCentre);
        double no[3] = {0, 0, 0};
        no[best] = sign;
        n = c.toShape.transposed({no[0], no[1], no[2]}).normalized();
    }
    const double vn = obc::math::dot(v, n);
    if (vn < 0) {
        v = v - n * (vn * (1.0 + c.bounce)); // (v − v_n) − bounce·v_n
        if (c.random > 0) {
            const double z = 2 * unit21(scatter, 0) - 1, a = 2 * Pi * unit21(scatter, 1), rr = std::cbrt(unit21(scatter, 2));
            const double xy = std::sqrt(std::max(0.0, 1 - z * z));
            const Vec3 ball{rr * xy * std::cos(a), rr * xy * std::sin(a), rr * z};
            v = v + ball * (v.length() * c.random);
            const double vn2 = obc::math::dot(v, n);
            if (vn2 < 0)
                v = v - n * (2 * vn2);
        }
    }
    if (normal)
        *normal = n;
    return true;
}

double surfaceDistance(const ColliderShape &c, const Vec3 &p)
{
    if (c.sphere)
        return std::max(0.0, (p - c.centre).length() - c.radius);
    const Vec3 q = c.toShape.point(p) - c.boxCentre;
    const Vec3 qc{std::clamp(q.x, -c.half.x, c.half.x), std::clamp(q.y, -c.half.y, c.half.y), std::clamp(q.z, -c.half.z, c.half.z)};
    return (p - c.fromShape.point(qc + c.boxCentre)).length();
}

Vec3 latLongMap(const LatLongLaw &l, double lon0, double lat0, double alt0, const Vec3 &s)
{
    const double rh = l.radius + alt0 + s.y;
    if (rh == 0)
        return {};
    const double cosLat0 = std::max(std::cos(lat0), 1e-6);
    const double lon = lon0 + s.x / (rh * cosLat0);
    const double lat = lat0 - s.z / rh;
    const double cl = std::cos(lat);
    return Vec3{cl * std::sin(lon), std::sin(lat), cl * std::cos(lon)} * rh;
}

} // namespace obc::rfx
