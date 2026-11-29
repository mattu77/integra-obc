// The Nquad ("N Quad") geometry plugin (specs/plugins/b4b.md PB4B§2): a trapezoid in xy
// (top width widthT, bottom width widthL, height |height|), tessellated into II columns of
// triangle strips with JJ rows (vertices II·2·(JJ+1), primitives II [V]); Center X / Y
// anchors, shear (the two edges moved ±shift/2 in x), depth (the edges moved ±depth/2 in
// z; which edge goes forward is [I]), crops from the top / bottom in %, Left-Right
// orientation (axes swapped). `isBorder` draws an outline frame instead: one closed strip
// of 10 vertices outside the quad, borderH on the top, borderL on the bottom, their mean on
// the sides [I]. Image mapping: Stretch maps 0…1 over the quad, Tile uses world units / 100
// [I]. The stored hidden UV corners fTxU/V_00…01 (PB4B§16) are declared outside the
// descriptor and not used by the mesh.
#include "NquadParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Nquad;

namespace {

const obc::ParamList &allParams()
{
    static const obc::ParamList list = [] {
        obc::ParamList l = params();
        const char *names[8] = {"fTxU_00", "fTxV_00", "fTxU_10", "fTxV_10", "fTxU_11", "fTxV_11", "fTxU_01", "fTxV_01"};
        const double defs[8] = {0, 0, 1, 0, 1, 1, 0, 1};
        for (int i = 0; i < 8; ++i)
            l.append(obc::Param(OBC_PARAM_FLOAT, names[i], names[i]).range(defs[i], 0, 0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR));
        return l;
    }();
    return list;
}

void nquad(const Values &p, MeshOut &m)
{
    const int ii = std::clamp(roundInt(p.number(P_II)), 1, 100);
    const int jj = std::clamp(roundInt(p.number(P_JJ)), 1, 100);
    const bool leftRight = roundInt(p.number(P_orientation)) == 1;
    const double wT = std::max(0.0, p.number(P_widthT)), wL = std::max(0.0, p.number(P_widthL));
    const double h = std::abs(p.number(P_height));
    const double depth = p.number(P_depth), shift = p.number(P_shift);
    const int cx = roundInt(p.number(P_centerX)), cy = roundInt(p.number(P_centerY));
    const double cropH = std::clamp(p.number(P_cropH), 0.0, 100.0) / 100, cropL = std::clamp(p.number(P_cropL), 0.0, 100.0) / 100;
    const bool tile = roundInt(p.number(P_texCoord)) == 1;
    const double wMax = std::max(wT, wL);
    // Anchors: Center / Left / Right on x, Center / Bottom / Top on y (box rules [V]).
    const double ox = cx == 1 ? wMax / 2 : (cx == 2 ? -wMax / 2 : 0);
    const double oy = cy == 1 ? h / 2 : (cy == 2 ? -h / 2 : 0);
    // A point at the width fraction u (0 left … 1 right) and the height fraction v (0 bottom … 1 top).
    auto at = [&](double u, double v) {
        const double w = wL + (wT - wL) * v;
        const double x = (u - 0.5) * w + (v - 0.5) * shift + ox;
        const double y = (v - 0.5) * h + oy;
        const double z = (v - 0.5) * depth;
        return Vec3d{x, y, z};
    };
    auto emit = [&](const Vec3d &q, double u, double v) {
        const double tu = tile ? q.x / 100 : u, tv = tile ? q.y / 100 : v;
        if (leftRight)
            m.add(vtx(q.y, q.x, q.z, tu, tv));
        else
            m.add(vtx(q.x, q.y, q.z, tu, tv));
    };
    m.reverseWinding = leftRight; // the swapped axes mirror the quad (PRX§1.5)
    if (p.flag(P_isBorder)) {
        const double bH = std::max(0.0, p.number(P_borderH)), bL = std::max(0.0, p.number(P_borderL)), bS = (bH + bL) / 2;
        const Vec3d c[4] = {at(0, 0), at(1, 0), at(1, 1), at(0, 1)};
        const Vec3d o[4] = {{c[0].x - bS, c[0].y - bL, c[0].z}, {c[1].x + bS, c[1].y - bL, c[1].z}, {c[2].x + bS, c[2].y + bH, c[2].z}, {c[3].x - bS, c[3].y + bH, c[3].z}};
        m.beginPrimitive(P::TriangleStrip);
        for (int k = 0; k <= 4; ++k) {
            const int i = k % 4;
            emit(c[i], 1, k / 4.0); // inner first: counter-clockwise (PRX§1.5)
            emit(o[i], 0, k / 4.0);
        }
        m.endPrimitive();
        return;
    }
    const double v0 = cropL, v1 = 1 - cropH;
    for (int i = 0; i < ii; ++i) {
        const double ua = double(i) / ii, ub = double(i + 1) / ii;
        m.beginPrimitive(P::TriangleStrip);
        for (int j = 0; j <= jj; ++j) {
            const double v = v0 + (v1 - v0) * j / jj;
            emit(at(ua, v), ua, v);
            emit(at(ub, v), ub, v);
        }
        m.endPrimitive();
    }
}

} // namespace

class NquadGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Nquad.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return allParams(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        nquad(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.nquad", OBC_VERSION(1, 0, 0), "N Quad geometry (tessellated trapezoid with shear, depth, crop and border)", NquadGeometry)
