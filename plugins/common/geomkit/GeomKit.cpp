#include "GeomKit.h"

namespace obc::geomkit {

std::vector<Pt> clipPolygon(const std::vector<Pt> &poly, double l, double r, double b, double t)
{
    std::vector<Pt> out = poly;
    auto clip = [&out](auto inside, auto intersect) {
        std::vector<Pt> in = out;
        out.clear();
        for (size_t i = 0; i < in.size(); ++i) {
            const Pt cur = in[i], prev = in[(i + in.size() - 1) % in.size()];
            const bool ci = inside(cur), pi = inside(prev);
            if (ci) {
                if (!pi)
                    out.push_back(intersect(prev, cur));
                out.push_back(cur);
            } else if (pi) {
                out.push_back(intersect(prev, cur));
            }
        }
    };
    auto lerpX = [](double x) {
        return [x](Pt a, Pt c) { const double f = (x - a.x) / (c.x - a.x); return Pt{x, a.y + (c.y - a.y) * f}; };
    };
    auto lerpY = [](double y) {
        return [y](Pt a, Pt c) { const double f = (y - a.y) / (c.y - a.y); return Pt{a.x + (c.x - a.x) * f, y}; };
    };
    clip([l](Pt p) { return p.x >= l; }, lerpX(l));
    clip([r](Pt p) { return p.x <= r; }, lerpX(r));
    clip([b](Pt p) { return p.y >= b; }, lerpY(b));
    clip([t](Pt p) { return p.y <= t; }, lerpY(t));
    return out;
}

} // namespace obc::geomkit
