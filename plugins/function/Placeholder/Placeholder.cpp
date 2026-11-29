// The Placeholder plugin (specs/plugins/c3.md PC3§9): marks a compositing placeholder container
// for Trio [D]; no field, no LIST line, no ControlObject auto-add (no field_id) [V]. order is
// clamped to 0 … 256 by its descriptor range.
#include "PlaceholderParams.h"

using namespace obc::plugins::Placeholder;

namespace {

class Placeholder
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Placeholder.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Placeholder::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.placeholder", OBC_VERSION(1, 0, 0), "Placeholder (marks a compositing placeholder container)", Placeholder)
