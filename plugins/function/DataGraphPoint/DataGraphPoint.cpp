// DataGraphPoint (specs/plugins/b4n.md PB4N§8): a DataPool reader writing one point of the Graph in
// `graph_cont` (empty: the own container's Graph; a container without a Graph: nothing) live [V]: slot
// k = point_id − 1 + point_offset (point_id 0 or −1: nothing); the items are space-separated and only
// the first item / pair is used: Y: Y_k = m(v_0); X: X_k = v_0; X Y (and X Y W): X_k = v_0, Y_k =
// m(v_1); W has no visible target (lineWidth unchanged, PB4N-Q5) [V]. `use_datapool_cont` /
// `datapool_cont` (a DataPool container field naming the Graph) are not resolved [?].
#include "DataGraphPointParams.h"
#include "../DataGraph/GraphWrite.h"

#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataGraphPoint;

namespace {

class DataGraphPoint : public FieldReader<DataGraphPoint>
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
        s.icon = "icons/DataGraphPoint.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = "DataPool version 5.3.0.60013\n";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataGraphPoint::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        namespace gw = obc::graphwrite;
        const obc::Params p = ctx.params();
        if (p.b(P_use_datapool_cont)) {
            ctx.approximate("DataGraphPoint: use_datapool_cont / datapool_cont are not resolved (PB4N-Q5)");
            return;
        }
        OBCNode g = ctx.containerParam(P_graph_cont);
        if (!g.h)
            g = ctx.self();
        if (!gw::isGraph(ctx, g))
            return;
        const long id = p.i(P_point_id);
        if (id <= 0)
            return;
        const size_t k = size_t(id - 1 + p.i(P_point_offset));
        const std::vector<double> v = gw::items(value);
        if (v.empty())
            return;
        const gw::Map m{p.f(P_dataMin), p.f(P_dataMax), p.f(P_posMin), p.f(P_posMax), p.b(P_clamp)};
        switch (p.i(P_Format)) {
        case 0: gw::point(ctx, g, 'X', k, v[0]); break;
        case 1: gw::point(ctx, g, 'Y', k, m(v[0])); break;
        case 2: break; // W: no visible target (PB4N-Q5)
        default:
            gw::point(ctx, g, 'X', k, v[0]);
            if (v.size() > 1)
                gw::point(ctx, g, 'Y', k, m(v[1]));
            break;
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datagraphpoint", OBC_VERSION(1, 0, 0), "DataGraphPoint (a data field to one point of a Graph)", DataGraphPoint)
