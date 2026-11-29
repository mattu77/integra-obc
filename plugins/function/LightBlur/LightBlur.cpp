// LightBlur (specs/plugins/b4h.md PB4H§2): a plugin-owned texture image of 2^(index+1) texels per
// axis replacing the container's (not saved, SCEN v5), a round Gaussian spot
// c = mix(End, Start, g), g = exp(−96·(1 − Spread/100)·d²) about (PosX, PosY)/100 (v up) — the fit
// of the measured profiles [V/I]; Spread 100 is the uniform Start colour [V]. Formats: RgbA keeps
// the colours' alpha, Alpha draws white × g [V]; the luminance formats a grey [I]. savetoDB writes
// no image asset in OBC [D].
#include "LightBlurParams.h"

#include <TextureKit.h>

using namespace obc::plugins::LightBlur;
namespace tk = obc::texkit;

namespace {

std::array<float, 4> rgba(const OBCColor &c) { return {c.r, c.g, c.b, c.a}; }

class LightBlur
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/LightBlur.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::LightBlur::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        generate(ctx);
        return OBC_OK;
    }

    OBCResult execute(obc::Context &ctx)
    {
        if (ctx.params().revision() != m_revision)
            generate(ctx);
        return OBC_OK;
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_savetoDB)
            ctx.approximate("LightBlur: savetoDB writes no image asset in OBC (PB4H§2)");
    }

private:
    void generate(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        const obc::Params p = ctx.params();
        m_revision = p.revision();
        if (!self.h)
            return;
        if (!ctx.hasTextureServices()) {
            ctx.approximate("LightBlur: the host has no texture services (SCEN v5)");
            return;
        }
        const int w = tk::sideOf(p.i(P_m_iTexWidth)), h = tk::sideOf(p.i(P_m_iTexHeight));
        const std::vector<uint8_t> px = tk::lightBlur(w, h, int(p.i(P_m_iTexFormat)), p.f(P_m_fPosX), p.f(P_m_fPosY), p.f(P_m_fAlpha),
                                                      rgba(p.color(P_m_ColorLight)), rgba(p.color(P_m_ColorBg)));
        OBCTextureOverride o{};
        o.struct_size = sizeof o;
        o.fields = OBC_TEX_IMAGE;
        o.width = w;
        o.height = h;
        o.pixels = px.data();
        o.stride = size_t(w) * 4;
        ctx.setTextureOverride(self, &o);
    }

    uint64_t m_revision = ~0ull;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.lightblur", OBC_VERSION(1, 0, 0), "Light Blur (generated light spot texture)", LightBlur)
