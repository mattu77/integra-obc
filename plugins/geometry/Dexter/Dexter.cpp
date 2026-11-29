// The Dexter ticker geometry (specs/plugins/b4m.md PB4M§2). Its own geometry is only the screen
// area outline with `showarea` (a (screenw + 1) × (screenh + 1) box centred on the origin [V]).
// Adding it creates the children `Animation` and `Templates` (inactive) [V]; `build` makes, under
// Animation, `Group_0` with the text items `Text_<k>` (classic texts in `deffont`, scaling 0.2) at
// x = screenw/2 + the running width of the items before them, and the loop copies `TLoop_<j>`
// (item j mod m of cycle c = j / m at x_item + (c + 1)·p, p = the items' width + `loopkern`) until
// the loop items' advance reaches 1.5·screenw [V 5 cases]. Items: the text split at `<NEWLINE>`
// and, with `doautosplit`, at word boundaries (words merged up to `autosplitmin` characters [I]).
// `roll`: Group_0 at x = −(screenw/2 + width/2) and loop groups `GLoop_<i>` (siblings of Group_0)
// at y = −(i + 1)·32.3725 holding TLoop_0 … (the line pitch measured with arial-regular [V], used
// for every font [I]) until 1.5·screenw [V one case]. Text widths come from OBC's font metrics, so
// positions and loop counts follow OBC's widths [I]. `start` / `cont` set `status` 1, `stop` /
// `reset` 0 [V start / stop]; `clear` removes the generated items (the live box 0 [V]); the
// per-frame motion (time / speed, loop, reverse, triggers, stopper), the markup tokens other than
// `<NEWLINE>` and the script file are not implemented (PB4M-Q2), reported approximate.
#include "DexterParams.h"

#include <BoundsOutline.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Dexter;

namespace {

constexpr double TextScale = 0.2;
constexpr double RollPitch = 32.3725; // arial-regular at scaling 0.2 [V]
constexpr const char *TokenList = "{ ADD \"<ADD  >\" 2 } { CLEAR \"<CLEAR >\" 1 } { CONTAINER \"<CONTAINER >\" 1 } { ENDMAC \"<ENDMAC>\" 0 } "
                                  "{ EXEC \"<EXEC >\" 1 } { GROUP \"<GROUP>\" 0 } { IMAGE \"<IMAGE >\" 1 } { MACRO \"<MACRO >\" 1 } "
                                  "{ MARK \"<MARK >\" 1 } { MAX \"<MAX  >\" 2 } { MIN \"<MIN  >\" 2 } { NEWLINE \"<NEWLINE>\" 0 } "
                                  "{ NOTEXT \"<NOTEXT>\" 0 } { SET \"<SET  >\" 2 } ";
constexpr const char *LayoutNames =
    "AnchorX AnchorY AnchorZ AnimDirection AutoSplitCorr AutoSplitMin Col1 Col2 Col3 Command Detail DoAutoSplit Enlighted FontStyle GroupKerning "
    "ImageAlign ImageOffsX ImageOffsY ImageOffsZ Jump LastContainer LastX LastY MarkOffsX MarkOffsY Material ObjectKerning RollAlign RollBorder "
    "Scaling ShadowDirection ShadowDistance ShadowMaterial ShadowSharpen ShadowZOffset Sharpen SoftShadowLevel Step Template TemplateOverride "
    "TextKerning UseShadow UseSoftShadow WordSpacing XScaling YScaling ZScaling";

class DexterGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Dexter.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Dexter::params(); }
    static OBCResult build(const obc::Params &p, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        if (p.b(P_showarea))
            boundsOutline(m, p.f(P_screenw) - 1, p.f(P_screenh) - 1);
        m.finish();
        return OBC_OK;
    }

    void onLoad(obc::Context &ctx)
    {
        // The markup token table and the settable layout names, written at creation [V].
        const obc::Params p = ctx.params();
        if (p.str(P_toklist).empty())
            ctx.setParamText(P_toklist, TokenList);
        if (p.str(P_parlist).empty())
            ctx.setParamText(P_parlist, LayoutNames);
        structure(ctx);
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        switch (index) {
        case P_build: build(ctx); break;
        case P_clear: clear(ctx); break;
        case P_start:
        case P_cont:
            ctx.setParam(P_status, 1);
            ctx.approximate("Dexter: the ticker motion is not implemented (PB4M-Q2)");
            break;
        case P_stop:
        case P_reset: ctx.setParam(P_status, 0); break;
        default: ctx.approximate("Dexter: load / update (script file, markup) not implemented (PB4M-Q2)"); break;
        }
    }

