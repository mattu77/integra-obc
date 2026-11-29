#include "RibbonCurve.h"

#include <algorithm>
#include <cmath>

namespace obc::ribbon {

std::vector<RibbonPoint> pointsFromParams(const RibbonSource &p)
{
    const RibbonIndices &ix = *p.indices;
    const double count = p.countOverride >= 0 ? double(p.countOverride) : p.number(ix.nofControlPoints, 6);
    const int n = std::clamp(int(std::lround(count)), 2, MaxPoints);
    std::vector<RibbonPoint> pts;
    for (int i = 1; i <= n; ++i) {
        RibbonPoint q;
        // Defaults of the descriptor: x = −250 + 100·(i − 1), y = 0, w = 50 [D].
        q.x = p.number(ix.x[size_t(i - 1)], -250 + 100.0 * (i - 1));
        q.y = p.number(ix.y[size_t(i - 1)], 0);
        q.w = p.number(ix.w[size_t(i - 1)], 50);
        pts.push_back(q);
    }
    return pts;
}

RibbonCurve curveFromParams(const RibbonSource &p)
{
    const RibbonIndices &ix = *p.indices;
    const bool closed = p.closedOverride >= 0 ? p.closedOverride != 0 : p.number(ix.periodic, 0) != 0;
    return RibbonCurve(pointsFromParams(p), closed, p.number(ix.constantWidth, 1) != 0,
                       std::clamp(int(std::lround(p.number(ix.nofPolygons, 6))), 1, 100));
}

} // namespace obc::ribbon
