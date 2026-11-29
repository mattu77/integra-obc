// The ControlParameter template field (specs/plugins/control.md PCT§3.2): on every `input`
// SET the property `parameter` of its container (control_parent: the parent; control_scene:
// the scene [I]) is SET to s = prefix + input + suffix [V]. Numeric types (Integer, Float)
// write the leading number of s (the strtod prefix: `1,5` → 1, `-3e2` → −300), nothing at all when s
// has none; with normalize its unclamped linear map input_min … input_max → value_min …
// value_max; Integer is not rounded [V]. Other types write s. An invalid `parameter` changes
// nothing, without an error [V]. Changing the map does not re-apply [V]. The hidden
// internal_scene_id / internal_container_id are kept as stored.
#include "ControlParameterParams.h"

#include <DataKit.h>

#include <cmath>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlParameter;

namespace {

class ControlParameter
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlParameter.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlParameter::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index != P_input)
            return;
        const obc::Params p = ctx.params();
        const long type = p.i(P_type);
        std::string value = std::string(p.str(P_prefix)) + std::string(p.str(P_input)) + std::string(p.str(P_suffix));
        if (type == 1 || type == 2) {
            double v = 0;
            if (!parseNumber(value, &v))
                return; // no number: the target keeps its value [V]
            if (p.b(P_normalize))
                v = mapValue(v, p.f(P_input_min), p.f(P_input_max), p.f(P_value_min), p.f(P_value_max), false);
            value = general(v, 9);
        }
        const std::string parameter = trim(p.str(P_parameter));
        if (parameter.empty())
            return;
        if (p.b(P_control_scene)) {
            if (!executeCommand(ctx, "THIS_SCENE*" + parameter + " SET " + value))
                ctx.warn("ControlParameter: scene properties (control_scene) need the interpreter");
            return;
        }
        OBCNode n = ctx.self();
        if (p.b(P_control_parent))
            n = ctx.parent(n);
        if (!n.h)
            return;
        if (!executeCommand(ctx, handleOf(ctx, n) + "*" + parameter + " SET " + value))
            setProperty(ctx, n, parameter, value);
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlparameter", OBC_VERSION(1, 0, 0), "ControlParameter (a template field for a property)", ControlParameter)
