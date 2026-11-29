// The stored parameters of VertexBone (specs/plugins/vertex-skin.md): the catalogue lists none, all
// of them are hidden and stored, in this order.
#pragma once

#include <obc/plugin.hpp>

namespace obc::plugins::VertexBone {

constexpr const char *Name = "VertexBone";
constexpr const char *DisplayName = "Vertex Bone";
constexpr const char *Folder = "Transformation";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t {
    P_boneIndex,
    P_parentIndex,
    P_invBindPose_M11,
    P_invBindPose_M12,
    P_invBindPose_M13,
    P_invBindPose_M14,
    P_invBindPose_M21,
    P_invBindPose_M22,
    P_invBindPose_M23,
    P_invBindPose_M24,
    P_invBindPose_M31,
    P_invBindPose_M32,
    P_invBindPose_M33,
    P_invBindPose_M34,
    P_invBindPose_M41,
    P_invBindPose_M42,
    P_invBindPose_M43,
    P_invBindPose_M44,
    P_info,
    ParamCount = 19
};

inline obc::Param hidden(obc::Param p) { return p.flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NO_CLAMP); }

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            hidden(obc::intParam("boneIndex", "", 0, -2147483648.0, 2147483647.0)),
            hidden(obc::intParam("parentIndex", "", -1, -2147483648.0, 2147483647.0)),
            hidden(obc::floatParam("invBindPose_M11", "", 1.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M12", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M13", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M14", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M21", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M22", "", 1.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M23", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M24", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M31", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M32", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M33", "", 1.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M34", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M41", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M42", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M43", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("invBindPose_M44", "", 1.0, -1e30, 1e30)),
            hidden(obc::infoParam("info", "")),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::VertexBone
