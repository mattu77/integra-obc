// The 2DRibbon geometry plugin (specs/plugins/2dribbon.md, cited PRB§n),
// moved from the renderer (SKM§3.4): a strip (Ribbon), two strips (Double
// Outline) or a filled closed curve, with caps, progressive drawing, bumps
// and the globe mode (PRB§3, §10, §11); the parameter side effects, Reset and
// UpdateCommand (PRB§9); the panel dependencies (PRB§6).
//
// The control-point markers and the interactive mode (PRB§7, §8) are drawn /
// handled by the editor view (src/viewservice/RibbonEdit), which reads this
// instance's parameters and writes the control points with ordinary SETs.
#include "2DRibbonParams.h"

#include <GeomKit.h>
#include <RibbonCurve.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

using namespace obc::geomkit;
using namespace obc::ribbon;
using namespace obc::plugins::P2DRibbon;

namespace {

// Hidden stored parameters outside the descriptor (PRB§1), then the control points beyond the
// recorded 50 (nofControlPoints goes up to 300; the original keeps those in its `data` block,
// PRB§9.6 — OBC keeps them as hidden values).
constexpr uint32_t H_PLUGIN_VERSION = ParamCount;
constexpr uint32_t H_GeomType = ParamCount + 1;
constexpr uint32_t H_GlobeRadius = ParamCount + 2;
constexpr uint32_t H_UpdateCommand = ParamCount + 3;
constexpr uint32_t H_singlePointDispaly = ParamCount + 4;
constexpr uint32_t ExtraFirst = ParamCount + 5;
uint32_t pointX(int i) { return i <= 50 ? P_controlPointX_1 + 3 * uint32_t(i - 1) : ExtraFirst + 3 * uint32_t(i - 51); }

const RibbonIndices &indices()
{
    static const RibbonIndices ix = [] {
        RibbonIndices r;
        r.nofControlPoints = P_nofControlPoints;
        r.periodic = P_periodic;
        r.constantWidth = P_constantWidth;
        r.nofPolygons = P_nofPolygons;
        for (int i = 1; i <= MaxPoints; ++i) {
            r.x[size_t(i - 1)] = int(pointX(i));
            r.y[size_t(i - 1)] = int(pointX(i) + 1);
            r.w[size_t(i - 1)] = int(pointX(i) + 2);
        }
        return r;
    }();
    return ix;
}

const obc::ParamList &allParams()
{
    static const obc::ParamList list = [] {
        obc::ParamList l = params();
        const uint32_t hidden = OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR;
        l.append(obc::Param(OBC_PARAM_STRING, "PLUGIN_VERSION", "Version").text("5.3.0.60060").maxLength(64).flags(hidden));
        l.append(obc::Param(OBC_PARAM_RADIO, "GeomType", "Geometry Type").range(0, 0, 0).options({"Flat", "Globe"}).flags(hidden));
        l.append(obc::Param(OBC_PARAM_FLOAT, "GlobeRadius", "    Globe Radius").range(50, 1, 999999).flags(hidden));
        l.append(obc::Param(OBC_PARAM_STRING, "UpdateCommand", "Update Command").text("").maxLength(1024).flags(hidden));
        l.append(obc::Param(OBC_PARAM_BOOL, "singlePointDispaly", "Draw First Point Only").range(0, 0, 1).flags(hidden));
        static std::vector<std::string> names;
        names.reserve(3 * (MaxPoints - 50));
        for (int i = 51; i <= MaxPoints; ++i)
            for (const char *axis : {"X", "Y", "W"})
                names.push_back(std::string("controlPoint") + axis + "_" + std::to_string(i));
        size_t k = 0;
        for (int i = 51; i <= MaxPoints; ++i) {
            const double defs[3] = {-250 + 100.0 * (i - 1), 0, 50};
            for (int a = 0; a < 3; ++a, ++k)
                l.append(obc::Param(OBC_PARAM_FLOAT, names[k].c_str(), names[k].c_str()).range(defs[a], 0, 0).flags(hidden));
        }
        return l;
    }();
    return list;
}

// --- the mesh (PRB§3, §10, §11) ---------------------------------------------------------------------

struct V {
    double x = 0, y = 0, z = 0, u = 0, v = 0;
    Vec3d n{0, 0, 1};
};
struct Prim {
    int type = P::TriangleStrip;
    std::vector<V> v;
};
struct Built {
    std::vector<Prim> prims;
    bool fill = false;                           // Filled Area: the contour, triangulated by the host
    std::vector<std::array<double, 2>> contour;
    bool globe = false;
    double rho = 50;
};

// One drawn sample of the centre line.
struct Sample {
    double px = 0, py = 0, w = 0;
    double tx = 0, ty = 0; // unit tangent, or zero
    double m = 1;          // the miter factor (Resolution 1)
    double c = 0;          // the texture coordinate along the ribbon
    bool edges = false;    // Resolution 1 partial end: the Center-aligned edge points are given
    double lx = 0, ly = 0, rx = 0, ry = 0;
};

struct Settings {
    int mode = 0, res = 6, align = 1, texDir = 0;
    bool globe = false, rotation = false, render = true;
    double rho = 50;
    bool caps = false, beginCap = false, endCap = false;
    int beginRes = 10, endRes = 10;
    bool preserve = false;
    double outline = 1, texStart = 100, texLength = 100;
    bool progress = false;
    int progressMode = 0;
    double progressLength = 100, progressPoints = 1;
    bool bumps = false, bumpFlip = false;
    int bumpGeometry = 1, bumpRes = 10;
    double bumpHead = 20, bumpSpread = 50, bumpScale = 1, bumpWidth = 20, bumpHeight = 10;
    std::vector<RibbonPoint> points;
    double wNext = 50; // W of point n + 1 (the closing span's preserveConstant test)
    bool closed = false, constantWidth = true;
};

Settings settingsOf(const obc::Params &params)
{
    const Values p(params);
    Settings s;
    auto integer = [&](uint32_t i) { return int(std::lround(p.number(i))); };
    s.globe = integer(H_GeomType) == 1;
    s.mode = s.globe ? 0 : std::clamp(integer(P_workingMode), 0, 2); // the globe forces Ribbon (PRB§10)
    s.rotation = !s.globe && p.flag(P_rotation);
    s.rho = p.number(H_GlobeRadius) + p.number(P_ZOffset);
    s.res = std::clamp(integer(P_nofPolygons), 1, 100);
    s.align = std::clamp(integer(P_controlPointsAlign), 0, 2);
    s.texDir = std::clamp(integer(P_textureDirection), 0, 3);
    s.render = p.flag(P_render);
    s.caps = p.flag(P_useCaps);
    s.beginCap = p.flag(P_BeginCaps);
    s.endCap = p.flag(P_EndCaps);
    s.beginRes = std::clamp(integer(P_BeginCapsRes), 1, 999);
    s.endRes = std::clamp(integer(P_EndCapsRes), 1, 999);
    s.preserve = p.flag(P_preserveConstant);
    s.outline = p.number(P_outlineWidth);
    s.texStart = p.number(P_textureStart);
    s.texLength = std::max(1.0, p.number(P_texturelength));
    s.progress = p.flag(P_use_progress);
    s.progressMode = integer(P_progress_mode);
    s.progressLength = p.number(P_progress_length);
    s.progressPoints = p.number(P_progress_control_points);
    s.bumps = p.flag(P_bumpOptions);
    s.bumpFlip = p.flag(P_bumpHorizontalFlip);
    s.bumpGeometry = std::clamp(integer(P_bumpGeometry), 0, 2);
    s.bumpRes = std::clamp(integer(P_bumpNofPolygons), 1, 100);
    s.bumpHead = p.number(P_bumpHeadOffset);
    s.bumpSpread = p.number(P_bumpSpread);
    s.bumpScale = p.number(P_bumpScale);
    s.bumpWidth = p.number(P_bumpWidth);
    s.bumpHeight = p.number(P_bumpHeight);
    RibbonSource src;
    src.block = params.block();
    src.indices = &indices();
    s.points = pointsFromParams(src);
    const int n = int(s.points.size());
    s.wNext = n < MaxPoints ? p.number(pointX(n + 1) + 2) : s.points.front().w;
    // workingMode forces periodic (PRB§3.1): Filled Area closed, Double Outline open.
    s.closed = s.mode == 1 ? true : s.mode == 2 ? false : p.flag(P_periodic);
    s.constantWidth = p.flag(P_constantWidth);
    return s;
}

void uvPair(int dir, double c, V &l, V &r)
{
    switch (dir) {
    case 1: l.u = 1, l.v = c, r.u = 0, r.v = c; break;   // Vertical
    case 2: l.u = c, l.v = 0, r.u = c, r.v = 1; break;   // -Horizontal
    case 3: l.u = 0, l.v = c, r.u = 1, r.v = c; break;   // -Vertical
    default: l.u = c, l.v = 1, r.u = c, r.v = 0; break;  // Horizontal
    }
}

// The drawn samples of the centre line: Resolution samples per span, cut at the progress end (PRB§3.3–§3.5).
std::vector<Sample> samplesOf(const Settings &s, const RibbonCurve &curve, double E)
{
    std::vector<Sample> out;
    const int spans = curve.spans(), n = int(s.points.size());
    const double T = curve.length();
    const bool poly = curve.polyline();
    auto tex = [&](double len) {
        const double c = (T > 0 ? len / T : 0.0) * (100.0 / s.texLength) + (s.texLength - s.texStart) / s.texLength;
        return std::clamp(c, 0.0, 1.0);
    };
    // The width of a node as the curve has it (constant width: point 1's).
    auto nodeWidth = [&](int node) { return s.constantWidth ? s.points.front().w : s.points[size_t(node % n)].w; };
    auto nodeSample = [&](int node, double len) { // Resolution 1: a mitred node
        const MiterNode mt = curve.miter(node);
        Sample q;
        q.px = s.points[size_t(node % n)].x;
        q.py = s.points[size_t(node % n)].y;
        q.m = mt.m;
        q.w = nodeWidth(node) * mt.m;
        q.tx = mt.tx;
        q.ty = mt.ty;
        q.c = tex(len);
        return q;
    };
    auto splineSample = [&](int span, double u, double len, bool first) {
        const CurveSample cs = curve.sample(span, u);
        Sample q;
        q.px = cs.x;
        q.py = cs.y;
        q.w = cs.w;
        // preserveConstant: a span between two equal widths keeps that width (PRB§3.3).
        if (s.preserve && !first) {
            const double w0 = s.points[size_t(span % n)].w;
            const double w1 = span + 1 < n ? s.points[size_t(span + 1)].w : s.wNext;
            if (float(w0) == float(w1))
                q.w = w0;
        }
        const double l = std::hypot(cs.dx, cs.dy);
        if (l > 0) {
            q.tx = cs.dx / l;
            q.ty = cs.dy / l;
        }
        q.c = tex(len);
        return q;
    };
    out.push_back(poly ? nodeSample(0, 0) : splineSample(0, 0, 0, true));
    for (int i = 0; i < spans; ++i) {
        const float t0 = float(curve.nodeLength(i)), t1 = float(curve.nodeLength(i + 1));
        if (double(t0) > E)
            break;
        const int r = poly ? 1 : s.res;
        const float dt = (t1 - t0) / float(r);
        const bool partial = double(t1) > E;
        int cnt = r;
        if (partial)
            cnt = dt > 0 ? std::clamp(int(std::trunc((E - double(t0)) / double(dt) + 1)), 1, r) : 1;
        for (int k = 1; k <= cnt; ++k) {
            const float len = t0 + float(k) * dt; // the nominal length (the texture coordinate's)
            const bool atEnd = partial && k == cnt;
            double u = 0;
            if (t1 - t0 > 1.2e-6f)
                u = atEnd ? (E - double(t0)) / double(t1 - t0) : double((len - t0) / (t1 - t0));
            u = std::clamp(u, 0.0, 1.0);
            if (!poly) {
                out.push_back(splineSample(i, u, double(len), false));
                continue;
            }
            if (!atEnd) {
                out.push_back(nodeSample(i + 1, double(len)));
                continue;
            }
            // The end pair is interpolated between the mitred, Center-aligned edge points of the
            // two nodes, per coordinate (PRB§3.5).
            const Sample a = nodeSample(i, 0), b = nodeSample(i + 1, 0);
            Sample q;
            q.px = a.px + (b.px - a.px) * u;
            q.py = a.py + (b.py - a.py) * u;
            auto fraction = [](double v, double v0, double v1) {
                if (std::abs(v1 - v0) < 0.01)
                    return 1.0;
                return std::max(0.01, (v - v0) / (v1 - v0));
            };
            const double fx = fraction(q.px, a.px, b.px), fy = fraction(q.py, a.py, b.py);
            const double alx = a.px - a.ty * a.w / 2, aly = a.py + a.tx * a.w / 2, arx = a.px + a.ty * a.w / 2, ary = a.py - a.tx * a.w / 2;
            const double blx = b.px - b.ty * b.w / 2, bly = b.py + b.tx * b.w / 2, brx = b.px + b.ty * b.w / 2, bry = b.py - b.tx * b.w / 2;
            q.edges = true;
            q.lx = alx + (blx - alx) * fx;
            q.ly = aly + (bly - aly) * fy;
            q.rx = arx + (brx - arx) * fx;
            q.ry = ary + (bry - ary) * fy;
            q.w = std::hypot(q.lx - q.rx, q.ly - q.ry);
            q.m = a.m + (b.m - a.m) * u;
            const double sl = std::hypot(b.px - a.px, b.py - a.py);
            if (q.w > 0) { // the tangent the edge points stand across: N = (−ty, tx) from R to L
                const double nx = (q.lx - q.rx) / q.w, ny = (q.ly - q.ry) / q.w;
                q.tx = ny;
                q.ty = -nx;
            } else if (sl > 0) {
                q.tx = (b.px - a.px) / sl;
                q.ty = (b.py - a.py) / sl;
            }
            q.c = tex(double(len));
            out.push_back(q);
        }
        if (partial)
            break;
    }
    return out;
}

// v rotated counter-clockwise about z (seen from +z).
std::array<double, 3> rotatedZ(const std::array<double, 3> &v, double angle)
{
    const double c = std::cos(angle), s = std::sin(angle);
    return {v[0] * c - v[1] * s, v[0] * s + v[1] * c, v[2]};
}

Built buildRibbon(const Settings &s)
{
    Built out;
    out.globe = s.globe;
    out.rho = s.rho;
    const RibbonCurve curve(s.points, s.closed, s.constantWidth, s.res);
    if (!curve.valid())
        return out;
    const int n = int(s.points.size());

    if (s.mode == 1) {
        // Filled Area: the interior of the closed centre line (PRB§3.8): node 1, then the samples
        // k / r of every span but the last one (node 1 again).
        out.fill = true;
        const int r = curve.polyline() ? 1 : s.res;
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < r; ++k) {
                const CurveSample cs = curve.sample(i, double(k) / r);
                out.contour.push_back({cs.x, cs.y});
            }
        return out;
    }

