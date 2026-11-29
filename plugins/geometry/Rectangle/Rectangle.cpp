// The Rectangle geometry plugin (specs/render/geometry-plugins.md RP§2), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "RectangleParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Rectangle;

namespace {

void rectangle(const Values &p, MeshOut &m)
{
    double w = p.number(P_width), h = p.number(P_height);
    const int tess = std::max(1, int(p.number(P_Tesselation)));
    const double bevel = std::max(0.0, p.number(P_bevel));
    const int corners = std::max(1, int(p.number(P_corners)));
    const int mode = int(p.number(P_Mode));
    m.reverseWinding = planarMirrored(mode);
    const bool colours = p.flag(P_use_vertexcolors);
    const auto ul = p.color(P_upperleft), ll = p.color(P_lowerleft);
    const auto ur = p.color(P_upperright), lr = p.color(P_lowerright);
    w = std::max(w, 2 * bevel); // the guide: the size grows to 2·bevel
    h = std::max(h, 2 * bevel);

    m.vertexColors = colours;
    auto putv = [&](double x, double y) {
        const double u = x / w + 0.5, v = y / h + 0.5;
        OBCVertex vx = planar(x, y, u, v, mode);
        if (colours) { // bilinear between the corner colours (Gouraud) [I]
            for (int c = 0; c < 4; ++c) {
                const double bottom = ll[size_t(c)] * (1 - u) + lr[size_t(c)] * u;
                const double top = ul[size_t(c)] * (1 - u) + ur[size_t(c)] * u;
                (&vx.r)[c] = float(bottom * (1 - v) + top * v);
            }
        }
        m.add(vx);
    };
    if (bevel <= 0) {
        // t strips of 2(t+1) vertices; the cell diagonal runs bottom-left → top-right.
        for (int j = 0; j < tess; ++j) {
            const double y0 = -h / 2 + h * j / tess, y1 = -h / 2 + h * (j + 1) / tess;
            m.beginPrimitive(P::TriangleStrip);
            for (int i = 0; i <= tess; ++i) {
                const double x = -w / 2 + w * i / tess;
                putv(x, y1);
                putv(x, y0);
            }
            m.endPrimitive();
        }
        return;
    }
    const double ix = w / 2 - bevel, iy = h / 2 - bevel;
    auto quad = [&](double x0, double y0, double x1, double y1) {
        m.beginPrimitive(P::TriangleStrip);
        putv(x0, y1);
        putv(x0, y0);
        putv(x1, y1);
        putv(x1, y0);
        m.endPrimitive();
    };
    quad(-ix, -iy, ix, iy);  // centre
    quad(-ix, iy, ix, h / 2); // top
    quad(-ix, -h / 2, ix, -iy);
    quad(-w / 2, -iy, -ix, iy);
    quad(ix, -iy, w / 2, iy);
    const double sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
    for (int c = 0; c < 4; ++c) {
        const double cx = sx[c] * ix, cy = sy[c] * iy;
        m.beginPrimitive(P::TriangleFan);
        putv(cx, cy);
        for (int k = 0; k <= corners; ++k) {
            const double a = radians(90.0 * c + 90.0 * k / corners);
            putv(cx + bevel * std::cos(a), cy + bevel * std::sin(a));
        }
        m.endPrimitive();
    }
}

} // namespace

class RectangleGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Rectangle.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Rectangle::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        rectangle(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.rectangle", OBC_VERSION(1, 0, 0), "Rectangle geometry (tessellated, bevelled, vertex colours)", RectangleGeometry)
