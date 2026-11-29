// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*LineStackMgr; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::LineStackMgr {

constexpr const char *Name = "LineStackMgr";
constexpr const char *DisplayName = "Line Stack";
constexpr const char *Folder = "VisualDataTools";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = false;

enum Param : uint32_t {
    P_INITIALIZE,
    P_StackGap,
    P_DataXFit,
    P_DataXScale,
    P_DataXOffset,
    P_DataXAutoScale,
    P_DataXFitSize,
    P_DataXDetectLimits,
    P_DataXLimitThreshold,
    P_DataXStart,
    P_DataXStop,
    P_DataYFit,
    P_DataYScale,
    P_DataYOffset,
    P_DataYAutoScale,
    P_DataYStop,
    P_DataAnimation,
    P_AnimationMode,
    P_AnimationBalance,
    P_AnimationDuration,
    P_AnimationProgress,
    P_HDataAnimation,
    P_HAnimationDuration,
    P_HAlignment,
    P_LineType,
    P_LengthMode,
    P_Length,
    P_TesselationLength,
    P_Width,
    P_Depth,
    P_TesselationWidth,
    P_TesselationDepth,
    P_ConstWidth,
    P_Miter,
    P_Selection,
    P_ConstSpeed,
    P_Start,
    P_Stop,
    P_RepositionStart,
    ParamCount = 39
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::buttonParam("INITIALIZE", "Initialize stacked chart"),
            obc::floatParam("StackGap", "Stack Gap", 0.0, 0.0, 100000.0),
            obc::boolParam("DataXFit", "DataX Fit", false),
            obc::floatParam("DataXScale", "  DataX Scale", 1.0, -100000.0, 100000.0),
            obc::floatParam("DataXOffset", "  DataX Offset", 0.0, -100000.0, 100000.0),
            obc::boolParam("DataXAutoScale", "  DataX Auto Scale", false),
            obc::radioParam("DataXFitSize", "    DataX Fit Size", 0, {" Total ", " Current "}),
            obc::boolParam("DataXDetectLimits", "    DataX Detect Limits", false),
            obc::floatParam("DataXLimitThreshold", "    DataX Threshold", 0.0, 0.0, 100000.0),
            obc::floatParam("DataXStart", "    DataX Start", 0.0, -100000.0, 100000.0),
            obc::floatParam("DataXStop", "    DataX Stop", 100.0, -100000.0, 100000.0),
            obc::boolParam("DataYFit", "DataY Fit", false),
            obc::floatParam("DataYScale", "  DataY Scale", 1.0, 0.0, 100000.0),
            obc::floatParam("DataYOffset", "  DataY Offset", 0.0, 0.0, 100000.0),
            obc::boolParam("DataYAutoScale", "  DataY AutoScale", false),
            obc::floatParam("DataYStop", "    DataY Stop", 100.0, 0.0, 100000.0),
            obc::radioParam("DataAnimation", "Value Animation", 0, {" Disable ", " Timer ", " Director "}),
            obc::radioParam("AnimationMode", "  Animation Mode", 0, {"Concurrent", "Left to Right", "Right to Left"}),
            obc::boolParam("AnimationBalance", "  Balance Speed", true),
            obc::floatParam("AnimationDuration", "  Duration[sec.]", 1.5, 0.1, 60.0).descriptor("\"AnimationDuration\" \"  Duration[sec.]\" FLOAT 1.500000 0.100000 60.000000"),
            obc::floatParam("AnimationProgress", "", 0.0, -1.0e30, 1.0e30).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NO_CLAMP),
            obc::radioParam("HDataAnimation", "Data Nodes Animation", 0, {" Disable ", " Timer "}),
            obc::floatParam("HAnimationDuration", "  Duration[sec.]", 1.5, 0.1, 60.0).descriptor("\"HAnimationDuration\" \"  Duration[sec.]\" FLOAT 1.500000 0.100000 60.000000"),
            obc::radioParam("HAlignment", "Horizontal Alignment", 0, {" Left ", " Center ", " Right "}),
            obc::radioParam("LineType", "Line Type", 0, {"Linear", "Spline", "Constrained Spline"}),
            obc::radioParam("LengthMode", "Width Mode", 0, {" Total ", " Single Line "}),
            obc::floatParam("Length", "Width", 50.0, 0.0, 100000.0),
            obc::intParam("TesselationLength", "  Tesselation Width", 30.0, 0.0, 500.0),
            obc::floatParam("Width", "Thickness", 10.0, 0.0, 100000.0),
            obc::floatParam("Depth", "Depth", 0.0, 0.0, 100000.0),
            obc::intParam("TesselationWidth", "Tesselation Thickness", 0.0, 0.0, 100.0),
            obc::intParam("TesselationDepth", "Tesselation Depth", 0.0, 0.0, 100.0),
            obc::boolParam("ConstWidth", "Const. Thickness", false),
            obc::boolParam("Miter", "  Miter", false),
            obc::radioParam("Selection", "Selection", 0, {" Relative ", " Absolute ", " ID "}),
            obc::boolParam("ConstSpeed", "Const. Speed", true),
            obc::floatParam("Start", "Start[%, abs, #]", 0.0, 0.0, 100000.0).descriptor("\"Start\" \"Start[%, abs, #]\" FLOAT 0.000000 0.000000 100000.000000"),
            obc::floatParam("Stop", "Stop[%, abs, #]", 100.0, 0.0, 100000.0).descriptor("\"Stop\" \"Stop[%, abs, #]\" FLOAT 100.000000 0.000000 100000.000000"),
            obc::boolParam("RepositionStart", "Reposition Start", false),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::LineStackMgr
