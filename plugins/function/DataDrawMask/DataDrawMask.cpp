// DataDrawMask (specs/plugins/b4k.md PB4K§8): a reader of a draw-mask value; 0, 1, 2, 3, 255 and `abc` changed no readable container
// property and the saved container carries no draw-mask field [V]: stored, registered, inert (PB4K-Q5).
#include "DataDrawMaskParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataDrawMask;

namespace {

class DataDrawMask : public FieldReader<DataDrawMask>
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
        s.icon = "icons/DataDrawMask.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataDrawMask::params(); }

    void apply(obc::Context &ctx, std::string_view)
    {
        if (!m_noted) { // once per instance: the effect is not modelled
            m_noted = true;
            ctx.approximate("DataDrawMask: the draw mask target is not known (PB4K-Q5)");
        }
    }

private:
    bool m_noted = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datadrawmask", OBC_VERSION(1, 0, 0), "DataDrawMask (a data field to the draw mask)", DataDrawMask)
