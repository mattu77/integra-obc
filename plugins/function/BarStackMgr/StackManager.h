// The common behaviour of the three stack managers (specs/plugins/b4n.md PB4N§2): AreaStackMgr,
// BarStackMgr, LineStackMgr. The children are the direct child containers carrying the managed chart
// geometry (tree order, the last is the bottom); the stacking itself is drawn by the charts
// (ChartKit stackOf: each chart reads its siblings). The manager writes [V]:
// - INITIALIZE: every manager parameter into every child (child values overwritten), DataXDetectLimits
//   0 among them (the chart's initial value is 1);
// - a manager parameter SET: that one parameter into every child at once (without INITIALIZE);
// - the name map of the Bar manager: DataYFit → DataFit, DataYScale → DataScale, DataYOffset →
//   DataOffset, DataYStop → DataStop; Area / Line keep the DataY* names;
// - Bar / Line children always get ConstSpeed 1 (also without INITIALIZE; a child's 0 is reset);
// - Y auto-scale (DataYFit 1 + DataYAutoScale 1 + DataYStop S): every child DataFit 1, DataStop S,
//   DataScale = S / (the maximum cumulative stack value); the child's own AutoScale stays 0;
// - StackGap g: child i at (x_b, y_b + (n − 1 − i)·g, z_b), (x_b, y_b, z_b) = the bottom child's
//   position: at the StackGap SET (live) and kept by the render (a moved upper child is put back).
// DataXScale reads back 1 for any value below 1 [V]. The value / node animations need frames (PB4N-Q10):
// not run. OBC also writes the forced ConstSpeed, the auto-scale and the gap positions at load.
#pragma once

#include <ChartKit.h>
#include <DataKit.h>
#include <VdtKit.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace obc::stackmgr {

struct Kind {
    const char *manager;   // the manager class
    const char *chart;     // the managed chart geometry
    bool barNames;         // the BarStackMgr name map
    bool forceConstSpeed;  // Bar / Line children: ConstSpeed 1
    const char *yValues;   // the chart's data parameter (Data / DataY)
};

// The manager parameter name → the child's ("" when not written).
inline std::string childName(const Kind &k, std::string_view name)
{
    if (name == "INITIALIZE" || name == "StackGap" || name == "AnimationProgress" || name == "DataYAutoScale" || name == "info")
        return {};
    if (k.barNames) {
        if (name == "DataYFit")
            return "DataFit";
        if (name == "DataYScale")
            return "DataScale";
        if (name == "DataYOffset")
            return "DataOffset";
        if (name == "DataYStop")
            return "DataStop";
    }
    return std::string(name);
}

class Manager
{
public:
    Manager(const Kind &k, const obc::ParamList &params) : m_kind(k)
    {
        for (uint32_t i = 0; i < params.size(); ++i)
            m_names.emplace_back(obc::view(params.data()[i].name));
    }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        maintain(ctx, true);
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (name(ctx, index) != "INITIALIZE")
            return;
        const obc::Params p = ctx.params();
        for (uint32_t i = 0; i < p.count(); ++i)
            propagate(ctx, i);
        maintain(ctx, true);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || m_writing)
            return;
        const obc::Params p = ctx.params();
        const std::string n = name(ctx, index);
        if (n == "DataXScale" && p.f(index) < 1) { // any value below 1 reads back 1 [V]
            selfSet(ctx, index, 1);
            return;
        }
        if (n != "StackGap")
            propagate(ctx, index);
        maintain(ctx, n == "StackGap" || n == "DataYFit" || n == "DataYAutoScale" || n == "DataYStop");
    }
    // The render keeps the gap positions and the forced ConstSpeed (render writer).
    void execute(obc::Context &ctx) { maintain(ctx, false); }

