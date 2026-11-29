// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*BarValues; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::BarValues {

constexpr const char *Name = "BarValues";
constexpr const char *DisplayName = "Bar Values";
constexpr const char *Folder = "Presenter";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = false;

enum Param : uint32_t {
    P_NumBars,
    P_Auto_Max,
    P_BarMax,
    P_BarMin,
    P_Scale,
    P_Bar_Anim,
    P_Bar_Value__1,
    P_Bar_Value__2,
    P_Bar_Value__3,
    P_Bar_Value__4,
    P_Bar_Value__5,
    P_Bar_Value__6,
    P_Bar_Value__7,
    P_Bar_Value__8,
    P_Bar_Value__9,
    P_Bar_Value__10,
    P_Bar_Value__11,
    P_Bar_Value__12,
    P_Bar_Value__13,
    P_Bar_Value__14,
    P_Bar_Value__15,
    P_Bar_Value__16,
    P_Bar_Value__17,
    P_Bar_Value__18,
    P_Bar_Value__19,
    P_Bar_Value__20,
    P_Bar_Value__21,
    P_Bar_Value__22,
    P_Bar_Value__23,
    P_Bar_Value__24,
    P_Bar_Value__25,
    ParamCount = 31
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::intParam("NumBars", "Num Bars", 1.0, 1.0, 25.0),
            obc::radioParam("Auto_Max", "Auto Max", 0, {"Manual", " Auto "}),
            obc::floatParam("BarMax", "Bar Max", 100.0, -9999999.0, 9999999.0),
            obc::floatParam("BarMin", "Bar Min", 0.0, -9999999.0, 9999999.0),
            obc::floatParam("Scale", "Scale", 1.0, 0.0, 1.0),
            obc::floatParam("Bar_Anim", "Bar Animation", 1.0, 0.0, 24.0) /* GET after the add 1 (PB4N§1 [V]) */.descriptor("\"Bar_Anim\" \"Bar Animation\" FLOAT 24.000000 0.000000 24.000000"),
            obc::floatParam("Bar_Value__1", "Bar Value  1", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__2", "Bar Value  2", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__3", "Bar Value  3", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__4", "Bar Value  4", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__5", "Bar Value  5", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__6", "Bar Value  6", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__7", "Bar Value  7", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__8", "Bar Value  8", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__9", "Bar Value  9", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__10", "Bar Value  10", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__11", "Bar Value  11", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__12", "Bar Value  12", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__13", "Bar Value  13", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__14", "Bar Value  14", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__15", "Bar Value  15", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__16", "Bar Value  16", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__17", "Bar Value  17", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__18", "Bar Value  18", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__19", "Bar Value  19", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__20", "Bar Value  20", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__21", "Bar Value  21", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__22", "Bar Value  22", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__23", "Bar Value  23", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__24", "Bar Value  24", 1.0, 0.0, 999999.0),
            obc::floatParam("Bar_Value__25", "Bar Value  25", 1.0, 0.0, 999999.0),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::BarValues
