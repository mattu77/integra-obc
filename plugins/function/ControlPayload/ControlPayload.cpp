// The ControlPayload template field (specs/plugins/c4.md PC4C§8): on every `input` SET a payload
// `<payload><field name="f">[<value>v</value>]</field>…</payload>` sets the Control field `f` among
// the descendants of its container (child and grandchild alike) to the field's value, "" for a field
// without `<value>` [V]; anything else (not XML, another root, an empty payload, "") changes nothing
// [V]. The value is written through the plugin's ControlObject (`ON f SET v`) when a Control plugin
// of a descendant has that id [I: a field of that id outside the subtree is set too]. A `<value>`
// with several `|`-separated values is passed as it is (PC4C-Q2 [D]). Hide on empty: not observed
// [V], not done (PC4C-Q2). Stored without its end spaces (PC4C§1).
#include "ControlPayloadParams.h"
#include "../ControlObject/ControlXml.h"

#include <DataKit.h>

#include <string>
#include <vector>

using namespace obc::controlxml;
using namespace obc::datakit;
using namespace obc::plugins::ControlPayload;

namespace {

class ControlPayload
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlPayload.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlPayload::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || m_busy || index != P_input)
            return;
        m_busy = true;
        const std::string raw(ctx.params().str(P_input));
        const std::string input = trim(raw);
        if (input != raw)
            ctx.setParamText(P_input, input);
        distribute(ctx, input);
        m_busy = false;
    }

private:
    static void distribute(obc::Context &ctx, const std::string &input)
    {
        XmlNode root;
        if (input.empty() || !XmlReader(input).document(&root) || root.name != "payload")
            return;
        const OBCNode self = ctx.self();
        const std::string co = controlObject(ctx);
        if (!self.h || co.empty())
            return;
        for (const XmlNode &f : root.children) {
            const std::string name = f.attribute("name");
            if (f.name != "field" || name.empty() || !below(ctx, self, name))
                continue;
            std::string value;
            for (const XmlNode &v : f.children)
                if (v.name == "value")
                    value = v.text;
            executeCommand(ctx, co + "*in SET ON " + name + " SET " + value);
        }
    }
    // A Control plugin with field_id `id` on a descendant of n.
    static bool below(const obc::Context &ctx, OBCNode n, const std::string &id)
    {
        static const char *const classes[] = {"ControlText",        "ControlParameter",   "ControlKeyframe", "ControlImage",     "ControlGeom",
                                              "ControlNum",         "ControlCondition",   "ControlContainer", "ControlList",     "ControlHideOnEmpty",
                                              "ControlHideInRange", "ControlOmo",         "ControlMaterial", "ControlScaling",   "ControlSoftclip",
                                              "ControlStoppoint",   "ControlClock",       "ControlSignContainer", "ControlDatapool", "ControlDPObject",
                                              "ControlAction",      "ControlActionTable", "ControlDataAction", "ControlMultiHop", "ControlPayload"};
        const obc::Host &h = obc::Host::get();
        const uint32_t k = ctx.childCount(n);
        for (uint32_t c = 0; c < k; ++c) {
            const OBCNode child = ctx.child(n, c);
            for (const char *cls : classes) {
                const OBCInstance i = ctx.functionInstance(child, cls);
                if (!i.h)
                    continue;
                const int32_t p = h.params().param_index(h.scene().instance_class(ctx.raw(), i), obc::str("field_id"));
                if (p >= 0 && trim(ctx.paramsOf(i).str(uint32_t(p))) == id)
                    return true;
            }
            if (below(ctx, child, id))
                return true;
        }
        return false;
    }
    // The location of the nearest ControlObject ("" without one).
    static std::string controlObject(const obc::Context &ctx)
    {
        for (OBCNode n = ctx.self(); n.h; n = ctx.parent(n)) {
            const OBCInstance co = ctx.functionInstance(n, "ControlObject");
            if (!co.h)
                continue;
            const std::string_view l = ctx.instanceLocation(co);
            return l.empty() ? handleOf(ctx, n) + "*FUNCTION*ControlObject" : std::string(l);
        }
        return {};
    }

    bool m_loaded = false;
    bool m_busy = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlpayload", OBC_VERSION(1, 0, 0), "ControlPayload (a template field that distributes a payload to the fields below)",
                  ControlPayload)
