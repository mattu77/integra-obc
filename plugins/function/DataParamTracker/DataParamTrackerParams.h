// Written from the recorded descriptor (specs/plugins/vectors/numeric/b4k_data.json `descriptors`,
// BUILT_IN*FUNCTION*DataParamTracker) and the stored block of the keep scene (`storage`, PB4K§13, §14): stored order =
// declaration order, the hidden stored parameters flagged; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

namespace obc::plugins::DataParamTracker {

constexpr const char *Name = "DataParamTracker";
constexpr const char *DisplayName = "Data Parameter Tracker";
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
    P_useObjContainer,
    P_whichObjContainer,
    P_objContainer,
    P_paramType,
    P_functionName,
    P_paramName,
    P_alwaysUpdate,
    P_PreSets,
    ParamCount = 18
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::infoParam("info", "").flags(OBC_PF_NOT_IN_DESCRIPTOR),
            obc::intParam("Magic", "", 9473.0, -2147483648.0, 2147483647.0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::stringParam("FieldName", "Output Field Name", "", 50, 100, ""),
            obc::boolParam("ValChangeNotify", "Notify Only On Change", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::boolParam("IsRemote", "", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::boolParam("IsOther", "Use Other Container", false),
            obc::radioParam("WhichOther", "    Which", 0, {"PARENT", "GrPARENT", " GrGrPARENT ", "REMOTE"}),
            obc::containerParam("RemoteContainer", "        Remote Container"),
            obc::boolParam("UseConvTable", "Use Conversion Table", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::stringParam("ConvTableName", "    Conversion Table Name", "", 50, 200, "").flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::boolParam("useObjContainer", "Use Object Container", false),
            obc::radioParam("whichObjContainer", "    Which", 0, {"PARENT", "GrPARENT", " GrGrPARENT ", "REMOTE"}),
            obc::containerParam("objContainer", "Data Object Container"),
            obc::radioParam("paramType", "Parameter Type", 0, {" Geometry ", " Function ", "Alpha"}),
            obc::stringParam("functionName", "Function Name", "", 50, 200, ""),
            obc::stringParam("paramName", "Parameter Name", "text", 50, 200, ""),
            obc::boolParam("alwaysUpdate", "Always Update", true),
            obc::Param(OBC_PARAM_LIST, "PreSets", "").range(0, 0, 0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataParamTracker
