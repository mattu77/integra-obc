// The Fade_Rectangle geometry plugin (specs/render/geometry-plugins.md RP§5), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "Fade_RectangleParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Fade_Rectangle;

namespace {

void fadeRectangle(const Values &p, MeshOut &m)
{
    const double w = p.number(P_width), h = p.number(P_height);
    const bool single = int(p.number(P_blend_select)) == 1;
    const double blend = p.number(P_blend);
    const double bx = std::clamp(single ? p.number(P_blend_x) : blend, 0.0, w / 2);
    const double by = std::clamp(single ? p.number(P_blend_y) : blend, 0.0, h / 2);
    const double factor = p.number(P_factor);
    const auto colour = p.color(P_color);
    const int mode = int(p.number(P_Mode));
    m.reverseWinding = planarMirrored(mode);
    // Ramp over x = d/blend (R-P2) [I]: 1 − (1 − x)² fits factor ≤ 5 (RP§5);
    // factor 100 fits (1 − e^(−4.5x)) / (1 − e^(−4.5)); factors in between blend
    // the two curves linearly.
    const double steep = std::clamp((factor - 5) / 95.0, 0.0, 1.0);
    auto ramp = [steep](double d, double b) {
        if (b <= 0)
            return 1.0;
        const double x = std::clamp(d / b, 0.0, 1.0);
        const double quadratic = 1.0 - (1.0 - x) * (1.0 - x);
        const double exponential = (1.0 - std::exp(-4.5 * x)) / (1.0 - std::exp(-4.5));
        return quadratic * (1.0 - steep) + exponential * steep;
    };
    // A 23 × 23 grid: 10 cells per fading border, 3 in the middle; every row
    // is three strips (left border, middle, right border): 69 strips, 1196
    // vertices (RP§5, the counts of every probe).
    constexpr int Border = 10, Middle = 3;
    auto axis = [](double size, double b) {
        std::vector<double> v;
        for (int i = 0; i <= Border; ++i)
            v.push_back(-size / 2 + b * i / Border);
        for (int i = 1; i <= Middle; ++i)
            v.push_back(-size / 2 + b + (size - 2 * b) * i / Middle);
        for (int i = 1; i <= Border; ++i)
            v.push_back(size / 2 - b + b * i / Border);
        return v;
    };
    const std::vector<double> xs = axis(w, bx), ys = axis(h, by);
    m.vertexColors = false;
    auto putv = [&](double x, double y) {
        OBCVertex v = planar(x, y, x / w + 0.5, y / h + 0.5, mode);
        const double a = ramp(std::min(x + w / 2, w / 2 - x), bx) * ramp(std::min(y + h / 2, h / 2 - y), by);
        v.r = colour[0];
        v.g = colour[1];
        v.b = colour[2];
        v.a = float(colour[3] + (1.0 - colour[3]) * a);
        m.add(v);
    };
    const int ranges[3][2] = {{0, Border}, {Border, Border + Middle}, {Border + Middle, 2 * Border + Middle}};
    for (size_t j = 0; j + 1 < ys.size(); ++j)
        for (const auto &r : ranges) {
            m.beginPrimitive(P::TriangleStrip);
            for (int i = r[0]; i <= r[1]; ++i) {
                putv(xs[size_t(i)], ys[j + 1]);
                putv(xs[size_t(i)], ys[j]);
            }
            m.endPrimitive();
        }
}

} // namespace

class Fade_RectangleGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Fade_Rectangle.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Fade_Rectangle::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        fadeRectangle(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.fade_rectangle", OBC_VERSION(1, 0, 0), "Fade Rectangle geometry (a rectangle with fading borders)", Fade_RectangleGeometry)