    // Progress (PRB§3.5).
    double E = curve.length();
    if (s.progress) {
        E = progressEnd(curve, s.progressMode, s.progressLength, s.progressPoints);
        if (E < 0)
            return out; // below the range: nothing is built
    }
    const std::vector<Sample> samples = samplesOf(s, curve, E);
    if (samples.empty())
        return out;

    // The two vertices of a sample at the offsets `left` / `right` from the centre line
    // (towards the left of the direction of travel / the right), PRB§3.3, §3.9, §10.
    auto pairAt = [&](const Sample &q, double left, double right, V *l, V *r) {
        const double nx = -q.ty, ny = q.tx;
        if (s.rotation) {
            // The band stands on the centre line: the left vertex below, the right one above.
            l->x = r->x = q.px;
            l->y = r->y = q.py;
            l->z = -left;
            r->z = -right;
            l->n = r->n = Vec3d{nx, ny, 0};
        } else if (s.globe) {
            // Degrees: the x offset grows with 1 / cos(latitude of the centre-line point).
            const double k = 1.0 / std::max(1e-9, std::cos(radians(q.py)));
            l->x = q.px + left * nx * k;
            l->y = q.py + left * ny;
            r->x = q.px + right * nx * k;
            r->y = q.py + right * ny;
        } else {
            l->x = q.px + left * nx;
            l->y = q.py + left * ny;
            r->x = q.px + right * nx;
            r->y = q.py + right * ny;
        }
        uvPair(s.texDir, q.c, *l, *r);
    };

