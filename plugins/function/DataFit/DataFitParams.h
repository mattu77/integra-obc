// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*DataFit; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::DataFit {

constexpr const char *Name = "DataFit";
constexpr const char *DisplayName = "Data Fit";
constexpr const char *Folder = "VisualDataTools";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = false;

enum Param : uint32_t {
    P_SharedMem,
    P_TransferMode,
    P_DataDelimSrc,
    P_DataDelimDest,
    P_KeyDataSrc1,
    P_KeyDataDest1,
    P_Scale1,
    P_Offset1,
    P_Autoscale1,
    P_Start1,
    P_Stop1,
    P_KeyDataSrc2,
    P_KeyDataDest2,
    P_Scale2,
    P_Offset2,
    P_Autoscale2,
    P_Start2,
    P_Stop2,
    P_KeyDataSrc3,
    P_KeyDataDest3,
    P_Scale3,
    P_Offset3,
    P_Autoscale3,
    P_Start3,
    P_Stop3,
    P_KeyDataSrc4,
    P_KeyDataDest4,
    P_Scale4,
    P_Offset4,
    P_Autoscale4,
    P_Start4,
    P_Stop4,
    P_KeyDataSrc5,
    P_KeyDataDest5,
    P_Scale5,
    P_Offset5,
    P_Autoscale5,
    P_Start5,
    P_Stop5,
    P_ResendData,
    ParamCount = 40
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::radioParam("SharedMem", "Shared Mem.", 3, {" Scene ", " Global ", " Distributed ", " Inactive "}),
            obc::radioParam("TransferMode", "Transfer Mode", 0, {" String ", " Array "}),
            obc::stringParam("DataDelimSrc", "Data Delim. Src.", ",", 50, 100, ""),
            obc::stringParam("DataDelimDest", "Data Delim. Dest.", ",", 50, 100, ""),
            obc::stringParam("KeyDataSrc1", "Key Data Src.1", "DataSrc1", 50, 100, ""),
            obc::stringParam("KeyDataDest1", "Key Data Dest.1", "DataDest1", 50, 50000, ""),
            obc::floatParam("Scale1", "Scale", 1.0, -1000.0, 1000.0),
            obc::floatParam("Offset1", "Offset", 0.0, -100000.0, 100000.0),
            obc::boolParam("Autoscale1", "Autoscale", false),
            obc::floatParam("Start1", "  Start", 0.0, -100000.0, 100000.0),
            obc::floatParam("Stop1", "  Stop", 100.0, -100000.0, 100000.0),
            obc::stringParam("KeyDataSrc2", "Key Data Src.2", "", 50, 100, ""),
            obc::stringParam("KeyDataDest2", "Key Data Dest.2", "", 50, 50000, ""),
            obc::floatParam("Scale2", "Scale", 1.0, -1000.0, 1000.0),
            obc::floatParam("Offset2", "Offset", 0.0, -100000.0, 100000.0),
            obc::boolParam("Autoscale2", "Autoscale", false),
            obc::floatParam("Start2", "  Start", 0.0, -100000.0, 100000.0),
            obc::floatParam("Stop2", "  Stop", 100.0, -100000.0, 100000.0),
            obc::stringParam("KeyDataSrc3", "Key Data Src.3", "", 50, 100, ""),
            obc::stringParam("KeyDataDest3", "Key Data Dest.3", "", 50, 50000, ""),
            obc::floatParam("Scale3", "Scale", 1.0, -1000.0, 1000.0),
            obc::floatParam("Offset3", "Offset", 0.0, -100000.0, 100000.0),
            obc::boolParam("Autoscale3", "Autoscale", false),
            obc::floatParam("Start3", "  Start", 0.0, -100000.0, 100000.0),
            obc::floatParam("Stop3", "  Stop", 100.0, -100000.0, 100000.0),
            obc::stringParam("KeyDataSrc4", "Key Data Src.4", "", 50, 100, ""),
            obc::stringParam("KeyDataDest4", "Key Data Dest.4", "", 50, 50000, ""),
            obc::floatParam("Scale4", "Scale", 1.0, -1000.0, 1000.0),
            obc::floatParam("Offset4", "Offset", 0.0, -100000.0, 100000.0),
            obc::boolParam("Autoscale4", "Autoscale", false),
            obc::floatParam("Start4", "  Start", 0.0, -100000.0, 100000.0),
            obc::floatParam("Stop4", "  Stop", 100.0, -100000.0, 100000.0),
            obc::stringParam("KeyDataSrc5", "Key Data Src.5", "", 50, 100, ""),
            obc::stringParam("KeyDataDest5", "Key Data Dest.5", "", 50, 50000, ""),
            obc::floatParam("Scale5", "Scale", 1.0, -1000.0, 1000.0),
            obc::floatParam("Offset5", "Offset", 0.0, -100000.0, 100000.0),
            obc::boolParam("Autoscale5", "Autoscale", false),
            obc::floatParam("Start5", "  Start", 0.0, -100000.0, 100000.0),
            obc::floatParam("Stop5", "  Stop", 100.0, -100000.0, 100000.0),
            obc::buttonParam("ResendData", "Resend Data"),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataFit
