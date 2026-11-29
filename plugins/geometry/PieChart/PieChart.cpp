// The PieChart geometry (specs/plugins/b4m.md PB4M§3, §7, §10): a disc of radius Diameter / 2 in the
// xy plane, extruded from z = 0 toward +z by Height [V]. Piece i gets |v_i| / Σ|v| of TotalSegment
// degrees [V; negatives as their magnitude I], the pieces start at −x (9 o'clock) and go clockwise
// [V]. CenterOffset moves every piece along its bisector, MovePiece k moves piece k by PieceOffset
// more [V]. PieceSize s < 100 % [V boxes, model I, PB4M-Q6]: All — the pieces cut at s of the total
// angle; Fit — every piece s of its angle, laid out one after the other; Single — the first piece
// only, s of its angle. InnerCutoff makes a ring of inner radius InnerCutoff / 2 [I; no change of
// the outer box V]. Corners = segments of the full circle [I; the measured 3 / 4 / 8 boxes are not
// reproduced, PB4M-Q6]; KeepProportions 0, bevel and the effect range are not modelled [I].
// Render writer (§10): with PosContainer, child i at the bisector of piece i at radius
// ContainerOffset, z = ContainerPosZ % of Height (PosX / PosY / PosZ choose the written axes) [V].
#include "PieChartParams.h"

#include <ChartKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::charts;
using namespace obc::plugins::PieChart;

