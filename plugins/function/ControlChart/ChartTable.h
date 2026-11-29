// The table behind a ControlChart field (specs/plugins/b4n.md PB4N§14), shared by the ControlChart
// plugin (its written counts) and ControlObject (the LIST line, the table GET / SET). The target is
// the ControlChart's own container: its BarValues / PieValues function (BarValues wins over a chart
// geometry) or its chart geometry (BarChart, LineChart, AreaChart, PieChart, ScatterChart, StockChart,
// Graph); none → an empty list [V]. Columns: Bar / Area / Pie `Y`; Line / Area with SpecifyXValues
// `X`, `Y`; Scatter `X`, `Y`, `Z`; Stock `Open`, `Close`, `High`, `Low`; Graph `X`, `Y`; BarValues /
// PieValues `Value` [V]. Rows: the parsed data (the longest column, missing items 0), Graph 50,
// BarValues NumBars, PieValues 20; the maximum row count 65536 for a chart geometry, 50 Graph, 25
// BarValues, 20 PieValues, 0 none [V]. A chart with SharedMem other than Inactive: no columns and an
// empty table GET (the guide: use Inactive), the row count still the data's [V].
#pragma once

#include <ChartKit.h>
#include <DataKit.h>
#include <VdtKit.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace obc::charttable {

enum class Kind { None, Bar, Line, Area, Pie, Scatter, Stock, Graph, BarValues, PieValues };

struct Table {
    Kind kind = Kind::None;
    OBCNode node{0};
    OBCInstance inst{0}; // the BarValues / PieValues function
    bool shm = false;
    std::vector<std::string> columns; // the schema
    std::vector<std::string> params;  // per column: the chart parameter holding it
    std::vector<std::vector<double>> rows;
    long maxCount = 0;
};

inline Table read(const obc::Context &ctx, OBCNode n)
{
    Table t;
    t.node = n;
    if (!n.h)
        return t;
    for (const char *cls : {"BarValues", "PieValues"}) {
        const OBCInstance i = ctx.functionInstance(n, cls);
        if (!i.h)
            continue;
        const bool bars = std::string_view(cls) == "BarValues";
        t.kind = bars ? Kind::BarValues : Kind::PieValues;
        t.inst = i;
        t.columns = {"Value"};
        t.maxCount = bars ? 25 : 20;
        const obc::Params p = ctx.paramsOf(i);
        const long count = bars ? std::clamp<long>(std::lround(p.f(uint32_t(std::max(0, obc::vdt::paramOf(ctx, i, "NumBars"))))), 0, 25) : 20;
        for (long r = 0; r < count; ++r) {
            const std::string name = bars ? "Bar_Value__" + std::to_string(r + 1) : "value" + std::to_string(r);
            const int32_t k = obc::vdt::paramOf(ctx, i, name.c_str());
            t.rows.push_back({k < 0 || !p.valid() ? 0.0 : p.f(uint32_t(k))});
        }
        return t;
    }
    const OBCGeometryInfo g = ctx.geometryInfo(n);
    if (g.source != OBC_GEOMETRY_PLUGIN)
        return t;
    const std::string_view plugin(g.plugin_name.ptr ? g.plugin_name.ptr : "", g.plugin_name.len);
    const obc::Params p = ctx.geometryParams(n);
    if (!p.valid())
        return t;
    auto idx = [&](const char *name) { return ctx.paramIndex(g.cls, name); };
    auto flag = [&](const char *name) {
        const int32_t k = idx(name);
        return k >= 0 && p.b(uint32_t(k));
    };
    if (plugin == "Graph") {
        t.kind = Kind::Graph;
        t.columns = {"X", "Y"};
        t.maxCount = 50;
        for (int r = 0; r < 50; ++r) {
            const int32_t x = idx(("X" + std::to_string(r)).c_str()), y = idx(("Y" + std::to_string(r)).c_str());
            t.rows.push_back({x < 0 ? 0.0 : p.f(uint32_t(x)), y < 0 ? 0.0 : p.f(uint32_t(y))});
        }
        return t;
    }
    if (plugin == "BarChart") {
        t.kind = Kind::Bar;
        t.columns = {"Y"};
        t.params = {"Data"};
    } else if (plugin == "PieChart") {
        t.kind = Kind::Pie;
        t.columns = {"Y"};
        t.params = {"Data"};
    } else if (plugin == "LineChart" || plugin == "AreaChart") {
        t.kind = plugin == "LineChart" ? Kind::Line : Kind::Area;
        if (flag("SpecifyXValues")) {
            t.columns = {"X", "Y"};
            t.params = {"DataX", "DataY"};
        } else {
            t.columns = {"Y"};
            t.params = {"DataY"};
        }
    } else if (plugin == "ScatterChart") {
        t.kind = Kind::Scatter;
        t.columns = {"X", "Y", "Z"};
        t.params = {"DataX", "DataY", "DataZ"};
    } else if (plugin == "StockChart") {
        t.kind = Kind::Stock;
        t.columns = {"Open", "Close", "High", "Low"};
        t.params = {"DataOpen", "DataClose", "DataHigh", "DataLow"};
    } else {
        return t;
    }
    t.maxCount = 65536;
    const int32_t dl = idx("DataDelim"), nf = idx("NumberFormat"), dp = idx("DecimalPoint");
    std::vector<std::vector<double>> cols;
    size_t n0 = 0;
    for (const std::string &name : t.params) {
        const int32_t k = idx(name.c_str());
        std::vector<double> v;
        if (k >= 0)
            v = obc::charts::parseData(p.str(uint32_t(k)), dl < 0 ? std::string_view(",") : p.str(uint32_t(dl)), nf >= 0 && p.i(uint32_t(nf)) == 1,
                                       dp < 0 ? std::string_view(".") : p.str(uint32_t(dp)));
        n0 = std::max(n0, v.size());
        cols.push_back(std::move(v));
    }
    for (size_t r = 0; r < n0; ++r) {
        std::vector<double> row;
        for (const std::vector<double> &c : cols)
            row.push_back(r < c.size() ? c[r] : 0.0);
        t.rows.push_back(std::move(row));
    }
    // SharedMem other than Inactive: no schema and an empty table; the counts still follow the data [V].
    const int32_t shm = idx("SharedMem");
    if (shm >= 0 && p.i(uint32_t(shm)) != 3) {
        t.shm = true;
        t.columns.clear();
        t.params.clear();
    }
    return t;
}

} // namespace obc::charttable
