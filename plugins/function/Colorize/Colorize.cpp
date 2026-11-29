// Colorize (specs/plugins/b4e.md PB4E§6): the children (tree order) fall into colour groups A
// (size_N_a × color_N_a) and B (size_N_b × color_N_b, the Default beyond); `colorize` = k of the
// M = Σ size_N_a children show their B colour, chosen by `anim_type` (Left, Right, Center,
// Left+Right); each shown colour C is written as the child's classic material (diffuse 0.8·C,
// ambient 0.2·C, no specular / emission, shininess 25.6, alpha 1; SCEN.set_material, ABI 1.5).
// Children without a material of their own are skipped [V 11 cases]. The original writes after
// Rebuild and on `colorize` SETs, and its render applies the full model anyway: OBC applies the
// full model in every pass (no live / stored split, PB4D§0).
#include "ColorizeParams.h"

#include <ContainerToolsKit.h>

using namespace obc::plugins::Colorize;
namespace ct = obc::ctools;

namespace {

class Colorize
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Colorize.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Colorize::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        if (!ctx.hasToolServices()) {
            ctx.approximate("Colorize: the host cannot write materials (SCEN v4)");
            return OBC_OK;
        }
        const obc::Params p = ctx.params();
        ct::ColorizeGroup a[10], b[10];
        auto rgba = [&](uint32_t i, float *out) {
            const OBCColor c = p.color(i);
            out[0] = c.r;
            out[1] = c.g;
            out[2] = c.b;
            out[3] = c.a;
        };
        for (uint32_t g = 0; g < 10; ++g) {
            a[g].size = int(p.i(P_size1_a + g));
            b[g].size = int(p.i(P_size1_b + g));
            rgba(P_color1_a + g, a[g].rgba);
            rgba(P_color1_b + g, b[g].rgba);
        }
        float def[4];
        rgba(P_default, def);
        const uint32_t n = ctx.childCount(self);
        const std::vector<ct::ColorizePick> picks = ct::colorize(n, a, b, def, p.i(P_colorize), int(p.i(P_anim_type)));
        for (uint32_t i = 0; i < n; ++i) {
            const OBCNode k = ctx.child(self, i);
            if (!picks[i].touched || !ctx.hasMaterial(k))
                continue;
            const float *c = picks[i].rgba;
            OBCMaterial m{};
            m.struct_size = sizeof m;
            m.diffuse = OBCColor{0.8f * c[0], 0.8f * c[1], 0.8f * c[2], 1};
            m.ambient = OBCColor{0.2f * c[0], 0.2f * c[1], 0.2f * c[2], 1};
            m.specular = OBCColor{0, 0, 0, 1};
            m.emission = OBCColor{0, 0, 0, 1};
            m.shininess = 25.6;
            m.alpha = 1;
            ctx.setMaterial(k, &m);
        }
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.colorize", OBC_VERSION(1, 0, 0), "Colorize (colour groups of the children)", Colorize)
