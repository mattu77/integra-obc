// BarStackMgr (specs/plugins/b4n.md PB4N§2): the stack manager of the BarChart children of its container;
// the common behaviour (parameter propagation, name map, forced values, Y auto-scale, StackGap
// positions) in StackManager.h, the stacked drawing and the cumulative DataMin / DataMax in the chart
// (BarChart, ChartKit stackOf). Value / node animations are not run (per frame, PB4N-Q10).
#include "BarStackMgrParams.h"
#include "StackManager.h"

using namespace obc::plugins::BarStackMgr;

namespace {

const obc::stackmgr::Kind kKind{"BarStackMgr", "BarChart", true, true, "Data"};

class BarStackMgr : public obc::stackmgr::Manager
{
public:
    BarStackMgr() : Manager(kKind, obc::plugins::BarStackMgr::params()) {}
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/BarStackMgr.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::BarStackMgr::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.barstackmgr", OBC_VERSION(1, 0, 0), "Bar Stack manager (stacked bar charts)", BarStackMgr)
