// TextAutoScale (PB4D§6): the container's stored x / y scaling = (Dx·f, Dy·f) with
// f = min(1, 500/(w·Dx), 500/(h·Dy)) of the text's own bounding box in the classic text box of
// 500 × 500 (z untouched); Enabled 0 → (1, 1). Height-limited texts measured 491 … 499 instead of
// 500 in the original (PB4D-Q5, approximate there).
#include "TextAutoScaleParams.h"
#include "TextToolsKit.h"

using namespace obc::plugins::TextAutoScale;
namespace tt = obc::texttools;

namespace {

constexpr double TextBox = 500; // the classic text box (elements 0502 / 0504), no command property [V]

class TextAutoScale
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/TextAutoScale.svg";
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::TextAutoScale::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasText(self))
            return OBC_OK;
        const obc::Params p = ctx.params();
        const OBCBox b = ctx.geometryBox(self);
        if (!b.valid)
            return OBC_OK;
        const double w = b.max[0] - b.min[0], h = b.max[1] - b.min[1];
        const double dx = p.f(P_DefaultX), dy = p.f(P_DefaultY);
        const tt::Scale2 s = tt::autoScale(w, h, dx, dy, p.b(P_Enabled), TextBox, TextBox);
        OBCVec3 sc = ctx.scaling(self);
        sc.x = s.x;
        sc.y = s.y;
        ctx.setScaling(self, sc);
        if (p.b(P_Enabled) && h * dy > TextBox && h * dy >= w * dx)
            ctx.approximate("TextAutoScale: height-limited fit (the original fits 491 … 499 of 500, PB4D-Q5)");
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.textautoscale", OBC_VERSION(1, 0, 0), "Text Auto Scale (scales a text into its text box)", TextAutoScale)
