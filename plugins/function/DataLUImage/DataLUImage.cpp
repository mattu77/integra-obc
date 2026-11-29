// DataLUImage (specs/plugins/b4j.md PB4J§10): on a value, the first i whose `Value<i>` equals it
// exactly (case-sensitive, `5` ≠ `5.0`) and whose `Image<i>` is set → TEXTURE*IMAGE of the target =
// Image<i> [V]. No match, or the match without an image → nothing; only an existing texture is
// changed (none is created) [V]. `Value<i>` keeps at most 30 characters (the descriptor's maximum).
#include "DataLUImageParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataLUImage;

namespace {

class DataLUImage : public FieldReader<DataLUImage>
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
        s.icon = "icons/DataLUImage.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataLUImage::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        for (uint32_t i = 0; i < 20; ++i) {
            if (p.str(P_Value0 + 2 * i) != value)
                continue;
            const std::string image(p.str(P_Image0 + 2 * i));
            if (image.empty())
                return; // the match without an image: nothing [V]
            const OBCNode t = target(ctx, P_IsOther);
            if (t.h && query(ctx, t, "TEXTURE*IMAGE"))
                command(ctx, t, "TEXTURE*IMAGE", "SET " + image);
            return;
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataluimage", OBC_VERSION(1, 0, 0), "DataLUImage (a data field looks up a texture image)", DataLUImage)
