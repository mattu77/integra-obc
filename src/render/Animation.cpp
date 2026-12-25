#include "Animation.h"

#include "codec/SceneData.h"

#include <algorithm>
#include <cmath>

namespace obc::render {

namespace {

double bezier(double p0, double p1, double p2, double p3, double s)
{
    const double r = 1.0 - s;
    return r * r * r * p0 + 3.0 * r * r * s * p1 + 3.0 * r * s * s * p2 + s * s * s * p3;
}

double bezierDerivative(double p0, double p1, double p2, double p3, double s)
{
    const double r = 1.0 - s;
    return 3.0 * r * r * (p1 - p0) + 6.0 * r * s * (p2 - p1) + 3.0 * s * s * (p3 - p2);
}

// Solves x(s) = x for a monotonic Bézier x component (Newton with bisection fallback).
double solveBezier(double x0, double x1, double x2, double x3, double x)
{
    double lo = 0, hi = 1, s = (x3 != x0) ? (x - x0) / (x3 - x0) : 0.5;
    s = std::clamp(s, 0.0, 1.0);
    for (int i = 0; i < 60; ++i) {
        const double f = bezier(x0, x1, x2, x3, s) - x;
        if (std::abs(f) < 1e-12)
            break;
        if (f > 0)
            hi = s;
        else
            lo = s;
        const double d = bezierDerivative(x0, x1, x2, x3, s);
        double next = d != 0 ? s - f / d : -1;
        if (next <= lo || next >= hi)
            next = 0.5 * (lo + hi);
        s = next;
    }
    return s;
}

double posMod(double a, double p)
{
    double r = std::fmod(a, p);
    if (r < 0)
        r += p;
    return r;
}

} // namespace

double evalSegment(const CurveKey &a, const CurveKey &b, double t)
{
    const double dt = b.time - a.time;
    if (dt <= 0)
        return b.value;
    // A handle is a vector of length weight at the angle bias, time in segment lengths (RA§2.1).
    auto control = [dt](double bias, double weight, double *frac, double *dv) {
        *frac = weight * std::cos(radians(bias));
        *dv = weight * std::sin(radians(bias)) * dt;
        if (*frac > 1) { // keeps the curve a function of time, and the tangent's direction
            *dv /= *frac;
            *frac = 1;
        }
        *frac = std::max(0.0, *frac);
    };
    double fR, dR, fL, dL;
    control(a.rightBias, a.rightWeight, &fR, &dR);
    control(b.leftBias, b.leftWeight, &fL, &dL);
    // A LINEAR side aims at the other key: both linear make a straight segment [I].
    if (a.rightLinear) {
        fR = 1.0 / 3;
        dR = (b.value - a.value) / 3;
    }
    if (b.leftLinear) {
        fL = 1.0 / 3;
        dL = (a.value - b.value) / 3;
    }
    const double x1 = a.time + fR * dt, y1 = a.value + dR;
    const double x2 = b.time - fL * dt, y2 = b.value + dL;
    const double s = solveBezier(a.time, x1, x2, b.time, std::clamp(t, a.time, b.time));
    return bezier(a.value, y1, y2, b.value, s);
}

double evalCurve(const QList<CurveKey> &keys, double t)
{
    if (keys.isEmpty())
        return 0;
    if (t <= keys.first().time)
        return keys.first().value;
    if (t >= keys.last().time)
        return keys.last().value;
    for (qsizetype i = 0; i + 1 < keys.size(); ++i)
        if (t <= keys[i + 1].time)
            return evalSegment(keys[i], keys[i + 1], t);
    return keys.last().value;
}

bool evalStep(const QList<std::pair<double, bool>> &keys, double t)
{
    if (keys.isEmpty())
        return false;
    bool v = keys.first().second;
    for (const auto &k : keys)
        if (k.first <= t + 1e-9)
            v = k.second;
    return v;
}

qint64 evalIntLinear(const QList<std::pair<double, qint64>> &keys, double t)
{
    if (keys.isEmpty())
        return 0;
    if (t <= keys.first().first)
        return keys.first().second;
    for (qsizetype i = 0; i + 1 < keys.size(); ++i) {
        const auto &a = keys[i], &b = keys[i + 1];
        if (t > b.first)
            continue;
        const double span = b.first - a.first;
        const double f = span > 0 ? (t - a.first) / span : 1.0;
        return std::llround(double(a.second) + f * double(b.second - a.second));
    }
    return keys.last().second;
}

double mapLoopTime(const LoopSettings &l, double first, double last, double t)
{
    const double base = l.loopFromFirstKey ? first : 0.0;
    const double p = last - base;
    if (p <= 0)
        return t;
    if (t > last) {
        if (l.postLoop) {
            if (!l.postInfinite && t - last > l.postCount * p + 1e-9)
                return last;
            const double k = std::floor((t - base) / p + 1e-9);
            double tau = posMod(t - base, p);
            if (std::abs(tau - p) < 1e-9)
                tau = 0;
            // Loop and swing together: every other period runs backwards [I].
            if (l.postSwing && (qint64(k) % 2) == 1)
                return last - tau;
            return base + tau;
        }
        if (l.postSwing) // one backward pass, then the first value (RA§2.3)
            return t <= last + p ? last - (t - last) : base;
        return t;
    }
    if (t < first) {
        if (l.preLoop) {
            // Times before 0 hold the first value (an_preloop) [I].
            if (t < 0 || (!l.preInfinite && first - t > l.preCount * p + 1e-9))
                return first;
            double tau = posMod(t - base, p);
            if (std::abs(tau - p) < 1e-9)
                tau = 0;
            return base + tau;
        }
        if (l.preSwing) // mirrored like the post swing [I]
            return t >= first - (last - first) ? first + (first - t) : last;
        return t;
    }
    return t;
}

namespace {

struct ArcTable {
    QList<double> cumulative; // per sample, from the path start
    QList<Vec3d> points;
};

Vec3d segmentPoint(const PathKey &a, const PathKey &b, double s)
{
    const Vec3d p0 = a.position, p3 = b.position;
    const Vec3d p1 = a.position + a.tangentRight * PathHandleFactor;
    const Vec3d p2 = b.position - b.tangentLeft * PathHandleFactor;
    return {bezier(p0.x, p1.x, p2.x, p3.x, s), bezier(p0.y, p1.y, p2.y, p3.y, s), bezier(p0.z, p1.z, p2.z, p3.z, s)};
}

ArcTable arcTable(const QList<PathKey> &keys)
{
    constexpr int Steps = 2000; // per segment
    ArcTable t;
    t.points.append(keys.first().position);
    t.cumulative.append(0);
    for (qsizetype i = 0; i + 1 < keys.size(); ++i)
        for (int k = 1; k <= Steps; ++k) {
            const Vec3d p = segmentPoint(keys[i], keys[i + 1], double(k) / Steps);
            t.cumulative.append(t.cumulative.last() + (p - t.points.last()).length());
            t.points.append(p);
        }
    return t;
}

Vec3d pointAtFraction(const QList<double> &cumulative, const QList<Vec3d> &points, double fraction)
{
    const double target = std::clamp(fraction, 0.0, 1.0) * cumulative.last();
    const auto it = std::lower_bound(cumulative.begin(), cumulative.end(), target);
    const qsizetype i = std::clamp<qsizetype>(it - cumulative.begin(), 1, cumulative.size() - 1);
    const double l0 = cumulative[i - 1], l1 = cumulative[i];
    const double f = l1 > l0 ? (target - l0) / (l1 - l0) : 0;
    return points[i - 1] + (points[i] - points[i - 1]) * f;
}

// The path position at time t with a ready arc table (none for a single key).
Vec3d evalPathWith(const QList<PathKey> &keys, const QList<double> &cumulative, const QList<Vec3d> &points, double t)
{
    if (keys.isEmpty())
        return {};
    if (t <= keys.first().time)
        return keys.first().position;
    if (t >= keys.last().time)
        return keys.last().position;
    for (qsizetype i = 0; i + 1 < keys.size(); ++i) {
        if (t > keys[i + 1].time)
            continue;
        // The distance moves along the speed handles' curve (RA§3.2; by default the ease).
        CurveKey a = keys[i].speed, b = keys[i + 1].speed;
        a.time = keys[i].time;
        a.value = keys[i].distance;
        b.time = keys[i + 1].time;
        b.value = keys[i + 1].distance;
        return pointAtFraction(cumulative, points, evalSegment(a, b, t) / 100.0);
    }
    return keys.last().position;
}

} // namespace

Vec3d pathPointAtFraction(const QList<PathKey> &keys, double fraction)
{
    if (keys.isEmpty())
        return {};
    if (keys.size() == 1)
        return keys.first().position;
    const ArcTable t = arcTable(keys);
    return pointAtFraction(t.cumulative, t.points, fraction);
}

Vec3d evalPath(const QList<PathKey> &keys, double t)
{
    if (keys.size() < 2)
        return keys.isEmpty() ? Vec3d{} : keys.first().position;
    const ArcTable a = arcTable(keys);
    return evalPathWith(keys, a.cumulative, a.points, t);
}

LoopSettings loopSettings(const codec::SceneChannel &ch)
{
    LoopSettings l;
    l.loopFromFirstKey = ch.loopType.value == 1;
    l.preSwing = ch.preSwing.value;
    l.postSwing = ch.postSwing.value;
    l.preLoop = ch.preLoop.value;
    l.postLoop = ch.postLoop.value;
    l.preInfinite = ch.preLoopInfinite.value;
    l.postInfinite = ch.postLoopInfinite.value;
    if (ch.preLoopCount.present())
        l.preCount = int(ch.preLoopCount.value);
    if (ch.postLoopCount.present())
        l.postCount = int(ch.postLoopCount.value);
    return l;
}

namespace {

CurveKey curveKey(const codec::SceneKey &k, double value, int component)
{
    CurveKey c;
    c.time = k.time.value;
    c.value = value;
    if (component < k.handles.size()) {
        const codec::SceneHandle &h = k.handles[component];
        // The file holds the bias in radians (FX§8.3 [V]: atan(slope)); the curve works in degrees.
        if (h.leftBias.present())
            c.leftBias = degrees(double(h.leftBias.value));
        if (h.leftWeight.present())
            c.leftWeight = h.leftWeight.value;
        if (h.rightBias.present())
            c.rightBias = degrees(double(h.rightBias.value));
        if (h.rightWeight.present())
            c.rightWeight = h.rightWeight.value;
        c.leftLinear = h.leftMode.present() && h.leftMode.value == 1;
        c.rightLinear = h.rightMode.present() && h.rightMode.value == 1;
    }
    return c;
}

} // namespace

std::optional<ChannelValue> evaluateChannel(const codec::SceneChannel &ch, double channelTime)
{
    return PreparedChannel(ch).evaluate(channelTime);
}

PreparedChannel::PreparedChannel(const codec::SceneChannel &ch)
{
    const bool colour = ch.classTag == 0x02DE || ch.classTag == 0x02DD;
    if (ch.keys.isEmpty() && (ch.axes.size() == 3 || (colour && ch.axes.size() == 4))) { // a split channel (S§12.3)
        m_kind = colour ? ChannelValue::Color
                 : ch.classTag == 0x02B2 ? ChannelValue::Position : ch.classTag == 0x02BC ? ChannelValue::Rotation : ChannelValue::Scaling;
        m_split = true;
        m_splitAxes = int(ch.axes.size());
        for (int c = 0; c < m_splitAxes; ++c) {
            const codec::SceneChannel &axis = ch.axes[c];
            for (const codec::SceneKey &k : axis.keys)
                m_curves[c].append(curveKey(k, k.scalar.value, 0));
            if (axis.keys.isEmpty())
                continue;
            m_axisFirst[c] = axis.keys.first().time.value;
            m_axisLast[c] = axis.keys.last().time.value;
            m_axisLoop[c] = loopSettings(axis);
        }
        return;
    }
    if (ch.keys.isEmpty())
        return;
    switch (ch.classTag) {
    case 0x02A9: m_kind = ChannelValue::Float; break;
    case 0x02D0: m_kind = ChannelValue::Bool; break;
    case 0x02B2: m_kind = ChannelValue::Position; break;
    case 0x02BC: m_kind = ChannelValue::Rotation; break;
    case 0x02C7: m_kind = ChannelValue::Scaling; break;
    case 0x02AC: m_kind = ChannelValue::Int; break; // plugin INT parameters (plugins B1)
    case 0x02BB: return; // a plugin button: its keys press it, no value (TL§1.5, S§12.3)
    default: return;
    }
    m_first = ch.keys.first().time.value;
    m_last = ch.keys.last().time.value;
    m_loop = loopSettings(ch);
    switch (m_kind) {
    case ChannelValue::Float:
        for (const codec::SceneKey &k : ch.keys)
            m_curves[0].append(curveKey(k, k.scalar.value, 0));
        break;
    case ChannelValue::Int:
        for (const codec::SceneKey &k : ch.keys)
            m_ints.append({k.time.value, qint32(k.integer.value)});
        break;
    case ChannelValue::Bool:
        for (const codec::SceneKey &k : ch.keys)
            m_bools.append({k.time.value, k.flag.value != 0});
        break;
    case ChannelValue::Rotation:
    case ChannelValue::Scaling:
        for (int c = 0; c < 3; ++c)
            for (const codec::SceneKey &k : ch.keys)
                m_curves[c].append(curveKey(k, k.vector.value[size_t(c)], c));
        break;
    case ChannelValue::Position: {
        for (qsizetype i = 0; i < ch.keys.size(); ++i) {
            PathKey k;
            k.time = ch.keys[i].time.value;
            k.distance = ch.keys[i].scalar.value;
            k.speed = curveKey(ch.keys[i], k.distance, 0);
            if (i < ch.path.size()) {
                const codec::ScenePathPoint &p = ch.path[i];
                auto vec = [](const codec::Field<codec::Vec3> &f) { return Vec3d{f.value[0], f.value[1], f.value[2]}; };
                k.position = vec(p.position);
                k.tangentLeft = vec(p.leftTangent);
                k.tangentRight = vec(p.rightTangent);
            }
            m_path.append(k);
        }
        if (m_path.size() >= 2) {
            ArcTable a = arcTable(m_path);
            m_arcLength = std::move(a.cumulative);
            m_arcPoints = std::move(a.points);
        }
        break;
    }
    case ChannelValue::Unknown:
    case ChannelValue::Color:
        break;
    }
}

std::optional<ChannelValue> PreparedChannel::evaluate(double channelTime) const
{
    if (m_kind == ChannelValue::Unknown)
        return std::nullopt;
    ChannelValue v;
    v.kind = m_kind;
    if (m_split) {
        v.axes = 0;
        for (int c = 0; c < m_splitAxes; ++c)
            if (!m_curves[c].isEmpty()) {
                v.axes |= 1u << c;
                const double value = evalCurve(m_curves[c], mapLoopTime(m_axisLoop[c], m_axisFirst[c], m_axisLast[c], channelTime));
                if (m_kind == ChannelValue::Color)
                    v.color[c] = value;
                else
                    (c == 0 ? v.vector.x : c == 1 ? v.vector.y : v.vector.z) = value;
            }
        return v;
    }
    const double t = mapLoopTime(m_loop, m_first, m_last, channelTime);
    switch (m_kind) {
    case ChannelValue::Float:
        v.scalar = evalCurve(m_curves[0], t);
        break;
    case ChannelValue::Int:
        v.scalar = double(evalIntLinear(m_ints, t));
        break;
    case ChannelValue::Bool:
        v.flag = evalStep(m_bools, t);
        break;
    case ChannelValue::Rotation:
    case ChannelValue::Scaling:
        v.vector = {evalCurve(m_curves[0], t), evalCurve(m_curves[1], t), evalCurve(m_curves[2], t)};
        break;
    case ChannelValue::Position:
        v.vector = m_path.size() < 2 ? (m_path.isEmpty() ? Vec3d{} : m_path.first().position)
                                     : evalPathWith(m_path, m_arcLength, m_arcPoints, t);
        break;
    case ChannelValue::Unknown:
    case ChannelValue::Color:
        return std::nullopt;
    }
    return v;
}

} // namespace obc::render
