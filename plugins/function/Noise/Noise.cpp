// Noise (specs/plugins/b4h.md PB4H§1): replaces the container's classic texture image by a
// plugin-owned image of 2^(index+1) × 2^(index+1) texels (created when the container has none; the
// other texture fields stay), regenerated on every parameter change and never saved (SCEN v5,
// ABI 1.7). The preset buttons write exactly the measured parameters [V]; the pattern is an
// inferred fractal value noise between ColorBg and ColorFg [I]; Randomize changes no parameter [V]
// and only reseeds OBC's pattern [I]; savetoDB writes no image asset in OBC [D].
#include "NoiseParams.h"

#include <TextureKit.h>

#include <cmath>

using namespace obc::plugins::Noise;
namespace tk = obc::texkit;

namespace {

std::array<float, 4> rgba(const OBCColor &c) { return {c.r, c.g, c.b, c.a}; }

class Noise
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Noise.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Noise::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        generate(ctx);
        return OBC_OK;
    }

    OBCResult execute(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        if (p.revision() != m_revision || m_seed != m_generatedSeed)
            generate(ctx);
        return OBC_OK;
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        int preset = -1;
        switch (index) {
        case P_noiseTypeWave: preset = 0; break;
        case P_noiseTypeClouds: preset = 1; break;
        case P_noiseTypeMarbel: preset = 2; break;
        case P_noiseTypeNoise: preset = 3; break;
        case P_noiseRandomize: ++m_seed; generate(ctx); return;
        case P_savetoDB: ctx.approximate("Noise: savetoDB writes no image asset in OBC (PB4H§1)"); return;
        default: return;
        }
        const tk::NoisePreset n = tk::noisePreset(preset);
        const double v[5] = {n.turbulence1, n.turbulence2, n.turbulence3, n.frequency, n.exponent};
        const uint32_t at[5] = {P_Turbulence1, P_Turbulence2, P_Turbulence3, P_Frequency, P_Exponent};
        for (int k = 0; k < 5; ++k)
            if (!std::isnan(v[k]))
                ctx.setParam(at[k], v[k]);
    }

private:
    void generate(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        const obc::Params p = ctx.params();
        m_revision = p.revision();
        m_generatedSeed = m_seed;
        if (!self.h)
            return;
        if (!ctx.hasTextureServices()) {
            ctx.approximate("Noise: the host has no texture services (SCEN v5)");
            return;
        }
        const int w = tk::sideOf(p.i(P_m_iTexWidth)), h = tk::sideOf(p.i(P_m_iTexHeight));
        tk::NoiseParams n;
        n.factorX = p.f(P_FactorX);
        n.factorY = p.f(P_FactorY);
        n.turbulence1 = p.f(P_Turbulence1);
        n.turbulence2 = p.f(P_Turbulence2);
        n.turbulence3 = int(p.i(P_Turbulence3));
        n.frequency = int(p.i(P_Frequency));
        n.exponent = p.f(P_Exponent);
        n.seed = m_seed;
        const std::vector<uint8_t> px = tk::noise(w, h, int(p.i(P_m_iTexFormat)), n, rgba(p.color(P_ColorFg)), rgba(p.color(P_ColorBg)));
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
    uint32_t m_seed = 0, m_generatedSeed = 0;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.noise", OBC_VERSION(1, 0, 0), "Noise (generated noise texture)", Noise)
