// The TrioScroll geometry (specs/plugins/b2-geometry.md PB2G§4, specs/plugins/b4m.md PB4M§12): Viz
// Trio credits / crawl. As loaded it draws its bounds outline when showBounds: four 1-unit bars,
// 16 vertices / 4 primitives, box (w + 2) × (h + 2) [V]. Adding it creates the children
// `active_elements`, `base_elements`, `prototypes` (inactive) [V PB2G§4].
// `init` (and every later parameter change once initialised) lays the elements out [V PB4M§12, 12
// cases]: the children of base_elements are copied into active_elements as `active_element_<i>`
// (stored in reverse order: each copy goes first), base_elements is parked at (100000, 100000);
// Up (mode 0): active_elements at y = −height/2 + startPos, element i centred at y = −(the extents
// before it) − spaceBefore_i − h_i/2, an extent being spaceBefore + h + spaceAfter + `spacing`
// (TrioScrollElement's spaces); Down mirrors y; Left (Crawl): active_elements at x = width/2 and the
// elements along +x by their widths; Right mirrors x. `alignment` Left/Bottom puts the element's
// left edge at 0 (+w/2), Right/Top its right edge (−w/2) [V Up]; for Left / Right the same on y
// (bottom / top edge) [I]; startPos along the crawl direction [I]. currentPos = startPos [V].
// The scrolling over time (speed per field, progress, easepoints, loop, commands) is not run
// (PB4M-Q1: a `progress` SET hung the original; OBC only stores it).
#include "TrioScrollParams.h"

#include <BoundsOutline.h>

#include <string>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::TrioScroll;

namespace {

OBCNode childNamed(obc::Context &ctx, OBCNode n, std::string_view name)
{
    const uint32_t k = ctx.childCount(n);
    for (uint32_t i = 0; i < k; ++i)
        if (ctx.name(ctx.child(n, i)) == name)
            return ctx.child(n, i);
    return OBCNode{0};
}

} // namespace

class TrioScrollGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TrioScroll.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TrioScroll::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        if (p.flag(P_showBounds))
            boundsOutline(m, p.number(P_width), p.number(P_height));
        m.finish();
        return OBC_OK;
    }

    void onLoad(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasNodeCreation())
            return;
        // The created structure [V PB2G§4], when missing.
        const char *names[3] = {"active_elements", "base_elements", "prototypes"};
        for (uint32_t i = 0; i < 3; ++i)
            if (!childNamed(ctx, self, names[i]).h) {
                const OBCNode n = ctx.createNode(self, ctx.childCount(self), names[i]);
                if (n.h && i == 2)
                    ctx.setActive(n, false);
            }
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_init)
            init(ctx);
        else if (index != P_reload)
            ctx.approximate("TrioScroll: the scroll run (start / stop / continue / commands) is not implemented (PB4M-Q1)");
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_currentPos || index == P_progress || index == P_totalTime || index == P_commandResult)
            return;
        const OBCNode act = ctx.self().h ? childNamed(ctx, ctx.self(), "active_elements") : OBCNode{0};
        if (act.h && ctx.childCount(act) > 0) // initialised
            layout(ctx);
    }

private:
    static void init(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        const OBCNode base = childNamed(ctx, self, "base_elements"), act = childNamed(ctx, self, "active_elements");
        if (!base.h || !act.h || !ctx.hasTreeEdits())
            return;
        while (ctx.childCount(act) > 0)
            if (ctx.removeNode(ctx.child(act, 0)) != OBC_OK)
                return;
        const uint32_t n = ctx.childCount(base);
        for (uint32_t i = 0; i < n; ++i) {
            const OBCNode c = ctx.copyNode(ctx.child(base, i), act, 0); // each copy first: stored 2, 1, 0 [V]
            if (c.h)
                ctx.setName(c, "active_element_" + std::to_string(i));
        }
        ctx.setPosition(base, OBCVec3{100000, 100000, 0});
        layout(ctx);
    }

    static void layout(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        const OBCNode act = childNamed(ctx, self, "active_elements");
        if (!act.h)
            return;
        const obc::Params p = ctx.params();
        const int mode = int(p.i(P_mode)), align = int(p.i(P_alignment));
        const double w = p.f(P_width), h = p.f(P_height), start = p.f(P_startPos), spacing = p.f(P_spacing);
        const bool vertical = mode == 0 || mode == 1;
        // active_elements: at the entry edge, moved by startPos along the motion [V Up; I others].
        OBCVec3 ap{0, 0, 0};
        switch (mode) {
        case 0: ap.y = -h / 2 + start; break;
        case 1: ap.y = h / 2 - start; break;
        case 2: ap.x = w / 2 - start; break;
        default: ap.x = -w / 2 + start; break;
        }
        ctx.setPosition(act, ap);
        const OBCClass ecls = ctx.findClass(OBC_KIND_CONTAINER_FUNCTION, "TrioScrollElement");
        const int32_t iBefore = ecls.h ? ctx.paramIndex(ecls, "spaceBefore") : -1, iAfter = ecls.h ? ctx.paramIndex(ecls, "spaceAfter") : -1;
        // The copies are in reverse order: active_element_i is child n − 1 − i.
        const uint32_t n = ctx.childCount(act);
        double run = 0;
        for (uint32_t i = 0; i < n; ++i) {
            const OBCNode e = ctx.child(act, n - 1 - i);
            double before = 0, after = 0;
            const OBCInstance f = ctx.functionInstance(e, "TrioScrollElement");
            if (f.h && iBefore >= 0 && iAfter >= 0) {
                const obc::Params ep = ctx.paramsOf(f);
                before = ep.f(uint32_t(iBefore));
                after = ep.f(uint32_t(iAfter));
            }
            const OBCBox b = ctx.box(e);
            const double ex = b.valid ? b.max[0] - b.min[0] : 0, ey = b.valid ? b.max[1] - b.min[1] : 0;
            const double cx = b.valid ? (b.min[0] + b.max[0]) / 2 : 0, cy = b.valid ? (b.min[1] + b.max[1]) / 2 : 0;
            const double extent = vertical ? ey : ex;
            const double centre = run + before + extent / 2;
            run += before + extent + after + spacing;
            // Across the motion: the alignment of the element's edge [V Up; I crawl].
            const double across = vertical ? ex : ey;
            const double off = align == 1 ? across / 2 : align == 3 ? -across / 2 : 0;
            OBCVec3 pos{0, 0, 0};
            if (vertical) {
                pos.y = (mode == 0 ? -centre : centre) - cy;
                pos.x = off - cx;
            } else {
                pos.x = (mode == 2 ? centre : -centre) - cx;
                pos.y = off - cy;
            }
            ctx.setPosition(e, pos);
        }
        if (p.f(P_currentPos) != start)
            ctx.setParam(P_currentPos, start);
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.trioscroll", OBC_VERSION(1, 0, 0), "TrioScroll credits geometry (bounds outline, element layout)", TrioScrollGeometry)
