// The Wave geometry plugin (specs/plugins/b4b.md PB4B§8): a flat grid in xy centred on the
// origin, x ±sizex/2, y ±sizey/2; d = √(sizex² + sizey²), cols = floor(tessel·sizex/d), rows
// = floor(tessel·sizey/d), one strip per row of 2·(cols + 1) vertices [V].
// Heights [V 2026-11-25, sampled with a 2 × 2 patch moved over the wave]: with the distance
// d from the reference point (Circular) or from the line through it (Linear: |dx·sin(angle)
// + dy·cos(angle)|, the wave runs both ways), dx / dy stretched by strx / stry (%):
//  - wave mode (`dis` 0): z = amp · sin((time + offs/10 + 2.25 − d) / len) — `len` is the
//    wavelength / 2π, and `time` moves the wave outwards by one unit per unit of time;
//  - envelope mode (`dis` 1, the default): a wave packet that starts at the reference point
//    at time 0 and travels outwards: s = time − offs/10 − d, z = amp · sin(s / len) ·
//    e(s) / 100 for 0 ≤ s ≤ the envelope's last x, else 0; e = the upper envelope `eg1`
//    ("x y x y …" break points over s) where the sine is positive, the lower `eg2` where it
//    is negative. Flat at time 0, flat again when the packet has left the grid.
// Damping scales by the distance, u = d / dampv (0 from u = 1 on): Linear 1 − u, Log1
// 1 − ln(1 + 8u)/ln 9, Log2 ln(1 + 8(1 − u))/ln 9. `inv` negates. `res` is a derived
// read-only table of the packet (recomputed on load and on every change that moves it,
// never trusted from the file). `veg` (view data) crashed the original: a no-op flag here
// [I]. Buttons: `reset` puts time back to 0; `init` and `debug` do nothing.
#include "WaveParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Wave;

namespace {

std::vector<double> numbers(std::string_view s) { return numberList(s); }

// The envelope value (y, in % of the amplitude) at s; 0 past the last break point, a straight
// line from (0, 0) before the first.
double envelope(const std::vector<double> &pts, double x)
{
    const size_t n = pts.size() / 2;
    if (n == 0 || x < 0)
        return 0;
    if (x < pts[0])
        return pts[1] * x / std::max(pts[0], 1e-9);
    for (size_t i = 0; i + 1 < n; ++i) {
        const double x0 = pts[2 * i], x1 = pts[2 * i + 2];
        if (x <= x1)
            return x1 > x0 ? pts[2 * i + 1] + (pts[2 * i + 3] - pts[2 * i + 1]) * (x - x0) / (x1 - x0) : pts[2 * i + 3];
    }
    return n == 1 && x <= pts[0] ? pts[1] : 0;
}

double lastX(const std::vector<double> &pts) { return pts.size() >= 2 ? pts[pts.size() - 2 - (pts.size() & 1)] : 0; }

// The packet's height at s (the distance behind its front), in units of the amplitude.
double packet(const std::vector<double> &eg1, const std::vector<double> &eg2, double s, double len)
{
    // The tail ends one unit past the last break point, with its value [V].
    const double end = std::max(lastX(eg1), lastX(eg2));
    if (s < 0 || s > end + 1)
        return 0;
    const double w = std::sin(s / len);
    return w >= 0 ? w * envelope(eg1, std::min(s, lastX(eg1))) / 100 : -w * envelope(eg2, std::min(s, lastX(eg2))) / 100;
}

// `res`: 200 samples of the packet from its tail to its front, "s z" pairs with one decimal,
// z cut (not rounded) [V: the original's table for the defaults, within its own 1-unit steps].
std::string resultTable(std::string_view eg1Text, std::string_view eg2Text, double amp, double len)
{
    const std::vector<double> eg1 = numbers(eg1Text), eg2 = numbers(eg2Text);
    const double xMax = std::max(lastX(eg1), lastX(eg2));
    if (eg1.size() < 2 || xMax <= 0)
        return {};
    std::string out;
    const int n = 200;
    for (int i = n - 1; i >= 0; --i) {
        const double s = (xMax + 1) * i / n;
        const double z = amp * packet(eg1, eg2, std::min(std::ceil(s - 1e-9) + 1, xMax), len);
        out += " " + numberText(s, 1) + " " + numberText(std::trunc(z * 10) / 10, 1);
    }
    return out;
}

void wave(const Values &p, const obc::Params &raw, MeshOut &m)
{
    const int sizex = std::clamp(roundInt(p.number(P_sizex)), 1, 2048), sizey = std::clamp(roundInt(p.number(P_sizey)), 1, 2048);
    const double tessel = std::clamp(p.number(P_tessel), 1.0, 100.0);
    const double d = std::hypot(double(sizex), double(sizey));
    const int cols = int(std::floor(tessel * sizex / d + 1e-9)), rows = int(std::floor(tessel * sizey / d + 1e-9));
    if (rows <= 0)
        return;
    const bool linear = roundInt(p.number(P_geom)) == 1;
    const double amp = std::clamp(p.number(P_amp), 0.0, 200.0), len = std::clamp(p.number(P_len), 1.0, 100.0);
    const double offs = p.number(P_offs), strx = std::max(0.01, p.number(P_strx)), stry = std::max(0.01, p.number(P_stry));
    const double cx = p.number(P_centx), cy = p.number(P_centy), ang = radians(p.number(P_angle));
    const int damp = std::clamp(roundInt(p.number(P_damp)), 0, 3);
    const double dampv = std::max(1.0, p.number(P_dampv));
    const bool inv = p.flag(P_inv), envelopeMode = p.flag(P_dis);
    const double time = std::max(0.0, p.number(P_time));
    const std::vector<double> eg1 = numbers(raw.str(P_eg1)), eg2 = numbers(raw.str(P_eg2));
    const double sa = std::sin(ang), ca = std::cos(ang), ln9 = std::log(9.0);
    auto height = [&](double x, double y) {
        const double dx = (x - cx) * strx / 100, dy = (y - cy) * stry / 100;
        const double dist = linear ? std::abs(dx * sa + dy * ca) : std::hypot(dx, dy);
        double z = envelopeMode ? amp * packet(eg1, eg2, time - offs / 10 - dist, len) : amp * std::sin((time + offs / 10 + 2.25 - dist) / len);
        if (damp != 0) {
            const double u = dist / dampv;
            if (u >= 1)
                z = 0;
            else if (damp == 1)
                z *= 1 - u;
            else if (damp == 2)
                z *= 1 - std::log(1 + 8 * u) / ln9;
            else
                z *= std::log(1 + 8 * (1 - u)) / ln9;
        }
        return inv ? -z : z;
    };
    // Smooth normals from the slope of the height field (central differences) [I]: without
    // them every vertex faces +z and the lit wave shades like a flat sheet.
    const double eps = std::max(1e-3, 0.25 * std::min(double(sizex) / std::max(cols, 1), double(sizey) / rows));
    auto vertex = [&](double x, double y, double u, double v) {
        Vec3d n{-(height(x + eps, y) - height(x - eps, y)) / (2 * eps), -(height(x, y + eps) - height(x, y - eps)) / (2 * eps), 1};
        const double l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        n = {n.x / l, n.y / l, n.z / l};
        return vtx(x, y, height(x, y), u, v, n);
    };
    m.builder().reserve(uint32_t(2 * rows * (cols + 1)), uint32_t(rows));
    for (int j = 0; j < rows; ++j) {
        m.beginPrimitive(P::TriangleStrip);
        for (int i = 0; i <= cols; ++i) {
            if (cols == 0) {
                // No column fits: the original reports a zero box [V]; two points at the origin.
                m.add(vtx(0, 0, 0, 0, 0));
                m.add(vtx(0, 0, 0, 0, 1));
                continue;
            }
            const double x = -sizex / 2.0 + double(sizex) * i / cols;
            const double y0 = -sizey / 2.0 + double(sizey) * j / rows, y1 = -sizey / 2.0 + double(sizey) * (j + 1) / rows;
            m.add(vertex(x, y1, double(i) / cols, double(j + 1) / rows));
            m.add(vertex(x, y0, double(i) / cols, double(j) / rows));
        }
        m.endPrimitive();
    }
}

} // namespace

class WaveGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Wave.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Wave::params(); }

    void onLoad(obc::Context &ctx) { refreshResult(ctx); }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_eg1 || index == P_eg2 || index == P_amp || index == P_len)
            refreshResult(ctx);
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_reset)
            ctx.setParam(P_time, 0);
    }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        wave(p, params, m);
        m.finish();
        return OBC_OK;
    }

private:
    void refreshResult(obc::Context &ctx)
    {
        if (m_busy)
            return;
        m_busy = true;
        const obc::Params &q = ctx.params();
        const Values v(q);
        const std::string res = resultTable(q.str(P_eg1), q.str(P_eg2), std::clamp(v.number(P_amp), 0.0, 200.0), std::clamp(v.number(P_len), 1.0, 100.0));
        if (ctx.params().str(P_res) != res)
            ctx.setParamText(P_res, res);
        m_busy = false;
    }
    bool m_busy = false;
};

OBC_PLUGIN_MODULE("org.integra.obc.wave", OBC_VERSION(1, 0, 0), "Wave geometry (grid with a wave or envelope height field)", WaveGeometry)
