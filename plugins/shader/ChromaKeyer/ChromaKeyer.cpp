// The ChromaKeyer shader plugin (specs/plugins/b4g.md PB4G§2.13): a classic shader stage, V3 scenes
// only (accepted in V4 scenes with no effect, as measured, PB4G§0); approximate model, see PB4G§2.13.
#include "ChromaKeyerParams.h"

#include <algorithm>
#include <cmath>
#include <string_view>

using namespace obc::plugins::ChromaKeyer;

namespace {

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

class ChromaKeyer
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ChromaKeyer.svg";
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // V4: accepted, no effect [V] (MultiTextureBlend too)
        s.flags |= OBC_CLASS_STAGE_ALPHA; // the stage lowers alpha: drawn with the blended items (SKA§32)
        s.stage = "stages/ChromaKeyer.glsl";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ChromaKeyer::params(); }

    // v[0] = (blend, invert, 0, 0).
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        const obc::Params p = ctx.params();
        put4(out.uniforms, p.f(P_Blend) / 100, p.b(P_Invert) ? 1 : 0, 0, 0);
        ctx.approximate("ChromaKeyer: no video input, mask 0");
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.chromakeyer", OBC_VERSION(1, 0, 0), "Chroma keyer shader (a video key as the container alpha)", ChromaKeyer)
