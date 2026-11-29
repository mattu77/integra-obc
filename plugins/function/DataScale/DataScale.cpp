// DataScale (specs/plugins/b4j.md PB4J§4): the axis writer of PB4J§3 on TRANSFORMATION*SCALING
// (format axes, repeat-last, the doubled axes outside a partial format on incremental) with the
// results clamped to ≥ 0 by the plugin [V]; dataMin/Max → matMin/Max in single precision.
#include "DataScaleParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataScale;

namespace {

class DataScale : public FieldReader<DataScale>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false; // [I] incremental: a parameter change must not add again

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataScale.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataScale::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const AxisRange r{p.f(P_dataMin), p.f(P_dataMax), p.f(P_matMin), p.f(P_matMax)};
        const AxisRange ranges[3] = {r, r, r};
        writeAxes(ctx, target(ctx, P_IsOther), AxisKind::Scale, value, p.i(P_Format), p.b(P_incremental), ranges, p.b(P_clamp));
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datascale", OBC_VERSION(1, 0, 0), "DataScale (a data field into the scaling)", DataScale)