namespace {

struct Piece {
    double from = 0, to = 0; // degrees, from > to (clockwise)
    double mid = 0;          // the bisector of the full piece, degrees
    double offset = 0;       // along the bisector
};

std::vector<Piece> pieces(const obc::Params &p, bool *approximate)
{
    std::vector<Piece> out;
    Fit f;
    f.fit = p.b(P_DataFit);
    f.scale = p.f(P_DataScale);
    f.offset = p.f(P_DataOffset);
    f.autoScale = p.b(P_DataAutoScale);
    f.detect = p.b(P_DataDetectLimits);
    f.start = p.f(P_DataStart);
    f.stop = p.f(P_DataStop);
    const std::vector<double> v = applyFit(parseData(p.str(P_Data), p.str(P_DataDelim), p.i(P_NumberFormat) == 1, p.str(P_DecimalPoint)), f);
    double sum = 0;
    for (double x : v)
        sum += std::abs(x);
    if (sum <= 0)
        return out;
    const double total = std::clamp(p.f(P_TotalSegment), 0.0, 360.0);
    const double s = std::max(0.0, p.f(P_PieceSize)) / 100;
    const int scaling = int(p.i(P_PieceScaling));
    if (s < 1 && approximate)
        *approximate = true;
    double at = 180, fitAt = 180;
    const double cut = 180 - std::min(1.0, s) * total;
    const long move = p.i(P_MovePiece);
    for (size_t i = 0; i < v.size(); ++i) {
        const double a = std::abs(v[i]) / sum * total;
        Piece q;
        q.mid = at - a / 2;
        q.offset = p.f(P_CenterOffset) + (long(i) == move ? p.f(P_PieceOffset) : 0);
        if (s >= 1) {
            q.from = at;
            q.to = at - a;
        } else if (scaling == 0) { // All: cut at s of the total angle
            q.from = at;
            q.to = std::max(at - a, cut);
        } else if (scaling == 2) { // Fit: each piece s of its angle, consecutively
            q.mid = fitAt - a / 2; // the offset direction: the full angle from the new start [V sep_fit50]
            q.from = fitAt;
            q.to = fitAt - a * s;
            fitAt = q.to;
        } else { // Single: the first piece only [I]
            q.from = at;
            q.to = i == 0 ? at - a * s : at;
        }
        at -= a;
        out.push_back(q);
    }
    return out;
}

void sector(MeshOut &m, double from, double to, double r0, double r1, double h, double ox, double oy, int segs)
{
    if (from - to <= 1e-9 || r1 <= r0)
        return;
    const int n = std::max(1, segs);
    std::vector<Pt> outer, inner;
    for (int k = 0; k <= n; ++k) {
        const double t = radians(from + (to - from) * double(k) / double(n));
        outer.push_back({ox + r1 * std::cos(t), oy + r1 * std::sin(t)});
        inner.push_back({ox + r0 * std::cos(t), oy + r0 * std::sin(t)});
    }
    // The caps (z = h front, z = 0 back): strips between the inner and the outer arc.
    for (int face = 0; face < (h > 0 ? 2 : 1); ++face) {
        const double z = face == 0 ? h : 0.0;
        m.beginPrimitive(P::TriangleStrip);
        for (int k = 0; k <= n; ++k) {
            m.add(vtx(inner[size_t(k)].x, inner[size_t(k)].y, z, 0, 0, {0, 0, z == h ? 1.0 : -1.0}));
            m.add(vtx(outer[size_t(k)].x, outer[size_t(k)].y, z, 1, 0, {0, 0, z == h ? 1.0 : -1.0}));
        }
        m.endPrimitive();
    }
    if (h <= 0)
        return;
    // The outer (and inner) wall, the two cut faces.
    for (const auto *arc : {&outer, &inner}) {
        if (arc == &inner && r0 <= 0)
            continue;
        m.beginPrimitive(P::TriangleStrip);
        for (int k = 0; k <= n; ++k) {
            const Pt &q = (*arc)[size_t(k)];
            const double t = radians(from + (to - from) * double(k) / double(n));
            const double sgn = arc == &outer ? 1 : -1;
            m.add(vtx(q.x, q.y, h, 0, 0, {sgn * std::cos(t), sgn * std::sin(t), 0}));
            m.add(vtx(q.x, q.y, 0, 0, 1, {sgn * std::cos(t), sgn * std::sin(t), 0}));
        }
        m.endPrimitive();
    }
    for (const int k : {0, n}) {
        const Pt &a = inner[size_t(k)], &b = outer[size_t(k)];
        m.beginPrimitive(P::TriangleStrip);
        m.add(vtx(a.x, a.y, 0, 0, 0));
        m.add(vtx(b.x, b.y, 0, 1, 0));
        m.add(vtx(a.x, a.y, h, 0, 1));
        m.add(vtx(b.x, b.y, h, 1, 1));
        m.endPrimitive();
    }
}

class PieChartGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/PieChart.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::PieChart::params(); }
    static OBCResult build(const obc::Params &p, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        bool approximate = false;
        const double R = std::max(0.0, p.f(P_Diameter)) / 2, r0 = std::clamp(p.f(P_InnerCutoff) / 2, 0.0, R);
        const double h = std::max(0.0, p.f(P_Height));
        // Corners: segments of the full circle; fewer than 4 draw the full circle (3 → the full box [V]) [I].
        const int corners = p.i(P_Corners) < 4 ? 30 : int(p.i(P_Corners));
        for (const Piece &q : pieces(p, &approximate)) {
            const double t = radians(q.mid);
            const int segs = int(std::ceil(double(corners) * (q.from - q.to) / 360.0 - 1e-9));
            sector(m, q.from, q.to, r0, R, h, q.offset * std::cos(t), q.offset * std::sin(t), segs);
        }
        if (approximate || !p.b(P_KeepProportions) || p.b(P_Bevel) || p.i(P_Corners) < 12)
            m.note = "PieChart: PieceSize < 100 %, KeepProportions 0, bevel and few corners are approximate (PB4M-Q6)";
        m.finish();
        return OBC_OK;
    }

    void onLoad(obc::Context &ctx) { writers(ctx); }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_AnimationProgress || index == P_ColorStorage)
            return;
        writers(ctx);
    }

private:
    static void writers(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        if (!p.b(P_PosContainer) || !ctx.self().h)
            return;
        const std::vector<Piece> ps = pieces(p, nullptr);
        const OBCNode self = ctx.self();
        const uint32_t kids = ctx.childCount(self);
        const double r = p.f(P_ContainerOffset), z = p.f(P_ContainerPosZ) / 100 * p.f(P_Height);
        for (uint32_t i = 0; i < kids && i < ps.size(); ++i) {
            const OBCNode k = ctx.child(self, i);
            const double t = radians(ps[i].mid);
            OBCVec3 v = ctx.position(k);
            double x = r * std::cos(t), y = r * std::sin(t);
            const OBCBox bx = ctx.box(k);
            if (p.b(P_CenterContainer) && bx.valid) {
                x -= (bx.min[0] + bx.max[0]) / 2;
                y -= (bx.min[1] + bx.max[1]) / 2;
            }
            if (p.b(P_PosX))
                v.x = std::abs(x) < 1e-9 ? 0.0 : x;
            if (p.b(P_PosY))
                v.y = std::abs(y) < 1e-9 ? 0.0 : y;
            if (p.b(P_PosZ))
                v.z = z;
            ctx.setPosition(k, v);
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.piechart", OBC_VERSION(1, 0, 0), "PieChart geometry (VisualDataTools pie from a data string)", PieChartGeometry)
