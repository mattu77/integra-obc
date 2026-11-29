// The SplinePath geometry plugin (specs/plugins/b4b.md PB4B§11): a spline through editable
// nodes (X Y Z + Add / Move / Remove / Clear with `Node`, −1 = append [V]), swept as a tube
// of radius `Width` (12 sides, one strip of 26 vertices per segment: 2 nodes → 26 / 1 [V]) or
// a band of half-width Width/2 in the XY / XZ / YZ plane (one strip [V]). `Length` is an
// output: the path length after every edit; a SET below it draws that much of the path, a
// SET at or above it (or 0) reads the full length again [V]. The nodes live in the hidden
// `data` (the stored type-17 blob of PB4B§16, kept here as text). Model [I]: a Catmull-Rom
// spline sampled by recursive bisection with the flatness Threshold/10; the measured segment
// counts of curved paths (145, 241 …) and the overshoot are approximate. `Node` clamps at
// 1000 [V]. `Arrow` adds one fan at the end; TextureStretchingMode only maps the texture.
#include "SplinePathParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::SplinePath;

namespace {

constexpr uint32_t P_data = ParamCount;

const obc::ParamList &allParams()
{
    static const obc::ParamList list = [] {
        obc::ParamList l = params();
        l.append(obc::Param(OBC_PARAM_STRING, "data", "data").text("").maxLength(65000).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR));
        return l;
    }();
    return list;
}

std::vector<Vec3d> parseNodes(std::string_view s)
{
    std::vector<Vec3d> out;
    size_t start = 0;
    while (start < s.size()) {
        size_t end = s.find(';', start);
        if (end == std::string_view::npos)
            end = s.size();
        const std::vector<double> v = numberList(s.substr(start, end - start));
        if (v.size() == 3)
            out.push_back({v[0], v[1], v[2]});
        start = end + 1;
    }
    return out;
}

std::string serialize(const std::vector<Vec3d> &nodes)
{
    std::string s;
    for (size_t i = 0; i < nodes.size(); ++i)
        s += (i ? ";" : "") + numberText(nodes[i].x) + " " + numberText(nodes[i].y) + " " + numberText(nodes[i].z);
    return s;
}

