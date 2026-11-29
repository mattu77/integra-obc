// Animation evaluation at a time t (specs/render/animation.md, cited RA§n):
// time-weighted cubic Bézier segments, default handles, loops and swings, bool
// steps and position paths traversed by arc length. Pure functions; the
// scene evaluator applies the values (SceneEvaluator.cpp).
#pragma once

#include "RenderMath.h"

#include <QList>
#include <QString>

#include <optional>

namespace obc::codec {
struct SceneChannel;
} // namespace obc::codec

namespace obc::render {

// One key of a value curve; weights are fractions (file 0243/0247: 0.3),
// biases in degrees (RA§2.1; the file 0241/0245 holds radians, S§12.4.1 / FX§8.3).
struct CurveKey {
    double time = 0;
    double value = 0;
    double leftBias = 0, leftWeight = 0.3;
    double rightBias = 0, rightWeight = 0.3;
    bool leftLinear = false, rightLinear = false; // LINEAR: that side ignores bias and weight [I]
};

// Value between two keys at time t ∈ [a.time, b.time] (RA§2.1).
double evalSegment(const CurveKey &a, const CurveKey &b, double t);
// Whole curve: first/last value outside the key range (RA§2.2).
double evalCurve(const QList<CurveKey> &keys, double t);
// Step function of bool keys: the last key with time <= t (RA§2.4).
bool evalStep(const QList<std::pair<double, bool>> &keys, double t);
// Int channel (plugin parameters, specs/plugins/omo.md §2): the linear
// interpolation of the keys rounded to the nearest integer, first/last value
// outside the key range.
qint64 evalIntLinear(const QList<std::pair<double, qint64>> &keys, double t);

// Loop / swing fields of a channel (S§12.3, RA§2.3).
struct LoopSettings {
    bool preSwing = false, postSwing = false;
    bool preLoop = false, postLoop = false;
    bool preInfinite = false, postInfinite = false;
    int preCount = 1, postCount = 1;
    bool loopFromFirstKey = false; // LOOP_FROM_FIRST_KEYFRAME (02D5)
};
// Maps a channel time to the time at which the key curve is evaluated.
double mapLoopTime(const LoopSettings &loop, double firstKeyTime, double lastKeyTime, double t);

// Position channel: path through the key positions plus a speed curve over
// the distance in percent of the path length (RA§3).
struct PathKey {
    CurveKey speed; // the speed handles of the distance curve
    double time = 0;
    double distance = 0; // percent of the total arc length (05C7)
    Vec3d position, tangentLeft, tangentRight; // 0615, 0644, 0645
};
constexpr double PathHandleFactor = 1.30; // RA§3.1 (fit, R-A3)
Vec3d evalPath(const QList<PathKey> &keys, double t);
// The point at arc length fraction `fraction` (0..1) of the whole path.
Vec3d pathPointAtFraction(const QList<PathKey> &keys, double fraction);

// A channel of the scene model evaluated at its local time.
struct ChannelValue {
    enum Kind { Float, Bool, Position, Rotation, Scaling, Int, Unknown, Color };
    Kind kind = Unknown;
    double scalar = 0; // Float; Int (already rounded)
    bool flag = false;
    Vec3d vector;
    unsigned axes = 7; // the axes of `vector` the channel drives (a split channel: those with keys)
    double color[4] = {0, 0, 0, 1}; // Color (a split colour channel, FX§8.2): the components in `axes` (bits 0–3)
};
LoopSettings loopSettings(const codec::SceneChannel &channel);
std::optional<ChannelValue> evaluateChannel(const codec::SceneChannel &channel, double channelTime);

// A channel decoded once for repeated evaluation (playback, NF§2): the key
// curves, loop settings and the arc-length table of a position path are
// built in the constructor, so evaluate() neither allocates nor resamples
// the path. evaluate() gives exactly evaluateChannel()'s values.
class PreparedChannel
{
public:
    explicit PreparedChannel(const codec::SceneChannel &channel);
    std::optional<ChannelValue> evaluate(double channelTime) const;

private:
    ChannelValue::Kind m_kind = ChannelValue::Unknown;
    LoopSettings m_loop;
    double m_first = 0, m_last = 0;
    QList<CurveKey> m_curves[4];
    int m_splitAxes = 3;
    bool m_split = false; // one float curve per axis, each with its own range and loop
    LoopSettings m_axisLoop[4];
    double m_axisFirst[4] = {0, 0, 0, 0}, m_axisLast[4] = {0, 0, 0, 0};
    QList<std::pair<double, qint64>> m_ints;
    QList<std::pair<double, bool>> m_bools;
    QList<PathKey> m_path;
    QList<double> m_arcLength; // cumulative, per path sample
    QList<Vec3d> m_arcPoints;
};

} // namespace obc::render
