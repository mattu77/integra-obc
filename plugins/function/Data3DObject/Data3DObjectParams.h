// Written from the recorded descriptor (specs/plugins/vectors/numeric/b4k_data.json `descriptors`,
// BUILT_IN*FUNCTION*Data3DObject) and the stored block of the keep scene (`storage`, PB4K§13, §14): stored order =
// declaration order, the hidden stored parameters flagged; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

namespace obc::plugins::Data3DObject {

constexpr const char *Name = "Data3DObject";
constexpr const char *DisplayName = "Data 3D Object";
constexpr const char *Folder = "Data";
constexpr const char *Info = "DataPool version 5.3.0.60013\n";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t {
    P_info,
    P_Magic,
    P_FieldName,
    P_ValChangeNotify,
    P_IsRemote,
    P_IsOther,
    P_WhichOther,
    P_RemoteContainer,
    P_UseConvTable,
    P_ConvTableName,
    P_StartAnimation,
    P_Prefix,
    P_isFolder,
    P_Suffix,
    P_DefaultObject,
    ParamCount = 15
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::infoParam("info", "").flags(OBC_PF_NOT_IN_DESCRIPTOR),
            obc::intParam("Magic", "", 9473.0, -2147483648.0, 2147483647.0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::stringParam("FieldName", "Field Name", "", 50, 100, ""),
            obc::boolParam("ValChangeNotify", "Notify Only On Change", false),
            obc::boolParam("IsRemote", "", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::boolParam("IsOther", "Use Other Container", false),
            obc::radioParam("WhichOther", "    Which", 0, {"PARENT", "GrPARENT", " GrGrPARENT ", "REMOTE"}),
            obc::containerParam("RemoteContainer", "        Remote Container"),
            obc::boolParam("UseConvTable", "Use Conversion Table", false),
            obc::stringParam("ConvTableName", "    Conversion Table Name", "", 50, 200, ""),
            obc::boolParam("StartAnimation", "Start Animation After Copy", false),
            obc::stringParam("Prefix", "Prefix", "", 50, 200, ""),
            obc::boolParam("isFolder", "Prefix is Folder (=Append /)", false),
            obc::stringParam("Suffix", "Suffix", "", 50, 200, ""),
            obc::stringParam("DefaultObject", "Default Object", "", 50, 200, ""),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::Data3DObject
