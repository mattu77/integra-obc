// Data3DObject (specs/plugins/b4k.md PB4K§8): loads the object `Prefix [/] value Suffix` (DefaultObject when not found) into the
// container, optionally starting its animation [D]. Non-resolving names left the container without
// geometry or children [V]; resolving objects were not probed (PB4K-Q7): stored, registered, inert.
#include "Data3DObjectParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::Data3DObject;

namespace {

class Data3DObject : public FieldReader<Data3DObject>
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
        s.icon = "icons/Data3DObject.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Data3DObject::params(); }

    void apply(obc::Context &ctx, std::string_view)
    {
        if (!m_noted) { // once per instance: the effect is not modelled
            m_noted = true;
            ctx.approximate("Data3DObject: loading an object asset into the container is not modelled (PB4K-Q7)");
        }
    }

private:
    bool m_noted = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.data3dobject", OBC_VERSION(1, 0, 0), "Data3DObject (a data field selects an object to load)", Data3DObject)
