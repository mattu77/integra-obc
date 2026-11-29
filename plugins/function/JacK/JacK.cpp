// The JacK clock / date text (specs/plugins/b2-tools.md PB2T§4): every evaluated field the
// local time (plus the corrections) formatted per the documented rules [D] is drawn as a
// display-only text of its container's text geometry (SCEN v2 set_text_override, SK-Q15):
// the stored text never changes [V]. Roman numbers ("tempreserved") are not documented: not
// applied. The clock is read with the C++ standard library (portable).
#include "JacKParams.h"
#include "JackFormat.h"

#include <chrono>
#include <ctime>

using namespace obc::plugins::JacK;

namespace {

obc::jack::Clock now()
{
    const std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return {tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec};
}

class JacK
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/JacK.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::JacK::params(); }

    static obc::jack::Settings settings(const obc::Params &p)
    {
        obc::jack::Settings s;
        s.mode = int(p.i(P_mode));
        s.hrform = int(p.i(P_hrform));
        s.minform = int(p.i(P_minform));
        s.secform = int(p.i(P_secform));
        s.yrform = int(p.i(P_yrform));
        s.monform = int(p.i(P_monform));
        s.dayform = int(p.i(P_dayform));
        s.hrminsep = int(p.i(P_hrminsep));
        s.minsecsep = int(p.i(P_minsecsep));
        s.ampmsep = int(p.i(P_ampmsep));
        s.firstsep = int(p.i(P_firstsep));
        s.secsep = int(p.i(P_secsep));
        s.blink = p.b(P_blink);
        s.ap24mode = int(p.i(P_ap24mode));
        s.ampmform = int(p.i(P_ampmform));
        s.order = int(p.i(P_order));
        s.hrcorr = int(p.i(P_hrcorr));
        s.mincorr = int(p.i(P_mincorr));
        s.seccorr = int(p.i(P_seccorr));
        s.yrcorr = int(p.i(P_yrcorr));
        s.moncorr = int(p.i(P_moncorr));
        s.daycorr = int(p.i(P_daycorr));
        return s;
    }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self))
            return OBC_OK;
        const obc::jack::Settings s = settings(ctx.params());
        const std::string text = obc::jack::format(obc::jack::corrected(now(), s), s);
        if (text != m_last || !m_set) {
            m_set = ctx.setTextOverride(self, text);
            m_last = text;
        }
        return OBC_OK;
    }

private:
    std::string m_last;
    bool m_set = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.jack", OBC_VERSION(1, 0, 0), "JacK clock / date text (drawn, not stored)", JacK)
