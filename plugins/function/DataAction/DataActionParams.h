// Written from the catalogue descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*DataAction) and the stored block of the C4 template (specs/plugins/vectors/numeric/
// c4_control.json p5 `stored`, PC4C§9): stored order = declaration order, hidden stored parameters
// flagged (the reader block the descriptor leaves out is stored, as PB4I§1); reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

namespace obc::plugins::DataAction {

constexpr const char *Name = "DataAction";
constexpr const char *DisplayName = "Data Action";
constexpr const char *Folder = "Data";
// The INFO text: the DataPool plugins' (PB4I§18; not recorded for this class [I]).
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
    P_Action,
    P_ignore,
    ParamCount = 12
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
            obc::stringParam("Action", "Action", "", 100, 2048, ""),
            obc::boolParam("ignore", "Set to Mute", false),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataAction
