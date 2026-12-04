#include "ContainerFxKit.h"

#include "TextFxKit.h"

#include <obc/charconv.hpp>
#include <obc/plugin.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace obc::cfx {

namespace {
constexpr double Pi = 3.14159265358979323846;
} // namespace

Timing timingFrom(const obc::Params &p)
{
    Timing t;
    t.progress = std::min(p.f(C_progress), 100.0);
    t.progressType = int(p.i(C_progress_type));
    t.direction = int(p.i(C_direction));
    t.interpolate = int(p.i(C_interpolate));
    t.effectRange = p.f(C_effect_range);
    t.waveCenter = p.f(C_wave_center_size);
    t.seed = int(p.i(C_random_seed_base));
    t.order = int(p.i(C_container_order));
    t.orderDirection = int(p.i(C_container_direction));
    return t;
}

bool clampProgress(obc::Context &ctx, uint32_t index, uint32_t progressIndex)
{
    if (index != progressIndex)
        return false;
    const obc::Params p = ctx.params();
    if (!p.valid() || progressIndex >= p.count() || p.f(progressIndex) <= 100.0)
        return false;
    ctx.setParam(progressIndex, 100.0);
    return true;
}

std::vector<Child> children(const obc::Context &ctx, OBCNode owner, int order, int orderDirection)
{
    std::vector<Child> out;
    if (!owner.h)
        return out;
    const uint32_t n = ctx.childCount(owner);
    out.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        const OBCNode k = ctx.child(owner, i);
        if (!k.h || !ctx.active(k))
            continue; // inactive children are skipped and not counted [V]
        Child c;
        c.node = k;
        c.treeIndex = int(i);
        const OBCTransform t = ctx.transform(k, OBC_TF_POSITION | OBC_TF_ROTATION | OBC_TF_SCALING);
        c.position = {t.position.x, t.position.y, t.position.z};
        c.rotation = {t.rotation.x, t.rotation.y, t.rotation.z};
        c.scaling = {t.scaling.x, t.scaling.y, t.scaling.z};
        c.box = ctx.box(k);
        out.push_back(c);
    }
    if (order == 1) {
        // Horizontal: by stored y, top first; equal y: by x, Right reversing it (PB4C-Q1).
        std::stable_sort(out.begin(), out.end(), [&](const Child &a, const Child &b) {
            if (a.position.y != b.position.y)
                return a.position.y > b.position.y;
            return orderDirection == 1 ? a.position.x > b.position.x : a.position.x < b.position.x;
        });
    } else if (order == 2) {
        std::stable_sort(out.begin(), out.end(), [&](const Child &a, const Child &b) {
            return orderDirection == 1 ? a.position.x > b.position.x : a.position.x < b.position.x;
        });
    }
    return out;
}

std::vector<double> weights(const Timing &t, size_t n, bool *approximate)
{
    if (t.direction == Wave && n > 0) {
        // The pulse of PB4C§1 with the engine's plateau test: a child exactly at the plateau's edge
        // is outside it, and a plateau as wide as the pulse (wave_center_size 100) leaves only the
        // centre child on (the slope's division by zero) [V n6 wave_p50_r2_c100].
        const double N = double(n), p = std::min(t.progress, 100.0), r = std::min(std::max(t.effectRange, 0.0), N);
        const double T = t.progressType == 1 ? 10 * N : 100;
        const double x = (N + r) * p / T - r / 2, h = r / 2, ph = std::clamp(t.waveCenter, 0.0, 100.0) / 100 * h;
        std::vector<double> f(n, 0.0);
        for (size_t i = 0; i < n; ++i) {
            const double d = std::abs(double(i) - x);
            double v = 0;
            if (d < ph || d == 0)
                v = 1;
            else if (h - ph > 0)
                v = std::clamp((h - d) / (h - ph), 0.0, 1.0);
            f[i] = t.interpolate == 1 ? (1 - std::cos(Pi * v)) / 2 : v;
        }
        return f;
    }
    obc::textfx::Timing tt;
    tt.progress = std::min(t.progress, 100.0);
    tt.progressType = t.progressType;
    tt.direction = t.direction;
    tt.interpolate = t.interpolate;
    tt.effectRange = t.effectRange;
    tt.waveCenter = t.waveCenter;
    tt.seed = t.seed;
    return obc::textfx::weightsN(tt, int(n), approximate);
}

Vec3 anchorPoint(int h, int v, const OBCBox &box)
{
    if (!box.valid)
        return {0, 0, 0};
    Vec3 p{(box.min[0] + box.max[0]) / 2, (box.min[1] + box.max[1]) / 2, (box.min[2] + box.max[2]) / 2};
    switch (h) {
    case 0: p.x = box.min[0]; break;
    case 2: p.x = box.max[0]; break;
    default: break;
    }
    switch (v) {
    case 0: p.y = box.max[1]; break;
    case 2: p.y = box.min[1]; break;
    default: break;
    }
    return p;
}

Mat4 aboutPivot(const Vec3 &pivot, const Mat4 &fx)
{
    return Mat4::translation(pivot) * fx * Mat4::translation({-pivot.x, -pivot.y, -pivot.z});
}

Mat4 toMat(const OBCMat4 &m)
{
    Mat4 r;
    std::copy(std::begin(m.m), std::end(m.m), r.m.begin());
    return r;
}

OBCMat4 fromMat(const Mat4 &m)
{
    OBCMat4 r;
    std::copy(m.m.begin(), m.m.end(), r.m);
    return r;
}

void applyAfter(OBCMat4 &local, const Mat4 &m) { local = fromMat(toMat(local) * m); }
void applyBefore(OBCMat4 &local, const Mat4 &m) { local = fromMat(m * toMat(local)); }

Mat4 rotationXYZ(const Vec3 &deg) { return Mat4::rotationX(deg.x) * Mat4::rotationY(deg.y) * Mat4::rotationZ(deg.z); }

Vec3 eulerXYZ(const Mat4 &r)
{
    // R = Rx(a)·Ry(b)·Rz(c): m02 = sin b, m01 = −cos b sin c, m00 = cos b cos c, m12 = −sin a cos b, m22 = cos a cos b.
    const double sb = std::clamp(r.at(0, 2), -1.0, 1.0);
    Vec3 e;
    e.y = obc::math::degrees(std::asin(sb));
    if (std::abs(sb) < 1 - 1e-9) {
        e.z = obc::math::degrees(std::atan2(-r.at(0, 1), r.at(0, 0)));
        e.x = obc::math::degrees(std::atan2(-r.at(1, 2), r.at(2, 2)));
    } else {
        // Gimbal lock: a + c (or a − c) is determined; put it all in x.
        e.z = 0;
        e.x = obc::math::degrees(std::atan2(r.at(2, 1), r.at(1, 1)));
        if (sb < 0)
            e.x = -e.x;
    }
    return e;
}

OBCColor lerp(const OBCColor &a, const OBCColor &b, double f)
{
    auto mix = [f](float x, float y) { return float(x + (y - x) * f); };
    return OBCColor{mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
}

double unitHash(uint64_t seed, uint64_t a, uint64_t b, uint64_t c) { return obc::textfx::unitHash(seed, a, b, c); }
std::vector<int> permutation(int n, int seed) { return obc::textfx::permutation(n, seed); }

void ChildFxTable::adjustMatrix(OBCNode owner, OBCMat4 &local) const
{
    const ChildFx *f = find(owner.h);
    if (!f)
        return;
    if (f->hasAfter)
        applyAfter(local, f->after);
    if (f->hasBefore)
        applyBefore(local, f->before);
}

void ChildFxTable::adjustAlpha(OBCNode owner, double &alpha) const
{
    if (const ChildFx *f = find(owner.h); f && f->hasAlpha)
        alpha *= std::clamp(f->alpha, 0.0, 1.0);
}

void ChildFxTable::adjustColor(OBCNode owner, OBCColor &color) const
{
    if (const ChildFx *f = find(owner.h); f && f->hasColor)
        color = f->color;
}

std::vector<double> numbers(std::string_view text)
{
    // Not strtod: it reads the process locale's decimal point (a comma in pl_PL).
    std::vector<double> v;
    const char *p = text.data(), *end = p + text.size();
    while (p < end) {
        if (*p == '+')
            ++p;
        double x = 0;
        const std::from_chars_result r = obc::from_chars(p, end, x);
        if (r.ptr == p) {
            ++p;
            continue;
        }
        if (r.ec == std::errc())
            v.push_back(x);
        p = r.ptr;
    }
    return v;
}

double curveValue(std::string_view curve, double t, double fallback)
{
    const std::vector<double> v = numbers(curve);
    if (v.size() < 2)
        return fallback;
    const size_t keys = v.size() / 2;
    if (t <= v[0])
        return v[1];
    for (size_t k = 1; k < keys; ++k) {
        const double t0 = v[2 * (k - 1)], v0 = v[2 * (k - 1) + 1], t1 = v[2 * k], v1 = v[2 * k + 1];
        if (t <= t1)
            return t1 > t0 ? v0 + (v1 - v0) * (t - t0) / (t1 - t0) : v1;
    }
    return v[2 * (keys - 1) + 1];
}

namespace {

Vec3 sub(const Vec3 &a, const Vec3 &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 addScaled(const Vec3 &a, const Vec3 &d, double s) { return {a.x + d.x * s, a.y + d.y * s, a.z + d.z * s}; }

double bezier(double a, double b, double c, double d, double s)
{
    const double u = 1 - s;
    return u * u * u * a + 3 * u * u * s * b + 3 * u * s * s * c + s * s * s * d;
}

Vec3 catmullRom(const Vec3 &p0, const Vec3 &p1, const Vec3 &p2, const Vec3 &p3, double s)
{
    const double s2 = s * s, s3 = s2 * s;
    const double h00 = 2 * s3 - 3 * s2 + 1, h10 = s3 - 2 * s2 + s, h01 = -2 * s3 + 3 * s2, h11 = s3 - s2;
    auto c = [&](double a0, double a1, double a2, double a3) { return h00 * a1 + h10 * 0.5 * (a2 - a0) + h01 * a2 + h11 * 0.5 * (a3 - a1); };
    return {c(p0.x, p1.x, p2.x, p3.x), c(p0.y, p1.y, p2.y, p3.y), c(p0.z, p1.z, p2.z, p3.z)};
}

constexpr int SamplesPerSegment = 64; // as src/render/PathAnimation

} // namespace

double pathEase(double u)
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

std::vector<Vec3> pathShapePoints(const PathShape &s)
{
    std::vector<Vec3> out;
    const bool ccw = s.direction == 1;
    const double deg = Pi / 180;
    switch (s.shape) {
    case 0: { // Circle: r points, no closing duplicate; the start is a percentage of the turn
        const int r = std::max(s.circleRes, 1);
        for (int k = 0; k < r; ++k) {
            const double th = (ccw ? 180 + 360 * s.circleStart / 100 + 360.0 * k / r : 180 - 360 * s.circleStart / 100 - 360.0 * k / r) * deg;
            const double c = s.circleRadius * std::cos(th), q = s.circleRadius * std::sin(th);
            out.push_back(s.circleAxis == 1 ? Vec3{c, 0, q} : Vec3{c, q, 0});
        }
        break;
    }
    case 2: { // Spring: n·r + 1 points
        const int r = std::max(s.springRes, 1), n = std::max(s.springCount, 0);
        for (int k = 0; k <= n * r; ++k) {
            const double th = (ccw ? 180 + 360.0 * k / r : 180 - 360.0 * k / r) * deg;
            const double rho = s.springRadius * (1 + s.springRadiusChange / 100 * (n * r > 0 ? double(k) / (n * r) : 0));
            const double h = s.springType == 1 ? double(k / r) * s.springDistance : k * s.springDistance / r;
            const double c = rho * std::cos(th), q = rho * std::sin(th);
            out.push_back(s.springAxis == 1 ? Vec3{c, h, q} : Vec3{c, q, h});
        }
        break;
    }
    case 3: { // Line: r points along the axis, negative with Counter Clock
        const int r = std::max(s.lineRes, 2);
        for (int k = 0; k < r; ++k) {
            const double a = k * s.lineLength / (r - 1) * (ccw ? -1 : 1);
            Vec3 p{0, 0, 0};
            (s.lineAxis == 1 ? p.y : s.lineAxis == 2 ? p.z : p.x) = a;
            out.push_back(p);
        }
        break;
    }
    default: { // Wave: n·r + 1 points, one count = a half wave of length λ
        const int r = std::max(s.waveRes, 1), n = std::max(s.waveCount, 0);
        for (int k = 0; k <= n * r; ++k) {
            const double x = k * s.waveLength / r, y = s.waveAmplitude * std::sin(Pi * (double(k) / r + s.waveStart / 100));
            out.push_back(s.waveAxis == 1 ? Vec3{0, y, x} : Vec3{x, y, 0});
        }
        if (ccw)
            std::reverse(out.begin(), out.end());
        break;
    }
    }
    return out;
}

int pathResolution(const PathShape &s)
{
    switch (s.shape) {
    case 0: return s.circleRes;
    case 2: return s.springRes;
    case 3: return s.lineRes;
    default: return s.waveRes;
    }
}

bool resolutionResamples(int shape) { return shape != 0; }

size_t pathPointCount(const PathShape &s)
{
    switch (s.shape) {
    case 0: return size_t(std::max(s.circleRes, 1));
    case 2: return size_t(std::max(s.springCount, 0) * std::max(s.springRes, 1) + 1);
    case 3: return size_t(std::max(s.lineRes, 2));
    default: return size_t(std::max(s.waveCount, 0) * std::max(s.waveRes, 1) + 1);
    }
}

void PathModel::prepare()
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
            const Vec3 &p0 = points[i == 0 ? 0 : i - 1], &p3 = points[std::min(i + 2, n - 1)];
            for (int j = 0; j < SamplesPerSegment; ++j)
                m_samples.push_back(catmullRom(p0, points[i], points[i + 1], p3, double(j) / SamplesPerSegment));
        }
        m_samples.push_back(points.back());
    }
    m_cum.resize(m_samples.size());
    for (size_t i = 0; i < m_samples.size(); ++i)
        m_cum[i] = i == 0 ? 0 : m_cum[i - 1] + sub(m_samples[i], m_samples[i - 1]).length();
}

double PathModel::value(double t) const
{
    if (keys.empty())
        return 0;
    if (t <= keys.front().first)
        return keys.front().second;
    for (size_t k = 1; k < keys.size(); ++k) {
        const auto &a = keys[k - 1], &b = keys[k];
        if (t <= b.first) {
            const double u = b.first > a.first ? (t - a.first) / (b.first - a.first) : 1;
            return a.second + (b.second - a.second) * pathEase(u);
        }
    }
    return keys.back().second;
}

Vec3 PathModel::tangentAt(double f) const
{
    if (!valid())
        return {1, 0, 0};
    const double L = m_cum.back(), s = std::clamp(f, 0.0, 1.0) * L;
    size_t i = size_t(std::upper_bound(m_cum.begin(), m_cum.end(), s) - m_cum.begin());
    i = std::clamp<size_t>(i, 1, m_samples.size() - 1);
    while (i + 1 < m_samples.size() && m_cum[i] - m_cum[i - 1] <= 0)
        ++i;
    const Vec3 d = sub(m_samples[i], m_samples[i - 1]);
    const double l = d.length();
    return l > 0 ? Vec3{d.x / l, d.y / l, d.z / l} : Vec3{1, 0, 0};
}

Vec3 PathModel::pointAt(double f) const
{
    if (m_samples.empty())
        return {0, 0, 0};
    if (!valid())
        return m_samples.front();
    const double L = m_cum.back();
    if (f < 0)
        return addScaled(m_samples.front(), tangentAt(0), f * L);
    if (f > 1)
        return addScaled(m_samples.back(), tangentAt(1), (f - 1) * L);
    const double s = f * L;
    size_t i = size_t(std::lower_bound(m_cum.begin(), m_cum.end(), s) - m_cum.begin());
    if (i == 0)
        return m_samples.front();
    i = std::min(i, m_samples.size() - 1);
    const double seg = m_cum[i] - m_cum[i - 1], w = seg > 0 ? (s - m_cum[i - 1]) / seg : 0;
    return addScaled(m_samples[i - 1], sub(m_samples[i], m_samples[i - 1]), w);
}

