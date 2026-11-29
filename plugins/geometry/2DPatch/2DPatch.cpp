// The 2DPatch geometry plugin (specs/plugins/b4b.md PB4B§13): a patch over 2·(NX + NY)
// boundary control points (counter-clockwise from the bottom-left corner: left edge bottom →
// top, top edge, right edge top → bottom, bottom edge right → left [V]), interpolated as a
// Coons patch (`interDirect` Both) or ruled between the left / right (U only) or bottom /
// top (V only) edges [I], sampled MX × MY per interval: NX·NY·MY strips of 2·(MX + 1)
// vertices [V]; `_1D_mode` counts NX as 1 [V]. The U / V control values map the texture
// alike. `resetXY` lays the boundary points evenly over ±SX/2 × ±SY/2 (and the U / V
// values over 0 … 100) [V, I for U/V]; `resetUV` only the latter. Changing NX / NY does not
// rewrite the points (the mesh then uses the first 2·(NX + NY) stored ones, as the original)
// [V]. Geo, ZOffset, the editing and display switches change nothing in the mesh [V]. The
// hidden stored parameters PLUGIN_VERSION, GeomType and GlobeRadius (PB4B§16) are declared
// outside the descriptor.
#include "2DPatchParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::P2DPatch;

namespace {

constexpr int MaxPoints = 40;

const obc::ParamList &allParams()
{
    static const obc::ParamList list = [] {
        obc::ParamList l = params();
        l.append(obc::Param(OBC_PARAM_STRING, "PLUGIN_VERSION", "PLUGIN_VERSION").text("5.3.0.60060").maxLength(64).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR));
        l.append(obc::Param(OBC_PARAM_RADIO, "GeomType", "GeomType").range(0, 0, 0).options({"0", "1"}).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR));
        l.append(obc::Param(OBC_PARAM_FLOAT, "GlobeRadius", "GlobeRadius").range(50, 0, 0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR));
        return l;
    }();
    return list;
}

uint32_t pointX(int n) { return P_controlPointX_1 + 4u * uint32_t(n - 1); } // X, Y, U, V follow

// A closed polyline of the boundary points evaluated piecewise-linearly at the parameter
// 0 … 1 over the points first … last (inclusive, in the given order).
struct Edge {
    std::vector<Pt> pts;
    Pt at(double t) const
    {
        if (pts.size() == 1)
            return pts[0];
        const double f = std::clamp(t, 0.0, 1.0) * (pts.size() - 1);
        const size_t i = std::min(size_t(std::floor(f)), pts.size() - 2);
        const double g = f - i;
        return {pts[i].x + (pts[i + 1].x - pts[i].x) * g, pts[i].y + (pts[i + 1].y - pts[i].y) * g};
    }
};

struct Boundary {
    Edge left, top, right, bottom; // left / right: v 0 (bottom) … 1 (top); top / bottom: u 0 (left) … 1 (right)
    Pt at(double u, double v, int direct) const
    {
        const Pt l = left.at(v), r = right.at(v), b = bottom.at(u), t = top.at(u);
        if (direct == 0)
            return {(1 - u) * l.x + u * r.x, (1 - u) * l.y + u * r.y};
        if (direct == 1)
            return {(1 - v) * b.x + v * t.x, (1 - v) * b.y + v * t.y};
        const Pt c00 = bottom.at(0), c10 = bottom.at(1), c01 = top.at(0), c11 = top.at(1);
        const double bx = (1 - u) * (1 - v) * c00.x + u * (1 - v) * c10.x + (1 - u) * v * c01.x + u * v * c11.x;
        const double by = (1 - u) * (1 - v) * c00.y + u * (1 - v) * c10.y + (1 - u) * v * c01.y + u * v * c11.y;
        return {(1 - u) * l.x + u * r.x + (1 - v) * b.x + v * t.x - bx, (1 - u) * l.y + u * r.y + (1 - v) * b.y + v * t.y - by};
    }
};

