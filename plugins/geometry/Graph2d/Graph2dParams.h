// Written by a B4m generator from the recorded descriptor (specs/plugins/vectors/b4m/descriptors.json,
// BUILT_IN*GEOM*Graph2d) and the stored block (storage.json, PB4M§14): stored order = declaration order,
// the hidden stored parameters flagged; the INFO entry is the host's trailing one; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::Graph2d {

constexpr const char *Name = "Graph2d";
constexpr const char *DisplayName = "Graph 2D";
constexpr const char *Folder = "Default";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t {
    P_channel,
    P_use,
    P_max,
    P_3D,
    P_bShowBack,
    P_graphType,
    P_constWidth,
    P_lineWidth,
    P_constLineWidth,
    P_barWidth,
    P_barType,
    P_barAnimType,
    P_reduction,
    P_minNumPoints,
    P_bUseColors,
    P_bColorKey,
    P_fValueOffset,
    P_colPositive,
    P_colNegative,
    P_showFrame,
    P_szData,
    P_fileName,
    P_fAspectRatio,
    P_refresh,
    ParamCount = 24
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::intParam("channel", "Channel", 1.0, 1.0, 999.0),
            obc::radioParam("use", "Use", 0, {"Channel", "Remote"}),
            obc::floatParam("max", "Max (%)", 100.0, 0.0, 100.0),
            obc::boolParam("3D", "3D", false),
            obc::boolParam("bShowBack", "    Show Back", false),
            obc::radioParam("graphType", "Type", 0, {"Graph", "Line", "Bars"}),
            obc::boolParam("constWidth", "    Constant Width", false),
            obc::intParam("lineWidth", "    Line Width (%)", 5.0, 0.0, 100.0),
            obc::floatParam("constLineWidth", "    Line Width (%)", 1.0, 0.0, 100.0),
            obc::intParam("barWidth", "    Bar Width (%)", 70.0, 0.0, 100.0),
            obc::radioParam("barType", "    Bar Type", 0, {"Box", "Cylinder"}),
            obc::radioParam("barAnimType", "    Bar Animation", 0, {"One By One", "All Together"}),
            obc::intParam("reduction", "    Reduction (%)", 0.0, 0.0, 100.0),
            obc::intParam("minNumPoints", "    Minimum Points", 25.0, 2.0, 1000.0),
            obc::boolParam("bUseColors", "Use Colors", false),
            obc::radioParam("bColorKey", "    Color According to", 0, {"Value", "Gradient"}),
            obc::floatParam("fValueOffset", "    Value Offset", 0.0, -999999.0, 999999.0),
            obc::colorParam("colPositive", "    Positve", 1.0f, 1.0f, 1.0f, 1.0f),
            obc::colorParam("colNegative", "    Negative", 1.0f, 1.0f, 1.0f, 1.0f),
            obc::boolParam("showFrame", "Show Frame", false),
            obc::stringParam("szData", "", "", 0, 65000, "").flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::stringParam("fileName", "", "", 0, 65000, "").flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::floatParam("fAspectRatio", "Aspect Ratio", 1.0, 0.01, 99.0),
            obc::buttonParam("refresh", "Refresh Data File"),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::Graph2d
