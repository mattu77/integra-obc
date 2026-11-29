#include "PathAnimation.h"

#include <algorithm>
#include <cmath>

namespace obc::render {

namespace {

constexpr int SamplesPerSegment = 64;

double bezier(double a, double b, double c, double d, double s)
{
    const double u = 1 - s;
    return u * u * u * a + 3 * u * u * s * b + 3 * u * s * s * c + s * s * s * d;
}

// The default ease of one key interval: u (time fraction) → value fraction.
double ease(double u)
{
    if (u <= 0)
        return 0;
    if (u >= 1)
        return 1;
    double lo = 0, hi = 1;
    for (int i = 0; i < 60; ++i) {
        const double m = 0.5 * (lo + hi);
        (bezier(0, 0.3, 0.7, 1, m) < u ? lo : hi) = m;
    }
    return bezier(0, 0, 1, 1, 0.5 * (lo + hi));
}

Vec3d catmullRom(const Vec3d &p0, const Vec3d &p1, const Vec3d &p2, const Vec3d &p3, double s)
{
    const double s2 = s * s, s3 = s2 * s;
    const double h00 = 2 * s3 - 3 * s2 + 1, h10 = s3 - 2 * s2 + s, h01 = -2 * s3 + 3 * s2, h11 = s3 - s2;
    auto c = [&](double a0, double a1, double a2, double a3) { return h00 * a1 + h10 * 0.5 * (a2 - a0) + h01 * a2 + h11 * 0.5 * (a3 - a1); };
    return {c(p0.x, p1.x, p2.x, p3.x), c(p0.y, p1.y, p2.y, p3.y), c(p0.z, p1.z, p2.z, p3.z)};
}

} // namespace

void PathAnimation::prepare()
{
    m_samples.clear();
    m_cum.clear();
    const size_t n = points.size();
    if (n == 0)
        return;
    if (n == 1 || !smooth) {
        m_samples = points;
    } else {
        for (size_t i = 0; i + 1 < n; ++i) {
            const Vec3d &p0 = points[i == 0 ? 0 : i - 1], &p3 = points[std::min(i + 2, n - 1)];
            for (int j = 0; j < SamplesPerSegment; ++j)
                m_samples.push_back(catmullRom(p0, points[i], points[i + 1], p3, double(j) / SamplesPerSegment));
        }
        m_samples.push_back(points.back());
    }
    m_cum.resize(m_samples.size());
    for (size_t i = 0; i < m_samples.size(); ++i)
        m_cum[i] = i == 0 ? 0 : m_cum[i - 1] + (m_samples[i] - m_samples[i - 1]).length();
}

double PathAnimation::value(double t) const
{
    if (keys.empty())
        return 0;
    if (t <= keys.front().first)
        return keys.front().second;
    for (size_t k = 1; k < keys.size(); ++k) {
        const auto &a = keys[k - 1], &b = keys[k];
        if (t <= b.first) {
            const double u = b.first > a.first ? (t - a.first) / (b.first - a.first) : 1;
            return a.second + (b.second - a.second) * ease(u);
        }
    }
    return keys.back().second;
}

Vec3d PathAnimation::pointAt(double fraction) const
{
    if (m_samples.empty())
        return {0, 0, 0};
    const double L = m_cum.back();
    if (L <= 0)
        return m_samples.front();
    const double s = std::clamp(fraction, 0.0, 1.0) * L;
    size_t i = size_t(std::lower_bound(m_cum.begin(), m_cum.end(), s) - m_cum.begin());
    if (i == 0)
        return m_samples.front();
    i = std::min(i, m_samples.size() - 1);
    const double seg = m_cum[i] - m_cum[i - 1], w = seg > 0 ? (s - m_cum[i - 1]) / seg : 0;
    return m_samples[i - 1] + (m_samples[i] - m_samples[i - 1]) * w;
}

} // namespace obc::render
