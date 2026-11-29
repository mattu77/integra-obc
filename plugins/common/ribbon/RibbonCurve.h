// The 2DRibbon curve read from a 2DRibbon parameter block (specs/plugins/
// 2dribbon.md, cited PRB§n), shared by the geometry plugin and 2DFollow
// (moved from the renderer, SKM§2.2). The curve itself is RibbonMath.h.
#pragma once

#include "RibbonMath.h"

#include <GeomKit.h>

#include <array>
#include <cstdint>
#include <vector>

namespace obc::ribbon {

// Where the 2DRibbon parameters are in a parameter block (−1: not declared,
// the descriptor default is used, as the earlier name-keyed reads did).
struct RibbonIndices {
    int nofControlPoints = -1, periodic = -1, constantWidth = -1, nofPolygons = -1;
    std::array<int, MaxPoints> x{}, y{}, w{};
    RibbonIndices()
    {
        x.fill(-1);
        y.fill(-1);
        w.fill(-1);
    }
};

struct RibbonSource {
    const OBCParamBlock *block = nullptr;
    const RibbonIndices *indices = nullptr;
    int countOverride = -1; // a point count to use instead of nofControlPoints
    int closedOverride = -1; // 0 / 1 instead of periodic

    double number(int index, double fallback) const
    {
        return index >= 0 && block && uint32_t(index) < block->count ? block->values[index].f : fallback;
    }
};

// The control points 1 … n of a parameter block.
std::vector<RibbonPoint> pointsFromParams(const RibbonSource &p);
// The curve of 2DRibbon parameters (nofControlPoints, controlPointX/Y/W_i, periodic,
// constantWidth, nofPolygons).
RibbonCurve curveFromParams(const RibbonSource &p);

} // namespace obc::ribbon
