// The ControlStoppoint template field (specs/plugins/c3.md PC3§7.3): on every `time` SET (direct
// or `ON id SET v`) the STOP event named `stoppoint` (exact; TAG events are not matched) of the
// top-level director named `director` (exact, the first of that name) gets TIME = time [V]. No
// such director or stop, or an empty name: nothing. Changing `director` / `stoppoint` applies
// nothing until the next time SET [V]. Through the owning interpreter only (a draw-only host has
// no stage).
#include "ControlStoppointParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlStoppoint;

namespace {

class ControlStoppoint
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlStoppoint.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlStoppoint::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index != P_time)
            return;
        const obc::Params p = ctx.params();
        const std::string director(p.str(P_director)), stop(p.str(P_stoppoint));
        if (director.empty() || stop.empty())
            return;
        std::string reply;
        if (!executeCommand(ctx, "THIS_SCENE*STAGE GET_TOPLEVEL_DIRECTORS", &reply) || isError(reply))
            return;
        // `{#<handle> <path> <name>} …`: the name is the rest of the group.
        std::string handle;
        for (size_t at = reply.find('{'); at != std::string::npos && handle.empty(); at = reply.find('{', at + 1)) {
            const size_t end = reply.find('}', at);
            if (end == std::string::npos)
                break;
            const std::string group = reply.substr(at + 1, end - at - 1);
            const size_t a = group.find(' ');
            const size_t b = a == std::string::npos ? std::string::npos : group.find(' ', a + 1);
            if (b != std::string::npos && group.substr(b + 1) == director)
                handle = group.substr(0, a);
        }
        if (handle.empty())
            return;
        std::string stops;
        if (!executeCommand(ctx, handle + "*EVENT_CHANNEL*STOPS GET_ALL", &stops) || isError(stops))
            return;
        for (const std::string &e : split(stops, " ")) {
            if (e.empty())
                continue;
            std::string name, type;
            executeCommand(ctx, e + "*NAME GET", &name);
            executeCommand(ctx, e + "*VALUE GET", &type);
            if (name == stop && type == "STOP") {
                executeCommand(ctx, e + "*TIME SET " + general(p.f(P_time), 9));
                return;
            }
        }
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlstoppoint", OBC_VERSION(1, 0, 0), "ControlStoppoint (a template field for a director stop time)", ControlStoppoint)
