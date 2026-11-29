// ControlChart (specs/plugins/b4n.md PB4N§14): a list field of the ControlObject template table for the
// chart / BarValues / PieValues of its own container (ChartTable.h). The LIST line, the table GET and
// SET are ControlObject's. The plugin writes its counts from the target [V]: exposed_count = the current
// rows (kept while custom_exposed_count is 1), min_count 0 / max_count = the target's maximum (65536
// chart, 50 Graph, 25 BarValues, 20 PieValues, 0 none; kept while custom_min_count / custom_max_count
// is 1) — at every parameter change and at `refresh` (which ControlObject presses after a table SET).
// Custom axes (custom_axes + axes_identifiers) are applied by the engine only at (re)registration
// (the live LIST keeps `Y`, a reloaded scene shows them, PB4N§14 [V]): OBC's LIST keeps the target's
// columns (the reload case is not reproduced).
#include "ControlChartParams.h"
#include "ChartTable.h"

#include <string>

using namespace obc::plugins::ControlChart;

namespace {

class ControlChart
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlChart.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlChart::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t)
    {
        if (m_loaded && !m_writing)
            counts(ctx);
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_refresh)
            counts(ctx);
    }

private:
    void counts(obc::Context &ctx)
    {
        const obc::charttable::Table t = obc::charttable::read(ctx, ctx.self());
        const obc::Params p = ctx.params();
        m_writing = true;
        if (!p.b(P_custom_exposed_count))
            write(ctx, P_exposed_count, "exposed_count", double(t.rows.size()));
        if (!p.b(P_custom_min_count))
            write(ctx, P_min_count, "min_count", 0);
        if (!p.b(P_custom_max_count))
            write(ctx, P_max_count, "max_count", double(t.maxCount));
        m_writing = false;
    }
    static void write(obc::Context &ctx, uint32_t index, const char *name, double v)
    {
        if (ctx.params().f(index) == v)
            return;
        const std::string_view where = ctx.instanceLocation(ctx.instance());
        if (where.empty() || !obc::datakit::executeCommand(ctx, std::string(where) + "*" + name + " SET " + obc::vdt::num(v)))
            ctx.setParam(index, v);
    }
    bool m_loaded = false;
    bool m_writing = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlchart", OBC_VERSION(1, 0, 0), "ControlChart (a template list field for a chart)", ControlChart)
