// TextLink (PB4D§4): `doitnow` copies the container's text into every linked text container
// (classic and V4) at once; after `initalize` (sic) the copy is repeated every frame. Targets
// without a text are ignored [V].
#include "TextLinkParams.h"

#include <string>

using namespace obc::plugins::TextLink;

namespace {

class TextLink
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TextLink.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TextLink::params(); }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_initalize)
            m_linked = true;
        else if (index == P_doitnow)
            copy(ctx);
    }

    OBCResult execute(obc::Context &ctx)
    {
        if (m_linked)
            copy(ctx);
        return OBC_OK;
    }

private:
    void copy(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self))
            return;
        const std::string source(ctx.text(self));
        const obc::Params p = ctx.params();
        for (uint32_t i = P_container_1; i <= P_container_10; ++i) {
            OBCNode n = p.node(i);
            if (!n.h)
                n = ctx.containerParam(i);
            if (!n.h || n.h == self.h || !ctx.hasText(n))
                continue;
            if (ctx.text(n) != source)
                ctx.setText(n, source);
        }
    }

    bool m_linked = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.textlink", OBC_VERSION(1, 0, 0), "Textlink (copies its text into linked containers)", TextLink)
