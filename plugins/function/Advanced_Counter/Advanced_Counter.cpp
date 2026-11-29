// The Advanced_Counter function plugin (specs/plugins/text-functions.md, PTX§1),
// moved from the renderer (SKM§3.4): formats a number into its container's text.
#include "Advanced_CounterParams.h"
#include "CounterFormat.h"

#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::Advanced_Counter;

namespace {

class AdvancedCounter
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Advanced_Counter.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Advanced_Counter::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self))
            return OBC_OK;
        const obc::Params p = ctx.params();
        m_format.value = p.f(P_bInt) != 0 ? double(int(p.i(P_inumber))) : double(float(p.f(P_fnumber))); // a 32-bit float
        m_format.mask.assign(p.str(P_inpmask));
        m_format.leadingBlanks = int(p.i(P_handlb));
        m_format.forcePrefix = p.f(P_fprefix) != 0;
        m_format.deleteCommas = p.f(P_delcom) != 0;
        m_format.commaSeparator = int(p.i(P_decsep)) == 1;
        ctx.setText(self, obc::counter::formatCounter(m_format, m_buffers));
        return OBC_OK;
    }

private:
    obc::counter::CounterFormat m_format;
    obc::counter::CounterBuffers m_buffers;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.advanced_counter", OBC_VERSION(1, 0, 0), "Advanced Counter function (a formatted number as its text)", AdvancedCounter)
