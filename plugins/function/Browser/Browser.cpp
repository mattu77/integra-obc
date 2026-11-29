// Browser (specs/plugins/b4h.md PB4H§9): a web page rendered into the container texture in the
// original. OBC keeps the descriptor and the stored parameters only: no web backend, and never a
// network access — the default `url` is not loaded (an opt-in backend can come later) [D].
#include "BrowserParams.h"

using namespace obc::plugins::Browser;

namespace {

class Browser
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Browser.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Browser::params(); }

    void onButton(obc::Context &ctx, uint32_t)
    {
        ctx.approximate("Browser: no web backend in OBC; no page is loaded (PB4H§9) [D]");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.browser", OBC_VERSION(1, 0, 0), "Browser (web page texture; descriptor and storage only)", Browser)