    std::vector<Prim> strips;
    if (s.mode == 2) {
        // Double Outline: two strips of outlineWidth centred on the edges of the Center-aligned ribbon (PRB§3.7).
        Prim a, b;
        for (const Sample &q : samples) {
            const double hw = q.w / 2, h = s.outline / 2 * q.m;
            V l, r;
            // Standing (rotation), each strip runs the other way across (PRB§3.9).
            if (s.rotation)
                pairAt(q, hw - h, hw + h, &l, &r);
            else
                pairAt(q, hw + h, hw - h, &l, &r);
            a.v.push_back(l);
            a.v.push_back(r);
            if (s.rotation)
                pairAt(q, -(hw + h), -(hw - h), &l, &r);
            else
                pairAt(q, -(hw - h), -(hw + h), &l, &r);
            b.v.push_back(l);
            b.v.push_back(r);
        }
        strips.push_back(std::move(a));
        strips.push_back(std::move(b));
    } else {
        Prim a;
        for (const Sample &q : samples) {
            V l, r;
            if (q.edges && !s.rotation && !s.globe) {
                l.x = q.lx, l.y = q.ly, r.x = q.rx, r.y = q.ry; // Center-aligned whatever the alignment (PRB§3.5)
                uvPair(s.texDir, q.c, l, r);
            } else if (q.edges) {
                pairAt(q, q.w / 2, -q.w / 2, &l, &r);
            } else {
                const double left = s.align == 0 ? q.w : s.align == 1 ? q.w / 2 : 0.0;
                const double right = s.align == 0 ? 0.0 : s.align == 1 ? q.w / 2 : q.w;
                pairAt(q, left, -right, &l, &r);
            }
            a.v.push_back(l);
            a.v.push_back(r);
        }
        strips.push_back(std::move(a));
    }
    // Caps and bumps carry the last texture coordinate emitted (PRB§3.11) [I].
    V carry = strips.back().v.back();
    auto plain = [&](const std::array<double, 3> &p) {
        V v;
        v.x = p[0], v.y = p[1], v.z = p[2];
        v.u = carry.u, v.v = carry.v;
        return v;
    };
    auto pos = [](const V &v) { return std::array<double, 3>{v.x, v.y, v.z}; };

