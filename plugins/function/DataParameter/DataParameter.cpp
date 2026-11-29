// The DataParameter reader (specs/plugins/datapool.md PDP§3, §4): the value through the
// linear map of PDP§3, then a parameter of the target's geometry [V], a function plugin
// (functionName), the scene plugin functionName or the shader [D], clamped by that
// parameter's descriptor. Script parameters are not reachable yet (warned).
#include "DataParameterParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataParameter;

namespace {

class DataParameter : public Reader<DataParameter>
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataParameter.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataParameter::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        double v = 0;
        if (!parseNumber(value, &v))
            return;
        v = mapValue(v, p.f(P_dataMin), p.f(P_dataMax), p.f(P_valMin), p.f(P_valMax), p.b(P_clamp));
        const std::string name = trim(p.str(P_paramName));
        const OBCNode t = target(ctx);
        if (name.empty())
            return;
        const obc::Host &h = obc::Host::get();
        OBCInstance inst{0};
        switch (p.i(P_paramType)) {
        case 0:
            if (t.h)
                ctx.setGeometryParam(t, name, v);
            return;
        case 1: inst = ctx.functionInstance(t, trim(p.str(P_functionName))); break;
        case 2: inst = h.scene().scene_instance(ctx.raw(), obc::str(trim(p.str(P_functionName)))); break;
        case 3: inst = h.scene().shader_instance(ctx.raw(), t); break;
        default:
            ctx.warn("DataParameter: script parameters are not reachable");
            return;
        }
        if (!inst.h)
            return;
        const int32_t index = h.params().param_index(h.scene().instance_class(ctx.raw(), inst), obc::str(name));
        if (index >= 0)
            ctx.setParamOf(inst, uint32_t(index), v);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataparameter", OBC_VERSION(1, 0, 0), "DataParameter (a data field into a plugin parameter)", DataParameter)
