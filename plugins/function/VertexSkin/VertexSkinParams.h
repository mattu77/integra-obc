// From the recorded catalogue (BUILT_IN*FUNCTION*VertexSkin) plus the hidden stored parameters, in
// the stored order (specs/plugins/vertex-skin.md).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::VertexSkin {

constexpr const char *Name = "VertexSkin";
constexpr const char *DisplayName = "Vertex Skin";
constexpr const char *Folder = "Transformation";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t {
    P_Root,
    P_ShowBones,
    P_ShowWeight,
    P_IgnoreMeshTransformation,
    P_reserved0,
    P_reserved1,
    P_reserved2,
    P_ShmTrack,
    P_ShmKey,
    P_ShmKeyBonePrefix,
    P_ShmPositionRoot,
    P_ShmApplyPosition,
    P_ShmApplyRotation,
    P_ShmApplyScaling,
    P_ShmKeyBones,
    P_M_11,
    P_M_12,
    P_M_13,
    P_M_14,
    P_M_21,
    P_M_22,
    P_M_23,
    P_M_24,
    P_M_31,
    P_M_32,
    P_M_33,
    P_M_34,
    P_M_41,
    P_M_42,
    P_M_43,
    P_M_44,
    ParamCount = 31
};

inline obc::Param hidden(obc::Param p) { return p.flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NO_CLAMP); }

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::containerParam("Root", "Root"),
            obc::boolParam("ShowBones", "Show bones", false),
            obc::boolParam("ShowWeight", "Show the weight of a bone", false),
            obc::boolParam("IgnoreMeshTransformation", "Ignore transformation on mesh container", true),
            hidden(obc::boolParam("reserved0", "", false)),
            hidden(obc::boolParam("reserved1", "", false)),
            hidden(obc::boolParam("reserved2", "", false)),
            obc::boolParam("ShmTrack", "Shared Mem. Tracking", false),
            obc::stringParam("ShmKey", "  Shared Mem. Key", "", 30, 512, ""),
            obc::stringParam("ShmKeyBonePrefix", "  Bone Key Prefix", "", 30, 512, ""),
            obc::boolParam("ShmPositionRoot", "  Position Root Bone only", false),
            hidden(obc::boolParam("ShmApplyPosition", "", true)),
            hidden(obc::boolParam("ShmApplyRotation", "", true)),
            hidden(obc::boolParam("ShmApplyScaling", "", false)),
            obc::textParam("ShmKeyBones", "", "", 350, 300),
            hidden(obc::floatParam("M_11", "", 1.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_12", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_13", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_14", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_21", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_22", "", 1.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_23", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_24", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_31", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_32", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_33", "", 1.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_34", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_41", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_42", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_43", "", 0.0, -1e30, 1e30)),
            hidden(obc::floatParam("M_44", "", 1.0, -1e30, 1e30)),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::VertexSkin
