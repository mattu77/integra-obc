// The Filecard geometry plugin (specs/render/geometry-plugins.md RP§11.1): a card
// whose right part (the tab) has the full height and whose left part is lower,
// joined by an S-shaped step of two arcs and a straight piece.
#include "FilecardParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Filecard;

namespace {

// RP§11.1.2: the outline, counter-clockwise, in single precision (§11.1.7).
std::vector<Pt> outline(float W, float H, float pw, float ph, float alpha, float b, int T)
{
    const float x0 = -W / 2;
    const float hy = H * ph / 100;
    std::vector<Pt> o{{x0, 0}, {x0 + W, 0}, {x0 + W, H}};
    if (!(pw > 0) || !(ph < 100)) {
        o.push_back({x0, hy});
        return o;
    }
    const float a = float(double(alpha) * 3.14159265358979323846 / 180.0);
    const float s = std::sin(a), c = std::cos(a);
    const float tx = W * pw / 100;
    const float X = x0 + tx;
    const float d = H - hy;
    float r = b, g = 0, L = 0, R = 0, v = 0;
    auto derive = [&] {
        v = 2 * (r - c * r);
        if (alpha < 90) {
            g = d - v;
            L = g / std::tan(a);
            if (a == 0 || L > tx || !std::isfinite(L))
                L = tx;
        } else {
            g = d - 2 * r;
            L = 0;
        }
        R = 2 * s * r + L;
    };
    derive();
    if (v > d) {
        r = d / (2 * (1 - c)) - 0.1f;
        derive();
    }
    const float X2 = X - R;
    o.push_back({X, H});
    for (int i = 1; i <= T; ++i) { // arc 1, convex
        const float th = float(i) * a / float(T);
        o.push_back({X - r * std::sin(th), H - r * (1 - std::cos(th))});
    }
    const int n = (g > 0 && L > 0) ? T : T - 1;
    for (int j = n; j >= 1; --j) { // arc 2, concave
        const float th = float(j) * a / float(T);
        o.push_back({X2 + r * std::sin(th), hy + r * (1 - std::cos(th))});
    }
    o.push_back({X2, hy});
    o.push_back({x0, hy});
    return o;
}

double cross(const Pt &a, const Pt &b, const Pt &c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// RP§11.1.4 path 1: every non-degenerate triangle of the fan around point 0 has one orientation.
bool fanConsistent(const std::vector<Pt> &o)
{
    int sign = 0;
    for (size_t i = 1; i + 1 < o.size(); ++i) {
        const double k = cross(o[0], o[i], o[i + 1]);
        if (k == 0)
            continue;
        const int sg = k > 0 ? 1 : -1;
        if (sign && sg != sign)
            return false;
        sign = sg;
    }
    return true;
}

bool inTriangle(const Pt &p, const Pt &a, const Pt &b, const Pt &c)
{
    return cross(a, b, p) >= 0 && cross(b, c, p) >= 0 && cross(c, a, p) >= 0;
}

// Ear clipping of a simple polygon (coincident points merged); triangles as index triples.
std::vector<Pt> triangulate(std::vector<Pt> o)
{
    std::vector<Pt> poly;
    for (const Pt &p : o)
        if (poly.empty() || std::abs(p.x - poly.back().x) > 1e-7 || std::abs(p.y - poly.back().y) > 1e-7)
            poly.push_back(p);
    while (poly.size() > 1 && std::abs(poly.front().x - poly.back().x) <= 1e-7 && std::abs(poly.front().y - poly.back().y) <= 1e-7)
        poly.pop_back();
    double area = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const Pt &p = poly[i], &q = poly[(i + 1) % poly.size()];
        area += p.x * q.y - q.x * p.y;
    }
    if (area < 0)
        std::reverse(poly.begin(), poly.end());
    std::vector<Pt> tris;
    while (poly.size() >= 3) {
        bool cut = false;
        const size_t n = poly.size();
        for (size_t i = 0; i < n && !cut; ++i) {
            const Pt &a = poly[(i + n - 1) % n], &b = poly[i], &c = poly[(i + 1) % n];
            const double k = cross(a, b, c);
            if (k < 0)
                continue; // reflex corner
            bool ear = true;
            for (size_t j = 0; j < n && ear && k > 0; ++j) {
                if (j == i || j == (i + n - 1) % n || j == (i + 1) % n)
                    continue;
                const Pt &p = poly[j];
                const bool same = (p.x == a.x && p.y == a.y) || (p.x == b.x && p.y == b.y) || (p.x == c.x && p.y == c.y);
                if (!same && inTriangle(p, a, b, c))
                    ear = false;
            }
            if (!ear)
                continue;
            if (k > 0) {
                tris.push_back(a);
                tris.push_back(b);
                tris.push_back(c);
            }
            poly.erase(poly.begin() + long(i));
            cut = true;
        }
        if (!cut) { // an outline crossing itself: finish with a fan
            for (size_t i = 1; i + 1 < poly.size(); ++i) {
                tris.push_back(poly[0]);
                tris.push_back(poly[i]);
                tris.push_back(poly[i + 1]);
            }
            break;
        }
    }
    return tris;
}

void filecard(const Values &p, MeshOut &m)
{
    const int tess = std::clamp(int(p.number(P_Tesselation)), 1, 100);
    const std::vector<Pt> o = outline(float(p.number(P_width)), float(p.number(P_height)), float(p.number(P_percwidth)),
                                      float(p.number(P_percheight)), float(p.number(P_angle)), float(p.number(P_bevel)), tess);
    // RP§11.1.6: no own texture coordinates; the engine's are u = x/100, v = y/100 (repeating).
    auto putv = [&](const Pt &q) { m.add(vtx(q.x, q.y, 0, q.x / 100.0, q.y / 100.0)); };
    if (o.size() <= 100 && fanConsistent(o)) {
        // Path 1: one fan around the bottom-left corner, all emitted points kept.
        m.beginPrimitive(P::TriangleFan);
        for (const Pt &q : o)
            putv(q);
        m.endPrimitive();
        return;
    }
    // Path 2 (§11.1.4): the same area; the original's primitive layout is not reproduced.
    m.beginPrimitive(P::Triangles);
    for (const Pt &q : triangulate(o))
        putv(q);
    m.endPrimitive();
    m.layoutKnown = false;
    m.note = "Filecard: tessellated outline, primitive layout differs from the original";
}

} // namespace

class FilecardGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Filecard.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Filecard::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        filecard(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.filecard", OBC_VERSION(1, 0, 0), "Filecard geometry (a card with a tab)", FilecardGeometry)
