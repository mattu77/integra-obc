// Shared code of the VisualDataTools / Presenter function plugins of batch B4n (specs/plugins/b4n.md
// PB4N): the shared-memory scope of a `SharedMem` radio (§3, §16), the engine's `%f` number text,
// item splitting, and writes to a container given either as a node of the evaluated scene or as a
// command-language location (a container a plugin made in the owning interpreter's document: the
// native mirror does not see it until it is rebuilt). Header-only; needs DataKit.
#pragma once

#include <DataKit.h>

#include <obc/plugin.hpp>

#include <cfloat>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace obc::vdt {

// `SharedMem` RADIO (Scene, Global, Distributed, Inactive) → OBCShmScope, −1 for Inactive.
inline int shmScope(long radio) { return radio >= 0 && radio <= 2 ? int(radio) : -1; }

// The engine's `%f` (six decimals, `.`, PB4N§4 [V]); a NaN prints as the engine host's C runtime did
// (`-nan(ind)`, the degenerate Autoscale [V]).
inline std::string printfF(double v)
{
    if (std::isnan(v))
        return "-nan(ind)";
    return obc::datakit::fixed(v, 6);
}

// The items of a data string split at `delim` (`,` when empty), blanks around each item removed.
inline std::vector<std::string> items(std::string_view text, std::string_view delim)
{
    std::vector<std::string> out;
    if (text.empty())
        return out;
    for (const std::string &s : obc::datakit::split(text, delim.empty() ? std::string_view(",") : delim))
        out.push_back(obc::datakit::trim(s));
    return out;
}

// A number item: C locale (`.`; the engine host's Polish locale truncated `1.5`, PB4N-Q11 [I]); an
// empty or non-numeric item is 0 [V].
inline double itemValue(std::string_view s)
{
    double v = 0;
    std::string_view t = s;
    if (!obc::datakit::scanNumber(t, &v) || !std::isfinite(v))
        return 0;
    return v;
}

// A container of the scene: the evaluated node, and the command location the owning interpreter
// knows it by ("" in a draw-only host).
struct Target {
    OBCNode node{0};
    std::string location;
};

inline Target targetOf(const obc::Context &ctx, OBCNode n)
{
    Target t;
    t.node = n;
    if (n.h)
        t.location = obc::datakit::handleOf(ctx, n);
    return t;
}

// `<location>*<path> SET <value>` through the owning interpreter; in a draw-only host (or when the
// interpreter refuses) the SCEN write of DataKit::setProperty on the node.
inline bool write(const obc::Context &ctx, const Target &t, std::string_view path, std::string_view value)
{
    if (!t.location.empty()) {
        std::string reply;
        if (obc::datakit::executeCommand(ctx, t.location + "*" + std::string(path) + " SET " + std::string(value), &reply)
            && !obc::datakit::isError(reply))
            return true;
    }
    return t.node.h && obc::datakit::setProperty(ctx, t.node, path, value);
}

// A number as command text that reads back as itself.
inline std::string num(double v) { return obc::datakit::general(v, 9); }

// The scaling a zero-sized writer stores (FLT_MIN, PB4N§5, §9 [V]).
inline double nonZeroScale(double s) { return s == 0 ? double(FLT_MIN) : s; }

// The plugin parameter `name` of instance i (−1 when the class has none).
inline int32_t paramOf(const obc::Context &ctx, OBCInstance i, const char *name)
{
    const obc::Host &h = obc::Host::get();
    return h.params().param_index(h.scene().instance_class(ctx.raw(), i), obc::str(name));
}

} // namespace obc::vdt
