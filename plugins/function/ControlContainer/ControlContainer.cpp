// The ControlContainer template fields (specs/plugins/c2.md PC2§4): switches that expose the
// container's visibility, geometry and transformation groups as sub-fields `<id>.active`,
// `<id>.geom`, `<id>.position|rotation|scaling` (one triplet per group, the axis switches set its
// range; a `<group>_kframe` key name moves the location to that stop key's VALUE). The fields
// are listed, read and written by ControlObject (PCT§4, PC2§6); the plugin itself only holds the
// parameters.
#include "ControlContainerParams.h"

namespace {

class ControlContainer
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = obc::plugins::ControlContainer::Name;
        s.displayName = obc::plugins::ControlContainer::DisplayName;
        s.folder = obc::plugins::ControlContainer::Folder;
        s.icon = "icons/ControlContainer.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = obc::plugins::ControlContainer::EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlContainer::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlcontainer", OBC_VERSION(1, 0, 0), "ControlContainer (template fields for a container)", ControlContainer)