private:
    static OBCNode childNamed(obc::Context &ctx, OBCNode n, std::string_view name)
    {
        const uint32_t k = ctx.childCount(n);
        for (uint32_t i = 0; i < k; ++i)
            if (ctx.name(ctx.child(n, i)) == name)
                return ctx.child(n, i);
        return OBCNode{0};
    }
    // Animation and Templates (inactive) under the Dexter container [V].
    static OBCNode structure(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasNodeCreation())
            return OBCNode{0};
        OBCNode anim = childNamed(ctx, self, "Animation");
        if (!anim.h)
            anim = ctx.createNode(self, 0, "Animation");
        if (!childNamed(ctx, self, "Templates").h) {
            const OBCNode t = ctx.createNode(self, ctx.index(anim) + 1, "Templates");
            if (t.h)
                ctx.setActive(t, false);
        }
        return anim;
    }
    static void clear(obc::Context &ctx)
    {
        const OBCNode anim = structure(ctx);
        if (!anim.h)
            return;
        while (ctx.childCount(anim) > 0)
            if (ctx.removeNode(ctx.child(anim, ctx.childCount(anim) - 1)) != OBC_OK)
                break;
    }
    // The text items: split at <NEWLINE>, then (doautosplit) at word boundaries.
    static std::vector<std::string> items(const obc::Params &p)
    {
        std::vector<std::string> lines;
        std::string t(p.str(P_text));
        const std::string nl = "<NEWLINE>";
        for (size_t at = 0;;) {
            const size_t e = t.find(nl, at);
            lines.push_back(t.substr(at, e == std::string::npos ? std::string::npos : e - at));
            if (e == std::string::npos)
                break;
            at = e + nl.size();
        }
        if (!p.b(P_doautosplit))
            return lines;
        std::vector<std::string> out;
        const size_t minChars = size_t(std::max<long>(0, p.i(P_autosplitmin)));
        for (const std::string &line : lines) {
            std::string cur;
            for (size_t i = 0; i < line.size(); ++i) {
                cur += line[i];
                const bool boundary = line[i] == ' ' && (i + 1 == line.size() || line[i + 1] != ' ');
                if (boundary && cur.size() >= minChars) {
                    out.push_back(cur);
                    cur.clear();
                }
            }
            if (!cur.empty())
                out.push_back(cur);
        }
        return out;
    }
    static OBCNode textNode(obc::Context &ctx, OBCNode parent, uint32_t index, const std::string &name, const std::string &text, std::string_view font,
                            double x, double *width)
    {
        const OBCNode n = ctx.createNode(parent, index, name);
        if (!n.h)
            return n;
        ctx.setClassicText(n, text, font);
        ctx.setScaling(n, OBCVec3{TextScale, TextScale, TextScale});
        ctx.setPosition(n, OBCVec3{x, 0, 0});
        if (width) {
            const OBCBox b = ctx.geometryBox(n);
            *width = b.valid ? (b.max[0] - b.min[0]) * TextScale : 0.0;
        }
        return n;
    }
    static void build(obc::Context &ctx)
    {
        const OBCNode anim = structure(ctx);
        if (!anim.h) {
            ctx.approximate("Dexter: the host cannot create containers (SCEN v9)");
            return;
        }
        clear(ctx);
        const obc::Params p = ctx.params();
        const std::string font(p.str(P_deffont));
        const double sw = p.f(P_screenw), loopkern = p.f(P_loopkern), groupkern = p.f(P_groupkern);
        const bool roll = p.b(P_roll);
        const std::vector<std::string> its = items(p);
        const OBCNode group = ctx.createNode(anim, 0, "Group_0");
        if (!group.h)
            return;
        std::vector<double> x, w;
        double run = sw / 2;
        for (size_t k = 0; k < its.size(); ++k) {
            double wk = 0;
            textNode(ctx, group, uint32_t(k), "Text_" + std::to_string(k), its[k], font, run, &wk);
            x.push_back(run);
            w.push_back(wk);
            run += wk + (k + 1 < its.size() ? groupkern : 0.0);
        }
        const double width = run - sw / 2;
        const double pitch = width + loopkern;
        int objects = int(its.size()), groups = 1;
        if (pitch <= 0 || its.empty()) {
            ctx.setParamText(P_messagetext, "Built 1 group/s and " + std::to_string(objects) + " object/s, ready");
            return;
        }
        if (!roll) {
            double adv = 0;
            for (size_t j = 0; adv < 1.5 * sw && j < 100000; ++j) {
                const size_t c = j / its.size(), k = j % its.size();
                textNode(ctx, group, uint32_t(its.size() + j), "TLoop_" + std::to_string(j), its[k], font, x[k] + double(c + 1) * pitch, nullptr);
                adv += w[k] + (k + 1 == its.size() ? loopkern : groupkern);
                ++objects;
            }
        } else {
            const double gx = -(sw / 2 + width / 2);
            ctx.setPosition(group, OBCVec3{gx, 0, 0});
            for (int i = 0; double(i) * RollPitch < 1.5 * sw && i < 100000; ++i) {
                const OBCNode g = ctx.createNode(anim, uint32_t(i + 1), "GLoop_" + std::to_string(i));
                if (!g.h)
                    break;
                ctx.setPosition(g, OBCVec3{gx, -double(i + 1) * RollPitch, 0});
                for (size_t k = 0; k < its.size(); ++k) {
                    textNode(ctx, g, uint32_t(k), "TLoop_" + std::to_string(k), its[k], font, x[k], nullptr);
                    ++objects;
                }
                ++groups;
            }
            ctx.approximate("Dexter: the roll line pitch is the one measured with arial-regular (PB4M§2)");
        }
        ctx.setParamText(P_messagetext, "Built " + std::to_string(groups) + " group/s and " + std::to_string(objects) + " object/s, ready");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dexter", OBC_VERSION(1, 0, 0), "Dexter ticker geometry (built text items and loop copies)", DexterGeometry)
