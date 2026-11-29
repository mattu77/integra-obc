// The Roll geometry plugin (specs/plugins/roll-expert.md PRX§3, descriptor and time-0 boxes
// specs/plugins/b4b.md PB4B§9): a sizex × sizey sheet in xy centred on the origin (y split as
// −ceil(sizey/2) … floor(sizey/2) [V]) that rolls up (Cigar roll) or is folded over (Wipe)
// along D = (cos ang, −sin ang) as `time` advances. The sheet's outline stays the axis-aligned
// rectangle; only the roll line s = F (s = p·D) is oblique (PRX§3.1) [V].
//
// Front F = s₀ + ε + along·time/100 (ε = 0.005·diam at every angle, along = the sheet's extent
// along D); a point with a = F − s > 0 is taken up and keeps its coordinate c along the roll
// axis C = (sin ang, cos ang). Cigar: φ = a/diam, r = diam − diam·spiral/(320·2π)·φ, s′ = F −
// r·sin φ, z = diam − r·cos φ (r ≤ 0: F + 0.7071 at z = diam), also after the full roll
// (§3.2) [V; spiral > 0 approximate, RX-Q4]. Wipe: a half circle of radius diam, then folded
// back flat at z = 2·diam pointing forward; `spiral` ignored (§3.3) [V].
//
// Tessellation (§3.4): bands parallel to the roll axis, h = max(sx, sy)/tessel, N = ⌊along/h⌋
// bands of equal width from s₀ + ε to s₁ [I layout]; at oblique angles the band edges also
// include the two middle corners and the first band starts in the corner s₀ (N + 2 bands, the
// end bands triangles: Segments 4n − 2 vertices [V]). Segments: one strip per band; Mesh:
// axis angles n strips of 2·(rows + 1) (PB4B§9) [V], oblique: per band an inner strip with
// rows every h along the roll axis plus one triangle per oblique sheet edge, the end bands one
// fan (3n − 4 primitives [V]; vertex layout [I], RX-Q6).
//
// Normals rotate with the curl: flat +z, taken up sin φ·D + cos φ·ẑ (towards the roll axis;
// front = the inside of the roll), the Wipe's folded part −z (§3.5) [V]; triangles are
// counter-clockwise seen from the normal side. `outline` changes nothing measurable [V].
#include "RollParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Roll;

namespace {

void roll(const Values &p, MeshOut &m)
{
    const int sizex = std::clamp(roundInt(p.number(P_sizex)), 1, 2000), sizey = std::clamp(roundInt(p.number(P_sizey)), 1, 2000);
    const int tessel = std::clamp(roundInt(p.number(P_tessel)), 10, 500);
    const double ang = radians(std::clamp(p.number(P_ang), -10000.0, 10000.0));
    const double diam = std::clamp(p.number(P_diam), 1.0, 200.0);
    const double spiral = std::clamp(p.number(P_spiral), 0.0, 500.0);
    const bool mesh = roundInt(p.number(P_mode)) == 1, wipe = roundInt(p.number(P_style)) == 1;
    const double time = std::clamp(p.number(P_time), 0.0, 1000.0);
    // The sheet: x ±sizex/2, y −ceil(sizey/2) … floor(sizey/2).
    const double x0 = -sizex / 2.0, x1 = sizex / 2.0, y0 = -std::ceil(sizey / 2.0), y1 = std::floor(sizey / 2.0);
    // Roll direction D (ang 0: +x from the left edge; 90: −y from the top edge [V]) and the roll axis C;
    // (D, C) is right-handed like (x, y).
    const double dx = std::cos(ang), dy = -std::sin(ang);
    const double cx = -dy, cy = dx;
    const double cs[4][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
    double sc[4];
    for (int i = 0; i < 4; ++i)
        sc[i] = cs[i][0] * dx + cs[i][1] * dy;
    std::sort(sc, sc + 4);
    const double s0 = sc[0], s1 = sc[3], along = s1 - s0;
    const double scale = std::max(x1 - x0, y1 - y0);
    const double h = scale / tessel;
    const int n = int(std::floor(along / h + 1e-9));
    if (n <= 0 || along <= 0)
        return;
    // Oblique: the two middle corners lie strictly inside (s₀, s₁).
    const double tiny = 1e-9 * scale;
    const bool oblique = sc[1] - s0 > tiny && s1 - sc[2] > tiny;
    const double eps = diam * 0.005;
    const double front = s0 + eps + along * time / 100;
    // Radius lost per radian (cigar): diam·spiral/(320·2π) on the measured 200-long sheets
    // (PRX§3.2), scaled by 200/along — the 400 × 225 sheets of the angle series roll with the
    // gap of the fit × 200/along (PRX vectors tag A) [I].
    const double k = diam * spiral / (320 * 2 * Pi) * 200 / along;

    // The c-range of the line s = t inside the sheet.
    auto clip = [&](double t, double &lo, double &hi) {
        lo = -1e300;
        hi = 1e300;
        auto range = [&](double base, double dir, double a, double b) {
            // a ≤ base + c·dir ≤ b
            if (std::abs(dir) < 1e-12)
                return;
            double ca = (a - base) / dir, cb = (b - base) / dir;
            if (ca > cb)
                std::swap(ca, cb);
            lo = std::max(lo, ca);
            hi = std::min(hi, cb);
        };
        range(t * dx, cx, x0, x1);
        range(t * dy, cy, y0, y1);
        if (lo > hi)
            lo = hi = (lo + hi) / 2;
    };
    // A sheet point (s along D, c along C) after rolling / folding.
    auto emit = [&](double s, double c) {
        const double px = s * dx + c * cx, py = s * dy + c * cy;
        const double u = (px - x0) / (x1 - x0), v = (py - y0) / (y1 - y0);
        // Material below s₀ + ε does not exist (the oblique start corner is taken as s₀ + ε).
        const double a = front - std::max(s, s0 + eps);
        double os = s, oz = 0;
        Vec3d nrm{0, 0, 1};
        if (a > 0) {
            if (wipe) {
                if (a <= Pi * diam) {
                    const double phi = a / diam;
                    os = front - diam * std::sin(phi);
                    oz = diam * (1 - std::cos(phi));
                    nrm = {std::sin(phi) * dx, std::sin(phi) * dy, std::cos(phi)};
                } else {
                    // Folded flat: the material s₀ + ε … s₁ spans the sheet's full extent again,
                    // measured from F − ε (PB4B§9 boxes at time 250 … 1000, PRX§3.3) [V].
                    const double sm = s0 + (std::max(s, s0 + eps) - s0 - eps) * along / (along - eps);
                    os = 2 * (front - eps) - Pi * diam - sm;
                    oz = 2 * diam;
                    nrm = {0, 0, -1};
                }
            } else {
                const double phi = a / diam;
                const double r = diam - k * phi;
                if (r <= 0) {
                    os = front - eps + 0.70710678; // the spiral's end (measured from F − ε, PB4B§9 / PRX§3.2)
                    oz = diam;
                } else {
                    os = front - r * std::sin(phi);
                    oz = diam - r * std::cos(phi);
                }
                nrm = {std::sin(phi) * dx, std::sin(phi) * dy, std::cos(phi)};
            }
        }
        m.add(vtx(os * dx + c * cx, os * dy + c * cy, oz, u, v, nrm));
    };

    // Band edges.
    std::vector<double> edges;
    edges.push_back(oblique ? s0 : s0 + eps);
    for (int i = 1; i < n; ++i)
        edges.push_back(s0 + eps + (along - eps) * i / n);
    if (oblique) {
        edges.push_back(sc[1]);
        edges.push_back(sc[2]);
    }
    edges.push_back(s1);
    std::sort(edges.begin() + 1, edges.end() - 1);
    const int bands = int(edges.size()) - 1;
    // Mesh rows along the roll axis (oblique): every h from the sheet's lowest c.
    double cmin = 1e300;
    for (const auto &q : cs)
        cmin = std::min(cmin, q[0] * cx + q[1] * cy);
    // Axis angles, Mesh: rows = floor(across / band width) (= floor(tessel · sizey / sizex) at
    // the default, PB4B§9) [V; the original loses one row where the quotient is an integer
    // plus ε at 90° / 180°, float rounding, not reproduced].
    double lo0, hi0;
    clip((s0 + s1) / 2, lo0, hi0);
    const double across = hi0 - lo0;
    const int axisRows = mesh ? std::max(1, int(std::floor(across * n / (along - eps) + 1e-9))) : 1;

    m.builder().reserve(uint32_t(bands * 2 * (axisRows + 1)), uint32_t(3 * bands));
    for (int i = 0; i < bands; ++i) {
        const double sa = edges[size_t(i)], sb = edges[size_t(i + 1)];
        double alo, ahi, blo, bhi;
        clip(sa, alo, ahi);
        clip(sb, blo, bhi);
        const bool aPoint = oblique && i == 0, bPoint = oblique && i == bands - 1;
        if (!mesh || !oblique) {
            const int r = mesh ? axisRows : 1;
            m.beginPrimitive(P::TriangleStrip);
            if (aPoint) {
                emit(sa, (alo + ahi) / 2);
                emit(sb, blo);
                emit(sb, bhi);
            } else if (bPoint) {
                emit(sa, alo);
                emit(sb, (blo + bhi) / 2);
                emit(sa, ahi);
            } else {
                for (int j = 0; j <= r; ++j) {
                    emit(sa, alo + (ahi - alo) * j / r);
                    emit(sb, blo + (bhi - blo) * j / r);
                }
            }
            m.endPrimitive();
            continue;
        }
        // Oblique Mesh: rows c = cmin + j·h strictly inside (lo, hi).
        auto rowsIn = [&](double lo, double hi) {
            std::vector<double> r{lo};
            for (int j = int(std::floor((lo - cmin) / h)) + 1; cmin + j * h < hi - 1e-9 * scale; ++j)
                if (cmin + j * h > lo + 1e-9 * scale)
                    r.push_back(cmin + j * h);
            r.push_back(hi);
            return r;
        };
        if (aPoint) {
            m.beginPrimitive(P::TriangleFan);
            emit(sa, (alo + ahi) / 2);
            for (double c : rowsIn(blo, bhi))
                emit(sb, c);
            m.endPrimitive();
            continue;
        }
        if (bPoint) {
            m.beginPrimitive(P::TriangleFan);
            emit(sb, (blo + bhi) / 2);
            const std::vector<double> r = rowsIn(alo, ahi);
            for (auto it = r.rbegin(); it != r.rend(); ++it)
                emit(sa, *it);
            m.endPrimitive();
            continue;
        }
        const double ilo = std::max(alo, blo), ihi = std::max(ilo, std::min(ahi, bhi));
        m.beginPrimitive(P::TriangleStrip);
        for (double c : rowsIn(ilo, ihi)) {
            emit(sa, c);
            emit(sb, c);
        }
        m.endPrimitive();
        // The pieces where the band meets the oblique sheet edges (counter-clockwise).
        m.beginPrimitive(P::Triangles);
        if (alo <= blo) {
            emit(sa, alo);
            emit(sb, blo);
            emit(sa, blo);
        } else {
            emit(sb, blo);
            emit(sb, alo);
            emit(sa, alo);
        }
        m.endPrimitive();
        m.beginPrimitive(P::Triangles);
        if (ahi >= bhi) {
            emit(sa, bhi);
            emit(sb, bhi);
            emit(sa, ahi);
        } else {
            emit(sa, ahi);
            emit(sb, ahi);
            emit(sb, bhi);
        }
        m.endPrimitive();
    }
    if (time > 0 && !wipe && spiral > 0)
        m.note = "Roll: the helix (spiral > 0) is approximate (PRX RX-Q4)";
}

} // namespace

class RollGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Roll.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Roll::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        roll(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.roll", OBC_VERSION(1, 0, 0), "Roll geometry (a sheet rolled up or wiped along a direction)", RollGeometry)
