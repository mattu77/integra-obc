#include "RibbonMath.h"

#include <algorithm>
#include <cmath>

namespace obc::ribbon {

namespace {

// Node derivatives of the natural / periodic cubic spline with a uniform
// parameter (PRB§3.2), solved in 32-bit float as the original does.
std::vector<float> derivatives(const std::vector<float> &p, bool periodic)
{
    const int n = int(p.size());
    std::vector<float> d(size_t(n), 0.0f);
    if (n < 2)
        return d;
    if (periodic) {
        if (n < 3)
            return d; // two points: both right-hand sides are 0 (the degenerate closed curve, PL-Q9c)
        // D[i−1] + 4·D[i] + D[i+1] = 3·(p[i+1] − p[i−1]), indices modulo n; solved densely (n ≤ 300).
        std::vector<std::vector<double>> a(size_t(n), std::vector<double>(size_t(n + 1), 0.0));
        for (int i = 0; i < n; ++i) {
            a[size_t(i)][size_t((i + n - 1) % n)] += 1;
            a[size_t(i)][size_t(i)] += 4;
            a[size_t(i)][size_t((i + 1) % n)] += 1;
            a[size_t(i)][size_t(n)] = 3.0 * (double(p[size_t((i + 1) % n)]) - double(p[size_t((i + n - 1) % n)]));
        }
        for (int c = 0; c < n; ++c) {
            int piv = c;
            for (int r = c + 1; r < n; ++r)
                if (std::abs(a[size_t(r)][size_t(c)]) > std::abs(a[size_t(piv)][size_t(c)]))
                    piv = r;
            std::swap(a[size_t(c)], a[size_t(piv)]);
            for (int r = 0; r < n; ++r) {
                if (r == c || a[size_t(r)][size_t(c)] == 0)
                    continue;
                const double f = a[size_t(r)][size_t(c)] / a[size_t(c)][size_t(c)];
                for (int k = c; k <= n; ++k)
                    a[size_t(r)][size_t(k)] -= f * a[size_t(c)][size_t(k)];
            }
        }
        for (int i = 0; i < n; ++i)
            d[size_t(i)] = float(a[size_t(i)][size_t(n)] / a[size_t(i)][size_t(i)]);
        return d;
    }
    // Open: 2·D0 + D1 = 3·(p1 − p0); D[i−1] + 4·D[i] + D[i+1] = 3·(p[i+1] − p[i−1]);
    // D[m−1] + 2·D[m] = 3·(p[m] − p[m−1]) (Thomas algorithm).
    std::vector<float> c(size_t(n), 0.0f), r(size_t(n), 0.0f);
    c[0] = 0.5f;
    r[0] = 3.0f * (p[1] - p[0]) / 2.0f;
    for (int i = 1; i < n; ++i) {
        const float diag = (i == n - 1 ? 2.0f : 4.0f) - c[size_t(i - 1)];
        const float rhs = i == n - 1 ? 3.0f * (p[size_t(i)] - p[size_t(i - 1)]) : 3.0f * (p[size_t(i + 1)] - p[size_t(i - 1)]);
        c[size_t(i)] = 1.0f / diag;
        r[size_t(i)] = (rhs - r[size_t(i - 1)]) / diag;
    }
    d[size_t(n - 1)] = r[size_t(n - 1)];
    for (int i = n - 2; i >= 0; --i)
        d[size_t(i)] = r[size_t(i)] - c[size_t(i)] * d[size_t(i + 1)];
    return d;
}

} // namespace

RibbonCurve::RibbonCurve(std::vector<RibbonPoint> points, bool closed, bool constantWidth, int resolution)
    : m_pts(std::move(points)), m_closed(closed), m_constantWidth(constantWidth), m_res(std::clamp(resolution, 1, 100))
{
    const int n = int(m_pts.size());
    if (n < 2) {
        m_closed = false;
        return;
    }
    // Nodes: with constant width the first point's width wins (PRB§3.1).
    std::array<std::vector<float>, 3> v;
    for (const RibbonPoint &q : m_pts) {
        v[0].push_back(float(q.x));
        v[1].push_back(float(q.y));
        v[2].push_back(float(m_constantWidth ? m_pts.front().w : q.w));
    }
    std::array<std::vector<float>, 3> d;
    for (int k = 0; k < 3; ++k)
        d[size_t(k)] = m_res == 1 ? std::vector<float>(size_t(n), 0.0f) : derivatives(v[size_t(k)], m_closed);
    const int nodes = m_closed ? n + 1 : n;
    for (int i = 0; i < nodes; ++i) {
        const size_t j = size_t(i % n);
        m_p.push_back({double(v[0][j]), double(v[1][j]), double(v[2][j])});
        m_d.push_back({double(d[0][j]), double(d[1][j]), double(d[2][j])});
    }
    // The length table, accumulated in float.
    const int sp = spans();
    float t = 0;
    m_len.push_back(0);
    if (m_res == 1) {
        // The polyline: the plain 2D segment lengths (PRB§3.4).
        for (int i = 0; i < sp; ++i) {
            t += float(std::hypot(m_p[size_t(i + 1)][0] - m_p[size_t(i)][0], m_p[size_t(i + 1)][1] - m_p[size_t(i)][1]));
            m_len.push_back(double(t));
        }
        return;
    }
    // 5·r chords per span in (x, y, w); u accumulated in float until u ≥ 1 + 0.1 / r (PRB§3.2).
    const float step = 0.2f / float(m_res), stop = 1.0f + 0.1f / float(m_res);
    for (int i = 0; i < sp; ++i) {
        CurveSample prev = sample(i, 0);
        for (float u = step; u < stop; u += step) {
            const CurveSample cur = sample(i, double(u));
            const double dx = cur.x - prev.x, dy = cur.y - prev.y, dw = cur.w - prev.w;
            t += float(std::sqrt(dx * dx + dy * dy + dw * dw));
            prev = cur;
        }
        m_len.push_back(double(t));
    }
}

double RibbonCurve::value(int k, int span, double u, int derivative) const
{
    const double p0 = m_p[size_t(span)][size_t(k)], p1 = m_p[size_t(span + 1)][size_t(k)];
    if (m_res == 1)
        return derivative ? p1 - p0 : p0 + (p1 - p0) * u;
    const double d0 = m_d[size_t(span)][size_t(k)], d1 = m_d[size_t(span + 1)][size_t(k)];
    const double c = 3 * (p1 - p0) - 2 * d0 - d1, d = 2 * (p0 - p1) + d0 + d1;
    return derivative ? d0 + 2 * c * u + 3 * d * u * u : p0 + d0 * u + c * u * u + d * u * u * u;
}

CurveSample RibbonCurve::sample(int span, double u) const
{
    CurveSample s;
    if (!valid())
        return s;
    span = std::clamp(span, 0, spans() - 1);
    s.x = value(0, span, u, 0);
    s.y = value(1, span, u, 0);
    s.w = value(2, span, u, 0);
    s.dx = value(0, span, u, 1);
    s.dy = value(1, span, u, 1);
    return s;
}

std::array<double, 2> RibbonCurve::point(double u) const
{
    if (!valid())
        return {0, 0};
    u = std::clamp(u, 0.0, double(spans()));
    const int i = std::min(int(std::floor(u)), spans() - 1);
    const CurveSample s = sample(i, u - i);
    return {s.x, s.y};
}

std::array<double, 2> RibbonCurve::tangent(double u) const
{
    if (!valid())
        return {1, 0};
    u = std::clamp(u, 0.0, double(spans()));
    const int i = std::min(int(std::floor(u)), spans() - 1);
    const CurveSample s = sample(i, u - i);
    double dx = s.dx, dy = s.dy, l = std::hypot(dx, dy);
    if (l < 1e-12) { // a cusp: look a little further along
        const double e = 1e-4;
        const auto a = point(std::max(0.0, u - e)), b = point(std::min(double(spans()), u + e));
        dx = b[0] - a[0];
        dy = b[1] - a[1];
        l = std::hypot(dx, dy);
    }
    return l > 0 ? std::array<double, 2>{dx / l, dy / l} : std::array<double, 2>{1, 0};
}

double RibbonCurve::width(double u) const
{
    if (!valid())
        return 0;
    u = std::clamp(u, 0.0, double(spans()));
    const int i = std::min(int(std::floor(u)), spans() - 1);
    return value(2, i, u - i, 0);
}

double RibbonCurve::paramAtLength(double s) const
{
    const int n = spans();
    if (!valid() || n < 1 || m_len.size() < 2)
        return 0;
    s = std::clamp(s, 0.0, m_len.back());
    for (int i = 0; i < n; ++i) {
        const double s0 = m_len[size_t(i)], s1 = m_len[size_t(i + 1)];
        if (s <= s1 || i + 1 == n) {
            // A span shorter than 1.2e-6 gives u = 0.
            const double u = s1 - s0 > 1.2e-6 ? std::clamp((s - s0) / (s1 - s0), 0.0, 1.0) : 0.0;
            return i + u;
        }
    }
    return n;
}

MiterNode RibbonCurve::miter(int node) const
{
    MiterNode out;
    if (!valid())
        return out;
    const int sp = spans();
    // The unit direction of the nearest segment of at least 0.01 before / after the node.
    auto direction = [&](int from, int step, double *x, double *y) {
        for (int k = 0, i = from; k < sp; ++k, i += step) {
            if (m_closed)
                i = ((i % sp) + sp) % sp;
            else if (i < 0 || i >= sp)
                return false;
            const double dx = m_p[size_t(i + 1)][0] - m_p[size_t(i)][0], dy = m_p[size_t(i + 1)][1] - m_p[size_t(i)][1];
            const double l = std::hypot(dx, dy);
            if (l >= 0.01) {
                *x = dx / l;
                *y = dy / l;
                return true;
            }
        }
        return false;
    };
    double ax = 0, ay = 0, bx = 0, by = 0;
    const bool end = !m_closed && (node <= 0 || node >= sp);
    const bool before = !(end && node <= 0) && direction(node - 1, -1, &ax, &ay);
    const bool after = !(end && node >= sp) && direction(m_closed ? node % sp : node, 1, &bx, &by);
    if (!before || !after) {
        // An end of an open line (or nothing but short segments on one side): its only segment.
        out.tx = before ? ax : bx;
        out.ty = before ? ay : by;
        return out;
    }
    if (std::abs(ax * by - ay * bx) < 0.01) {
        out.tx = ax;
        out.ty = ay;
        return out;
    }
    const double sx = ax + bx, sy = ay + by, l = std::hypot(sx, sy);
    out.tx = l > 0 ? sx / l : ax;
    out.ty = l > 0 ? sy / l : ay;
    // θ = the angle between −da and db (the interior angle); m = 1 / sin(θ/2), at most 5.
    const double cosT = std::clamp(-(ax * bx + ay * by), -1.0, 1.0);
    const double sinHalf = std::sqrt(std::max(0.0, (1 - cosT) / 2));
    if (sinHalf > 0.01)
        out.m = std::min(5.0, 1 / sinHalf);
    return out;
}

std::vector<RibbonPoint> redistribute(const RibbonCurve &curve, int count)
{
    std::vector<RibbonPoint> out;
    if (!curve.valid() || count < 1)
        return out;
    const double T = curve.length();
    for (int j = 0; j < count; ++j) {
        const double s = curve.closed() ? j * T / count : (count == 1 ? 0.0 : j * T / (count - 1));
        const double u = curve.paramAtLength(s);
        const auto p = curve.point(u);
        out.push_back({p[0], p[1], curve.width(u)});
    }
    return out;
}

double falloffWeight(int mode, double f)
{
    if (f < 0.001)
        return 1;
    if (f >= 1)
        return 0;
    if (mode == 0)
        return 1;
    if (mode == 1)
        return 1 - f;
    return (1 - f) * (1 - f) * (1 - f);
}

std::vector<double> neighbourWeights(const RibbonCurve &curve, int active, double rangePercent, int mode)
{
    const int n = int(curve.points().size());
    std::vector<double> w(size_t(std::max(0, n)), 0.0);
    if (!curve.valid() || active < 0 || active >= n)
        return w;
    w[size_t(active)] = 1;
    const double T = curve.length(), R = T * rangePercent / 100.0;
    for (int i = 0; i < n; ++i) {
        if (i == active)
            continue;
        if (!curve.closed() && (i == 0 || i == n - 1))
            continue; // the two end points of an open curve never follow
        double s = std::abs(curve.nodeLength(i) - curve.nodeLength(active));
        if (curve.closed())
            s = std::min(s, T - s);
        if (!(s < R))
            continue;
        w[size_t(i)] = falloffWeight(mode, s / R);
    }
    return w;
}

double progressEnd(const RibbonCurve &curve, int mode, double progressLength, double v)
{
    const double T = curve.length();
    if (mode == 0)
        return progressLength < 0 ? -1.0 : double(float(progressLength) * float(T) / 100.0f);
    const int n = int(curve.points().size());
    if (v < 1)
        return -1.0;
    if (v >= n)
        return T;
    const int j = int(std::floor(v - 1));
    return curve.nodeLength(j) + (curve.nodeLength(j + 1) - curve.nodeLength(j)) * (v - 1 - j);
}

} // namespace obc::ribbon
