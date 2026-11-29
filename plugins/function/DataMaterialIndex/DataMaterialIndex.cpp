// DataMaterialIndex (specs/plugins/b4j.md PB4J§12): row i = trunc(value) + offset (a value that is not a
// number counts as 0) of the scene's DataMaterialTable is copied to the target's classic material:
// DIFFUSE = the row's diffuse, SHININESS = 100·shininess, AMBIENT 0 0 0 (measured for every row, rows
// with a white ambient, PB4J-Q3) [V]; specular / emission are not written (not measured) [I]. The row
// is read through the table's own parameters (`index SET i`, the GETs, then the previous index back);
// no table, a row outside 0 … 255 or no material → nothing [I].
#include "DataMaterialIndexParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataMaterialIndex;

namespace {

class DataMaterialIndex : public FieldReader<DataMaterialIndex>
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
        s.icon = "icons/DataMaterialIndex.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataMaterialIndex::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const OBCNode t = target(ctx, P_IsOther);
        double x = 0;
        if (!scanNumber(value, &x) || !std::isfinite(x))
            x = 0;
        const double i = std::trunc(std::clamp(x, -1e9, 1e9)) + double(ctx.params().i(P_offset));
        if (!t.h || i < 0 || i > 255 || !query(ctx, t, "MATERIAL*DIFFUSE"))
            return;
        const std::string table = "THIS_SCENE*FUNCTION*DataMaterialTable*";
        std::string previous, diffuse, shininess;
        if (!executeCommand(ctx, table + "index GET", &previous) || isError(previous))
            return;
        executeCommand(ctx, table + "index SET " + std::to_string(long(i)));
        executeCommand(ctx, table + "diffuse GET", &diffuse);
        executeCommand(ctx, table + "shininess GET", &shininess);
        executeCommand(ctx, table + "index SET " + previous);
        if (isError(diffuse) || isError(shininess))
            return;
        command(ctx, t, "MATERIAL*DIFFUSE", "SET " + diffuse);
        command(ctx, t, "MATERIAL*AMBIENT", "SET 0 0 0 1");
        command(ctx, t, "MATERIAL*SHININESS", "SET " + general(leadingNumber(shininess) * 100.0, 9));
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datamaterialindex", OBC_VERSION(1, 0, 0), "DataMaterialIndex (a data field selects a material row)", DataMaterialIndex)
