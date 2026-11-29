// AreaStackMgr (specs/plugins/b4n.md PB4N§2): the stack manager of the AreaChart children of its container;
// the common behaviour (parameter propagation, name map, forced values, Y auto-scale, StackGap
// positions) in StackManager.h, the stacked drawing and the cumulative DataMin / DataMax in the chart
// (AreaChart, ChartKit stackOf). Value / node animations are not run (per frame, PB4N-Q10).
#include "AreaStackMgrParams.h"
#include "../BarStackMgr/StackManager.h"

using namespace obc::plugins::AreaStackMgr;

namespace {

const obc::stackmgr::Kind kKind{"AreaStackMgr", "AreaChart", false, false, "DataY"};

class AreaStackMgr : public obc::stackmgr::Manager
{
public:
    AreaStackMgr() : Manager(kKind, obc::plugins::AreaStackMgr::params()) {}
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/AreaStackMgr.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::AreaStackMgr::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.areastackmgr", OBC_VERSION(1, 0, 0), "Area Stack manager (stacked area charts)", AreaStackMgr)
