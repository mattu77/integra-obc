// OBC Plugin SDK example (SKA§10.2, SKB§7): a shader plugin with a stage
// function. The owner's colour is mixed towards `tint` by `amount`; an
// optional image multiplies the alpha.
#include <obc/plugin.hpp>

#include <string_view>

class ObcExampleTint
{
public:
    enum P : uint32_t { Tint, Amount, Mask, Count };

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = "ObcExampleTint";
        s.displayName = "Example Tint";
        s.folder = "Examples";
        s.icon = "icons/ObcExampleTint.svg";
        s.stage = "stages/ObcExampleTint.glsl";
        return s;
    }
    static const obc::ParamList &params()
    {
        static const obc::ParamList p{obc::colorParam("tint", "Tint", 1, 0.5f, 0, 1), obc::floatParam("amount", "Amount (%)", 50, 0, 100),
                                      obc::imageParam("mask", "Mask")};
        return p;
    }

    // v[0] = tint rgb + amount, v[1].x = 1 when the mask texture is bound.
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        const OBCColor t = p.color(Tint);
        out.uniforms[0] = t.r;
        out.uniforms[1] = t.g;
        out.uniforms[2] = t.b;
        out.uniforms[3] = float(p.f(Amount) / 100);
        if (!p.str(Mask).empty()) {
            const OBCImage img = ctx.resolveImage(p.str(Mask));
            if (img.h) {
                out.texture_count = 1;
                out.images[0] = img;
                out.samplers[0] = OBC_SAMPLER_LINEAR_CLAMP;
                out.uniforms[4] = 1;
            }
        }
        return true;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.example.tint", OBC_VERSION(1, 0, 0), "Example shader plugin", ObcExampleTint)