// The boundary of nx × ny intervals from the stored points (component offset 0: X/Y, 2: U/V).
Boundary boundary(const obc::Params &p, int nx, int ny, uint32_t offset)
{
    const int n = 2 * (nx + ny);
    auto pt = [&](int i) {
        const int k = ((i % n) + n) % n + 1;
        if (k > MaxPoints)
            return Pt{0, 0};
        return Pt{p.f(pointX(k) + offset), p.f(pointX(k) + offset + 1)};
    };
    Boundary b;
    for (int i = 0; i <= ny; ++i)
        b.left.pts.push_back(pt(i));
    for (int i = 0; i <= nx; ++i)
        b.top.pts.push_back(pt(ny + i));
    for (int i = ny; i >= 0; --i) // stored top → bottom, wanted bottom → top
        b.right.pts.push_back(pt(ny + nx + i));
    for (int i = nx; i >= 0; --i) // stored right → left, wanted left → right
        b.bottom.pts.push_back(pt(2 * ny + nx + i));
    return b;
}

void patch(const obc::Params &p, MeshOut &m)
{
    const int nx = p.b(P__1D_mode) ? 1 : std::clamp(int(p.i(P_NX)), 1, 10), ny = std::clamp(int(p.i(P_NY)), 1, 10);
    const int mx = std::clamp(int(p.i(P_MX)), 1, 30), my = std::clamp(int(p.i(P_MY)), 1, 30);
    const int direct = std::clamp(int(p.i(P_interDirect)), 0, 2);
    const Boundary xy = boundary(p, nx, ny, 0), uv = boundary(p, nx, ny, 2);
    m.builder().reserve(uint32_t(nx * ny * my * 2 * (mx + 1)), uint32_t(nx * ny * my));
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j)
            for (int r = 0; r < my; ++r) {
                const double v0 = (j + double(r) / my) / ny, v1 = (j + double(r + 1) / my) / ny;
                m.beginPrimitive(P::TriangleStrip);
                for (int k = 0; k <= mx; ++k) {
                    const double u = (i + double(k) / mx) / nx;
                    const Pt a = xy.at(u, v1, direct), b = xy.at(u, v0, direct);
                    const Pt ta = uv.at(u, v1, direct), tb = uv.at(u, v0, direct);
                    m.add(vtx(a.x, a.y, 0, ta.x / 100, ta.y / 100));
                    m.add(vtx(b.x, b.y, 0, tb.x / 100, tb.y / 100));
                }
                m.endPrimitive();
            }
    m.note = "2DPatch: Coons interpolation of the boundary polyline (PB4B§13 [I])";
}

} // namespace

class Patch2D
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/2DPatch.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return allParams(); }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index != P_resetXY && index != P_resetUV)
            return;
        const obc::Params p = ctx.params();
        const int nx = std::clamp(int(p.i(P_NX)), 1, 10), ny = std::clamp(int(p.i(P_NY)), 1, 10);
        const double sx = p.f(P_SX), sy = p.f(P_SY);
        // Boundary points counter-clockwise from the bottom-left corner.
        std::vector<Pt> ring;
        for (int i = 0; i < ny; ++i)
            ring.push_back({0, double(i) / ny});
        for (int i = 0; i < nx; ++i)
            ring.push_back({double(i) / nx, 1});
        for (int i = ny; i > 0; --i)
            ring.push_back({1, double(i) / ny});
        for (int i = nx; i > 0; --i)
            ring.push_back({double(i) / nx, 0});
        for (int k = 1; k <= MaxPoints; ++k) {
            const bool used = k <= int(ring.size());
            const Pt f = used ? ring[size_t(k - 1)] : Pt{0, 0};
            if (index == P_resetXY) {
                ctx.setParam(pointX(k), used ? (f.x - 0.5) * sx : 0);
                ctx.setParam(pointX(k) + 1, used ? (f.y - 0.5) * sy : 0);
            }
            ctx.setParam(pointX(k) + 2, used ? f.x * 100 : 0);
            ctx.setParam(pointX(k) + 3, used ? f.y * 100 : 0);
        }
    }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        patch(params, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.2dpatch", OBC_VERSION(1, 0, 0), "2D Patch geometry (Coons patch over editable boundary points)", Patch2D)
