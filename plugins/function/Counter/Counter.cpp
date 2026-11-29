// Counter (PB4D§1): the decimal representation of `number` written into the container's
// text every frame (a render writer; `initialize` is the GUI's re-run hint and changes nothing).
#include "CounterParams.h"

#include <cstdint>
#include <cstdio>

using namespace obc::plugins::Counter;

namespace {

class Counter
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Counter.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Counter::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self))
            return OBC_OK;
        const obc::Params p = ctx.params();
        char buf[32];
        std::snprintf(buf, sizeof buf, "%d", int(int32_t(p.i(P_number))));
        ctx.setText(self, buf);
        if (ctx.renderEngine() == OBC_ENGINE_V4)
            ctx.approximate("Counter in a V4 text: the original leaves the V4 text unchanged (PB4D§1), OBC writes it");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.counter", OBC_VERSION(1, 0, 0), "Counter (its number as the container text)", Counter)
