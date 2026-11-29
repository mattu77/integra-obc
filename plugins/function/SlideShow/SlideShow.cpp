// SlideShow (specs/plugins/b4h.md PB4H§8): the direct children k = 0 … n−1 fade in over
// [100k, 100k + 100] of b = blend_value + 100·start_with and out (fade_out On, or Last for the last
// child) over the next 100; active while 100k ≤ b < 100(k + 2); use_offset puts child k at
// k·(x, y, z)_offset [V 24 cases]. The original writes active / alpha / position in its save-time
// render (live GETs stay); OBC writes them in every pass (no live / stored split, PB4D§0).
// `initialize` adds the children's Alpha in the original; OBC's alpha write switches it on [V/I].
#include "SlideShowParams.h"

#include <TextureKit.h>

using namespace obc::plugins::SlideShow;
namespace tk = obc::texkit;

namespace {

class SlideShow
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/SlideShow.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::SlideShow::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const uint32_t n = ctx.childCount(self);
        const std::vector<tk::Slide> slides = tk::slideShow(int(n), p.f(P_blend_value), int(p.i(P_fade_out)), int(p.i(P_start_with)));
        const bool offset = p.b(P_use_offset);
        for (uint32_t k = 0; k < n; ++k) {
            const OBCNode c = ctx.child(self, k);
            OBCTransform t{};
            t.struct_size = sizeof t;
            t.active = slides[k].active ? 1 : 0;
            t.alpha = slides[k].alpha / 100.0;
            t.alpha_on = 1;
            uint32_t fields = OBC_TF_ACTIVE | OBC_TF_ALPHA;
            if (offset) {
                t.position = OBCVec3{k * p.f(P_x_offset), k * p.f(P_y_offset), k * p.f(P_z_offset)};
                fields |= OBC_TF_POSITION;
            }
            ctx.setTransform(c, fields, t);
        }
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.slideshow", OBC_VERSION(1, 0, 0), "Slideshow (blends the children in turn)", SlideShow)
