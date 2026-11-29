// Written from the recorded descriptor (specs/plugins/vectors/numeric/b4k_data.json `descriptors`,
// BUILT_IN*FUNCTION*DataObjectTracker) and the stored block of the keep scene (`storage`, PB4K§13, §14): stored order =
// declaration order, the hidden stored parameters flagged; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

namespace obc::plugins::DataObjectTracker {

constexpr const char *Name = "DataObjectTracker";
constexpr const char *DisplayName = "Data Object Tracker";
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
    P_DestField,
    P_useObjContainer,
    P_whichObjContainer,
    P_objContainer,
    P_type,
    P_Format,
    P_trackWhenHidden,
    P_alwaysUpdate,
    P_offX,
    P_offY,
    P_offZ,
    P_scaleX,
    P_scaleY,
    P_scaleZ,
    P_absolute,
    ParamCount = 25
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::infoParam("info", "").flags(OBC_PF_NOT_IN_DESCRIPTOR),
            obc::intParam("Magic", "", 9473.0, -2147483648.0, 2147483647.0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::stringParam("FieldName", "Field Name", "", 50, 100, "").flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::boolParam("ValChangeNotify", "Notify Only On Change", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::boolParam("IsRemote", "", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::boolParam("IsOther", "Use Other Container", false),
            obc::radioParam("WhichOther", "    Which", 0, {"PARENT", "GrPARENT", " GrGrPARENT ", "REMOTE"}),
            obc::containerParam("RemoteContainer", "        Remote Container"),
            obc::boolParam("UseConvTable", "Use Conversion Table", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::stringParam("ConvTableName", "    Conversion Table Name", "", 50, 200, "").flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::stringParam("DestField", "Destination Field", "", 50, 20, ""),
            obc::boolParam("useObjContainer", "Use Object Container", false),
            obc::radioParam("whichObjContainer", "    Which", 0, {"PARENT", "GrPARENT", " GrGrPARENT ", "REMOTE"}),
            obc::containerParam("objContainer", "    Data Object Container"),
            obc::radioParam("type", "Track Type", 0, {" Position ", " Rotation ", " Scaling ", " BBox Size ", " Screen Pos ", " Visible "}),
            obc::radioParam("Format", "Format", 6, {"X", "Y", "Z", "X Y", "X Z", "Y Z", " X Y Z "}),
            obc::boolParam("trackWhenHidden", "Track when hidden", true),
            obc::boolParam("alwaysUpdate", "Always Update", false),
            obc::floatParam("offX", "Offset X", 0.0, -10000.0, 10000.0),
            obc::floatParam("offY", "Offset Y", 0.0, -10000.0, 10000.0),
            obc::floatParam("offZ", "Offset Z", 0.0, -10000.0, 10000.0),
            obc::floatParam("scaleX", "Scale X", 1.0, -10000.0, 10000.0),
            obc::floatParam("scaleY", "Scale Y", 1.0, -10000.0, 10000.0),
            obc::floatParam("scaleZ", "Scale Z", 1.0, -10000.0, 10000.0),
            obc::boolParam("absolute", "Absolute Values", false),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataObjectTracker
