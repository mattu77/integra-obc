// TrioScrollElement (specs/plugins/b4m.md PB4M§12): the per-element settings of a TrioScroll
// (PB2G§4) element — spaceBefore / spaceAfter, used by the TrioScroll layout [V], and five
// easepoints (slow down over out_length, pause pause_time s (−1 indefinitely), speed up over
// in_length, aligning element_alignment of the element with screen_alignment of the area) [D].
// The plugin itself does nothing: TrioScroll reads its parameters; the easepoints need the scroll
// run, which OBC does not implement (PB4M-Q1).
#include "TrioScrollElementParams.h"

using namespace obc::plugins::TrioScrollElement;

namespace {

class TrioScrollElement
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TrioScrollElement.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TrioScrollElement::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.trioscrollelement", OBC_VERSION(1, 0, 0), "TrioScrollElement (spaces and easepoints of a TrioScroll element)", TrioScrollElement)
