// The SplineStrip geometry plugin (specs/plugins/b4b.md PB4B§12, V3 only): nodes kept in the
// visible `Storage` string, "x y z tc#" per node with %f formatting [V]; `AddNode` appends
// X Y Z TC and rewrites PathNodeIndex (the count), PathLength (0) and ShowPath (0) as the
// original does [V]; `RemoveNode` removed nothing in the original [V] and does nothing here;
// `ClearStorage` empties the list [V]; `MoveNode` rewrites node PathNodeIndex (0-based) [I].
// Node markers of half-size 2.5·NodeSize [V]. The strip itself is frame-built in the original
// (no geometry without a frame, PB4B§12 [V]); OBC builds it whenever the geometry is needed
// [I, D]: a Catmull-Rom path through the nodes sampled in PathSteps steps from PathStart over
// PathLength (0 = the rest of the path), swept with a Line (band of ShapeWidth), Circle (tube
// ShapeWidth × ShapeHeight) or Rectangle shape rotated by ShapeRotation, organic width
// modulation, terminations / arrows of the Object sizes, flipped normals, the Color as
// vertex colour. Time code, terrain alignment, regular sampling, tolerance and buffering are
// not modelled. Gate G-B4b-4 is visual.
#include "SplineStripParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::SplineStrip;

