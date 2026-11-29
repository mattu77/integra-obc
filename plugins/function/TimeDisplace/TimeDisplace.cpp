// TimeDisplace (specs/plugins/b4e.md PB4E§10; the guide's "Time Displacement"): `execute` box-filters
// the grey image to image_width × image_height and walks its pixels from the bottom row up, left to
// right; pixel i gives the i-th selected container (the animated children, or the animated subtree
// depth-first; tree order or by name; Including / Excluding name filters) the time offset
// range·v/255 + offset frames (50 fps), with the threshold actions Skip / Visible / Invisible;
// selected containers left without a pixel are switched off [V 16 cases]. The offsets go to
// SCEN.set_time_offset (ABI 1.5). `cont_offset` changed nothing in the original (PB4E-Q5).
#include "TimeDisplaceParams.h"

#include <ContainerToolsKit.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace obc::plugins::TimeDisplace;
namespace ct = obc::ctools;

namespace {

class TimeDisplace
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TimeDisplace.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TimeDisplace::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_filter_string) {
            const std::string_view v = ctx.params().str(P_filter_string);
            const std::string cut = ct::cutCodePoints(v, 120);
            if (cut.size() != v.size())
                ctx.setParamText(P_filter_string, cut);
        }
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        const OBCNode self = ctx.self();
        if (index != P_execute || !self.h)
            return;
        if (!ctx.hasToolServices()) {
            ctx.approximate("TimeDisplace: the host has no time offsets (SCEN v4)");
            return;
        }
        const obc::Params p = ctx.params();
        // The selected containers.
        std::vector<OBCNode> sel;
        const bool recursive = p.i(P_tree_read) == 1;
        collect(ctx, self, recursive, sel);
        const int filter = int(p.i(P_filter_type));
        const std::string pattern(p.str(P_filter_string));
        if (filter != 0)
            sel.erase(std::remove_if(sel.begin(), sel.end(),
                                     [&](OBCNode n) { return ct::wildcardMatch(pattern, ctx.name(n)) != (filter == 1); }),
                      sel.end());
        if (p.i(P_pixel_ref) == 1)
            std::stable_sort(sel.begin(), sel.end(), [&](OBCNode a, OBCNode b) { return ctx.name(a) < ctx.name(b); });
        // The pixels.
        ct::DisplaceInput in;
        in.invert = p.b(P_invert);
        in.thresholdAction = int(p.i(P_threshold_action));
        in.threshold = int(p.i(P_threshold));
        in.range = p.f(P_range);
        in.offset = p.f(P_offset);
        const int w = int(p.i(P_image_width)), h = int(p.i(P_image_height));
        bool image = false;
        if (const OBCAssetApi *assets = obc::Host::get().assets()) {
            const OBCImage img = ctx.resolveImage(p.str(P_image));
            OBCImageInfo info{};
            info.struct_size = sizeof info;
            size_t stride = 0;
            const uint8_t *px = img.h && assets->image_info(ctx.raw(), img, &info) == OBC_OK
                                    ? assets->image_pixels(ctx.raw(), img, OBC_PIXELS_RGBA8, &stride)
                                    : nullptr;
            if (px && info.width > 0 && info.height > 0) {
                std::vector<uint8_t> grey(size_t(info.width) * size_t(info.height));
                for (int y = 0; y < info.height; ++y)
                    for (int x = 0; x < info.width; ++x) {
                        const uint8_t *q = px + size_t(y) * stride + size_t(x) * 4;
                        grey[size_t(y) * size_t(info.width) + size_t(x)] = uint8_t((q[0] + q[1] + q[2] + 1) / 3); // grey [I]
                    }
                in.pixels = ct::boxFilterBottomUp(grey, info.width, info.height, w, h);
                image = true;
                assets->release_pixels(ctx.raw(), img);
            }
        }
        if (!image) {
            for (OBCNode n : sel)
                ctx.setTimeOffset(n, 0); // no image: offsets 0 [V]
            return;
        }
        const std::vector<ct::DisplaceResult> r = ct::timeDisplace(in, sel.size());
        for (size_t i = 0; i < sel.size(); ++i) {
            ctx.setTimeOffset(sel[i], r[i].seconds);
            ctx.setActive(sel[i], r[i].active);
        }
    }

private:
    static void collect(const obc::Context &ctx, OBCNode n, bool recursive, std::vector<OBCNode> &out)
    {
        for (uint32_t i = 0, c = ctx.childCount(n); i < c; ++i) {
            const OBCNode k = ctx.child(n, i);
            if (ctx.hasAnimation(k))
                out.push_back(k);
            if (recursive)
                collect(ctx, k, true, out);
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.timedisplace", OBC_VERSION(1, 0, 0), "Time Displacement (animation time offsets from an image)", TimeDisplace)
