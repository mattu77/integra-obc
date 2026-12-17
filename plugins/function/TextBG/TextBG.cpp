// The TextBG function plugin (specs/plugins/text-functions.md, PTX§3), moved
// from the renderer (SKM§3.4): sizes a background to a target's bounding box.
#include "TextBGParams.h"

#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::TextBG;

namespace {

class TextBG
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TextBG.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TextBG::params(); }

    void onLoad(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (self.h)
            m_generation = ctx.geometryInfo(self).generation;
    }

    void onParamChanged(obc::Context &ctx, uint32_t name)
    {
        if (m_inChange)
            return;
        m_inChange = true;
        const obc::Params p = ctx.params();
        // Lock Margins: setting the left margin set the right one too, top and
        // bottom kept [V one case]; the pairs left/right and top/bottom [I].
        if (p.f(P_m_bLockMargins) != 0) {
            static const uint32_t pairs[4][2] = {{P_m_iLeftMargin, P_m_iRightMargin},
                                                 {P_m_iTopMargin, P_m_iBottomMargin},
                                                 {P_m_fLeftMargin, P_m_fRightMargin},
                                                 {P_m_fTopMargin, P_m_fBottomMargin}};
            for (const auto &[a, b] : pairs) {
                if (name == a)
                    ctx.setParam(b, p.f(a));
                else if (name == b)
                    ctx.setParam(a, p.f(b));
            }
        }
        // Switching precision off truncates the floats into the ints [V]; on
        // copies the ints into the floats [I].
        if (name == P_m_bHighPrecision) {
            static const uint32_t sides[4][2] = {{P_m_iRightMargin, P_m_fRightMargin},
                                                 {P_m_iLeftMargin, P_m_fLeftMargin},
                                                 {P_m_iBottomMargin, P_m_fBottomMargin},
                                                 {P_m_iTopMargin, P_m_fTopMargin}};
            for (const auto &[i, f] : sides) {
                if (p.f(name) != 0)
                    ctx.setParam(f, p.f(i));
                else
                    ctx.setParam(i, std::trunc(p.f(f)));
            }
        }
        m_inChange = false;
    }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        // Replacing the background geometry stopped the updates [V].
        if (ctx.geometryInfo(self).generation != m_generation)
            return OBC_OK;
        const obc::Params p = ctx.params();
        OBCNode target{0};
        const int which = int(p.i(P_m_iWhichTextContainer));
        const int index = int(ctx.index(self));
        switch (which) {
        case 0:
            target = index > 0 ? ctx.sibling(self, uint32_t(index - 1)) : OBCNode{0};
            break;
        case 1:
            target = ctx.parent(self);
            break;
        case 2:
            target = uint32_t(index + 1) < ctx.siblingCount(self) ? ctx.sibling(self, uint32_t(index + 1)) : OBCNode{0};
            break;
        default:
            target = ctx.containerParam(P_m_pszContainer);
            break;
        }
        if (p.f(P_m_bEnableSubstring) != 0)
            ctx.approximate("TextBG substring option ignored (PL-Q6)");

        // T: the target's box. PARENT: the parent's OWN geometry box (plugin geometry, image
        // quad, text) in its own space — never its subtree, never its scaling (PTX§3.1 [V]); a
        // parent with neither geometry nor image: nothing is written at all [V]. PREV / NEXT /
        // OTHER: the target's box in the background's parent space (position + (box − centre)
        // × scaling) [V]. No target: a box of size 0 at the origin (PTX§3.1 `km_def` [V]).
        double lo[2] = {0, 0}, hi[2] = {0, 0};
        bool marginsOnly = false; // a hidden target: margins only, whatever Keep Margins [V PTX§3]
        if (which == 1 && target.h) {
            const OBCBox tb = ctx.geometryBox(target);
            if (!tb.valid)
                return OBC_OK;
            for (int k = 0; k < 2; ++k) {
                lo[k] = tb.min[k];
                hi[k] = tb.max[k];
            }
        } else if (target.h) {
            const OBCBox tb = ctx.box(target, self);
            const OBCVec3 ps = ctx.position(target), s = ctx.scaling(target), c = ctx.center(target);
            const double pp[2] = {ps.x, ps.y}, ss[2] = {s.x, s.y}, cc[2] = {c.x, c.y};
            for (int k = 0; k < 2; ++k) {
                if (!tb.valid) { // a hidden target without children: margins only, around its position
                    lo[k] = hi[k] = pp[k];
                    marginsOnly = true;
                    continue;
                }
                const double a = pp[k] + ss[k] * (tb.min[k] - cc[k]), b = pp[k] + ss[k] * (tb.max[k] - cc[k]);
                lo[k] = std::min(a, b);
                hi[k] = std::max(a, b);
            }
        }
        const bool hp = p.f(P_m_bHighPrecision) != 0;
        auto margin = [&](uint32_t f, uint32_t i) { return hp ? p.f(f) : double(int(p.i(i))); };
        const double L = margin(P_m_fLeftMargin, P_m_iLeftMargin), R = margin(P_m_fRightMargin, P_m_iRightMargin),
                     B = margin(P_m_fBottomMargin, P_m_iBottomMargin), U = margin(P_m_fTopMargin, P_m_iTopMargin);
        // A box of width 0 (an empty text, no target): 2·(L + R) with Always Keep Margins, else
        // 0.005; the height keeps the normal formula (PTX§3.1 [V]). A hidden target (no box at
        // all) gave the margins with Keep Margins on (PTX§3 `tbg_t_hidden` [V]); its probe scene
        // stores Keep Margins 0 (the first-save oddity), so it keeps the margins either way [I].
        const double tw = hi[0] - lo[0];
        const double width = tw != 0 || marginsOnly ? tw + 2 * (L + R) : p.f(P_m_bKeepMargins) != 0 ? 2 * (L + R) : 0.005;
        const double height = hi[1] - lo[1] + 2 * (B + U);
        const double cx = (lo[0] + hi[0]) / 2 + (R - L), cy = (lo[1] + hi[1]) / 2 + (U - B);
        // Hide On Empty: hidden exactly when the target is a text whose string is empty (a space
        // is not empty); no target and other targets: shown (PTX§3.1 [V]). Without Hide On Empty
        // ACTIVE is left alone.
        if (p.f(P_m_bHideOnEmpty) != 0)
            ctx.setActive(self, !(target.h && ctx.hasText(target) && ctx.text(target).empty()));
        const int dir = int(p.i(P_m_iDirection));
        const bool doX = dir == 0 || dir == 2, doY = dir == 1 || dir == 2;
        OBCVec3 pos = ctx.position(self);
        if (doX)
            pos.x = cx;
        if (doY)
            pos.y = cy;
        if (int(p.i(P_m_iSizeParam)) == 1) {
            // SCALE: scaling = wanted size / own geometry size; geometry left alone [V].
            const OBCBox own = ctx.geometryBox(self);
            OBCVec3 s = ctx.scaling(self);
            if (own.valid) {
                const double gw = own.max[0] - own.min[0], gh = own.max[1] - own.min[1];
                if (doX && gw > 0)
                    s.x = width / gw;
                if (doY && gh > 0)
                    s.y = height / gh;
            }
            ctx.setScaling(self, s);
        } else {
            if (doX)
                ctx.setGeometryParam(self, "width", width);
            if (doY)
                ctx.setGeometryParam(self, "height", height);
        }
        ctx.setPosition(self, pos);
        return OBC_OK;
    }

private:
    int m_generation = 0;
    bool m_inChange = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.textbg", OBC_VERSION(1, 0, 0), "Text BG function (sizes a background to a text)", TextBG)