private:
    std::string name(const obc::Context &, uint32_t index) const { return index < m_names.size() ? m_names[index] : std::string(); }

    std::vector<OBCNode> children(const obc::Context &ctx) const
    {
        std::vector<OBCNode> out;
        const OBCNode self = ctx.self();
        if (!self.h)
            return out;
        const uint32_t n = ctx.childCount(self);
        for (uint32_t i = 0; i < n; ++i) {
            const OBCNode k = ctx.child(self, i);
            const OBCGeometryInfo g = ctx.geometryInfo(k);
            if (g.source == OBC_GEOMETRY_PLUGIN && std::string_view(g.plugin_name.ptr ? g.plugin_name.ptr : "", g.plugin_name.len) == m_kind.chart)
                out.push_back(k);
        }
        return out;
    }
    // A child parameter, written when it differs.
    static void setChild(const obc::Context &ctx, OBCNode k, const std::string &param, double v)
    {
        const OBCGeometryInfo g = ctx.geometryInfo(k);
        const int32_t i = ctx.paramIndex(g.cls, param);
        if (i < 0)
            return;
        const obc::Params q = ctx.geometryParams(k);
        if (q.valid() && uint32_t(i) < q.count() && q.f(uint32_t(i)) == v)
            return;
        obc::vdt::write(ctx, obc::vdt::targetOf(ctx, k), "GEOM*" + param, obc::vdt::num(v));
    }
    void propagate(const obc::Context &ctx, uint32_t index) const
    {
        const std::string child = childName(m_kind, name(ctx, index));
        if (child.empty())
            return;
        const double v = ctx.params().f(index);
        for (const OBCNode k : children(ctx))
            setChild(ctx, k, child, v);
    }
    void selfSet(obc::Context &ctx, uint32_t index, double v)
    {
        m_writing = true;
        const std::string_view where = ctx.instanceLocation(ctx.instance());
        if (where.empty() || !obc::datakit::executeCommand(ctx, std::string(where) + "*" + name(ctx, index) + " SET " + obc::vdt::num(v)))
            ctx.setParam(index, v);
        m_writing = false;
    }
    // The raw values of a child chart.
    std::vector<double> raw(const obc::Context &ctx, OBCNode k) const
    {
        const OBCGeometryInfo g = ctx.geometryInfo(k);
        const obc::Params q = ctx.geometryParams(k);
        const int32_t d = ctx.paramIndex(g.cls, m_kind.yValues), dl = ctx.paramIndex(g.cls, "DataDelim"), nf = ctx.paramIndex(g.cls, "NumberFormat"),
                      dp = ctx.paramIndex(g.cls, "DecimalPoint");
        if (!q.valid() || d < 0 || dl < 0 || nf < 0 || dp < 0)
            return {};
        return obc::charts::parseData(q.str(uint32_t(d)), q.str(uint32_t(dl)), q.i(uint32_t(nf)) == 1, q.str(uint32_t(dp)));
    }
    int32_t own(const obc::Context &, const char *param) const
    {
        const std::vector<std::string> &n = m_names;
        const auto it = std::find(n.begin(), n.end(), param);
        return it == n.end() ? -1 : int32_t(it - n.begin());
    }
    // Forced ConstSpeed, auto-scale, gap positions (positions only when `positions`, or as the render
    // keeps them).
    void maintain(const obc::Context &ctx, bool positions) const
    {
        (void)positions;
        const std::vector<OBCNode> kids = children(ctx);
        if (kids.empty())
            return;
        const obc::Params p = ctx.params();
        if (m_kind.forceConstSpeed)
            for (const OBCNode k : kids)
                setChild(ctx, k, "ConstSpeed", 1);
        const int32_t fit = own(ctx, "DataYFit"), autoScale = own(ctx, "DataYAutoScale"), stop = own(ctx, "DataYStop");
        if (fit >= 0 && autoScale >= 0 && stop >= 0 && p.b(uint32_t(fit)) && p.b(uint32_t(autoScale))) {
            std::vector<double> sum;
            for (const OBCNode k : kids) {
                const std::vector<double> v = raw(ctx, k);
                if (sum.size() < v.size())
                    sum.resize(v.size(), 0.0);
                for (size_t j = 0; j < v.size(); ++j)
                    sum[j] += v[j];
            }
            double top = 0;
            for (double s : sum)
                top = std::max(top, s);
            const double S = p.f(uint32_t(stop));
            const std::string fitName = m_kind.barNames ? "DataFit" : "DataYFit", stopName = m_kind.barNames ? "DataStop" : "DataYStop",
                              scaleName = m_kind.barNames ? "DataScale" : "DataYScale";
            for (const OBCNode k : kids) {
                setChild(ctx, k, fitName, 1);
                setChild(ctx, k, stopName, S);
                if (top > 0)
                    setChild(ctx, k, scaleName, double(float(S / top)));
            }
        }
        const int32_t gap = own(ctx, "StackGap");
        if (gap < 0)
            return;
        const double g = p.f(uint32_t(gap));
        const OBCVec3 b = ctx.position(kids.back());
        for (size_t i = 0; i + 1 < kids.size(); ++i) {
            const OBCVec3 want{b.x, b.y + double(kids.size() - 1 - i) * g, b.z};
            const OBCVec3 is = ctx.position(kids[i]);
            if (is.x == want.x && is.y == want.y && is.z == want.z)
                continue;
            const std::string v = obc::vdt::num(want.x) + " " + obc::vdt::num(want.y) + " " + obc::vdt::num(want.z);
            obc::vdt::write(ctx, obc::vdt::targetOf(ctx, kids[i]), "TRANSFORMATION*POSITION", v);
        }
    }

    Kind m_kind;
    std::vector<std::string> m_names;
    bool m_loaded = false;
    bool m_writing = false;
};

} // namespace obc::stackmgr
