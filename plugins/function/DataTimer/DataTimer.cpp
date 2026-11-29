// DataTimer (specs/plugins/b4i.md PB4I§6): when `enabled`, runs `Action` (an action text,
// PB4I§16) in the frame pass every `interval` milliseconds of the host's wall clock, the first
// time at the first render [V: TK=1 after one render, nothing without a render]. The repetition
// rate against the wall clock is not measured [I, PB4I-Q6].
#include "DataTimerParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataTimer;

namespace {

class DataTimer
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataTimer.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataTimer::params(); }

    void onParamChanged(obc::Context &, uint32_t index)
    {
        if (index == P_enabled || index == P_interval)
            m_started = false;
    }

    OBCResult execute(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        if (!p.b(P_enabled) || !ctx.hasWallClock())
            return OBC_OK;
        const int64_t now = ctx.wallClockNs(), interval = int64_t(p.i(P_interval)) * 1000000;
        if (m_started && now - m_last < interval)
            return OBC_OK;
        m_started = true;
        m_last = now;
        runAction(ctx, p.str(P_Action));
        return OBC_OK;
    }

private:
    bool m_started = false;
    int64_t m_last = 0;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datatimer", OBC_VERSION(1, 0, 0), "DataTimer (a periodic DataPool action)", DataTimer)
