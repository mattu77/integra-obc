// Magnify (specs/plugins/b4e.md PB4E§14, [D] guide; descriptor and storage [V]): the classic-path
// texture of the container is drawn magnified by `scale` about its centre (a draw-time texture
// matrix, adjust_texture) [I]. The Blur / Pixel effects, the alpha and the "source" parent's
// texture lookup of the guide recipe are not modelled: reported approximate. Nothing stored changes.
#include "MagnifyParams.h"

using namespace obc::plugins::Magnify;

namespace {

class Magnify
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Magnify.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Magnify::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        m_scale = p.f(P_scale) > 0 ? p.f(P_scale) : 1;
        ctx.approximate("Magnify: a texture-matrix magnification about the centre; effects / alpha not drawn (PB4E§14)");
        return OBC_OK;
    }

    void adjustTexture(obc::Context &ctx, OBCNode owner, double *affine) const
    {
        if (owner.h != ctx.self().h || ctx.renderEngine() != OBC_ENGINE_V3)
            return;
        // st' = (st − ½)/s + ½ after the existing transform.
        const double k = 1 / m_scale;
        for (int i = 0; i < 6; ++i)
            affine[i] *= (i == 2 || i == 5) ? 1 : k;
        affine[2] = affine[2] * k + 0.5 * (1 - k);
        affine[5] = affine[5] * k + 0.5 * (1 - k);
    }

private:
    double m_scale = 1;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.magnify", OBC_VERSION(1, 0, 0), "Magnify (draws the source texture magnified)", Magnify)
