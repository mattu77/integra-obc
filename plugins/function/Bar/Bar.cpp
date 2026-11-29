// Bar (Presenter; specs/plugins/b4n.md PB4N§9): each render the plugin maps its value onto its own
// container (nothing is written before a render [V]): o = ObjMin + value·(ObjMax − ObjMin)/(BarMax −
// BarMin) (BarMin only widens the divisor) [V 9 cases]. ParamType Param: the container geometry's
// parameter named ParamName = o (`GEOM*height` → nothing); Position / Rotation: that axis = o; Scale All
// → (o, o, o), X / Y / Z → that axis, o = 0 → FLT_MIN; Text: the container text = value (unmapped),
// Integer `%.0f` rounded half away (12.5 → 13), Float `%.2f`; Alpha and Formatted write nothing
// (PB4N-Q6) [V]. standalone 1: the plugin's own value; otherwise the nearest BarValues / BarValue
// ancestor writes `value` / `BarMax` (stored) before (PB4N§10, §11); without one nothing is drawn [I].
// `Initialize` changed nothing observable [V].
#include "BarParams.h"
#include "Presenter.h"

#include <cmath>
#include <string>

using namespace obc::plugins::Bar;

namespace {

class Bar
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Bar.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = "Bar (Presenter): maps its value onto the container\n";
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Bar::params(); }

    // The render writer.
    void execute(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        const OBCNode self = ctx.self();
        if (!self.h || (!p.b(P_standalone) && !obc::presenter::nearest(ctx, self, {"BarValues", "BarValue"}).h))
            return;
        const double range = p.f(P_BarMax) - p.f(P_BarMin);
        const double v = p.f(P_value);
        const double o = range != 0 ? p.f(P_ObjMin) + v * (p.f(P_ObjMax) - p.f(P_ObjMin)) / range : p.f(P_ObjMin);
        const obc::vdt::Target t = obc::vdt::targetOf(ctx, self);
        static const char *const axes[3] = {"X", "Y", "Z"};
        switch (p.i(P_ParamType)) {
        case 0: { // Param: a geometry parameter by name
            const std::string name(p.str(P_ParamName));
            const OBCGeometryInfo g = ctx.geometryInfo(self);
            if (name.empty() || name.find('*') != std::string::npos || g.source != OBC_GEOMETRY_PLUGIN || ctx.paramIndex(g.cls, name) < 0)
                return;
            ctx.setGeometryParam(self, name, o);
            return;
        }
        case 1: obc::datakit::setProperty(ctx, self, std::string("TRANSFORMATION*POSITION*") + axes[std::clamp<long>(p.i(P_PosParam), 0, 2)], obc::vdt::num(o)); return;
        case 2: obc::datakit::setProperty(ctx, self, std::string("TRANSFORMATION*ROTATION*") + axes[std::clamp<long>(p.i(P_RotParam), 0, 2)], obc::vdt::num(o)); return;
        case 3: {
            const std::string s = obc::vdt::num(obc::vdt::nonZeroScale(o));
            const long a = p.i(P_ScaleParam);
            if (a == 0)
                obc::datakit::setProperty(ctx, self, "TRANSFORMATION*SCALING", s + " " + s + " " + s);
            else
                obc::datakit::setProperty(ctx, self, std::string("TRANSFORMATION*SCALING*") + axes[std::clamp<long>(a - 1, 0, 2)], s);
            return;
        }
        case 5: {
            const long type = p.i(P_TextParam);
            if (type == 2 || !ctx.hasText(self))
                return; // Formatted: nothing (PB4N-Q6)
            const std::string text = obc::datakit::fixedAway(v, type == 0 ? 0 : 2);
            if (ctx.text(self) != text)
                ctx.setText(self, text);
            return;
        }
        default: return; // Alpha: nothing (PB4N-Q6)
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.bar", OBC_VERSION(1, 0, 0), "Bar (Presenter: a value mapped onto its container)", Bar)
