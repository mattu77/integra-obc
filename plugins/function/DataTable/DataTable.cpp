// DataTable (specs/plugins/b4k.md PB4K§10): an array of `.dp` objects named TableName. The engine has
// no object types, so it registers nothing (neither `Table` nor the TableName [V]) and stores only its
// four parameters (no INFO entry, no reader block [V]). `Type` reads 0 (anything non-numeric is
// refused); `TypeStr` dropped a short single word (`x`, `ts2` → "") and kept `a b c` and a 39-character
// word [V]: reproduced as "a word of at most three characters is cleared" [I, PB4K-Q10].
#include "DataTableParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataTable;

namespace {

class DataTable
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataTable.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataTable::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded)
            return;
        const obc::Params p = ctx.params();
        if (index == P_Type && p.i(P_Type) != 0)
            ctx.setParam(P_Type, 0);
        if (index == P_TypeStr) {
            const std::string_view s = p.str(P_TypeStr);
            if (!s.empty() && s.size() <= 3 && s.find(' ') == std::string_view::npos)
                ctx.setParamText(P_TypeStr, "");
        }
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datatable", OBC_VERSION(1, 0, 0), "DataTable (an array of .dp objects)", DataTable)
