// The ControlHideOnEmpty template field (specs/plugins/c3.md PC3§2): on every `input` SET (direct
// or ControlObject `ON id SET v`) the plugin writes its own container's ACTIVE: hidden iff the
// input is "", or treat_input_as_numerical is on and the input is exactly `0` or `0.0` (a string
// test, not a number test: `0.00`, `-0`, `00` are shown) [V]. Changing treat_input_as_numerical
// applies nothing until the next input SET [V]. Writes go through the owning interpreter, in a
// draw-only host as a property write.
#include "ControlHideOnEmptyParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlHideOnEmpty;

namespace {

class ControlHideOnEmpty
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlHideOnEmpty.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlHideOnEmpty::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index != P_input)
            return;
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        const obc::Params p = ctx.params();
        const std::string_view v = p.str(P_input);
        const bool hidden = v.empty() || (p.b(P_treat_input_as_numerical) && (v == "0" || v == "0.0"));
        const char *active = hidden ? "0" : "1";
        if (!executeCommand(ctx, handleOf(ctx, n) + "*ACTIVE SET " + active))
            setProperty(ctx, n, "ACTIVE", active);
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlhideonempty", OBC_VERSION(1, 0, 0), "ControlHideOnEmpty (hides its container on an empty input)", ControlHideOnEmpty)
