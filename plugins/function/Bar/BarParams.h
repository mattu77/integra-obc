// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*Bar; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged, the INFO entry at its stored place;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::Bar {

constexpr const char *Name = "Bar";
constexpr const char *DisplayName = "Bar";
constexpr const char *Folder = "Presenter";
constexpr uint32_t EnginesListed = OBC_ENGINE_V3 | OBC_ENGINE_V4;
constexpr bool OwnInfo = true; // the stored block carries `info` at its place (OBC_CLASS_OWN_INFO)

enum Param : uint32_t {
    P_standalone,
    P_BarMin,
    P_BarMax,
    P_value,
    P_ObjMin,
    P_ObjMax,
    P_ParamType,
    P_ParamName,
    P_PosParam,
    P_RotParam,
    P_ScaleParam,
    P_TextParam,
    P_info,
    P_Initialize,
    ParamCount = 14
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::boolParam("standalone", "Standalone", false),
            obc::floatParam("BarMin", "Bar Min", 0.0, -9999999.0, 9999999.0),
            obc::floatParam("BarMax", "Bar Max", 100.0, -9999999.0, 9999999.0),
            obc::floatParam("value", "Value", 0.0, -9999999.0, 9999999.0),
            obc::floatParam("ObjMin", "Obj Min", 0.0, -9999999.0, 9999999.0),
            obc::floatParam("ObjMax", "Obj Max", 100.0, -9999999.0, 9999999.0),
            obc::radioParam("ParamType", "Param Type  ", 0, {"Param", "Position", "Rotation", "Scale", "Alpha", "Text"}),
            obc::stringParam("ParamName", "Param Name  ", "", 20, 50, "-*/_A-Za-z0-9 "),
            obc::radioParam("PosParam", "Position", 0, {"  X  ", "  Y  ", "  Z  "}),
            obc::radioParam("RotParam", "Rotation", 0, {"  X  ", "  Y  ", "  Z  "}),
            obc::radioParam("ScaleParam", "Scale", 0, {" All ", "  X  ", "  Y  ", "  Z  "}),
            obc::radioParam("TextParam", "Text", 0, {"Integer", "Float", "Formatted"}),
            obc::infoParam("info", "").flags(OBC_PF_NOT_IN_DESCRIPTOR),
            obc::buttonParam("Initialize", "Initialize"),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::Bar
