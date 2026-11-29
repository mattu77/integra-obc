// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*DataLabel; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::DataLabel {

constexpr const char *Name = "DataLabel";
constexpr const char *DisplayName = "Data Label";
constexpr const char *Folder = "VisualDataTools";
constexpr uint32_t EnginesListed = OBC_ENGINE_V3 | OBC_ENGINE_V4;
constexpr bool OwnInfo = false;

enum Param : uint32_t {
    P_SharedMem,
    P_KeyData,
    P_TransferMode,
    P_Data,
    P_DataDelim,
    P_LabelType,
    P_DataFit,
    P_DataScale,
    P_DataOffset,
    P_DataAutoScale,
    P_DataFitSize,
    P_DataDetectLimits,
    P_DataLimitThreshold,
    P_DataStart,
    P_DataStop,
    P_NiceNubers,
    P_RemoveMultiples,
    P_Sort,
    P_DrawZero,
    P_Decimals,
    P_CustomDecimalSymbol,
    P_DecimalSymbol,
    P_Prefix,
    P_Unit,
    P_HAlignment,
    P_PosX,
    P_PosXType,
    P_OffsetX,
    P_DistanceX,
    P_PosY,
    P_PosYType,
    P_OffsetY,
    P_DistanceY,
    P_PosZ,
    P_PosZType,
    P_OffsetZ,
    P_DistanceZ,
    P_CopyContainer,
    P_UseAlpha,
    P_UseScaling,
    P_AnimateValues,
    P_RelativeLength,
    P_ConstSpeed,
    P_TotalLength,
    P_Alphamax,
    P_Scalingmax,
    ParamCount = 46
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::radioParam("SharedMem", "Shared Mem.", 3, {" Scene ", " Global ", " Distributed ", " Inactive "}),
            obc::stringParam("KeyData", "Key Data", "Data", 40, 100, ""),
            obc::radioParam("TransferMode", "Transfer Mode", 0, {" String ", " Array "}),
            obc::stringParam("Data", "Data", "", 40, 65000, ""),
            obc::stringParam("DataDelim", "Data Delim.", ",", 40, 100, ""),
            obc::radioParam("LabelType", "Label Type", 0, {" Numeric ", " Alphabetic "}),
            obc::boolParam("DataFit", "Data Fit", false),
            obc::floatParam("DataScale", "  Data Scale", 1.0, -100000.0, 100000.0),
            obc::floatParam("DataOffset", "  Data Offset", 0.0, -100000.0, 100000.0),
            obc::boolParam("DataAutoScale", "  Data Auto Scale", false),
            obc::radioParam("DataFitSize", "    Data Fit Size", 0, {" Total ", " Current "}),
            obc::boolParam("DataDetectLimits", "    Data Detect Limits", false),
            obc::floatParam("DataLimitThreshold", "    Data Threshold", 0.0, 0.0, 100000.0),
            obc::floatParam("DataStart", "    Data Start", 0.0, -100000.0, 100000.0),
            obc::floatParam("DataStop", "    Data Stop", 100.0, -100000.0, 100000.0),
            obc::boolParam("NiceNubers", "Nice Numbers", false),
            obc::boolParam("RemoveMultiples", "Remove Multiples", false),
            obc::radioParam("Sort", "Sort", 0, {" Off ", " Ascending ", " Descending "}),
            obc::boolParam("DrawZero", "Draw Zero", true),
            obc::intParam("Decimals", "Decimals", 2.0, 0.0, 100.0),
            obc::boolParam("CustomDecimalSymbol", "Custom Decimal Symbol", false),
            obc::stringParam("DecimalSymbol", "Decimal Symbol", ".", 40, 40, ""),
            obc::stringParam("Prefix", "Prefix", "", 40, 50, ""),
            obc::stringParam("Unit", "Suffix", "", 40, 50, ""),
            obc::radioParam("HAlignment", "Horizontal Alignment", 0, {" Left ", " Center ", " Right "}),
            obc::boolParam("PosX", "", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::radioParam("PosXType", "PosX", 0, {" Off ", " Range ", " Data "}),
            obc::floatParam("OffsetX", "  OffsetX", 0.0, -100000.0, 100000.0),
            obc::floatParam("DistanceX", "  DistanceX", 100.0, -100000.0, 100000.0),
            obc::boolParam("PosY", "", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::radioParam("PosYType", "PosY", 0, {" Off ", " Range ", " Data "}),
            obc::floatParam("OffsetY", "  OffsetY", 0.0, -100000.0, 100000.0),
            obc::floatParam("DistanceY", "  DistanceY", 100.0, -100000.0, 100000.0),
            obc::boolParam("PosZ", "", false).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::radioParam("PosZType", "PosZ", 0, {" Off ", " Range ", " Data "}),
            obc::floatParam("OffsetZ", "  OffsetZ", 0.0, -100000.0, 100000.0),
            obc::floatParam("DistanceZ", "  DistanceZ", 100.0, -100000.0, 100000.0),
            obc::boolParam("CopyContainer", "Copy Container", false),
            obc::boolParam("UseAlpha", "Use Alpha", false),
            obc::boolParam("UseScaling", "Use Scaling", false),
            obc::boolParam("AnimateValues", "Animate Values", false),
            obc::boolParam("RelativeLength", "  Relative Length", false),
            obc::boolParam("ConstSpeed", "  Const. Speed", false),
            obc::floatParam("TotalLength", "  Total Length[%]", 100.0, 0.0, 100000.0).descriptor("\"TotalLength\" \"  Total Length[%]\" FLOAT 100.000000 0.000000 100000.000000"),
            obc::floatParam("Alphamax", "  Alpha max.", 100.0, 0.0, 100.0),
            obc::floatParam("Scalingmax", "  Scaling max.", 1.0, 0.0, 100.0),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataLabel
