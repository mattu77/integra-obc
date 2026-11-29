// The Cogwheel geometry plugin (specs/plugins/b2-geometry.md PB2G§2): a gear
// prism along y. The cross-section is fitted to the measured boxes [V]: a
// 2·corners-gon of radius diameter/2 − THeiht with vertices at k·180°/corners
// (from +x towards +z), every other edge (centres at 90°/corners + k·360°/corners)
// pushed out by THeiht as a rectangular tooth. The mesh layout reproduces the
// measured vertex / primitive counts (PB2G§2): per cap a centre fan plus
// tesselation − 1 rings over the polygon and one quad strip per tooth; six
// side quads per tooth period; a hole adds a polygonal inner wall and turns the
// fan into a ring. The flank shape (tesselation as curvature) and the bevel are
// not known (PB2-Q2): flanks are straight and the bevel is not drawn.
#include "CogwheelParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Cogwheel;

namespace {

void cogwheel(const Values &p, MeshOut &m)
{
    const int c = std::max(3, roundInt(p.number(P_corners)));
    const int t = std::max(1, roundInt(p.number(P_tesselation)));
    const double h = std::max(0.0, p.number(P_height));
    const double th = std::max(0.0, p.number(P_THeiht));
    const double d = std::max(0.0, p.number(P_diameter));
    const double hole = std::max(0.0, p.number(P_hole));
    const int centre = roundInt(p.number(P_center));
    const double y0 = centre == 1 ? 0 : (centre == 2 ? -h : -h / 2), y1 = y0 + h;
    const double r = std::max(0.0, d / 2 - th);
    const int n = 2 * c;
    std::vector<Pt> poly(size_t(n) + 1), inner(size_t(n) + 1);
    for (int i = 0; i <= n; ++i) {
        const double a = Pi * (i % n) / c;
        poly[size_t(i)] = {r * std::cos(a), r * std::sin(a)};
        inner[size_t(i)] = {hole / 2 * std::cos(a), hole / 2 * std::sin(a)};
    }
    // Tooth k on the edge poly[2k] → poly[2k+1]: tips a, b.
    std::vector<Pt> tipA(static_cast<size_t>(c)), tipB(static_cast<size_t>(c));
    for (int k = 0; k < c; ++k) {
        const double a = Pi * (2 * k + 0.5) / c;
        const Pt o{th * std::cos(a), th * std::sin(a)};
        tipA[size_t(k)] = {poly[size_t(2 * k)].x + o.x, poly[size_t(2 * k)].y + o.y};
        tipB[size_t(k)] = {poly[size_t(2 * k + 1)].x + o.x, poly[size_t(2 * k + 1)].y + o.y};
    }
    const double uvScale = d > 0 ? 1.0 / d : 0.0;
    auto capV = [&](const Pt &q, double y, bool top) {
        return vtx(q.x, y, q.y, q.x * uvScale + 0.5, (top ? -q.y : q.y) * uvScale + 0.5, {0, top ? 1.0 : -1.0, 0});
    };
    auto lerp = [](const Pt &a, const Pt &b, double s) { return Pt{a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s}; };
    auto cap = [&](double y, bool top) {
        if (hole > 0) {
            for (int j = 0; j < t; ++j) {
                m.beginPrimitive(P::TriangleStrip);
                for (int i = 0; i <= n; ++i) {
                    const int ii = top ? i : n - i;
                    m.add(capV(lerp(inner[size_t(ii)], poly[size_t(ii)], double(j + 1) / t), y, top));
                    m.add(capV(lerp(inner[size_t(ii)], poly[size_t(ii)], double(j) / t), y, top));
                }
                m.endPrimitive();
            }
        } else {
            m.beginPrimitive(P::TriangleFan);
            m.add(capV({0, 0}, y, top));
            for (int i = 0; i <= n; ++i) {
                const int ii = top ? n - i : i;
                m.add(capV(lerp({0, 0}, poly[size_t(ii)], 1.0 / t), y, top));
            }
            m.endPrimitive();
            for (int j = 1; j < t; ++j) {
                m.beginPrimitive(P::TriangleStrip);
                for (int i = 0; i <= n; ++i) {
                    const int ii = top ? i : n - i;
                    m.add(capV(lerp({0, 0}, poly[size_t(ii)], double(j + 1) / t), y, top));
                    m.add(capV(lerp({0, 0}, poly[size_t(ii)], double(j) / t), y, top));
                }
                m.endPrimitive();
            }
        }
        for (int k = 0; k < c; ++k) {
            m.beginPrimitive(P::TriangleStrip);
            const Pt q[4] = {poly[size_t(2 * k)], poly[size_t(2 * k + 1)], tipA[size_t(k)], tipB[size_t(k)]};
            if (!top) { // counter-clockwise seen from the cap's normal side (PRX§1.5)
                m.add(capV(q[1], y, top));
                m.add(capV(q[0], y, top));
                m.add(capV(q[3], y, top));
                m.add(capV(q[2], y, top));
            } else {
                for (const Pt &x : q)
                    m.add(capV(x, y, top));
            }
            m.endPrimitive();
        }
    };
    // Sides: one quad strip per outline edge (flat normals), u along the outline.
    double perimeter = 0;
    std::vector<Pt> outline;
    for (int k = 0; k < c; ++k) {
        const Pt v0 = poly[size_t(2 * k)], v1 = poly[size_t(2 * k + 1)];
        const Pt ta = tipA[size_t(k)], tb = tipB[size_t(k)];
        outline.insert(outline.end(), {v0, lerp(v0, ta, 0.5), ta, tb, lerp(v1, tb, 0.5), v1});
    }
    outline.push_back(outline.front());
    for (size_t i = 0; i + 1 < outline.size(); ++i)
        perimeter += std::hypot(outline[i + 1].x - outline[i].x, outline[i + 1].y - outline[i].y);
    double u = 0;
    for (size_t i = 0; i + 1 < outline.size(); ++i) {
        const Pt a = outline[i], b = outline[i + 1];
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        const Vec3d nrm = len > 0 ? Vec3d{(b.y - a.y) / len, 0, -(b.x - a.x) / len} : Vec3d{1, 0, 0};
        const double u1 = perimeter > 0 ? u + len / perimeter : u;
        m.beginPrimitive(P::TriangleStrip);
        m.add(vtx(a.x, y0, a.y, u, 0, nrm));
        m.add(vtx(a.x, y1, a.y, u, 1, nrm));
        m.add(vtx(b.x, y0, b.y, u1, 0, nrm));
        m.add(vtx(b.x, y1, b.y, u1, 1, nrm));
        m.endPrimitive();
        u = u1;
    }
    if (hole > 0) {
        m.beginPrimitive(P::TriangleStrip);
        for (int i = 0; i <= n; ++i) {
            const Pt q = inner[size_t(n - i)];
            const double a = Pi * ((n - i) % n) / c;
            const Vec3d nrm{-std::cos(a), 0, -std::sin(a)};
            m.add(vtx(q.x, y0, q.y, double(i) / n, 0, nrm));
            m.add(vtx(q.x, y1, q.y, double(i) / n, 1, nrm));
        }
        m.endPrimitive();
    }
    if (p.flag(P_ShowTop))
        cap(y1, true);
    if (p.flag(P_ShowBottom))
        cap(y0, false);
    m.note = "Cogwheel tooth profile inferred (PB2-Q2)";
    if (p.number(P_bevel) > 0)
        m.note += "; bevel not drawn";
}

} // namespace

class CogwheelGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cogwheel.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cogwheel::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        cogwheel(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.cogwheel", OBC_VERSION(1, 0, 0), "Cogwheel geometry (gear prism, approximate profile)", CogwheelGeometry)