    std::vector<Prim> extra;
    if (s.caps && !curve.closed()) {
        if (s.mode == 0) {
            // A half circle over the actual end edge (PRB§3.6): C, then C + v turned by k·180°/(Res + 1).
            auto cap = [&](const V &a, const V &b, bool begin, int res) {
                const auto A = pos(a), B = pos(b);
                const std::array<double, 3> C{(A[0] + B[0]) / 2, (A[1] + B[1]) / 2, (A[2] + B[2]) / 2};
                const std::array<double, 3> from = begin ? A : B;
                const std::array<double, 3> v{from[0] - C[0], from[1] - C[1], from[2] - C[2]};
                Prim f;
                f.type = P::TriangleFan;
                f.v.push_back(plain(C));
                for (int k = 0; k <= res + 1; ++k) {
                    const auto t = rotatedZ(v, Pi * k / (res + 1));
                    f.v.push_back(plain({C[0] + t[0], C[1] + t[1], C[2] + t[2]}));
                }
                extra.push_back(std::move(f));
            };
            const std::vector<V> &st = strips[0].v;
            if (s.beginCap)
                cap(st[0], st[1], true, s.beginRes);
            if (s.endCap)
                cap(st[st.size() - 2], st[st.size() - 1], false, s.endRes);
        } else {
            // Double Outline: a strip joining the two outlines around the end (PRB§3.7).
            auto cap = [&](bool begin, int res) {
                const std::vector<V> &a = strips[0].v, &b = strips[1].v;
                const size_t i = begin ? 0 : a.size() - 2;
                const auto innerA = pos(a[i + 1]), innerB = pos(b[i]);
                const std::array<double, 3> C{(innerA[0] + innerB[0]) / 2, (innerA[1] + innerB[1]) / 2, (innerA[2] + innerB[2]) / 2};
                const auto inner = begin ? innerA : innerB;
                const auto outer = begin ? pos(a[i]) : pos(b[i + 1]);
                const std::array<double, 3> v1{inner[0] - C[0], inner[1] - C[1], inner[2] - C[2]};
                const std::array<double, 3> v2{outer[0] - C[0], outer[1] - C[1], outer[2] - C[2]};
                Prim f;
                for (int k = 0; k <= res + 1; ++k) {
                    const auto t1 = rotatedZ(v1, Pi * k / (res + 1)), t2 = rotatedZ(v2, Pi * k / (res + 1));
                    f.v.push_back(plain({C[0] + t1[0], C[1] + t1[1], C[2] + t1[2]}));
                    f.v.push_back(plain({C[0] + t2[0], C[1] + t2[1], C[2] + t2[2]}));
                }
                extra.push_back(std::move(f));
            };
            if (s.beginCap)
                cap(true, s.beginRes);
            if (s.endCap)
                cap(false, s.endRes);
        }
    }

