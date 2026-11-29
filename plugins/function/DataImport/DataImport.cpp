// DataImport (specs/plugins/b4n.md PB4N§6 [D]): the guide's plugin reads Excel / Access tables through
// ADO (`File`, `Sheet`, `Column`, area / column / row inputs), joins rows with DataDelim and columns
// with ColumnDelim, sends the string to shared memory `Key` and shows it in `Result` when GetIt is
// pressed. The reading was never measured (no file was given, PB4N-Q3): OBC stores and reads back the
// parameters exactly (PB4N§1) and GetIt is inert (no file access) — approximate. `Result` is stored as
// the engine stores it only after a render ("" after the reload, PB4N§15): OBC keeps the SET value [I].
#include "DataImportParams.h"

using namespace obc::plugins::DataImport;

namespace {

class DataImport
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataImport.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataImport::params(); }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_GetIt)
            ctx.approximate("DataImport: GetIt does not read Excel / Access files (ADO, PB4N§6, PB4N-Q3)");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataimport", OBC_VERSION(1, 0, 0), "DataImport (Excel / Access import; inert)", DataImport)
