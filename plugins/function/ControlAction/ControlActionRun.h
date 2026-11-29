// The action engine of ControlAction and ControlActionTable (specs/plugins/c4.md PC4C§4, §5, §11):
// an action text is split at ';', each part with its leading spaces dropped (empty parts run
// nothing), no substitution of the input. Viz Command (method 0): each part is a command line of
// the owning interpreter (CMND.execute_command; `THIS_SCENE` is resolved by the interpreter,
// `THIS_CONTAINER` here to the plugin's container); replies and errors are dropped [V]. In a
// draw-only host the part is posted (CMND.post_command). ControlObject Command (method 1): each part
// is a request of the plugin's ControlObject (its own container's or the nearest ancestor's), sent
// as its `in`; the request's `result` / `error` end as those of the last part [V] (ControlObject
// answers a request that arrives while it runs one, PC4C§4).
#pragma once

#include <DataKit.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace obc::plugins::ControlActionRun {

inline std::vector<std::string> parts(std::string_view action)
{
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= action.size()) {
        const size_t end = std::min(action.find(';', at), action.size());
        std::string_view p = action.substr(at, end - at);
        const size_t lead = p.find_first_not_of(' ');
        if (lead != std::string_view::npos)
            out.emplace_back(p.substr(lead));
        at = end + 1;
    }
    return out;
}

// The location of the plugin's ControlObject ("" without one).
inline std::string controlObject(const obc::Context &ctx)
{
    for (OBCNode n = ctx.self(); n.h; n = ctx.parent(n)) {
        const OBCInstance co = ctx.functionInstance(n, "ControlObject");
        if (!co.h)
            continue;
        const std::string_view l = ctx.instanceLocation(co);
        return l.empty() ? obc::datakit::handleOf(ctx, n) + "*FUNCTION*ControlObject" : std::string(l);
    }
    return {};
}

inline void run(const obc::Context &ctx, std::string_view action, long method)
{
    const std::vector<std::string> list = parts(action);
    if (list.empty())
        return;
    if (method == 1) {
        const std::string co = controlObject(ctx);
        if (co.empty())
            return;
        for (const std::string &p : list)
            obc::datakit::executeCommand(ctx, co + "*in SET " + p);
        return;
    }
    for (std::string p : list) {
        if (p.compare(0, 14, "THIS_CONTAINER") == 0)
            p = obc::datakit::handleOf(ctx, ctx.self()) + p.substr(14);
        if (!obc::datakit::executeCommand(ctx, p))
            ctx.postCommand(p);
    }
}

} // namespace obc::plugins::ControlActionRun
