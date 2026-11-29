// The ControlSoftclip template field (specs/plugins/c3.md PC3§7.2): no parameters of its own
// besides the field ones. Its field (ControlObject) is the SoftClip plugin of the same container:
// LIST `<id>:#c*FUNCTION*SoftClip*clipFile:avi::::<desc>`, ON SET / GET forwarded there [V].
#include "ControlSoftclipParams.h"

using namespace obc::plugins::ControlSoftclip;

namespace {

class ControlSoftclip
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlSoftclip.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlSoftclip::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlsoftclip", OBC_VERSION(1, 0, 0), "ControlSoftclip (a template field for the SoftClip of its container)", ControlSoftclip)
