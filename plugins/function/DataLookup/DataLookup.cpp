// DataLookup (specs/plugins/b4i.md PB4I§10) [D only]: a lookup in DataPool objects of `.dp` object
// types, which OBC does not define yet (PDP DataArray, "OBJECT TYPES NOT DEFINED"). The parameters
// behave as measured (sweep [V]); a notification is reported as an approximation and changes
// nothing (PB4I-Q8).
#include "DataLookupParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataLookup;

namespace {

class DataLookup : public FieldReader<DataLookup>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataLookup.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataLookup::params(); }

    void apply(obc::Context &ctx, std::string_view)
    {
        ctx.approximate("DataLookup: DataPool object types (.dp) are not defined in OBC; the lookup does nothing (PB4I-Q8)");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datalookup", OBC_VERSION(1, 0, 0), "DataLookup (a lookup in DataPool objects)", DataLookup)
