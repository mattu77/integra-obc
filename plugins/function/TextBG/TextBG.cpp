// The TextBG function plugin (specs/plugins/text-functions.md, PTX§3), moved
// from the renderer (SKM§3.4): sizes a background to a target's bounding box,
// with the background's own SCALING / CENTER (PTX§3.2) and the panel's SHOW
// flags (gui_status, PTX§3.2 GUI table).
#include "TextBGParams.h"

#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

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
        // The High Precision value as last handled, per background: the interpreter re-reads
        // a container after each SET (a new instance whose on_load already sees the new value),
        // so it is kept by location, seeded once from the scene as loaded.
        if (self.h)
            if (const std::string_view loc = ctx.location(self); !loc.empty()) {
                const std::lock_guard<std::mutex> lock(precisionMutex());
                precisionByLocation().emplace(std::string(loc), ctx.params().f(P_m_bHighPrecision) != 0);
            }
    }

    void onParamChanged(obc::Context &ctx, uint32_t name)
    {
        if (m_inChange)
            return;
        m_inChange = true;
        const obc::Params p = ctx.params();
        // The plugin's own writes are stored like a SET (the engine saves the locked pair and
        // the truncated ints [V PTX§3]): through the interpreter where there is one (its nested
        // on_param_changed returns at m_inChange), in the instance in any case.
        auto setCompanion = [&](uint32_t index, double v) {
            ctx.setParam(index, v);
            const OBCNode self = ctx.self();
            const std::string_view loc = self.h ? ctx.location(self) : std::string_view();
            if (loc.empty())
                return;
            const bool integer = index >= P_m_iRightMargin && index <= P_m_iTopMargin;
            char value[64];
            std::snprintf(value, sizeof value, integer ? "%.0f" : "%.9g", v);
            std::string reply;
            ctx.executeCommand(std::string(loc) + "*FUNCTION*" + Name + "*" + std::string(params().data()[index].name.ptr, params().data()[index].name.len) + " SET " + value, &reply);
        };
        // Lock Margins: setting the left margin set the right one too, top and
        // bottom kept [V one case]; the pairs left/right and top/bottom [I].
        if (p.f(P_m_bLockMargins) != 0) {
            static const uint32_t pairs[4][2] = {{P_m_iLeftMargin, P_m_iRightMargin},
                                                 {P_m_iTopMargin, P_m_iBottomMargin},
                                                 {P_m_fLeftMargin, P_m_fRightMargin},
                                                 {P_m_fTopMargin, P_m_fBottomMargin}};
            for (const auto &[a, b] : pairs) {
                if (name == a && p.f(b) != p.f(a))
                    setCompanion(b, p.f(a));
                else if (name == b && p.f(a) != p.f(b))
                    setCompanion(a, p.f(b));
            }
        }
        // Switching precision off truncates the floats into the ints [V]; on
        // copies the ints into the floats [I].
        // Only a real switch: the subtitle probes SET High Precision 0 on a background that
        // had it off, and the int margins stayed (PTX§3.2 `u_case` [V]).
        const bool hpNow = p.f(P_m_bHighPrecision) != 0;
        bool hpSwitched = false;
        if (const OBCNode self = ctx.self(); self.h)
            if (const std::string_view loc = ctx.location(self); !loc.empty()) {
                const std::lock_guard<std::mutex> lock(precisionMutex());
                auto [it, added] = precisionByLocation().emplace(std::string(loc), hpNow);
                hpSwitched = name == P_m_bHighPrecision && !added && it->second != hpNow;
                it->second = hpNow;
            }
        if (hpSwitched) {
            static const uint32_t sides[4][2] = {{P_m_iRightMargin, P_m_fRightMargin},
                                                 {P_m_iLeftMargin, P_m_fLeftMargin},
                                                 {P_m_iBottomMargin, P_m_fBottomMargin},
                                                 {P_m_iTopMargin, P_m_fTopMargin}};
            for (const auto &[i, f] : sides) {
                if (p.f(name) != 0) {
                    if (p.f(f) != p.f(i))
                        setCompanion(f, p.f(i));
                } else if (p.f(i) != std::trunc(p.f(f))) {
                    setCompanion(i, std::trunc(p.f(f)));
                }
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
        const int which = int(p.i(P_m_iWhichTextContainer));
        const OBCNode target = targetOf(ctx, self, which);
        if (p.f(P_m_bEnableSubstring) != 0)
            ctx.approximate("TextBG substring option ignored");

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
        // Hide On Empty: with a text target, hidden exactly when its string is empty (a space is
        // not empty) and shown again when it is not (PTX§3.1 [V]). No target or a target that is
        // not a text: ACTIVE is left alone, so a background hidden by the user stays hidden
        // (PTX§3.1 item 5; every measured case is consistent with it [I]). Without Hide On
        // Empty ACTIVE is left alone too.
        if (p.f(P_m_bHideOnEmpty) != 0 && target.h && ctx.hasText(target))
            ctx.setActive(self, !ctx.text(target).empty());
        const int dir = int(p.i(P_m_iDirection));
        const bool doX = dir == 0 || dir == 2, doY = dir == 1 || dir == 2;
        // The background's own SCALING S and CENTER c (as CENTER GET answers it) before the
        // plugin runs (PTX§3.2 [V]). The engine draws position + S·(v − c).
        const OBCVec3 S = ctx.scaling(self), c = ctx.center(self);
        OBCVec3 pos = ctx.position(self);
        // A background geometry drawn off its origin: a Noggi with hAlignment 0 (x ∈ [0, w]) /
        // 2 ([−w, 0]) or vAlignment 0 (y ∈ [0, h]) / 2 ([−h, 0]) (RG§1). TextBG fits its drawn
        // box, so the position moves by that box's centre (RX§1.5.6 [S]: x = T.left − 2·L,
        // y = T.top + 2·U at S 1, c 0); with S ≠ 1 or c ≠ 0 the centre is scaled like any
        // vertex, keeping PTX§3.2's drawn centre [I]. `alignOffset(w, h)`: that centre in object
        // units for a geometry of w × h. The Noggi's stretch (shear) does not enter: the stored
        // x follows T.left − 2·L exactly (RX§1.5.6) [I: the stretch of those backgrounds unknown].
        const OBCGeometryInfo gi = ctx.geometryInfo(self);
        const bool noggi = gi.source == OBC_GEOMETRY_PLUGIN && obc::view(gi.plugin_name) == "Noggi";
        const int hAlign = noggi ? int(ctx.geometryParam(self, "hAlignment", 1)) : 1;
        const int vAlign = noggi ? int(ctx.geometryParam(self, "vAlignment", 1)) : 1;
        auto alignOffset = [&](double w, double h) {
            const double dx = hAlign == 0 ? w / 2 : hAlign == 2 ? -w / 2 : 0;
            const double dy = vAlign == 0 ? h / 2 : vAlign == 2 ? -h / 2 : 0;
            return std::pair<double, double>{dx, dy};
        };
        if (int(p.i(P_m_iSizeParam)) == 1) {
            // SCALE: SCALING = wanted size / own geometry size, the geometry left alone; then
            // position = T.centre + margin difference + S_new·c, so the drawn box is exactly
            // T + 2·margins centred on T + margin difference [V].
            const OBCBox own = ctx.geometryBox(self);
            OBCVec3 s = S;
            if (own.valid) {
                const double gw = own.max[0] - own.min[0], gh = own.max[1] - own.min[1];
                if (doX && gw > 0)
                    s.x = width / gw;
                if (doY && gh > 0)
                    s.y = height / gh;
            }
            ctx.setScaling(self, s);
            const auto [ax, ay] = noggi ? alignOffset(ctx.geometryParam(self, "width", 0), ctx.geometryParam(self, "height", 0))
                                        : std::pair<double, double>{0, 0};
            if (doX)
                pos.x = cx + s.x * (c.x - ax);
            if (doY)
                pos.y = cy + s.y * (c.y - ay);
        } else {
            // W/H: the size divided by the own scaling (the drawn size is T + 2·margins), the
            // centre added unscaled: the drawn box sits c·(1 − S) off T's centre, as the
            // original draws it [V] — kept, not "fixed". SCALING and CENTER are not written.
            // A zero scaling is not divided out [I: not measured].
            auto unscale = [](double v, double k) { return k != 0 ? v / std::abs(k) : v; };
            const double w = doX ? unscale(width, S.x) : noggi ? ctx.geometryParam(self, "width", 0) : 0;
            const double h = doY ? unscale(height, S.y) : noggi ? ctx.geometryParam(self, "height", 0) : 0;
            const auto [ax, ay] = alignOffset(w, h); // (0, 0) unless an aligned Noggi
            if (doX) {
                ctx.setGeometryParam(self, "width", w);
                pos.x = cx + c.x - S.x * ax;
            }
            if (doY) {
                ctx.setGeometryParam(self, "height", h);
                pos.y = cy + c.y - S.y * ay;
            }
        }
        ctx.setPosition(self, pos);
        return OBC_OK;
    }

    // Panel visibility (PTX§3.2 GUI table [V]): fields are hidden, never greyed; one margin
    // set (int with High Precision off, float with it on), only the margins of the axes
    // Direction writes, Other container only for OTHER, Always Keep Margins only without Hide
    // On Empty, Enable Substring only for a target holding a text, First / Last only with it on.
    void guiStatus(obc::Context &ctx, OBCGuiFlags *flags)
    {
        const obc::Params p = ctx.params();
        auto show = [&](uint32_t i, bool on) { flags[i].show = on ? 1 : 0; };
        const bool hp = p.f(P_m_bHighPrecision) != 0;
        const int dir = int(p.i(P_m_iDirection));
        const bool x = dir != 1, y = dir != 0;
        const int which = int(p.i(P_m_iWhichTextContainer));
        show(P_m_pszContainer, which == 3);
        show(P_m_bKeepMargins, p.f(P_m_bHideOnEmpty) == 0);
        show(P_m_iRightMargin, !hp && x);
        show(P_m_iLeftMargin, !hp && x);
        show(P_m_iBottomMargin, !hp && y);
        show(P_m_iTopMargin, !hp && y);
        show(P_m_fRightMargin, hp && x);
        show(P_m_fLeftMargin, hp && x);
        show(P_m_fBottomMargin, hp && y);
        show(P_m_fTopMargin, hp && y);
        const OBCNode self = ctx.self();
        const OBCNode target = self.h ? targetOf(ctx, self, which) : OBCNode{0};
        const bool substring = target.h && ctx.hasText(target);
        show(P_m_bEnableSubstring, substring);
        show(P_m_iFirstChar, substring && p.f(P_m_bEnableSubstring) != 0);
        show(P_m_iLastChar, substring && p.f(P_m_bEnableSubstring) != 0);
    }

private:
    // The target container: PREV / NEXT sibling, the parent, or the OTHER container; none: {0}.
    static OBCNode targetOf(obc::Context &ctx, OBCNode self, int which)
    {
        const int index = int(ctx.index(self));
        switch (which) {
        case 0:
            return index > 0 ? ctx.sibling(self, uint32_t(index - 1)) : OBCNode{0};
        case 1:
            return ctx.parent(self);
        case 2:
            return uint32_t(index + 1) < ctx.siblingCount(self) ? ctx.sibling(self, uint32_t(index + 1)) : OBCNode{0};
        default:
            return ctx.containerParam(P_m_pszContainer);
        }
    }

    static std::mutex &precisionMutex()
    {
        static std::mutex m;
        return m;
    }
    static std::unordered_map<std::string, bool> &precisionByLocation()
    {
        static std::unordered_map<std::string, bool> m;
        return m;
    }

    int m_generation = 0;
    bool m_inChange = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.textbg", OBC_VERSION(1, 0, 0), "Text BG function (sizes a background to a text)", TextBG)
