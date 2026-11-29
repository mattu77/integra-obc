// The Graph writes of DataGraph / DataGraphPoint (specs/plugins/b4n.md PB4N§7, §8): the target Graph
// geometry, the reader map m(v) = posMin + (v − dataMin)/(dataMax − dataMin)·(posMax − posMin) with the
// optional clamp to [posMin, posMax] (an inverted range too) [V], and the point writes.
#pragma once

#include <DataKit.h>
#include <VdtKit.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace obc::graphwrite {

struct Map {
    double dmin = 0, dmax = 100, pmin = 0, pmax = 100;
    bool clamp = false;
    double operator()(double v) const
    {
        double r = dmax != dmin ? pmin + (v - dmin) / (dmax - dmin) * (pmax - pmin) : pmin;
        if (clamp)
            r = std::clamp(r, std::min(pmin, pmax), std::max(pmin, pmax));
        return r;
    }
};

// n carries a Graph geometry.
inline bool isGraph(const obc::Context &ctx, OBCNode n)
{
    if (!n.h)
        return false;
    const OBCGeometryInfo g = ctx.geometryInfo(n);
    return g.source == OBC_GEOMETRY_PLUGIN && std::string_view(g.plugin_name.ptr ? g.plugin_name.ptr : "", g.plugin_name.len) == "Graph";
}

// The space-separated items of a field value, each its leading number (atof: `5,6,7` → 5, `[1` → 0) [V].
inline std::vector<double> items(std::string_view value)
{
    std::vector<double> out;
    for (const std::string &w : obc::datakit::split(value, " ")) {
        const std::string t = obc::datakit::trim(w);
        if (!t.empty())
            out.push_back(obc::datakit::leadingNumber(t));
    }
    return out;
}

// Graph X<k> / Y<k> (k < 50, the Graph's points [D]).
inline void point(const obc::Context &ctx, OBCNode graph, char axis, size_t k, double v)
{
    if (k >= 50)
        return;
    obc::vdt::write(ctx, obc::vdt::targetOf(ctx, graph), std::string("GEOM*") + axis + std::to_string(k), obc::vdt::num(v));
}

} // namespace obc::graphwrite
