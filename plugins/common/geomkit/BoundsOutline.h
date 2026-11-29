// The scroll-region outline of the ticker geometries (Scroller, TrioScroll; PB2G§3, §4): four
// 1-unit bars around a width × height region centred on the origin [V boxes].
#pragma once

#include "GeomKit.h"

namespace obc::geomkit {

inline void boundsOutline(MeshOut &m, double w, double h)
{
    const double x0 = -w / 2, x1 = w / 2, y0 = -h / 2, y1 = h / 2;
    auto bar = [&m](double l, double b, double r, double t) {
        m.beginPrimitive(P::TriangleStrip);
        m.add(vtx(l, b, 0, 0, 0));
        m.add(vtx(r, b, 0, 1, 0));
        m.add(vtx(l, t, 0, 0, 1));
        m.add(vtx(r, t, 0, 1, 1));
        m.endPrimitive();
    };
    bar(x0 - 1, y1, x1 + 1, y1 + 1); // top (with the corners)
    bar(x0 - 1, y0 - 1, x1 + 1, y0); // bottom
    bar(x0 - 1, y0, x0, y1);         // left
    bar(x1, y0, x1 + 1, y1);         // right
}

} // namespace obc::geomkit