std::vector<Vec3> PathModel::resampled(size_t n) const
{
    std::vector<Vec3> out;
    const double T = totalTime();
    for (size_t k = 0; k < n; ++k)
        out.push_back(at(n > 1 ? T * double(k) / double(n - 1) : 0));
    return out;
}

PathShape readPathFinder(const obc::Context &ctx, OBCInstance inst)
{
    PathShape v;
    if (!inst.h)
        return v;
    const obc::Params q = ctx.paramsOf(inst);
    if (!q.valid())
        return v;
    const OBCClass cls = obc::Host::get().scene().instance_class(ctx.raw(), inst);
    const OBCParamApi &parm = obc::Host::get().params();
    auto num = [&](const char *name, double fallback) {
        const int32_t i = cls.h ? parm.param_index(cls, obc::str(name)) : -1;
        return i >= 0 && uint32_t(i) < q.count() ? q.f(uint32_t(i)) : fallback;
    };
    auto in = [&](const char *name, int fallback) { return int(std::lround(num(name, fallback))); };
    v.shape = in("iShapeType", v.shape);
    v.smooth = in("iSmoothLevel", v.smooth);
    v.direction = in("direction", v.direction);
    v.lineAxis = in("iLineAxis", v.lineAxis);
    v.lineLength = num("fLineLength", v.lineLength);
    v.lineRes = in("nLineRes", v.lineRes);
    v.circleAxis = in("iCircleAxis", v.circleAxis);
    v.circleRadius = num("fCircleRadius", v.circleRadius);
    v.circleRes = in("nCircleRes", v.circleRes);
    v.circleStart = num("fCircleStart", v.circleStart);
    v.waveAxis = in("iWaveAxis", v.waveAxis);
    v.waveLength = num("fWaveLength", v.waveLength);
    v.waveAmplitude = num("fWaveAmplitude", v.waveAmplitude);
    v.waveRes = in("nWaveRes", v.waveRes);
    v.waveCount = in("nWaveCount", v.waveCount);
    v.waveStart = num("fWaveStart", v.waveStart);
    v.springAxis = in("iSpringAxis", v.springAxis);
    v.springType = in("iSpringType", v.springType);
    v.springRadius = num("fSpringRadius", v.springRadius);
    v.springRadiusChange = num("fSpringRadiusChange", v.springRadiusChange);
    v.springDistance = num("fSpringDistance", v.springDistance);
    v.springRes = in("nSpringRes", v.springRes);
    v.springCount = in("nSpringCount", v.springCount);
    v.totalTime = num("fTotalTime", v.totalTime);
    return v;
}

} // namespace obc::cfx
