// DataCondition (specs/plugins/b4i.md PB4I§8): compares the field value with `Arguments` and runs
// `Action` when the condition holds, `ElseAction` (with ElseEnable) when not [V]. Format Number:
// atof on both sides (a bare field name in Arguments is 0, `$(F)` reads field F); Between `a b`
// (space separated) is a ≤ v < b; True and If always hold, False never; `=` within Precision.
// Text: strcmp order, `=` exact. X Y / X Y Z: `=` when Σ|dᵢ| < n·Precision [V]; the ordering
// conditions hold when they hold for every component [I]. doOnce acts only when the result
// changes [V]. Action types: Command (an action text, PB4I§16), Show / Hide (the target's ACTIVE)
// [V]. CompareVectors is not interpreted [?].
#include "DataConditionParams.h"

#include <DataKit.h>

#include <cmath>
#include <optional>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataCondition;

namespace {

enum Cond { Lt, Gt, Le, Ge, Eq, Between, True, False, If };

bool compare(long c, double a, double b, double precision)
{
    switch (c) {
    case Lt: return a < b;
    case Gt: return a > b;
    case Le: return a <= b;
    case Ge: return a >= b;
    case Eq: return std::abs(a - b) < precision || a == b;
    default: return false;
    }
}

std::vector<double> numbersOf(std::string_view s)
{
    std::vector<double> out;
    double v = 0;
    while (nextNumber(s, &v))
        out.push_back(v);
    return out;
}

class DataCondition : public FieldReader<DataCondition>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataCondition.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataCondition::params(); }

    void loaded(obc::Context &ctx)
    {
        if (ctx.params().b(P_UseConvTable))
            ctx.approximate("conversion tables (DP_ConvTable.csv) are not read");
    }
    void changed(obc::Context &, uint32_t index)
    {
        if (index == P_doOnce || index == P_Condition || index == P_Arguments || index == P_Format)
            m_last.reset();
    }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const bool result = evaluate(ctx, p, value);
        if (p.b(P_doOnce) && m_last && *m_last == result)
            return;
        m_last = result;
        if (result)
            act(ctx, p.i(P_ActionType), p.str(P_Action));
        else if (p.b(P_ElseEnable))
            act(ctx, p.i(P_ElseActionType), p.str(P_ElseAction));
    }

private:
    static bool evaluate(const obc::Context &ctx, const obc::Params &p, std::string_view value)
    {
        const long c = p.i(P_Condition);
        if (c == True || c == If)
            return true;
        if (c == False)
            return false;
        const std::string args = substituteFields(ctx, p.str(P_Arguments));
        const double precision = p.f(P_Precision);
        switch (p.i(P_Format)) {
        case 1: { // Text
            const int k = std::string_view(value).compare(args);
            switch (c) {
            case Lt: return k < 0;
            case Gt: return k > 0;
            case Le: return k <= 0;
            case Ge: return k >= 0;
            case Eq: return k == 0;
            default: return false;
            }
        }
        case 2:
        case 3: { // X Y, X Y Z
            const size_t n = p.i(P_Format) == 2 ? 2 : 3;
            std::vector<double> v = numbersOf(value), a = numbersOf(args);
            v.resize(n, 0.0);
            a.resize(n, 0.0);
            if (c == Eq) { // single precision, as measured (`1.2 2` vs `1 2`, Precision 0.1: 0.2 is not < 0.2 [V])
                float sum = 0;
                for (size_t k = 0; k < n; ++k)
                    sum += std::abs(float(v[k]) - float(a[k]));
                return sum < float(n) * float(precision);
            }
            if (c == Between)
                return false;
            for (size_t k = 0; k < n; ++k)
                if (!compare(c, v[k], a[k], precision))
                    return false;
            return true;
        }
        default: { // Number
            const double v = leadingNumber(value);
            if (c == Between) {
                std::string_view rest = args;
                double a = 0, b = 0;
                // two numbers separated by white space only (`2,6`, `2;6` never match [V])
                if (!nextNumber(rest, &a) || rest.empty() || !std::isspace(static_cast<unsigned char>(rest[0])) || !nextNumber(rest, &b))
                    return false;
                return a <= v && v < b;
            }
            return compare(c, v, leadingNumber(args), precision);
        }
        }
    }

    static void act(const obc::Context &ctx, long type, std::string_view action)
    {
        if (type == 0) {
            runAction(ctx, action);
            return;
        }
        const OBCNode t = target(ctx, P_IsOther);
        if (t.h)
            ctx.setActive(t, type == 1);
    }

    std::optional<bool> m_last;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datacondition", OBC_VERSION(1, 0, 0), "DataCondition (an action when a data field meets a condition)", DataCondition)