    // Bumps (PRB§11): fans on one edge, half a width from the centre line; the layout of a bump
    // whose base spans several edge samples is not specified (PL-Q9b): one fan per bump here.
    if (s.bumps && !s.rotation && s.bumpWidth > 0) {
        const double T = curve.length();
        const double B = s.bumpWidth * s.bumpScale, H = s.bumpHeight * s.bumpScale;
        const double side = s.bumpFlip ? -1.0 : 1.0;
        struct EdgePoint {
            double x, y, nx, ny, tx, ty;
        };
        auto edgeAt = [&](double len) {
            const double u = curve.paramAtLength(std::clamp(len, 0.0, T));
            const int span = std::min(int(std::floor(u)), curve.spans() - 1);
            const CurveSample cs = curve.sample(span, u - span);
            const double l = std::hypot(cs.dx, cs.dy);
            const double tx = l > 0 ? cs.dx / l : 1, ty = l > 0 ? cs.dy / l : 0;
            const double k = s.globe ? 1.0 / std::max(1e-9, std::cos(radians(cs.y))) : 1.0;
            return EdgePoint{cs.x - ty * side * cs.w / 2 * k, cs.y + tx * side * cs.w / 2, -ty * side, tx * side, tx, ty};
        };
        const int r = curve.polyline() ? 1 : s.res;
        for (int k = 0;; ++k) {
            const double sk = s.bumpHead + s.bumpWidth / 2 + k * s.bumpSpread;
            if (!(sk + s.bumpWidth / 2 < T))
                break;
            if (sk + s.bumpWidth / 2 > E + 1e-3)
                break; // the base must lie on the drawn part
            const double s0 = std::max(0.0, sk - B / 2), s1 = std::min(T, sk + B / 2);
            // The base: its start, the edge samples inside it, its end.
            std::vector<EdgePoint> base{edgeAt(s0)};
            for (int i = 0; i < curve.spans(); ++i) {
                const double t0 = curve.nodeLength(i), dt = (curve.nodeLength(i + 1) - t0) / r;
                for (int j = (i == 0 ? 0 : 1); j <= r; ++j)
                    if (const double len = t0 + j * dt; len > s0 + 1e-3 && len < s1 - 1e-3)
                        base.push_back(edgeAt(len));
            }
            base.push_back(edgeAt(s1));
            const EdgePoint c = edgeAt(sk);
            const bool cold = s.bumpGeometry == 1 || (s.bumpGeometry == 2 && k % 2 == 0); // Occluded starts with Cold
            std::vector<std::array<double, 3>> ring; // counter-clockwise for the unflipped side
            Prim f;
            f.type = P::TriangleFan;
            if (cold) {
                // A triangle: the apex H above the base centre, away from the ribbon.
                ring.push_back({c.x + c.nx * H, c.y + c.ny * H, 0});
                for (const EdgePoint &b : base)
                    ring.push_back({b.x, b.y, 0});
            } else {
                // A half disc of radius B / 2 on the edge: the fan starts at the middle base point.
                const size_t mid = base.size() / 2;
                for (size_t i = mid; i + 1 < base.size(); ++i)
                    ring.push_back({base[i].x, base[i].y, 0});
                const int steps = s.bumpRes;
                for (int a = 0; a <= steps; ++a) {
                    const double phi = Pi * a / steps;
                    ring.push_back({c.x + B / 2 * (std::cos(phi) * c.tx + std::sin(phi) * c.nx),
                                    c.y + B / 2 * (std::cos(phi) * c.ty + std::sin(phi) * c.ny), 0});
                }
                for (size_t i = 1; i < mid; ++i)
                    ring.push_back({base[i].x, base[i].y, 0});
            }
            if (s.bumpFlip && ring.size() > 2)
                std::reverse(ring.begin() + 1, ring.end()); // keep the front towards +z
            for (const auto &p : ring)
                f.v.push_back(plain(p));
            extra.push_back(std::move(f));
            if (s.bumpSpread <= 0)
                break; // a spread of 0 would never end
        }
    }

    out.prims = std::move(strips);
    for (Prim &p : extra)
        out.prims.push_back(std::move(p));
    if (s.globe) {
        // Longitude / latitude in degrees onto the sphere of radius GlobeRadius + ZOffset (PRB§10).
        for (Prim &p : out.prims)
            for (V &v : p.v) {
                const double lon = radians(v.x), lat = radians(v.y);
                const Vec3d o{std::cos(lat) * std::sin(lon), std::sin(lat), std::cos(lat) * std::cos(lon)};
                v.x = s.rho * o.x;
                v.y = s.rho * o.y;
                v.z = s.rho * o.z;
                v.n = o;
            }
    }
    return out;
}

