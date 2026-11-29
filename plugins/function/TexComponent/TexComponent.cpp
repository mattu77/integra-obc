// TexComponent (specs/plugins/b4h.md PB4H§4): a draw-time texel filter of the classic texture in V3
// scenes: Alpha → rgb = `color` (grey), alpha = texel alpha; Color → rgb = texel, alpha = `alpha`;
// Alpha+Color unchanged [V frames]. `force_combine_ext` selects a GL path in the original and has no
// effect [V/I]. V4 scenes draw no classic texture at all [V]. Written as the texture override's
// component filter (SCEN v5); nothing is stored.
#include "TexComponentParams.h"

using namespace obc::plugins::TexComponent;

namespace {

class TexComponent
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TexComponent.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TexComponent::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        const obc::Params p = ctx.params();
        if (!self.h || !ctx.hasTextureServices() || (p.revision() == m_revision && m_written))
            return OBC_OK;
        m_revision = p.revision();
        m_written = true;
        OBCTextureOverride o{};
        o.struct_size = sizeof o;
        o.fields = OBC_TEX_COMPONENT;
        o.component = ctx.renderEngine() == OBC_ENGINE_V3 ? uint32_t(p.i(P_use_component)) : 2u;
        o.grey = float(p.f(P_color));
        o.alpha = float(p.f(P_alpha));
        ctx.setTextureOverride(self, &o);
        return OBC_OK;
    }

private:
    uint64_t m_revision = 0;
    bool m_written = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.texcomponent", OBC_VERSION(1, 0, 0), "TexComp (texel component filter of the classic texture)", TexComponent)
