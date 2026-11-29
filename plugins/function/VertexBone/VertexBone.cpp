// VertexBone (specs/plugins/vertex-skin.md): marks its container as a bone and stores the bone's
// index and inverse bind pose. It does nothing itself: VertexSkin reads it.
#include "VertexBoneParams.h"

namespace {

class VertexBone
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = obc::plugins::VertexBone::Name;
        s.displayName = obc::plugins::VertexBone::DisplayName;
        s.folder = obc::plugins::VertexBone::Folder;
        s.icon = "icons/VertexBone.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = obc::plugins::VertexBone::EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::VertexBone::params(); }
    OBCResult execute(obc::Context &) { return OBC_OK; }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.vertexbone", OBC_VERSION(1, 0, 0), "Vertex Bone function (a bone of a skinned mesh)", VertexBone)