void emit(const Settings &s, const Built &b, MeshOut &mesh)
{
    if (b.fill) {
        BoundingBox box;
        for (const auto &q : b.contour)
            box.add(q[0], q[1], 0);
        mesh.beginPrimitive(P::Triangles);
        // A contour thinner than 1e-5 in x or y gives no triangles (PRB§3.8).
        if (box.valid && box.max[0] - box.min[0] >= 1e-5 && box.max[1] - box.min[1] >= 1e-5) {
            std::vector<double> xy;
            for (const auto &q : b.contour) {
                xy.push_back(q[0]);
                xy.push_back(q[1]);
            }
            uint32_t points = 0;
            const double *tri = mesh.builder().triangulate(xy.data(), uint32_t(b.contour.size()), &points);
            for (uint32_t k = 0; tri && k + 2 < points; k += 3) {
                // Counter-clockwise seen from +z (PRX§1.5), whatever the triangulation's orientation;
                // no texture coordinates (PRB§3.8).
                const double *a = tri + 2 * k, *b1 = tri + 2 * (k + 1), *c = tri + 2 * (k + 2);
                const bool ccw = (b1[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b1[1] - a[1]) >= 0;
                for (const double *q : {a, ccw ? b1 : c, ccw ? c : b1})
                    mesh.add(vtx(q[0], q[1], 0, 0, 0));
            }
        }
        mesh.endPrimitive();
        // The same covered area as the engine's tessellation (odd rule); its primitive layout is not reproduced (PL-Q9c).
        mesh.layoutKnown = false;
        return;
    }
    for (const Prim &p : b.prims) {
        mesh.beginPrimitive(p.type);
        for (const V &v : p.v)
            mesh.add(vtx(v.x, v.y, v.z, v.u, v.v, v.n));
        mesh.endPrimitive();
    }
    if (s.bumps)
        mesh.layoutKnown = false; // the bump fans' layout is not specified (PL-Q9b)
}

// --- UpdateCommand (PRB§9.4) ------------------------------------------------------------------------

std::vector<std::string_view> tokens(std::string_view s)
{
    std::vector<std::string_view> out;
    size_t i = 0;
    while (i <= s.size()) {
        const size_t j = std::min(s.find(' ', i), s.size());
        if (j > i)
            out.push_back(s.substr(i, j - i));
        i = j + 1;
    }
    return out;
}

} // namespace

