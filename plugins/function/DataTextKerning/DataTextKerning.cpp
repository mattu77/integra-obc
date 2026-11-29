// DataTextKerning (specs/plugins/b4j.md PB4J§16): the first number of the value (strtod prefix:
// `1 2` → 1, `3x` → 3) into the classic text's GEOM*KERNING; a value that is not a number (`abc`, "")
// writes **1** [V V3]. A V4 text has no readable KERNING (invalid command): the write is refused there
// and the effect stays unknown [?] (PB4J-Q6). The hidden stored `RebuildNow` is kept as stored.
#include "DataTextKerningParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataTextKerning;

namespace {

class DataTextKerning : public FieldReader<DataTextKerning>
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
        s.icon = "icons/DataTextKerning.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataTextKerning::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const OBCNode t = target(ctx, P_IsOther);
        double k = 1;
        if (!t.h || !ctx.hasText(t))
            return;
        if (!scanNumber(value, &k))
            k = 1;
        const std::string v = floatText(float(k));
        std::string reply;
        // The interpreter's classic text (stored); the host's own text spacing as well, so that a
        // draw-only host and the interpreter's mirror lay out the same tracking.
        command(ctx, t, "GEOM*KERNING", "SET " + v, &reply);
        if (reply.empty() || !isError(reply))
            ctx.setGeometryParam(t, "KERNING", double(float(k)));
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datatextkerning", OBC_VERSION(1, 0, 0), "DataTextKerning (a data field into the text kerning)", DataTextKerning)
