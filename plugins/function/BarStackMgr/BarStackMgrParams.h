// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*BarStackMgr; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::BarStackMgr {

constexpr const char *Name = "BarStackMgr";
constexpr const char *DisplayName = "Bar Stack";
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
    P_Corners,
    P_Width,
    P_BarWidth,
    P_BarMaxWidth,
    P_Depth,
    P_BarDepth,
    P_BarGapRatio,
    P_DrawZero,
    P_TesselationLength,
    P_ProgressMode,
    P_RelativeLength,
    P_Start,
    P_TotalLength,
    P_RepositionStart,
    ParamCount = 38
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
            obc::intParam("Corners", "Corners", 2.0, 1.0, 1000.0),
            obc::radioParam("Width", "Chart Width", 0, {" Single Bar ", " Total "}),
            obc::floatParam("BarWidth", "Bar Width", 50.0, 0.0, 100000.0),
            obc::floatParam("BarMaxWidth", "  Max. Width", 100000.0, 0.0, 100000.0),
            obc::radioParam("Depth", "Depth", 0, {" Equals Width ", " Custom "}),
            obc::floatParam("BarDepth", "  Bar Depth", 50.0, 0.0, 100000.0),
            obc::floatParam("BarGapRatio", "Bar Gap Ratio[%]", 50.0, 0.0, 10000.0).descriptor("\"BarGapRatio\" \"Bar Gap Ratio[%]\" FLOAT 50.000000 0.000000 10000.000000"),
            obc::boolParam("DrawZero", "DrawZero", false),
            obc::intParam("TesselationLength", "Tesselation Length", 0.0, 0.0, 100.0),
            obc::radioParam("ProgressMode", "ProgressMode", 0, {" Bars ", " Chart X ", " Chart Y "}),
            obc::boolParam("RelativeLength", "Relative Length", false),
            obc::floatParam("Start", "Start[%]", 0.0, 0.0, 100000.0).descriptor("\"Start\" \"Start[%]\" FLOAT 0.000000 0.000000 100000.000000"),
            obc::floatParam("TotalLength", "Stop[%]", 100.0, 0.0, 100000.0).descriptor("\"TotalLength\" \"Stop[%]\" FLOAT 100.000000 0.000000 100000.000000"),
            obc::boolParam("RepositionStart", "Reposition Start", false),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::BarStackMgr
