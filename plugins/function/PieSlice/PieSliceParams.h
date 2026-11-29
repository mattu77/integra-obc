// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*PieSlice; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged, the INFO entry at its stored place;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::PieSlice {

constexpr const char *Name = "PieSlice";
constexpr const char *DisplayName = "Pie Slice";
constexpr const char *Folder = "Presenter";
constexpr uint32_t EnginesListed = OBC_ENGINE_V3 | OBC_ENGINE_V4;
constexpr bool OwnInfo = true; // the stored block carries `info` at its place (OBC_CLASS_OWN_INFO)

enum Param : uint32_t {
    P_info,
    P_BarMin,
    P_BarMax,
    P_value1,
    P_value2,
    P_ContFrom,
    P_ContTo,
    P_Offset,
    P_TextOfftse,
    P_ControlText,
    P_Initialize,
    ParamCount = 11
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::infoParam("info", "").flags(OBC_PF_NOT_IN_DESCRIPTOR),
            obc::floatParam("BarMin", "", 0.0, -1.0e30, 1.0e30).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NO_CLAMP),
            obc::floatParam("BarMax", "", 100.0, -1.0e30, 1.0e30).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NO_CLAMP),
            obc::floatParam("value1", "", 0.0, -1.0e30, 1.0e30).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NO_CLAMP),
            obc::floatParam("value2", "", 0.0, -1.0e30, 1.0e30).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NO_CLAMP),
            obc::floatParam("ContFrom", "Obj Min", 0.0, 0.0, 360.0),
            obc::floatParam("ContTo", "Obj Max", 360.0, 0.0, 360.0),
            obc::floatParam("Offset", "Offset", 0.0, 0.0, 100000.0),
            obc::floatParam("TextOfftse", "Text Offset", 0.0, -100000.0, 100000.0),
            obc::radioParam("ControlText", "Control Text Values", 0, {"No", "Integer", "Float", "Formatted"}),
            obc::buttonParam("Initialize", "Initialize"),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::PieSlice
