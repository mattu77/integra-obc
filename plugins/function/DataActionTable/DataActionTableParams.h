// Written from the recorded descriptor (specs/plugins/vectors/numeric/b4k_data.json `descriptors`,
// BUILT_IN*FUNCTION*DataActionTable) and the stored block of the keep scene (`storage`, PB4K§13, §14): stored order =
// declaration order, the hidden stored parameters flagged; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

namespace obc::plugins::DataActionTable {

constexpr const char *Name = "DataActionTable";
constexpr const char *DisplayName = "Data Action Table";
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
    P_isNumeric,
    P_Value1,
    P_Action1,
    P_Value2,
    P_Action2,
    P_Value3,
    P_Action3,
    P_Value4,
    P_Action4,
    P_Value5,
    P_Action5,
    P_Value6,
    P_Action6,
    P_Value7,
    P_Action7,
    P_Value8,
    P_Action8,
    P_Value9,
    P_Action9,
    P_Value10,
    P_Action10,
    P_Value11,
    P_Action11,
    P_Value12,
    P_Action12,
    P_Value13,
    P_Action13,
    P_Value14,
    P_Action14,
    P_Value15,
    P_Action15,
    P_Value16,
    P_Action16,
    P_Value17,
    P_Action17,
    P_Value18,
    P_Action18,
    P_Value19,
    P_Action19,
    P_Value20,
    P_Action20,
    P_DefaultValue,
    P_DefaultAction,
    ParamCount = 53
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
            obc::boolParam("IsOther", "Use Other Container", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::radioParam("WhichOther", "    Which", 0, {"PARENT", "GrPARENT", " GrGrPARENT ", "REMOTE"}).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::containerParam("RemoteContainer", "        Remote Container").flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::boolParam("UseConvTable", "Use Conversion Table", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::stringParam("ConvTableName", "    Conversion Table Name", "", 50, 200, "").flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::boolParam("isNumeric", "Numeric Values Only", false),
            obc::stringParam("Value1", "Value1", "", 20, 30, ""),
            obc::stringParam("Action1", "Action1", "", 80, 400, ""),
            obc::stringParam("Value2", "Value2", "", 20, 30, ""),
            obc::stringParam("Action2", "Action2", "", 80, 400, ""),
            obc::stringParam("Value3", "Value3", "", 20, 30, ""),
            obc::stringParam("Action3", "Action3", "", 80, 400, ""),
            obc::stringParam("Value4", "Value4", "", 20, 30, ""),
            obc::stringParam("Action4", "Action4", "", 80, 400, ""),
            obc::stringParam("Value5", "Value5", "", 20, 30, ""),
            obc::stringParam("Action5", "Action5", "", 80, 400, ""),
            obc::stringParam("Value6", "Value6", "", 20, 30, ""),
            obc::stringParam("Action6", "Action6", "", 80, 400, ""),
            obc::stringParam("Value7", "Value7", "", 20, 30, ""),
            obc::stringParam("Action7", "Action7", "", 80, 400, ""),
            obc::stringParam("Value8", "Value8", "", 20, 30, ""),
            obc::stringParam("Action8", "Action8", "", 80, 400, ""),
            obc::stringParam("Value9", "Value9", "", 20, 30, ""),
            obc::stringParam("Action9", "Action9", "", 80, 400, ""),
            obc::stringParam("Value10", "Value10", "", 20, 30, ""),
            obc::stringParam("Action10", "Action10", "", 80, 400, ""),
            obc::stringParam("Value11", "Value11", "", 20, 30, ""),
            obc::stringParam("Action11", "Action11", "", 80, 400, ""),
            obc::stringParam("Value12", "Value12", "", 20, 30, ""),
            obc::stringParam("Action12", "Action12", "", 80, 400, ""),
            obc::stringParam("Value13", "Value13", "", 20, 30, ""),
            obc::stringParam("Action13", "Action13", "", 80, 400, ""),
            obc::stringParam("Value14", "Value14", "", 20, 30, ""),
            obc::stringParam("Action14", "Action14", "", 80, 400, ""),
            obc::stringParam("Value15", "Value15", "", 20, 30, ""),
            obc::stringParam("Action15", "Action15", "", 80, 400, ""),
            obc::stringParam("Value16", "Value16", "", 20, 30, ""),
            obc::stringParam("Action16", "Action16", "", 80, 400, ""),
            obc::stringParam("Value17", "Value17", "", 20, 30, ""),
            obc::stringParam("Action17", "Action17", "", 80, 400, ""),
            obc::stringParam("Value18", "Value18", "", 20, 30, ""),
            obc::stringParam("Action18", "Action18", "", 80, 400, ""),
            obc::stringParam("Value19", "Value19", "", 20, 30, ""),
            obc::stringParam("Action19", "Action19", "", 80, 400, ""),
            obc::stringParam("Value20", "Value20", "", 20, 30, ""),
            obc::stringParam("Action20", "Action20", "", 80, 400, ""),
            obc::stringParam("DefaultValue", "", "", 20, 30, "").flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::stringParam("DefaultAction", "Default Action", "", 80, 400, ""),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataActionTable
