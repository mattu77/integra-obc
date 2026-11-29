// The ControlSignContainer template field (specs/plugins/c3.md PC3§4): on every `input` SET the
// input must be a complete C strtod number, hex included (`0x1`, `-0x5`, `.5`, `1e3`); anything
// else changes nothing [V]. Negative → the first direct child shown, positive → the second, zero
// (also `-0`) → the third; the other two of the three are hidden, a fourth child and the
// container itself are not touched [V]. With fewer than three children the existing ones are
// written [I].
#include "ControlSignContainerParams.h"
#include "../ControlHideInRange/ControlNumber.h"

#include <algorithm>
#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlSignContainer;

namespace {

class ControlSignContainer
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlSignContainer.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlSignContainer::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index != P_input)
            return;
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        double v = 0;
        if (!obc::plugins::control3::cNumber(ctx.params().str(P_input), &v))
            return; // no complete number: no change [V]
        const uint32_t shown = v < 0 ? 0 : (v > 0 ? 1 : 2); // nan: neither (the zero child [I])
        const uint32_t count = std::min<uint32_t>(ctx.childCount(n), 3);
        for (uint32_t c = 0; c < count; ++c) {
            const OBCNode child = ctx.child(n, c);
            const char *active = c == shown ? "1" : "0";
            if (!executeCommand(ctx, handleOf(ctx, child) + "*ACTIVE SET " + active))
                setProperty(ctx, child, "ACTIVE", active);
        }
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlsigncontainer", OBC_VERSION(1, 0, 0), "ControlSignContainer (shows one child by the sign of the input)", ControlSignContainer)
