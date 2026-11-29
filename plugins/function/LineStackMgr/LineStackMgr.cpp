// LineStackMgr (specs/plugins/b4n.md PB4N§2): the stack manager of the LineChart children of its container;
// the common behaviour (parameter propagation, name map, forced values, Y auto-scale, StackGap
// positions) in StackManager.h, the stacked drawing and the cumulative DataMin / DataMax in the chart
// (LineChart, ChartKit stackOf). Value / node animations are not run (per frame, PB4N-Q10).
#include "LineStackMgrParams.h"
#include "../BarStackMgr/StackManager.h"

using namespace obc::plugins::LineStackMgr;

namespace {

const obc::stackmgr::Kind kKind{"LineStackMgr", "LineChart", false, true, "DataY"};

class LineStackMgr : public obc::stackmgr::Manager
{
public:
    LineStackMgr() : Manager(kKind, obc::plugins::LineStackMgr::params()) {}
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/LineStackMgr.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::LineStackMgr::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.linestackmgr", OBC_VERSION(1, 0, 0), "Line Stack manager (stacked line charts)", LineStackMgr)
