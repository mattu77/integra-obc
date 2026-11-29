// Written from the recorded descriptor (specs/plugins/vectors/numeric/b4k_data.json `descriptors`,
// BUILT_IN*FUNCTION*DataFeedback) and the stored block of the keep scene (`storage`, PB4K§13, §14): stored order =
// declaration order, the hidden stored parameters flagged; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

namespace obc::plugins::DataFeedback {

constexpr const char *Name = "DataFeedback";
constexpr const char *DisplayName = "Data Feedback";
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
    P_DstHost,
    P_DstPort,
    P_type,
    P_Connect,
    P_Message,
    P_addEOL,
    P_addDelimiter,
    P_charOfDelimiter,
    P_readAnswers,
    ParamCount = 19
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
            obc::stringParam("DstHost", "Destination Host", "localhost", 40, 300, ""),
            obc::intParam("DstPort", "Destination Port", 7777.0, 0.0, 65536.0),
            obc::radioParam("type", "Connection Type", 0, {"  UDP  ", "  TCP  "}),
            obc::buttonParam("Connect", "Connect"),
            obc::stringParam("Message", "Message", "", 40, 300, ""),
            obc::boolParam("addEOL", "Add EOL (CR & LF) to TCP ", false),
            obc::boolParam("addDelimiter", "Add Delimiter to TCP", false),
            obc::intParam("charOfDelimiter", "    ASCII Of Delimiter", 10.0, 0.0, 255.0),
            obc::boolParam("readAnswers", "Read (and ignore) TCP Replies", false),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataFeedback
