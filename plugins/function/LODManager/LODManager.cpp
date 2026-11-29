// LODManager (specs/plugins/b4e.md PB4E§13): a scene plugin holding the reference zoom `ref_fovy`
// and the global `scale` every LOD reads (by parameter name); `ref_width` / `ref_height` are
// unused [D]. No behaviour of its own.
#include "LODManagerParams.h"

using namespace obc::plugins::LODManager;

namespace {

class LODManager
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SCENE_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/LODManager.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::LODManager::params(); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.lodmanager", OBC_VERSION(1, 0, 0), "Level of Detail Manager (scene reference zoom and scale for LOD)", LODManager)
