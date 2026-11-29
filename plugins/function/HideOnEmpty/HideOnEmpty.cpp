// The HideOnEmpty function plugin (specs/plugins/text-functions.md, PTX§2),
// moved from the renderer (SKM§3.4): hides its container when a text is empty.
#include "HideOnEmptyParams.h"

#include <string>
#include <string_view>
#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::HideOnEmpty;

namespace {

// "0,0": not probed on a target; the comma read as a decimal mark [I].
bool readsAsZero(std::string_view text, std::string &scratch)
{
    scratch.assign(trimmed(text));
    std::replace(scratch.begin(), scratch.end(), ',', '.');
    double v = 0;
    return toDouble(scratch, &v) && v == 0;
}

class HideOnEmpty
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/HideOnEmpty.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::HideOnEmpty::params(); }

    // The Other target is resolved on load and by Update Geometry: a path set
    // without the button had no effect in the first probe run (hoe_other),
    // with it it had (hoe2_other_upd) [V].
    void onLoad(obc::Context &ctx) { resolve(ctx); }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_UPDATE_GEOMETRY)
            resolve(ctx);
    }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        OBCNode target{0};
        switch (int(p.i(P_TextContainerChoice))) {
        case 0: // Self: no effect in the probes [V]
            return OBC_OK;
        case 1:
            target = ctx.childCount(self) == 0 ? OBCNode{0} : ctx.child(self, 0);
            break;
        default:
            target = m_target;
            break;
        }
        if (!target.h)
            return OBC_OK;
        const std::string_view t = ctx.hasText(target) ? ctx.text(target) : std::string_view();
        const bool empty = isBlank(t) || (p.f(P_TreatAsNumerical) != 0 && readsAsZero(t, m_scratch));
        ctx.setActive(self, p.f(P_InvertVisibility) != 0 ? empty : !empty);
        return OBC_OK;
    }

private:
    void resolve(obc::Context &ctx)
    {
        // A tree path only ("CONTAINER|T0/1/2" or "T0/1/2", S§8.5).
        const std::string_view path = ctx.params().str(P_TextContainerPath);
        const std::string_view t = trimmed(path);
        const bool tree = t.substr(0, 10) == "CONTAINER|" || t.substr(0, 3) == "T0/" || t == "T0";
        m_target = path.empty() || !tree ? OBCNode{0} : ctx.findByPath(path);
    }
    OBCNode m_target{0};
    std::string m_scratch;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.hideonempty", OBC_VERSION(1, 0, 0), "Hide-On-Empty function (hides its container when a text is empty)", HideOnEmpty)
