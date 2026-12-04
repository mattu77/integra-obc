// The common model of the ContainerFx plugins (specs/plugins/b4c.md PB4C§1): the nine-parameter
// timing block (the TextFX timing of PB4A§2.3 with the owner's active children in place of the
// characters, shared through TextFxKit), the child order keys (PB4C-Q1), anchors on the child's
// object-space box, the draw-time composition M_child · T(pivot) · Fx · T(−pivot), the per-child
// result table the draw hooks read, colours, the seeded generators of the approximate plugins
// and the PathFinder path model PathFinder writes and CFxPlusPlus follows (PB4E§11, PB4C§9).
// No Qt; compiled into each CFx module and into the B4c test.
#pragma once

#include <obc/math.hpp>
#include <obc/plugin.h>

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace obc { class Context; class Params; }

namespace obc::cfx {

using Mat4 = obc::math::Mat4;
using Vec3 = obc::math::Vec3;

// The common parameter block: indices 0 … 8 in every CFx class with the block (CFxArrange and
// CFx2DFollow have none).
enum CommonParam : uint32_t {
    C_progress, C_progress_type, C_direction, C_interpolate, C_effect_range, C_wave_center_size, C_random_seed_base,
    C_container_order, C_container_direction,
};
enum Direction { Start = 0, End = 1, Random = 2, Static = 3, Wave = 4, Center = 5, TwoCenter = 6 };

struct Timing {
    double progress = 0;     // clamped to 100 by the plugin (PB4C§0, PB4C-Q2)
    int progressType = 0;    // 0 Absolute (T = 100), 1 Relative (T = 10·N)
    int direction = Start;
    int interpolate = 1;     // 0 Linear, 1 Soft
    double effectRange = 1;
    double waveCenter = 25;  // percent
    int seed = 1;
    int order = 1;           // container_order: 0 Tree, 1 Horizontal, 2 Vertical
    int orderDirection = 0;  // container_direction: 0 Left, 1 Right
};
Timing timingFrom(const obc::Params &p);
// `progress` SETs above 100 read back as 100 (PB4C§0): called from on_param_changed; true when it
// clamped (the host calls on_param_changed again with the clamped value).
bool clampProgress(obc::Context &ctx, uint32_t index, uint32_t progressIndex = C_progress);

// One active direct child of the owner, in effect order.
struct Child {
    OBCNode node{};
    int treeIndex = 0;       // among the owner's children (all of them)
    Vec3 position{};         // stored position in the owner's space
    Vec3 rotation{}, scaling{1, 1, 1};
    OBCBox box{};            // object-space box (own geometry with its subtree)
};
// The owner's active children sorted by the order keys of PB4C§1 (Horizontal: stored y, top
// first, ties by x; Vertical: x ascending, Right descending; Tree: as stored).
std::vector<Child> children(const obc::Context &ctx, OBCNode owner, int order, int orderDirection);
// The weight f_i ∈ [0, 1] of child i of n (PB4C§1 = PB4A§2.3); `approximate` set for Random.
std::vector<double> weights(const Timing &t, size_t n, bool *approximate = nullptr);

// Anchors (PB4C§1): h 0 Left / 1 Center / 2 Right, v 0 Top / 1 Center / 2 Bottom on the child's box
// (an invalid box: the origin).
Vec3 anchorPoint(int h, int v, const OBCBox &box);
// T(pivot) · fx · T(−pivot).
Mat4 aboutPivot(const Vec3 &pivot, const Mat4 &fx);
// local = local · m (the effect in the child's local frame after its own transformation).
void applyAfter(OBCMat4 &local, const Mat4 &m);
// local = m · local (the effect in the owner's space before the child's transformation).
void applyBefore(OBCMat4 &local, const Mat4 &m);
Mat4 toMat(const OBCMat4 &m);
OBCMat4 fromMat(const Mat4 &m);
// Rx(x)·Ry(y)·Rz(z) in degrees (the container order XYZ).
Mat4 rotationXYZ(const Vec3 &deg);
// The Euler triple (degrees) of a rotation matrix in the XYZ order (R = Rx·Ry·Rz).
Vec3 eulerXYZ(const Mat4 &r);

// Colours: the per-component linear interpolation (PB4C§4, no truncation).
OBCColor lerp(const OBCColor &a, const OBCColor &b, double f);

// The seeded generators (own, PB4A-Q7): a number in [0, 1) of (seed, a, b, c), a permutation.
double unitHash(uint64_t seed, uint64_t a, uint64_t b, uint64_t c = 0);
std::vector<int> permutation(int n, int seed);

// The per-child results of an execute, read by the draw hooks (owner handle → values).
struct ChildFx {
    uint64_t node = 0;
    Mat4 after = Mat4::identity();   // applied after the child's matrix
    Mat4 before = Mat4::identity();  // applied before it (owner space)
    bool hasAfter = false, hasBefore = false;
    double alpha = 1;
    bool hasAlpha = false;
    OBCColor color{1, 1, 1, 1};
    bool hasColor = false;
};
class ChildFxTable
{
public:
    void clear() { m_fx.clear(); }
    ChildFx &add(uint64_t node)
    {
        m_fx.push_back(ChildFx{});
        m_fx.back().node = node;
        return m_fx.back();
    }
    const ChildFx *find(uint64_t node) const
    {
        for (const ChildFx &f : m_fx)
            if (f.node == node)
                return &f;
        return nullptr;
    }
    // The hook bodies shared by every CFx plugin.
    void adjustMatrix(OBCNode owner, OBCMat4 &local) const;
    void adjustAlpha(OBCNode owner, double &alpha) const;
    void adjustColor(OBCNode owner, OBCColor &color) const;
    size_t size() const { return m_fx.size(); }

private:
    std::vector<ChildFx> m_fx;
};

// A piecewise-linear curve "t v t v …" in 0 … 1 (CFxPlusPlus curves, PB4C§9); `fallback` for an
// empty / unparsable string.
// The numbers of a space-separated list (C locale); text between them is skipped.
std::vector<double> numbers(std::string_view text);
double curveValue(std::string_view curve, double t, double fallback);

// The PathFinder path (specs/plugins/b4e.md PB4E§11, resolves PB4C-Q7): the shape's path points,
// the value keys (time, percent) eased with the default Bézier (time handles 0.3 / 0.7, flat value
// handles) and the arc-length lookup on the spline through the points (linear for iSmoothLevel 0
// [V], Catmull-Rom for the smooth levels [I, PB4E-Q1]). The host evaluates the same model for the
// Position channel PathFinder writes (src/render/PathAnimation, SCEN v4); CFxPlusPlus samples it at
// its children's parameters.
struct PathShape {
    int shape = 1, smooth = 3, direction = 0; // iShapeType 0 Circle, 1 Wave, 2 Spring, 3 Line
    int lineAxis = 0, lineRes = 4;
    double lineLength = 500;
    int circleAxis = 0, circleRes = 4;
    double circleRadius = 150, circleStart = 0;
    int waveAxis = 0, waveRes = 4, waveCount = 2;
    double waveLength = 200, waveAmplitude = 80, waveStart = 0;
    int springAxis = 0, springType = 0, springRes = 4, springCount = 2;
    double springRadius = 200, springRadiusChange = 0, springDistance = 50;
    double totalTime = 10;
};
// The path points of a fresh build (PB4E§11 formulas) [V 72 cases].
std::vector<Vec3> pathShapePoints(const PathShape &s);
// The resolution parameter of the shape (nCircleRes …) and whether a change of it resamples the
// existing path instead of rebuilding it (Wave, Spring, Line; Circle rebuilds) [V].
int pathResolution(const PathShape &s);
bool resolutionResamples(int shape);
// The number of points the shape's formulas give at its resolution.
size_t pathPointCount(const PathShape &s);

class PathModel
{
public:
    std::vector<Vec3> points;
    std::vector<std::pair<double, double>> keys{{0, 0}, {10, 100}}; // (time, percent)
    bool smooth = true;

    void prepare(); // after filling points / smooth
    bool valid() const { return m_cum.size() >= 2 && m_cum.back() > 0; }
    double totalTime() const { return keys.empty() ? 0 : keys.back().first; }
    double value(double t) const; // percent at time t (clamped to the keys)
    // The point / unit tangent at arc-length fraction f; outside 0 … 1 along the end tangents.
    Vec3 pointAt(double f) const;
    Vec3 tangentAt(double f) const;
    Vec3 at(double t) const { return pointAt(value(t) / 100.0); }
    // `n` points of this path at the times T·k/(n − 1) (a resolution change, PB4E§11) [V linear].
    std::vector<Vec3> resampled(size_t n) const;

private:
    std::vector<Vec3> m_samples;
    std::vector<double> m_cum;
};

// The default ease of one key interval (time fraction → value fraction).
double pathEase(double u);

// The PathFinder values of an instance, by parameter name (SKA§6.5); the defaults without one.
PathShape readPathFinder(const obc::Context &ctx, OBCInstance inst);

} // namespace obc::cfx
