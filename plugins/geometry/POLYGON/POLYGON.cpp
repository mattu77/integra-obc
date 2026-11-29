// The POLYGON geometry plugin: listed by the engine among the geometry plugins
// (GUI generated, an empty PARAMETER reply); a fresh instance draws nothing
// (RP§11). How stored vector shapes (file kind 6) relate to it is open
// (QUESTIONS SK-Q1); they stay a core geometry kind.
#include "POLYGONParams.h"

using namespace obc::plugins::POLYGON;

class PolygonGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/POLYGON.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES | OBC_CLASS_NO_DESCRIPTOR;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::POLYGON::params(); }
    static OBCResult build(const obc::Params &, obc::MeshBuilder &) { return OBC_OK; } // an empty mesh
};

OBC_PLUGIN_MODULE("org.integra.obc.polygon", OBC_VERSION(1, 0, 0), "POLYGON geometry (draws nothing for a fresh instance)", PolygonGeometry)
