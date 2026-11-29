// DataInterpolate (specs/plugins/b4i.md PB4I§14): `result` = the field value × 2 (type Two) or
// × 10 (Ten) as `%f` [V]; non-numeric → 0. Written when resScope is Global (Local: invisible,
// PB4I§0). `ranges` is not used [D].
#include "DataInterpolateParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataInterpolate;

namespace {

class DataInterpolate : public FieldReader<DataInterpolate>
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
        s.icon = "icons/DataInterpolate.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataInterpolate::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const double factor = p.i(P_type) == 1 ? 10.0 : 2.0;
        writeField(ctx, p.str(P_result), fixed(leadingNumber(value) * factor + 0.0, 6), p.i(P_resScope) == 1);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datainterpolate", OBC_VERSION(1, 0, 0), "DataInterpolate (a scaled data field)", DataInterpolate)