class Ribbon2D
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/2DRibbon.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY; // control-point edits happen in on_param_changed, not in the build
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return allParams(); }

    // The values this instance saw last. OBC decision (PL-Q9e, lead 2026-11-18): the original
    // starts with an undefined "last interactive" and so copies `interactive` into
    // `drawControlPoints` on the first change after creation / load; OBC starts from the loaded
    // values, so a first `drawControlPoints SET 1` sticks.
    void onLoad(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        m_count = int(p.i(P_nofControlPoints));
        m_closed = p.b(P_periodic);
        m_interactive = p.b(P_interactive);
    }

    // PRB§9.1, in the original's order.
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (m_busy)
            return;
        m_busy = true;
        const obc::Params p = ctx.params();
        // 1. The hidden "Draw First Point Only" switches Show Spline.
        if (index == H_singlePointDispaly)
            ctx.setParam(P_render, p.b(H_singlePointDispaly) ? 0 : 1);
        // 2. Geo: globe mode when an ancestor holds a Globe; the reset sizes follow.
        if (index == P_Geo) {
            double radius = 0;
            bool globe = false;
            if (p.b(P_Geo))
                for (OBCNode a = ctx.parent(ctx.self()); a.h && !globe; a = ctx.parent(a)) {
                    const OBCGeometryInfo info = ctx.geometryInfo(a);
                    if (obc::view(info.plugin_name) != "Globe")
                        continue;
                    globe = true;
                    radius = ctx.geometryParam(a, "GlobeRadius", 50);
                }
            ctx.setParam(H_GeomType, globe ? 1 : 0);
            if (globe)
                ctx.setParam(H_GlobeRadius, radius);
            ctx.setParam(P_ribbonLength, p.b(P_Geo) ? 40 : 500);
            ctx.setParam(P_ribbonWidth, p.b(P_Geo) ? 2.9 : 50);
        }
        // 3. The globe draws a flat ribbon only.
        if (p.i(H_GeomType) == 1) {
            if (p.i(P_workingMode) != 0)
                ctx.setParam(P_workingMode, 0);
            if (p.b(P_rotation))
                ctx.setParam(P_rotation, 0);
        }
        // 4. Interactive Mode switches Show Control Points with it.
        if (p.b(P_interactive) != m_interactive) {
            m_interactive = p.b(P_interactive);
            ctx.setParam(P_drawControlPoints, m_interactive ? 1 : 0);
        }
        // 5. The working mode forces Closed Curve.
        const long mode = ctx.params().i(P_workingMode);
        if (mode == 1 && !p.b(P_periodic))
            ctx.setParam(P_periodic, 1);
        else if (mode == 2 && p.b(P_periodic))
            ctx.setParam(P_periodic, 0);
        // 6. The command channel; a changed point count.
        bool allPoints = false;
        if (index == H_UpdateCommand) {
            allPoints = updateCommand(ctx);
        } else if (index == P_nofControlPoints) {
            const int n = int(p.i(P_nofControlPoints));
            if (n != m_count) {
                // The new points lie along the current curve at equal arc-length steps (PRB§9.2).
                RibbonSource old;
                old.block = p.block();
                old.indices = &indices();
                old.countOverride = m_count;
                old.closedOverride = m_closed ? 1 : 0;
                const std::vector<RibbonPoint> pts = redistribute(curveFromParams(old), n);
                for (int i = 0; i < int(pts.size()); ++i) {
                    ctx.setParam(pointX(i + 1), pts[size_t(i)].x);
                    ctx.setParam(pointX(i + 1) + 1, pts[size_t(i)].y);
                    ctx.setParam(pointX(i + 1) + 2, pts[size_t(i)].w);
                }
                m_count = n;
                allPoints = true;
            }
        } else if (index == P_slaveMode && p.b(P_slaveMode)) {
            copyFromParent(ctx);
        }
        m_closed = ctx.params().b(P_periodic);
        feedSlaves(ctx, index, allPoints);
        textureFactor(ctx);
        m_busy = false;
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index != P_resetXY)
            return;
        // Reset (PRB§9.3): open, the points evenly on the x axis over the reset length; closed, on a
        // circle of radius L / 2, counter-clockwise from the +x axis. (The Geo mode's fitting to the
        // window is not reproduced, PL-Q9d.)
        const obc::Params p = ctx.params();
        const int n = int(p.i(P_nofControlPoints));
        const double len = p.f(P_ribbonLength), w = p.f(P_ribbonWidth);
        const bool closed = p.b(P_periodic);
        m_busy = true;
        for (int i = 0; i < n; ++i) {
            const double a = 2 * Pi * i / n;
            ctx.setParam(pointX(i + 1), closed ? len / 2 * std::cos(a) : -len / 2 + (n > 1 ? len * i / (n - 1) : 0));
            ctx.setParam(pointX(i + 1) + 1, closed ? len / 2 * std::sin(a) : 0);
            ctx.setParam(pointX(i + 1) + 2, w);
        }
        m_busy = false;
        feedSlaves(ctx, P_resetXY, true);
        textureFactor(ctx);
    }

    // PRB§6: which entries the panel shows.
    void guiStatus(obc::Context &ctx, OBCGuiFlags *flags)
    {
        const obc::Params p = ctx.params();
        auto show = [&](uint32_t i, bool on) { flags[i].show = on ? 1 : 0; };
        const long wm = p.i(P_workingMode), n = p.i(P_nofControlPoints);
        const bool globe = p.i(H_GeomType) == 1, slave = p.b(P_slaveMode), caps = p.b(P_useCaps);
        const bool inter = p.b(P_interactive), draw = inter && p.b(P_drawControlPoints);
        const bool reset = p.b(P_resetOptions), tex = p.b(P_textureOptions) && wm != 1;
        const bool prog = p.b(P_use_progress) && wm != 1, bumps = p.b(P_bumpOptions);
        const bool values = p.b(P_showControlPointsValues), constant = p.b(P_constantWidth);
        for (uint32_t i = ParamCount; i < p.count(); ++i)
            show(i, false); // the hidden entries and the points beyond 50
        show(P_ZOffset, globe);
        show(P_workingMode, !globe);
        show(P_rotation, !globe);
        show(P_nofControlPoints, !slave);
        show(P_nofPolygons, !slave);
        show(P_periodic, wm == 0);
        for (uint32_t i : {P_constantWidth, P_textureOptions, P_render, P_use_progress})
            show(i, wm != 1);
        show(P_preserveConstant, !constant && wm != 1);
        show(P_BeginCaps, caps);
        show(P_EndCaps, caps);
        show(P_BeginCapsRes, caps && p.b(P_BeginCaps));
        show(P_EndCapsRes, caps && p.b(P_EndCaps));
        show(P_outlineWidth, wm == 2);
        for (uint32_t i : {P_EditingRange, P_EditingMode, P_drawControlPoints})
            show(i, inter);
        show(P_pointSize, draw);
        show(P_pointColor, draw);
        show(P_controlPointsAlign, draw && wm == 0);
        for (uint32_t i : {P_ribbonLength, P_ribbonWidth, P_resetXY})
            show(i, reset);
        for (uint32_t i : {P_textureDirection, P_textureStart, P_texturelength, P_useTextureFactor})
            show(i, tex);
        show(P_textureFactor, tex && p.b(P_useTextureFactor));
        show(P_progress_mode, prog);
        show(P_progress_length, prog && p.i(P_progress_mode) == 0);
        show(P_progress_control_points, prog && p.i(P_progress_mode) == 1);
        for (uint32_t i : {P_bumpGeometry, P_bumpHeadOffset, P_bumpSpread, P_bumpScale, P_bumpWidth, P_bumpHorizontalFlip})
            show(i, bumps);
        show(P_bumpHeight, bumps && p.i(P_bumpGeometry) != 0);
        show(P_bumpNofPolygons, bumps && p.i(P_bumpGeometry) != 1);
        show(P_isInternalOutline, p.b(P_periodic) && wm != 1);
        for (int i = 1; i <= 50; ++i) {
            const bool on = values && i <= n;
            show(pointX(i), on && !slave);
            show(pointX(i) + 1, on && !slave);
            show(pointX(i) + 2, on && wm != 1 && (!constant || i == 1));
        }
    }

    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        const Settings s = settingsOf(params);
        // Show Spline off: no mesh at all; the box stays the ribbon's (boundingBox), PRB§3.9.
        if (s.render)
            emit(s, buildRibbon(s), m);
        m.finish();
        return OBC_OK;
    }

    // With Show Spline off the bounding box is still the ribbon's (PRB§3.9) [V].
    static bool boundingBox(const obc::Params &params, OBCBox &out)
    {
        if (params.b(P_render))
            return false; // the mesh's box (no allocation on this path: hosts ask every frame)
        const Settings s = settingsOf(params);
        const Built b = buildRibbon(s);
        BoundingBox box;
        for (const auto &q : b.contour)
            box.add(q[0], q[1], 0);
        for (const Prim &p : b.prims)
            for (const V &v : p.v)
                box.add(float(v.x), float(v.y), float(v.z));
        if (!box.valid)
            return false;
        for (int i = 0; i < 3; ++i) {
            out.min[i] = box.min[size_t(i)];
            out.max[i] = box.max[size_t(i)];
        }
        out.valid = 1;
        return true;
    }

