// The ControlGeom template field (specs/plugins/control.md PCT§3.5): an `input` SET loads the
// object geom_prefix + input (GEOM*/folder/name, folder/name, <uuid>) as its container's
// geometry through the owning interpreter (`#c*GEOM SET GEOM*<object>`, the pool-object load
// of SK-Q14). A value that is not a pool object (built-in names such as Circle or
// BUILT_IN*GEOM*Circle, unknown names) removes the container's geometry, without an error, and
// is consumed [V]. In a draw-only host the load goes out through CMND.post_command (SK-Q21).
#include "ControlGeomParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlGeom;

namespace {

class ControlGeom
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlGeom.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlGeom::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || m_writing || index != P_input)
            return;
        const obc::Params p = ctx.params();
        const std::string input = trim(p.str(P_input));
        if (input.empty())
            return;
        std::string object = std::string(p.str(P_geom_prefix)) + input;
        if (object.rfind("GEOM*", 0) != 0 && object[0] != '<')
            object = "GEOM*" + object;
        const std::string h = handleOf(ctx, ctx.self());
        std::string reply;
        if (!executeCommand(ctx, h + "*GEOM SET " + object, &reply)) {
            setProperty(ctx, ctx.self(), "GEOM", object);
            return;
        }
        if (!isError(reply))
            return;
        executeCommand(ctx, h + "*GEOM DELETE"); // not a pool object: the geometry is removed [V]
        m_writing = true;
        ctx.setParamText(P_input, "");
        m_writing = false;
    }

private:
    bool m_loaded = false;
    bool m_writing = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlgeom", OBC_VERSION(1, 0, 0), "ControlGeom (a template field that loads an object)", ControlGeom)
