// Written by a B4m generator from the recorded descriptor (specs/plugins/vectors/b4m/descriptors.json,
// BUILT_IN*GEOM*PieChart) and the stored block (storage.json, PB4M§14): stored order = declaration order,
// the hidden stored parameters flagged; the INFO entry is the host's trailing one; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::PieChart {

constexpr const char *Name = "PieChart";
constexpr const char *DisplayName = "Pie Chart";
constexpr const char *Folder = "VisualDataTools";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t {
    P_SharedMem,
    P_KeyData,
    P_TransferMode,
    P_Data,
    P_DataDelim,
    P_NumberFormat,
    P_DecimalPoint,
    P_DataFit,
    P_DataScale,
    P_DataOffset,
    P_DataAutoScale,
    P_DataFitSize,
    P_DataDetectLimits,
    P_DataLimitThreshold,
    P_DataStart,
    P_DataStop,
    P_DataAnimation,
    P_AnimationMode,
    P_AnimationBalance,
    P_AnimationDuration,
    P_AnimationProgress,
    P_Diameter,
    P_TotalSegment,
    P_InnerCutoff,
    P_Height,
    P_Corners,
    P_KeepProportions,
    P_ConstOffset,
    P_CenterOffset,
    P_PieceScaling,
    P_PieceSize,
    P_Bevel,
    P_BevelTop,
    P_BevelBottom,
    P_BevelSize,
    P_BevelSteps,
    P_MovePiece,
    P_PieceOffset,
    P_PieceHeightOffset,
    P_EffectRange,
    P_EffectDistribution,
    P_PosContainer,
    P_ContainerOffset,
    P_CenterContainer,
    P_PosX,
    P_PosY,
    P_PosZ,
    P_ContainerPosZ,
    P_Map,
    P_ColorID,
    P_Color,
    P_ColorStorage,
    ParamCount = 52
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
            obc::radioParam("NumberFormat", "Number Format", 0, {" System Locale ", " Custom "}),
            obc::stringParam("DecimalPoint", "  Decimal Symbol", ".", 40, 2, ""),
            obc::boolParam("DataFit", "Data Fit", false),
            obc::floatParam("DataScale", "  Data Scale", 1.0, -100000.0, 100000.0),
            obc::floatParam("DataOffset", "  Data Offset", 0.0, -100000.0, 100000.0),
            obc::boolParam("DataAutoScale", "  Data Auto Scale", false),
            obc::radioParam("DataFitSize", "    Data Fit Size", 0, {" Total ", " Current "}),
            obc::boolParam("DataDetectLimits", "    Data Detect Limits", false),
            obc::floatParam("DataLimitThreshold", "    Data Threshold", 0.0, 0.0, 100000.0),
            obc::floatParam("DataStart", "    Data Start", 0.0, -100000.0, 100000.0),
            obc::floatParam("DataStop", "    Data Stop", 100.0, -100000.0, 100000.0),
            obc::radioParam("DataAnimation", "Values Animation", 0, {" Disable ", " Timer ", " Director "}),
            obc::radioParam("AnimationMode", "  Animation Mode", 0, {"Concurrent", "Left to Right", "Right to Left"}),
            obc::boolParam("AnimationBalance", "  Balance Speed", true),
            obc::floatParam("AnimationDuration", "  Duration[sec.]", 1.5, 0.1, 60.0).descriptor("\"AnimationDuration\" \"  Duration[sec.]\" FLOAT 1.500000 0.100000 60.000000"),
            obc::floatParam("AnimationProgress", "", 0.0, -1.0e30, 1.0e30).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NO_CLAMP),
            obc::floatParam("Diameter", "Diameter", 100.0, 0.0, 1000000.0),
            obc::floatParam("TotalSegment", "Total Segment[deg]", 360.0, 0.0, 360.0).descriptor("\"TotalSegment\" \"Total Segment[deg]\" FLOAT 360.000000 0.000000 360.000000"),
            obc::floatParam("InnerCutoff", "Inner Cutoff", 0.0, 0.0, 1000000.0),
            obc::floatParam("Height", "Height", 20.0, 0.0, 1000000.0),
            obc::intParam("Corners", "Corners", 30.0, 0.0, 10000.0),
            obc::boolParam("KeepProportions", "Keep Proportions", true),
            obc::boolParam("ConstOffset", "  Const. Offset", true),
            obc::floatParam("CenterOffset", "Center Offset", 0.0, 0.0, 1000000.0),
            obc::radioParam("PieceScaling", "Piece Scaling", 0, {" All ", " Single ", " Fit "}),
            obc::floatParam("PieceSize", "Piece Size[%]", 100.0, 0.0, 100000.0).descriptor("\"PieceSize\" \"Piece Size[%]\" FLOAT 100.000000 0.000000 100000.000000"),
            obc::boolParam("Bevel", "Bevel", false),
            obc::boolParam("BevelTop", "  Bevel Top", false),
            obc::boolParam("BevelBottom", "  Bevel Bottom", false),
            obc::floatParam("BevelSize", "  Bevel Size[%]", 10.0, 0.0, 100.0).descriptor("\"BevelSize\" \"  Bevel Size[%]\" FLOAT 10.000000 0.000000 100.000000"),
            obc::intParam("BevelSteps", "  Bevel Steps", 1.0, 1.0, 100.0),
            obc::intParam("MovePiece", "Move Piece", -1.0, -1.0, 1000.0),
            obc::floatParam("PieceOffset", "  Center Offset", 50.0, 0.0, 100000.0),
            obc::floatParam("PieceHeightOffset", "  Height Offset", 0.0, -100000.0, 100000.0),
            obc::intParam("EffectRange", "  Effect Range", 0.0, 0.0, 1000.0),
            obc::boolParam("EffectDistribution", "  Effect Distribution", false),
            obc::boolParam("PosContainer", "Pos. Container", false),
            obc::floatParam("ContainerOffset", "  Container Offset", 100.0, 0.0, 100000.0),
            obc::boolParam("CenterContainer", "  Center Container", false),
            obc::boolParam("PosX", "  PosX", true),
            obc::boolParam("PosY", "  PosY", true),
            obc::boolParam("PosZ", "  PosZ", true),
            obc::floatParam("ContainerPosZ", "  Container Pos. Z[%]", 0.0, -100000.0, 100000.0).descriptor("\"ContainerPosZ\" \"  Container Pos. Z[%]\" FLOAT 0.000000 -100000.000000 100000.000000"),
            obc::radioParam("Map", "Map", 0, {" Color Bar ", " Image ", " Color "}),
            obc::intParam("ColorID", "  Color ID", 0.0, 0.0, 30.0),
            obc::colorParam("Color", "  Color", 1.0f, 1.0f, 1.0f, 1.0f),
            obc::stringParam("ColorStorage", "", "", 0, 65000, "").flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::PieChart
