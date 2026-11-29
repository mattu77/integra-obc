// DataMinMax (specs/plugins/b4i.md PB4I§13): for an array field `NAME[n]` the minimum and maximum
// of its n elements go to `minDstField` / `maxDstField` as `%f` [V]; a scalar field writes " "
// (blank) to both [V]. The destinations are DataPool fields (no scope parameter).
#include "DataMinMaxParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataMinMax;

namespace {

class DataMinMax : public FieldReader<DataMinMax>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = true;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataMinMax.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataMinMax::params(); }

    void loaded(obc::Context &ctx)
    {
        if (ctx.params().b(P_UseConvTable))
            ctx.approximate("conversion tables (DP_ConvTable.csv) are not read");
    }

    void apply(obc::Context &ctx, std::string_view)
    {
        const obc::Params p = ctx.params();
        const std::string field = trim(p.str(P_FieldName));
        const size_t open = field.find('[');
        std::string lo = " ", hi = " ";
        if (open != std::string::npos && field.back() == ']') {
            const std::string base = field.substr(0, open);
            const long n = std::strtol(field.c_str() + open + 1, nullptr, 10);
            double mn = std::numeric_limits<double>::infinity(), mx = -mn;
            for (long i = 0; i < n && i < 100000; ++i) {
                std::string_view v;
                if (!ctx.field(base + "[" + std::to_string(i) + "]", &v))
                    continue;
                const double x = leadingNumber(v);
                mn = std::min(mn, x);
                mx = std::max(mx, x);
            }
            if (mn <= mx) {
                lo = fixed(mn, 6);
                hi = fixed(mx, 6);
            }
        }
        writeField(ctx, p.str(P_minDstField), lo);
        writeField(ctx, p.str(P_maxDstField), hi);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataminmax", OBC_VERSION(1, 0, 0), "DataMinMax (the minimum and maximum of a data array)", DataMinMax)
