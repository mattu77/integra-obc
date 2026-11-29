// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*PieValues; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged, the INFO entry at its stored place;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::PieValues {

constexpr const char *Name = "PieValues";
constexpr const char *DisplayName = "Pie Values";
constexpr const char *Folder = "Presenter";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = true; // the stored block carries `info` at its place (OBC_CLASS_OWN_INFO)

enum Param : uint32_t {
    P_info,
    P_BarMin,
    P_BarMax,
    P_MinVal,
    P_MaxVal,
    P_Scale,
    P_Slice,
    P_value0,
    P_value1,
    P_value2,
    P_value3,
    P_value4,
    P_value5,
    P_value6,
    P_value7,
    P_value8,
    P_value9,
    P_value10,
    P_value11,
    P_value12,
    P_value13,
    P_value14,
    P_value15,
    P_value16,
    P_value17,
    P_value18,
    P_value19,
    ParamCount = 27
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::infoParam("info", "").flags(OBC_PF_NOT_IN_DESCRIPTOR),
            obc::floatParam("BarMin", "Pie Min", 0.0, -9999999.0, 9999999.0),
            obc::floatParam("BarMax", "Pie Max", 100.0, -9999999.0, 9999999.0),
            obc::floatParam("MinVal", "Min Value", 0.0, -9999999.0, 9999999.0),
            obc::floatParam("MaxVal", "Max Value", 100.0, -9999999.0, 9999999.0),
            obc::floatParam("Scale", "Scale", 1.0, 0.0, 1.0),
            obc::floatParam("Slice", "Slice", 19.0, 0.0, 19.0),
            obc::floatParam("value0", "Value 0", 0.0, 0.0, 9999999.0),
            obc::floatParam("value1", "Value 1", 0.0, 0.0, 9999999.0),
            obc::floatParam("value2", "Value 2", 0.0, 0.0, 9999999.0),
            obc::floatParam("value3", "Value 3", 0.0, 0.0, 9999999.0),
            obc::floatParam("value4", "Value 4", 0.0, 0.0, 9999999.0),
            obc::floatParam("value5", "Value 5", 0.0, 0.0, 9999999.0),
            obc::floatParam("value6", "Value 6", 0.0, 0.0, 9999999.0),
            obc::floatParam("value7", "Value 7", 0.0, 0.0, 9999999.0),
            obc::floatParam("value8", "Value 8", 0.0, 0.0, 9999999.0),
            obc::floatParam("value9", "Value 9", 0.0, 0.0, 9999999.0),
            obc::floatParam("value10", "Value 10", 0.0, 0.0, 9999999.0),
            obc::floatParam("value11", "Value 11", 0.0, 0.0, 9999999.0),
            obc::floatParam("value12", "Value 12", 0.0, 0.0, 9999999.0),
            obc::floatParam("value13", "Value 13", 0.0, 0.0, 9999999.0),
            obc::floatParam("value14", "Value 14", 0.0, 0.0, 9999999.0),
            obc::floatParam("value15", "Value 15", 0.0, 0.0, 9999999.0),
            obc::floatParam("value16", "Value 16", 0.0, 0.0, 9999999.0),
            obc::floatParam("value17", "Value 17", 0.0, 0.0, 9999999.0),
            obc::floatParam("value18", "Value 18", 0.0, 0.0, 9999999.0),
            obc::floatParam("value19", "Value 19", 0.0, 0.0, 9999999.0),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::PieValues
