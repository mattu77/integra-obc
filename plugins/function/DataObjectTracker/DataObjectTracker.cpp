// DataObjectTracker (specs/plugins/b4k.md PB4K§6): in 19 measured configurations no field was ever
// registered or written [V]; the guide's meaning — `(value + off)·scale` of the tracked container's
// position / rotation / scaling / box / screen position / visibility into `DestField` of the object
// container's DataPool object [D] — needs `.dp` object types (PB4K-Q1, Q2). Stored (the hidden
// FieldName / ValChangeNotify / UseConvTable / ConvTableName included, PB4K§14) and inert.
#include "DataObjectTrackerParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataObjectTracker;

namespace {

class DataObjectTracker
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataObjectTracker.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataObjectTracker::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataobjecttracker", OBC_VERSION(1, 0, 0), "DataObjectTracker (a container property into a .dp object field)", DataObjectTracker)