namespace {

struct Node {
    Vec3d p;
    long tc = 0;
};

std::vector<Node> parseStorage(std::string_view s)
{
    std::vector<Node> out;
    size_t start = 0;
    while (start < s.size()) {
        size_t end = s.find('#', start);
        if (end == std::string_view::npos)
            end = s.size();
        const std::vector<double> v = numberList(s.substr(start, end - start));
        if (v.size() >= 3)
            out.push_back({{v[0], v[1], v[2]}, v.size() > 3 ? long(v[3]) : 0L});
        start = end + 1;
    }
    return out;
}

std::string serialize(const std::vector<Node> &nodes)
{
    std::string s;
    for (const Node &n : nodes)
        s += numberText(n.p.x, 6) + " " + numberText(n.p.y, 6) + " " + numberText(n.p.z, 6) + " " + std::to_string(n.tc) + "#";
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

struct Path {
    std::vector<Vec3d> n;
    Vec3d tangent(size_t i) const
    {
        if (i == 0)
            return sub(n[1], n[0]);
        if (i + 1 >= n.size())
            return sub(n[i], n[i - 1]);
        return mul(sub(n[i + 1], n[i - 1]), 0.5);
    }
    Vec3d at(double u) const // u ∈ [0, spans]
    {
        const size_t span = std::min(size_t(std::floor(u)), n.size() - 2);
        const double t = u - span, t2 = t * t, t3 = t2 * t;
        const Vec3d m0 = tangent(span), m1 = tangent(span + 1);
        return add(add(mul(n[span], 2 * t3 - 3 * t2 + 1), mul(m0, t3 - 2 * t2 + t)), add(mul(n[span + 1], -2 * t3 + 3 * t2), mul(m1, t3 - t2)));
    }
};

struct Sample {
    Vec3d p, t;
    double s;
};

void cube(MeshOut &m, const Vec3d &c, double h, const OBCColor &col)
{
    static const int faces[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};
    static const Vec3d normals[6] = {{0, 0, -1}, {0, 0, 1}, {0, -1, 0}, {0, 1, 0}, {-1, 0, 0}, {1, 0, 0}};
    auto corner = [&](int k) { return Vec3d{c.x + ((k & 1) ? h : -h), c.y + ((k & 2) ? h : -h), c.z + ((k & 4) ? h : -h)}; };
    for (int f = 0; f < 6; ++f) {
        // The face loop a b c d as the strip a b d c, counter-clockwise seen from the normal's
        // side (PRX§1.5), else b a c d.
        const int *q = faces[f];
        const Vec3d e1 = corner(q[1]) - corner(q[0]), e2 = corner(q[3]) - corner(q[0]);
        const Vec3d g{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
        const bool ccw = dot(g, normals[f]) >= 0;
        const int order[4] = {ccw ? q[0] : q[1], ccw ? q[1] : q[0], ccw ? q[3] : q[2], ccw ? q[2] : q[3]};
        m.beginPrimitive(P::TriangleStrip);
        for (int k : order) {
            OBCVertex v = vtx(c.x + ((k & 1) ? h : -h), c.y + ((k & 2) ? h : -h), c.z + ((k & 4) ? h : -h), (k & 1) ? 1 : 0, (k & 2) ? 1 : 0, normals[f]);
            v.r = col.r;
            v.g = col.g;
            v.b = col.b;
            v.a = col.a;
            m.add(v);
        }
        m.endPrimitive();
    }
}

void strip(const obc::Params &p, MeshOut &m)
{
    const std::vector<Node> nodes = parseStorage(p.str(P_Storage));
    const OBCColor col = p.color(P_Color);
    // Markers of a fixed half-size 2.5 at the origin and at every node (the box is theirs [V];
    // NodeSize changes nothing measurable).
    const double marker = 2.5;
    m.vertexColors = true;
    cube(m, {0, 0, 0}, marker, col);
    for (const Node &n : nodes)
        cube(m, n.p, marker, col);
    if (nodes.size() < 2)
        return;
    Path path;
    for (const Node &n : nodes)
        path.n.push_back(n.p);
    // The path sampled finely for its arc length, then re-sampled in PathSteps steps.
    const int fine = 32 * int(nodes.size() - 1);
    std::vector<Sample> raw;
    for (int i = 0; i <= fine; ++i) {
        const double u = double(nodes.size() - 1) * i / fine;
        Sample s{path.at(u), {}, 0};
        if (i > 0)
            s.s = raw.back().s + len(sub(s.p, raw.back().p));
        raw.push_back(s);
    }
    const double total = raw.back().s;
    const double start = std::clamp(p.f(P_PathStart), 0.0, total);
    const double lengthParam = std::max(0.0, p.f(P_PathLength));
    const double end = lengthParam > 0 ? std::min(total, start + lengthParam) : total;
    if (end <= start + 1e-9)
        return;
    const int steps = std::clamp(int(p.i(P_PathSteps)), 2, 10000);
    auto atLength = [&](double s) {
        size_t k = 1;
        while (k + 1 < raw.size() && raw[k].s < s)
            ++k;
        const double f = std::clamp((s - raw[k - 1].s) / std::max(1e-12, raw[k].s - raw[k - 1].s), 0.0, 1.0);
        Sample out{add(raw[k - 1].p, mul(sub(raw[k].p, raw[k - 1].p), f)), unit(sub(raw[k].p, raw[k - 1].p)), s};
        return out;
    };
    std::vector<Sample> s;
    for (int i = 0; i <= steps; ++i)
        s.push_back(atLength(start + (end - start) * i / steps));
    const int shape = std::clamp(int(p.i(P_Shape)), 0, 2), orientation = std::clamp(int(p.i(P_ShapeOrientation)), 0, 3);
    const double w = std::max(0.0, p.f(P_ShapeWidth)), h = std::max(0.0, p.f(P_ShapeHeight));
    const double rot = radians(p.f(P_ShapeRotation));
    const bool organic = p.i(P_ShapeType) == 1, flip = p.b(P_FlipNormals), stretch = p.b(P_StretchTexture);
    const double orgAmp = p.f(P_OrganicAmplitude) / 100, orgLen = std::max(1e-6, p.f(P_OrganicPeriodsLength)), orgSpeed = p.f(P_OrganicSpeed);
    const int sides = shape == 1 ? std::max(3, p.i(P_ShapeTessellation) > 0 ? int(p.i(P_ShapeTessellation)) : 8) : 4;
    auto frame = [&](const Vec3d &t, Vec3d &n, Vec3d &b) {
        Vec3d up = orientation == 1 ? Vec3d{0, 1, 0} : (orientation == 2 ? Vec3d{1, 0, 0} : (orientation == 3 ? Vec3d{0, 0, 1} : (std::abs(t.y) > 0.9 ? Vec3d{0, 0, 1} : Vec3d{0, 1, 0})));
        b = unit(cross(t, up));
        n = unit(cross(b, t));
        if (rot != 0) {
            const Vec3d n2 = add(mul(n, std::cos(rot)), mul(b, std::sin(rot))), b2 = sub(mul(b, std::cos(rot)), mul(n, std::sin(rot)));
            n = n2;
            b = b2;
        }
    };
    auto widthAt = [&](double sArc) { return organic ? 1 + orgAmp * std::sin(2 * Pi * (sArc / orgLen + orgSpeed / 100)) : 1.0; };
    auto colour = [&](OBCVertex v) {
        v.r = col.r;
        v.g = col.g;
        v.b = col.b;
        v.a = col.a;
        return v;
    };
    const double shown = end - start;
    auto u = [&](const Sample &q) { return stretch ? (q.s - start) / shown : (q.s - start) / std::max(1.0, w); };
    if (shape == 0) {
        // A band of ShapeWidth around the path.
        m.beginPrimitive(P::TriangleStrip);
        for (const Sample &q : s) {
            Vec3d n, b;
            frame(q.t, n, b);
            const double hw = w / 2 * widthAt(q.s);
            const Vec3d nn = flip ? mul(n, -1) : n;
            const Vec3d a = add(q.p, mul(b, hw)), c = sub(q.p, mul(b, hw));
            m.add(colour(vtx(a.x, a.y, a.z, u(q), 1, nn)));
            m.add(colour(vtx(c.x, c.y, c.z, u(q), 0, nn)));
        }
        m.endPrimitive();
    } else {
        // A tube (circle) or box (rectangle) of ShapeWidth × ShapeHeight: one strip per side.
        auto ringPoint = [&](const Sample &q, int k, Vec3d &pos, Vec3d &nrm) {
            Vec3d n, b;
            frame(q.t, n, b);
            const double f = widthAt(q.s);
            if (shape == 1) {
                const double a = 2 * Pi * k / sides;
                nrm = add(mul(b, std::cos(a)), mul(n, std::sin(a)));
                pos = add(q.p, add(mul(b, w / 2 * f * std::cos(a)), mul(n, h / 2 * f * std::sin(a))));
            } else {
                static const double cx[4] = {1, 1, -1, -1}, cy[4] = {-1, 1, 1, -1};
                const int c = ((k % 4) + 4) % 4;
                pos = add(q.p, add(mul(b, w / 2 * f * cx[c]), mul(n, h / 2 * f * cy[c])));
                nrm = unit(add(mul(b, cx[c]), mul(n, cy[c])));
            }
            if (flip)
                nrm = mul(nrm, -1);
        };
        for (int k = 0; k < sides; ++k) {
            m.beginPrimitive(P::TriangleStrip);
            for (const Sample &q : s) {
                Vec3d pa, na, pb, nb;
                ringPoint(q, k, pa, na);
                ringPoint(q, k + 1, pb, nb);
                m.add(colour(vtx(pa.x, pa.y, pa.z, u(q), double(k) / sides, na)));
                m.add(colour(vtx(pb.x, pb.y, pb.z, u(q), double(k + 1) / sides, nb)));
            }
            m.endPrimitive();
        }
    }
    // Terminations and arrows at the ends: a fan of the Object sizes.
    const int termination = std::clamp(int(p.i(P_Termination)), 0, 3), arrow = std::clamp(int(p.i(P_Arrow)), 0, 3);
    const double ow = std::max(0.0, p.f(P_ObjectWidth)), ol = std::max(0.0, p.f(P_ObjectLength));
    auto fan = [&](const Sample &q, bool forward, bool pointed) {
        Vec3d n, b;
        frame(q.t, n, b);
        const Vec3d dir = forward ? q.t : mul(q.t, -1);
        const Vec3d tip = add(q.p, mul(dir, pointed ? ol : ol / 4));
        m.beginPrimitive(P::TriangleFan);
        m.add(colour(vtx(tip.x, tip.y, tip.z, 0.5, 0.5, dir)));
        const int k = std::max(3, int(p.i(P_ObjectTessellation)) > 0 ? int(p.i(P_ObjectTessellation)) : 8);
        for (int i = 0; i <= k; ++i) {
            const double a = 2 * Pi * i / k;
            const Vec3d d = add(mul(b, std::cos(a)), mul(n, std::sin(a)));
            const Vec3d r = add(q.p, mul(d, ow / 2));
            m.add(colour(vtx(r.x, r.y, r.z, 0.5 + std::cos(a) / 2, 0.5 + std::sin(a) / 2, d)));
        }
        m.endPrimitive();
    };
    if (termination == 1 || termination == 3)
        fan(s.front(), false, false);
    if (termination == 2 || termination == 3)
        fan(s.back(), true, false);
    if (arrow == 1 || arrow == 3)
        fan(s.front(), false, true);
    if (arrow == 2 || arrow == 3)
        fan(s.back(), true, true);
    m.note = "SplineStrip built without a frame (OBC extension, PB4B§12); shape model [D]";
}

} // namespace

class SplineStripGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/SplineStrip.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::SplineStrip::params(); }

