// The ControlMaterial template field (specs/plugins/c3.md PC3§5): on every `material` SET (direct
// or ControlObject `ON <id>.material SET v`) the container's material is set from the value [V]:
// - V3 (classic): a classic material location, `MATERIAL*<uuid>` / `MATERIAL*/folder/name`; an
//   unprefixed value is applied as `MATERIAL*<v>` [I]; a `MATERIAL_DEFINITION*…` value is not;
// - V4: a material definition, `<uuid>` or `MATERIAL_DEFINITION*<uuid>`; a classic `MATERIAL*…`
//   value is not applied.
// Empty or not found: the container keeps its material [V]. The field's ON GET (ControlObject)
// normalises the parameter, not the container (PC3§5).
#include "ControlMaterialParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlMaterial;

namespace {

bool startsWith(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

class ControlMaterial
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlMaterial.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlMaterial::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index != P_material)
            return;
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        const std::string v = trim(ctx.params().str(P_material));
        if (v.empty())
            return; // the container keeps its material [V]
        const std::string h = handleOf(ctx, n);
        if (ctx.renderEngine() & OBC_ENGINE_V4) {
            if (startsWith(v, "MATERIAL*"))
                return; // a classic material is not applied on V4 [V]
            executeCommand(ctx, h + "*MATERIAL_DEFINITION SET " + v);
            return;
        }
        if (startsWith(v, "MATERIAL_DEFINITION*"))
            return;
        executeCommand(ctx, h + "*MATERIAL SET " + (startsWith(v, "MATERIAL*") ? v : "MATERIAL*" + v));
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlmaterial", OBC_VERSION(1, 0, 0), "ControlMaterial (a template field for the container material)", ControlMaterial)
