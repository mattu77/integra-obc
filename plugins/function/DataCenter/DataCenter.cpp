// DataCenter (specs/plugins/b4j.md PB4J§5): the axis writer of PB4J§3 on TRANSFORMATION*CENTER with
// the property = −(mapped value) per format axis (incremental: c −= mapped, the axes outside a partial
// format doubled) [V]; dataMin/Max → centerMin/Max in single precision, negatives allowed.
#include "DataCenterParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataCenter;

namespace {

class DataCenter : public FieldReader<DataCenter>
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
        s.icon = "icons/DataCenter.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataCenter::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const AxisRange r{p.f(P_dataMin), p.f(P_dataMax), p.f(P_centerMin), p.f(P_centerMax)};
        const AxisRange ranges[3] = {r, r, r};
        writeAxes(ctx, target(ctx, P_IsOther), AxisKind::Center, value, p.i(P_Format), p.b(P_incremental), ranges, p.b(P_clamp));
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datacenter", OBC_VERSION(1, 0, 0), "DataCenter (a data field into the center)", DataCenter)
