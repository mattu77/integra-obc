// The DataSelector reader (specs/plugins/datapool.md PDP§4): child i = value − firstElement
// of the target is the only active one [V], or children 0 … i with selectUntil [V]. With
// useScale the value is first mapped from dataMin … dataMax onto the children [D, I
// rounding]. The dissolve (an alpha fade over dissolveTime fields) is not run: the
// switch is immediate (reported as approximate).
#include "DataSelectorParams.h"

#include <DataKit.h>

#include <cmath>

using namespace obc::datakit;
using namespace obc::plugins::DataSelector;

namespace {

class DataSelector : public Reader<DataSelector>
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataSelector.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataSelector::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx);
        double v = 0;
        if (!t.h || !parseNumber(value, &v))
            return;
        const uint32_t n = ctx.childCount(t);
        if (p.b(P_useScale) && n > 0)
            v = mapValue(v, p.f(P_dataMin), p.f(P_dataMax), 0, double(n - 1), true);
        const long i = std::lround(v) - p.i(P_firstElement);
        if (p.b(P_enableDissolve))
            ctx.approximate("DataSelector dissolve not animated");
        for (uint32_t k = 0; k < n; ++k) {
            const bool on = p.b(P_selectUntil) ? long(k) <= i : long(k) == i;
            ctx.setActive(ctx.child(t, k), on);
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataselector", OBC_VERSION(1, 0, 0), "DataSelector (a data field selects one child)", DataSelector)
