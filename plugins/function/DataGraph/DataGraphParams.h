// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*DataGraph; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged, the INFO entry at its stored place;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::DataGraph {

constexpr const char *Name = "DataGraph";
constexpr const char *DisplayName = "Data Graph";
constexpr const char *Folder = "Data";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = true; // the stored block carries `info` at its place (OBC_CLASS_OWN_INFO)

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
    P_Format,
    P_dataMin,
    P_dataMax,
    P_posMin,
    P_posMax,
    P_clamp,
    P_normalize,
    ParamCount = 17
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
            obc::radioParam("Format", "Format", 1, {"X", "Y", "  X Y  "}),
            obc::floatParam("dataMin", "Data Min", 0.0, -100000000.0, 100000000.0),
            obc::floatParam("dataMax", "Data Max", 100.0, -10000000.0, 100000000.0),
            obc::floatParam("posMin", "Position Min", 0.0, -10000.0, 10000.0),
            obc::floatParam("posMax", "Position Max", 100.0, -10000.0, 10000.0),
            obc::boolParam("clamp", "Clamp", false),
            obc::boolParam("normalize", "Normalize", false),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataGraph
