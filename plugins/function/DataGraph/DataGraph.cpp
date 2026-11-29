// DataGraph (specs/plugins/b4n.md PB4N§7): a DataPool reader writing the points of the Graph geometry
// (PB4M§9) of its own container (or the reader block's other container) live at the field update [V].
// The field value is a space-separated number list (`,` is no separator: `5,6,7` is one item, its
// leading number) [V]; m = the reader map with `clamp` (GraphWrite.h). Format Y: Y_i = m(v_i) and one
// extra slot Y_n = m(0); X: X_i = v_i unmapped, X_n = 0 [V identity, I]; X Y: pairs X_i = v_{2i}
// (unmapped), Y_i = m(v_{2i+1}), an odd tail sets only X (no extra slot [I]). Slots beyond keep their
// values; at most 50 points [D]. `normalize`: dataMin / dataMax replaced by the minimum / maximum of the
// odd-indexed items v_1, v_3, … (pairs over ⌈n/2⌉, a missing last odd item counts 0); equal → the
// parameters (the model fitting all 11 measured cases, PB4N-Q4). ValChangeNotify: no visible
// difference [V]; conversion tables are not read.
#include "DataGraphParams.h"
#include "GraphWrite.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataGraph;

namespace {

class DataGraph : public FieldReader<DataGraph>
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
        s.icon = "icons/DataGraph.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = "DataPool version 5.3.0.60013\n";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataGraph::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        namespace gw = obc::graphwrite;
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx, P_IsOther);
        if (!gw::isGraph(ctx, t))
            return;
        const std::vector<double> v = gw::items(value);
        gw::Map m{p.f(P_dataMin), p.f(P_dataMax), p.f(P_posMin), p.f(P_posMax), p.b(P_clamp)};
        if (p.b(P_normalize)) {
            std::vector<double> odd;
            for (size_t i = 0; 2 * i < v.size(); ++i)
                odd.push_back(2 * i + 1 < v.size() ? v[2 * i + 1] : 0.0);
            if (!odd.empty()) {
                const double lo = *std::min_element(odd.begin(), odd.end()), hi = *std::max_element(odd.begin(), odd.end());
                if (hi > lo) {
                    m.dmin = lo;
                    m.dmax = hi;
                }
            }
        }
        const long format = p.i(P_Format);
        if (format == 2) {
            for (size_t i = 0; 2 * i < v.size(); ++i) {
                gw::point(ctx, t, 'X', i, v[2 * i]);
                if (2 * i + 1 < v.size())
                    gw::point(ctx, t, 'Y', i, m(v[2 * i + 1]));
            }
            return;
        }
        const char axis = format == 0 ? 'X' : 'Y';
        for (size_t i = 0; i < v.size(); ++i)
            gw::point(ctx, t, axis, i, format == 0 ? v[i] : m(v[i]));
        gw::point(ctx, t, axis, v.size(), format == 0 ? 0.0 : m(0)); // the extra slot [V]
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datagraph", OBC_VERSION(1, 0, 0), "DataGraph (a data field to the points of a Graph)", DataGraph)
