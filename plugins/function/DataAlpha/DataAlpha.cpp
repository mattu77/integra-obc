// DataAlpha (specs/plugins/b4j.md PB4J§2): the field value mapped in single precision (dataMin/Max →
// valMin/Max, clamp after the map, PB4J§1) into ALPHA*ALPHA of the target. Only an existing Alpha
// function is written (none: nothing, no alpha is created) [V]; the alpha property clamps to 0 … 100
// itself. A value whose first token is not a number changes nothing [V].
#include "DataAlphaParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataAlpha;

namespace {

class DataAlpha : public FieldReader<DataAlpha>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false; // [I] a parameter change does not re-apply the field

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataAlpha.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataAlpha::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        double x = 0;
        const OBCNode t = target(ctx, P_IsOther);
        if (!t.h || !scanNumber(value, &x))
            return;
        const std::string v = floatText(mapSingle(x, p.f(P_dataMin), p.f(P_dataMax), p.f(P_valMin), p.f(P_valMax), p.b(P_clamp)));
        if (!command(ctx, t, "ALPHA*ALPHA", "SET " + v)) // a draw-only host: the host's alpha
            setProperty(ctx, t, "ALPHA*ALPHA", v);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataalpha", OBC_VERSION(1, 0, 0), "DataAlpha (a data field into the alpha)", DataAlpha)
