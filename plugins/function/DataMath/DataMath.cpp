// The DataMath plugin (specs/plugins/datapool.md PDP§4): when an argument field is
// assigned, result = op(arg1, arg2) is written as a field, which notifies its readers in
// the same call [V]. Arguments are field names or literal numbers [V `10`]. Formatting:
// NOFDigits decimals for + − * / ^ Cos Sin Rnd Min Max Avrg, an integer for Div Mod AND OR
// ++ −− Time [V]. AND / OR are logical (7 AND 2 = 1 [V]); Cos / Sin take radians [V];
// Rnd is uniform in [0, arg1) [I]; Time is the wall clock in milliseconds as a 32-bit
// integer [I: the unit was not identified].
#include "DataMathParams.h"

#include <DataKit.h>

#include <chrono>
#include <cmath>
#include <cstdint>

using namespace obc::datakit;
using namespace obc::plugins::DataMath;

namespace {

class DataMath
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataMath.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataMath::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        resubscribe(ctx);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (m_loaded && (index == P_arg1 || index == P_arg2))
            resubscribe(ctx);
    }
    OBCResult onData(obc::Context &ctx, std::string_view, std::string_view, uint32_t)
    {
        compute(ctx);
        return OBC_OK;
    }

private:
    static bool literal(std::string_view s, double *v) { return parseNumber(s, v) && !trim(s).empty(); }

    void resubscribe(obc::Context &ctx)
    {
        ctx.unsubscribeAll();
        const obc::Params p = ctx.params();
        for (uint32_t i : {uint32_t(P_arg1), uint32_t(P_arg2)}) {
            double v = 0;
            const std::string a = trim(p.str(i));
            if (!a.empty() && !literal(a, &v))
                ctx.subscribe(a);
        }
    }

    bool argument(obc::Context &ctx, uint32_t i, double *out) const
    {
        const std::string a = trim(ctx.params().str(i));
        if (a.empty()) {
            *out = 0;
            return true;
        }
        if (literal(a, out))
            return true;
        std::string_view v;
        *out = 0;
        return ctx.field(a, &v) ? (parseNumber(v, out), true) : true;
    }

    void compute(obc::Context &ctx)
    {
        if (m_busy)
            return; // a result field that is also an argument
        const obc::Params p = ctx.params();
        const std::string result = trim(p.str(P_result));
        if (result.empty())
            return;
        double a = 0, b = 0;
        argument(ctx, P_arg1, &a);
        argument(ctx, P_arg2, &b);
        double r = 0;
        bool integer = false;
        switch (p.i(P_operation)) {
        case 0: r = a + b; break;
        case 1: r = a - b; break;
        case 2: r = a * b; break;
        case 3: r = b != 0 ? a / b : 0; break;
        case 4: r = b != 0 ? std::trunc(a / b) : 0; integer = true; break;
        case 5: r = b != 0 ? std::fmod(std::trunc(a), std::trunc(b)) : 0; integer = true; break;
        case 6: r = std::pow(a, b); break;
        case 7: r = (a != 0 && b != 0) ? 1 : 0; integer = true; break;
        case 8: r = (a != 0 || b != 0) ? 1 : 0; integer = true; break;
        case 9: r = std::cos(a); break;
        case 10: r = std::sin(a); break;
        case 11: r = obc::Host::get().core().random_unit(ctx.raw()) * a; break;
        case 12: {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            r = double(int32_t(uint32_t(uint64_t(ms))));
            integer = true;
            break;
        }
        case 13: r = a + 1; integer = true; break;
        case 14: r = a - 1; integer = true; break;
        case 15: r = std::min(a, b); break;
        case 16: r = std::max(a, b); break;
        case 17: r = (a + b) / 2; break;
        default: return;
        }
        m_busy = true;
        ctx.setField(result, fixed(r, integer ? 0 : int(p.i(P_NOFDigits))));
        m_busy = false;
    }

    bool m_loaded = false;
    bool m_busy = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datamath", OBC_VERSION(1, 0, 0), "DataMath (arithmetic on data fields)", DataMath)
