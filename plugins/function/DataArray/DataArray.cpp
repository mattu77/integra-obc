// The DataArray reader (specs/plugins/datapool.md PDP§4) [D]: creates / sizes the child objects
// of an array of a `.dp` structure type and distributes `Arr[i]/F` data to them. OBC reads no
// `.dp` configuration files (the engine itself answered "OBJECT TYPES NOT DEFINED") and has no
// tree-edit API for the creation (SK-Q14), so the module subscribes and reports the instance
// as approximate; the stored children stay as they are.
#include "DataArrayParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataArray;

namespace {

class DataArray : public Reader<DataArray>
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataArray.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataArray::params(); }

    void apply(obc::Context &ctx, std::string_view)
    {
        ctx.approximate("DataArray: .dp structure types and child creation are not available (SK-Q14)");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataarray", OBC_VERSION(1, 0, 0), "DataArray (child objects of a .dp array type)", DataArray)