Vec3d sub(const Vec3d &a, const Vec3d &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3d add(const Vec3d &a, const Vec3d &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3d mul(const Vec3d &a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double len(const Vec3d &a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
Vec3d unit(const Vec3d &a)
{
    const double l = len(a);
    return l > 1e-12 ? mul(a, 1 / l) : Vec3d{1, 0, 0};
}
using obc::math::cross;

// Catmull-Rom (uniform) with the ends' tangents from their neighbours.
struct Spline {
    std::vector<Vec3d> n;
    Vec3d tangent(size_t i) const
    {
        if (n.size() < 2)
            return {1, 0, 0};
        if (i == 0)
            return sub(n[1], n[0]);
        if (i + 1 >= n.size())
            return sub(n[i], n[i - 1]);
        return mul(sub(n[i + 1], n[i - 1]), 0.5);
    }
    Vec3d at(size_t span, double t) const
    {
        const Vec3d &p0 = n[span], &p1 = n[span + 1];
        const Vec3d m0 = tangent(span), m1 = tangent(span + 1);
        const double t2 = t * t, t3 = t2 * t;
        const double h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
        return add(add(mul(p0, h00), mul(m0, h10)), add(mul(p1, h01), mul(m1, h11)));
    }
    Vec3d derivative(size_t span, double t) const
    {
        const Vec3d &p0 = n[span], &p1 = n[span + 1];
        const Vec3d m0 = tangent(span), m1 = tangent(span + 1);
        const double t2 = t * t;
        const double d00 = 6 * t2 - 6 * t, d10 = 3 * t2 - 4 * t + 1, d01 = -6 * t2 + 6 * t, d11 = 3 * t2 - 2 * t;
        return add(add(mul(p0, d00), mul(m0, d10)), add(mul(p1, d01), mul(m1, d11)));
    }
};

struct Sample {
    Vec3d p, t; // point, unit tangent
    double s;   // arc length
};

void subdivide(const Spline &sp, size_t span, double t0, double t1, double tol, int depth, std::vector<std::pair<size_t, double>> &out)
{
    const Vec3d a = sp.at(span, t0), b = sp.at(span, t1), mid = sp.at(span, (t0 + t1) / 2);
    const Vec3d chordMid = mul(add(a, b), 0.5);
    if (depth >= 10 || len(sub(mid, chordMid)) <= tol) {
        out.push_back({span, t1});
        return;
    }
    subdivide(sp, span, t0, (t0 + t1) / 2, tol, depth + 1, out);
    subdivide(sp, span, (t0 + t1) / 2, t1, tol, depth + 1, out);
}

std::vector<Sample> sample(const std::vector<Vec3d> &nodes, double threshold)
{
    std::vector<Sample> out;
    if (nodes.size() < 2)
        return out;
    Spline sp{nodes};
    std::vector<std::pair<size_t, double>> ts{{0, 0.0}};
    for (size_t i = 0; i + 1 < nodes.size(); ++i)
        subdivide(sp, i, 0, 1, std::max(0.01, threshold / 10), 0, ts);
    double s = 0;
    for (size_t k = 0; k < ts.size(); ++k) {
        const Vec3d p = sp.at(ts[k].first, ts[k].second);
        if (k > 0)
            s += len(sub(p, out.back().p));
        out.push_back({p, unit(sp.derivative(ts[k].first, ts[k].second)), s});
    }
    return out;
}

double pathLength(const std::vector<Vec3d> &nodes, double threshold)
{
    const auto s = sample(nodes, threshold);
    return s.empty() ? 0 : s.back().s;
}

// Cuts the sampled path at the arc length `drawn` (interpolating the last point).
void cut(std::vector<Sample> &s, double drawn)
{
    if (s.size() < 2 || drawn <= 0 || drawn >= s.back().s)
        return;
    size_t k = 1;
    while (k < s.size() && s[k].s < drawn)
        ++k;
    if (k >= s.size())
        return;
    const double f = (drawn - s[k - 1].s) / std::max(1e-12, s[k].s - s[k - 1].s);
    Sample end{add(s[k - 1].p, mul(sub(s[k].p, s[k - 1].p), f)), s[k - 1].t, drawn};
    s.resize(k);
    s.push_back(end);
}

void frame(const Vec3d &t, Vec3d &n, Vec3d &b)
{
    Vec3d up = std::abs(t.y) > 0.9 ? Vec3d{0, 0, 1} : Vec3d{0, 1, 0};
    b = unit(cross(t, up)); // points sideways
    n = unit(cross(b, t));  // points up-ish
}

void buildPath(const obc::Params &params, MeshOut &m)
{
    const std::vector<Vec3d> nodes = parseNodes(params.str(P_data));
    if (nodes.size() < 2)
        return;
    const double width = std::max(10.0, params.f(P_Width)), threshold = std::max(10.0, params.f(P_Threshold));
    const int mode = std::clamp(int(params.i(P_Mode)), 0, 3);
    const bool arrow = params.b(P_Arrow);
    const double arrowLen = std::max(20.0, params.f(P_ArrowLength)), arrowWidth = std::max(20.0, params.f(P_ArrowWidth));
    std::vector<Sample> s = sample(nodes, threshold);
    if (s.size() < 2)
        return;
    const double total = s.back().s;
    const double drawn = params.f(P_Length);
    if (drawn > 0 && drawn < total)
        cut(s, drawn);
    const double shown = s.back().s;
    const int stretch = int(params.i(P_TextureStretchingMode));
    auto u = [&](const Sample &q) { return stretch == 0 && shown > 0 ? q.s / shown : (stretch == 1 ? q.s / std::max(1.0, width) : 0.0); };
    if (mode == 0) {
        constexpr int Sides = 12;
        const double r = width;
        auto ringPoint = [&](const Sample &q, int k, Vec3d &pos, Vec3d &nrm) {
            Vec3d n, b;
            frame(q.t, n, b);
            const double a = 2 * Pi * k / Sides;
            nrm = add(mul(n, std::cos(a)), mul(b, std::sin(a)));
            pos = add(q.p, mul(nrm, r));
        };
        m.builder().reserve(uint32_t(26 * (s.size() - 1)) + (arrow ? Sides + 2 : 0), uint32_t(s.size() - 1 + (arrow ? 1 : 0)));
        for (size_t i = 0; i + 1 < s.size(); ++i) {
            m.beginPrimitive(P::TriangleStrip);
            for (int k = 0; k <= Sides; ++k) {
                Vec3d pa, na, pb, nb;
                ringPoint(s[i], k % Sides, pa, na);
                ringPoint(s[i + 1], k % Sides, pb, nb);
                m.add(vtx(pb.x, pb.y, pb.z, u(s[i + 1]), double(k) / Sides, nb));
                m.add(vtx(pa.x, pa.y, pa.z, u(s[i]), double(k) / Sides, na));
            }
            m.endPrimitive();
        }
        if (arrow) {
            const Sample &e = s.back();
            const Vec3d tip = add(e.p, mul(e.t, arrowLen));
            m.beginPrimitive(P::TriangleFan);
            m.add(vtx(tip.x, tip.y, tip.z, 1, 0.5, e.t));
            Vec3d n, b;
            frame(e.t, n, b);
            for (int k = 0; k <= Sides; ++k) {
                const double a = 2 * Pi * k / Sides;
                const Vec3d d = add(mul(n, std::cos(a)), mul(b, std::sin(a)));
                const Vec3d q = add(e.p, mul(d, arrowWidth / 2));
                m.add(vtx(q.x, q.y, q.z, 1, double(k) / Sides, d));
            }
            m.endPrimitive();
        }
        return;
    }
    // Bands: the offset lies in the band's plane, perpendicular to the tangent.
    const Vec3d planeNormal = mode == 1 ? Vec3d{0, 0, 1} : (mode == 2 ? Vec3d{0, 1, 0} : Vec3d{1, 0, 0});
    auto side = [&](const Vec3d &t) {
        Vec3d o = cross(planeNormal, t);
        if (len(o) < 1e-9)
            o = cross(planeNormal, Vec3d{std::abs(planeNormal.x) < 0.9 ? 1.0 : 0.0, std::abs(planeNormal.x) < 0.9 ? 0.0 : 1.0, 0});
        return unit(o);
    };
    const double hw = width / 2;
    m.builder().reserve(uint32_t(2 * s.size()) + (arrow ? 3 : 0), 1 + (arrow ? 1 : 0));
    m.beginPrimitive(P::TriangleStrip);
    for (const Sample &q : s) {
        const Vec3d o = side(q.t);
        const Vec3d a = add(q.p, mul(o, hw)), b = sub(q.p, mul(o, hw));
        m.add(vtx(a.x, a.y, a.z, u(q), 1, planeNormal));
        m.add(vtx(b.x, b.y, b.z, u(q), 0, planeNormal));
    }
    m.endPrimitive();
    if (arrow) {
        const Sample &e = s.back();
        const Vec3d o = side(e.t);
        const Vec3d tip = add(e.p, mul(e.t, arrowLen)), a = add(e.p, mul(o, arrowWidth / 2)), b = sub(e.p, mul(o, arrowWidth / 2));
        m.beginPrimitive(P::Triangles);
        m.add(vtx(a.x, a.y, a.z, 1, 1, planeNormal));
        m.add(vtx(b.x, b.y, b.z, 1, 0, planeNormal));
        m.add(vtx(tip.x, tip.y, tip.z, 1, 0.5, planeNormal));
        m.endPrimitive();
    }
    m.note = "SplinePath: spline type and segment counts approximate (PB4B§11)";
}

} // namespace

class SplinePathGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/SplinePath.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return allParams(); }

    void onLoad(obc::Context &ctx) { refreshLength(ctx, true); }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (m_busy)
            return;
        if (index == P_Node && ctx.params().f(P_Node) > 1000) {
            m_busy = true;
            ctx.setParam(P_Node, 1000); // clamps at 1000 although the descriptor says 2.1·10⁹ [V]
            m_busy = false;
        } else if (index == P_Length || index == P_Threshold) {
            refreshLength(ctx, index == P_Threshold);
        }
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        const obc::Params p = ctx.params();
        std::vector<Vec3d> nodes = parseNodes(p.str(P_data));
        const long node = p.i(P_Node);
        const Vec3d v{p.f(P_X), p.f(P_Y), p.f(P_Z)};
        if (index == P_Add) {
            if (node >= 1 && size_t(node) <= nodes.size())
                nodes.insert(nodes.begin() + node - 1, v);
            else
                nodes.push_back(v);
        } else if (index == P_Move) {
            if (node >= 1 && size_t(node) <= nodes.size())
                nodes[size_t(node - 1)] = v;
            else
                return;
        } else if (index == P_Remove) {
            if (node >= 1 && size_t(node) <= nodes.size())
                nodes.erase(nodes.begin() + node - 1);
            else if (node < 0 && !nodes.empty())
                nodes.pop_back();
            else
                return;
        } else if (index == P_Clear) {
            nodes.clear();
        } else {
            return;
        }
        m_busy = true;
        ctx.setParamText(P_data, serialize(nodes));
        ctx.setParam(P_Length, pathLength(nodes, std::max(10.0, p.f(P_Threshold))));
        m_busy = false;
    }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        buildPath(params, m);
        m.finish();
        return OBC_OK;
    }

private:
    // Length reads the path length unless a smaller positive value was set [V].
    void refreshLength(obc::Context &ctx, bool force)
    {
        const obc::Params p = ctx.params();
        const double full = pathLength(parseNodes(p.str(P_data)), std::max(10.0, p.f(P_Threshold)));
        const double v = p.f(P_Length);
        if (force || v <= 0 || v > full) {
            if (v != full) {
                m_busy = true;
                ctx.setParam(P_Length, full);
                m_busy = false;
            }
        }
    }
    bool m_busy = false;
};

OBC_PLUGIN_MODULE("org.integra.obc.splinepath", OBC_VERSION(1, 0, 0), "Spline Path geometry (tube or band along editable nodes)", SplinePathGeometry)