private:
    // `UPDATE <letters> <first> <last> <v> <v> …` writes control points first … last, one value per
    // letter (X, Y, W) and point; ignored when the range is wrong; the parameter is cleared at once.
    bool updateCommand(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        const std::string text(p.str(H_UpdateCommand));
        if (text.empty())
            return false;
        ctx.setParamText(H_UpdateCommand, "");
        const std::vector<std::string_view> t = tokens(text);
        if (t.size() < 4 || t[0] != "UPDATE")
            return false;
        for (char c : t[1])
            if (c != 'X' && c != 'Y' && c != 'W')
                return false;
        double first = 0, last = 0;
        if (!parseNumber(t[2], &first) || !parseNumber(t[3], &last))
            return false;
        const int a = int(first), b = int(last), n = int(p.i(P_nofControlPoints));
        if (a < 1 || b > n || a > b)
            return false;
        size_t k = 4;
        for (int i = a; i <= b; ++i)
            for (char c : t[1]) {
                double v = 0;
                if (k >= t.size() || !parseNumber(t[k++], &v))
                    return true; // the values ran out: the points written so far stay
                if (c == 'W')
                    v = std::max(0.0, v);
                ctx.setParam(pointX(i) + (c == 'X' ? 0u : c == 'Y' ? 1u : 2u), v);
            }
        return true;
    }

    // Use Texture Factor (PRB§3.11) [S]: the X scale of the container's (classic) texture
    // mapping becomes (200 / T)·(Texture Factor / 100), T the curve's length. The original writes
    // it after every build; OBC after every parameter change, by command (so it is stored), where
    // the host runs an interpreter and the container has a texture.
    void textureFactor(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        if (!p.b(P_useTextureFactor) || !ctx.self().h || !ctx.hasLocations())
            return;
        const std::string loc(ctx.location(ctx.self()));
        std::string reply;
        if (loc.empty() || ctx.executeCommand(loc + "*TEXTURE*SCALING GET", &reply) != OBC_OK)
            return;
        const std::vector<double> now = numberList(reply);
        if (now.size() < 2)
            return; // no texture (an error reply)
        RibbonSource src;
        src.block = p.block();
        src.indices = &indices();
        const double T = curveFromParams(src).length();
        if (!(T > 0))
            return;
        const double x = 200.0 / T * p.f(P_textureFactor) / 100.0;
        if (std::abs(x - now[0]) > 1e-6)
            ctx.postCommand(loc + "*TEXTURE*SCALING SET " + numberText(x, 6) + " " + numberText(now[1], 6));
    }

    // Slave Mode (PRB§9.5): the slave takes the parent ribbon's Resolution, point count and X / Y
    // (not the widths).
    void copyFromParent(obc::Context &ctx)
    {
        const OBCNode parent = ctx.parent(ctx.self());
        if (!parent.h || obc::view(ctx.geometryInfo(parent).plugin_name) != Name)
            return;
        const obc::Params src = ctx.geometryParams(parent);
        if (!src.valid() || src.count() < ExtraFirst)
            return;
        const int n = int(src.i(P_nofControlPoints));
        ctx.setParam(P_nofPolygons, src.f(P_nofPolygons));
        ctx.setParam(P_nofControlPoints, n);
        m_count = n;
        for (int i = 1; i <= n && pointX(i) + 1 < src.count(); ++i) {
            ctx.setParam(pointX(i), src.f(pointX(i)));
            ctx.setParam(pointX(i) + 1, src.f(pointX(i) + 1));
        }
    }

    // The slaves on the child containers follow a change of this ribbon: through commands, so
    // that their stored values change as the original's do (where the host runs an interpreter).
    void feedSlaves(obc::Context &ctx, uint32_t index, bool allPoints)
    {
        const bool point = (index >= P_controlPointX_1 && index < ParamCount) || index >= ExtraFirst;
        const bool own = point && (pointX(1) <= index) && ((index - (index >= ExtraFirst ? ExtraFirst : P_controlPointX_1)) % 3 != 2);
        if (!allPoints && !own && index != P_nofPolygons && index != P_nofControlPoints)
            return;
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasLocations())
            return;
        const obc::Params p = ctx.params();
        const uint32_t kids = ctx.childCount(self);
        for (uint32_t k = 0; k < kids; ++k) {
            const OBCNode child = ctx.child(self, k);
            if (obc::view(ctx.geometryInfo(child).plugin_name) != Name)
                continue;
            const obc::Params cp = ctx.geometryParams(child);
            if (!cp.valid() || cp.count() < ExtraFirst || !cp.b(P_slaveMode))
                continue;
            const std::string loc(ctx.location(child));
            if (loc.empty())
                continue;
            auto post = [&](const std::string &name, double v) { ctx.postCommand(loc + "*GEOM*" + name + " SET " + numberText(v)); };
            const int n = int(p.i(P_nofControlPoints));
            if (allPoints || index == P_nofPolygons || index == P_nofControlPoints) {
                post("nofPolygons", p.f(P_nofPolygons));
                post("nofControlPoints", n);
                for (int i = 1; i <= n; ++i) {
                    post("controlPointX_" + std::to_string(i), p.f(pointX(i)));
                    post("controlPointY_" + std::to_string(i), p.f(pointX(i) + 1));
                }
            } else {
                const uint32_t base = index >= ExtraFirst ? ExtraFirst : P_controlPointX_1;
                const int i = int((index - base) / 3) + (index >= ExtraFirst ? 51 : 1);
                post(std::string("controlPoint") + ((index - base) % 3 == 0 ? "X_" : "Y_") + std::to_string(i), p.f(index));
            }
        }
    }

    int m_count = 6;
    bool m_closed = false, m_interactive = false;
    bool m_busy = false;
};

OBC_PLUGIN_MODULE("org.integra.obc.2dribbon", OBC_VERSION(1, 0, 0), "2D Ribbon geometry (a spline band, outline or filled area)", Ribbon2D)
