// DataDirector (specs/plugins/b4j.md PB4J§13): the value is a director command, exact and upper case:
// `START` → `#d START`, `STOP` → `#d STOP`, `CONTINUE` → `#d CONTINUE` only while the director runs
// (after a STOP nothing) [V]; anything else (`start`, `START `, `START NORMAL`, `SHOW 1`, numbers …)
// does nothing [V]. The director: UseContainer 1 = the one animating the plugin's container (none:
// nothing), UseContainer 0 = the director named by the hidden stored `Director` (default `Default`).
#include "DataDirectorParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataDirector;

namespace {

class DataDirector : public FieldReader<DataDirector>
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
        s.icon = "icons/DataDirector.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataDirector::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        if (value != "START" && value != "STOP" && value != "CONTINUE")
            return;
        const obc::Params p = ctx.params();
        std::string director;
        if (p.b(P_UseContainer)) {
            director = directorOf(ctx, target(ctx, P_IsOther));
        } else {
            // A hidden parameter beyond the descriptor reads "" until written: its default then.
            std::string name = trim(p.str(P_Director));
            if (name.empty())
                name = "Default";
            director = "THIS_SCENE*STAGE*$" + name;
        }
        if (director.empty())
            return;
        if (value == "CONTINUE") {
            std::string status;
            if (!executeCommand(ctx, director + "*STATUS GET", &status) || status.rfind("RUNNING", 0) != 0)
                return;
        }
        executeCommand(ctx, director + " " + std::string(value));
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datadirector", OBC_VERSION(1, 0, 0), "DataDirector (a data field starts / stops a director)", DataDirector)