    // The read-back rules measured without a frame (PB4B§12 vectors [V]): PathNodeIndex clamps to
    // the node count; PathStart and PathLength to the path length (0 without nodes); ObjectWidth /
    // ObjectHeight have a floor of 5; ObjectLength always reads −0.001; Termination, Arrow,
    // UseSurfaceNormal and TranslateVerticesToTerrain stay 0 (not available without a terrain / frame).
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (m_busy)
            return;
        const obc::Params p = ctx.params();
        const double v = p.f(index);
        const size_t count = parseStorage(p.str(P_Storage)).size();
        double want = v;
        switch (index) {
        case P_PathNodeIndex: want = double(count); break; // always the node count [V]
        case P_PathStart:
        case P_PathLength: want = std::min(v, pathLengthOf(p)); break;
        case P_ObjectWidth:
        case P_ObjectHeight: want = std::max(v, 5.0); break;
        case P_ObjectLength: want = -0.001; break;
        case P_Termination:
        case P_Arrow:
        case P_UseSurfaceNormal:
        case P_TranslateVerticesToTerrain: want = count ? v : 0; break; // 0 while there are no nodes [V]
        default: return;
        }
        if (want != v) {
            m_busy = true;
            ctx.setParam(index, want);
            m_busy = false;
        }
    }
    static double pathLengthOf(const obc::Params &p)
    {
        const std::vector<Node> nodes = parseStorage(p.str(P_Storage));
        if (nodes.size() < 2)
            return 0;
        Path path;
        for (const Node &n : nodes)
            path.n.push_back(n.p);
        double total = 0;
        const int fine = 32 * int(nodes.size() - 1);
        Vec3d prev = path.at(0);
        for (int i = 1; i <= fine; ++i) {
            const Vec3d q = path.at(double(nodes.size() - 1) * i / fine);
            total += len(sub(q, prev));
            prev = q;
        }
        return total;
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        const obc::Params p = ctx.params();
        std::vector<Node> nodes = parseStorage(p.str(P_Storage));
        if (index == P_AddNode) {
            nodes.push_back({{p.f(P_X), p.f(P_Y), p.f(P_Z)}, p.i(P_TC)});
            ctx.setParamText(P_Storage, serialize(nodes));
            ctx.setParam(P_PathNodeIndex, double(nodes.size()));
            ctx.setParam(P_PathLength, 0);
            ctx.setParam(P_ShowPath, 0);
        } else if (index == P_MoveNode) {
            const long i = p.i(P_PathNodeIndex);
            if (i >= 0 && size_t(i) < nodes.size()) {
                nodes[size_t(i)] = {{p.f(P_X), p.f(P_Y), p.f(P_Z)}, p.i(P_TC)};
                ctx.setParamText(P_Storage, serialize(nodes));
            }
        } else if (index == P_ClearStorage) {
            ctx.setParamText(P_Storage, "");
        }
        else if (index == P_RemoveNode)
            ctx.setParam(P_PathNodeIndex, double(nodes.size())); // removed nothing, re-read the count [V]
    }

private:
    bool m_busy = false;

public:
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        strip(params, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.splinestrip", OBC_VERSION(1, 0, 0), "Spline Strip geometry (shape swept along stored nodes, node markers)", SplineStripGeometry)
