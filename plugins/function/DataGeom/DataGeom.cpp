// DataGeom (specs/plugins/b4j.md PB4J§7): i = trunc(first number) + offset (a value that is not a
// number counts as 0); when 0 ≤ i < the number of children of GroupParent, the i-th child's geometry
// is copied into the target (`#t*GEOM SET #child*GEOM`: a new, independent geometry with its
// parameters) [V]; out of range or no GroupParent → nothing [V]. copyContainer 1: the i-th child
// container itself is copied (with its name) as the target's only child, a previous copy replaced
// (`TREE COPY #child #t DOWN`), the target's own geometry unchanged [V]. StartAnimation [D]: not built.
#include "DataGeomParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataGeom;

namespace {

class DataGeom : public FieldReader<DataGeom>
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
        s.icon = "icons/DataGeom.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataGeom::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx, P_IsOther), group = ctx.containerParam(P_GroupParent);
        if (!t.h || !group.h)
            return;
        double x = 0;
        if (!scanNumber(value, &x) || !std::isfinite(x))
            x = 0;
        const double i = std::trunc(std::clamp(x, -1e9, 1e9)) + double(p.i(P_offset));
        if (i < 0 || i >= double(ctx.childCount(group)))
            return;
        const OBCNode source = ctx.child(group, uint32_t(i));
        if (!source.h)
            return;
        if (p.b(P_copyContainer)) {
            std::vector<std::string> previous;
            for (uint32_t k = 0; k < ctx.childCount(t); ++k)
                previous.push_back(handleOf(ctx, ctx.child(t, k)));
            std::string list;
            for (const std::string &h : previous)
                list += (list.empty() ? "" : " ") + h;
            if (!list.empty())
                executeCommand(ctx, "THIS_SCENE*TREE DELETE_CONTAINERS " + list);
            executeCommand(ctx, "THIS_SCENE*TREE COPY " + handleOf(ctx, source) + " " + handleOf(ctx, t) + " DOWN");
            return;
        }
        command(ctx, t, "GEOM", "SET " + handleOf(ctx, source) + "*GEOM");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datageom", OBC_VERSION(1, 0, 0), "DataGeom (a data field selects a geometry)", DataGeom)
