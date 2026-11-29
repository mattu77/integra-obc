// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*BarValue; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::BarValue {

constexpr const char *Name = "BarValue";
constexpr const char *DisplayName = "Bar Value";
constexpr const char *Folder = "Presenter";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = false;

enum Param : uint32_t {
    P_BarMin,
    P_BarMax,
    P_value,
    P_effectCounters,
    P_TriggerType0,
    P_threshold0,
    P_command0,
    P_pad0,
    P_TriggerType1,
    P_threshold1,
    P_command1,
    P_pad1,
    P_TriggerType2,
    P_threshold2,
    P_command2,
    P_pad2,
    P_TriggerType3,
    P_threshold3,
    P_command3,
    P_pad3,
    P_TriggerType4,
    P_threshold4,
    P_command4,
    P_pad4,
    ParamCount = 24
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::floatParam("BarMin", "Bar Min", 0.0, -9999999.0, 9999999.0),
            obc::floatParam("BarMax", "Bar Max", 100.0, -9999999.0, 9999999.0),
            obc::floatParam("value", "Value", 0.0, -9999999.0, 9999999.0),
            obc::boolParam("effectCounters", "control counters", true),
            obc::radioParam("TriggerType0", "Type", 0, {"Off", "Up", "Down"}),
            obc::floatParam("threshold0", "Threshold", 0.0, -9999999.0, 9999999.0),
            obc::stringParam("command0", "Command", "", 50, 200, " -*/_A-Za-z0-9"),
            obc::intParam("pad0", "", 0.0, -2147483648.0, 2147483647.0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::radioParam("TriggerType1", "Type", 0, {"Off", "Up", "Down"}),
            obc::floatParam("threshold1", "Threshold", 0.0, -9999999.0, 9999999.0),
            obc::stringParam("command1", "Command", "", 50, 200, " -*/_A-Za-z0-9"),
            obc::intParam("pad1", "", 0.0, -2147483648.0, 2147483647.0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::radioParam("TriggerType2", "Type", 0, {"Off", "Up", "Down"}),
            obc::floatParam("threshold2", "Threshold", 0.0, -9999999.0, 9999999.0),
            obc::stringParam("command2", "Command", "", 50, 200, " -*/_A-Za-z0-9"),
            obc::intParam("pad2", "", 0.0, -2147483648.0, 2147483647.0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::radioParam("TriggerType3", "Type", 0, {"Off", "Up", "Down"}),
            obc::floatParam("threshold3", "Threshold", 0.0, -9999999.0, 9999999.0),
            obc::stringParam("command3", "Command", "", 50, 200, " -*/_A-Za-z0-9"),
            obc::intParam("pad3", "", 0.0, -2147483648.0, 2147483647.0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
            obc::radioParam("TriggerType4", "Type", 0, {"Off", "Up", "Down"}),
            obc::floatParam("threshold4", "Threshold", 0.0, -9999999.0, 9999999.0),
            obc::stringParam("command4", "Command", "", 50, 200, " -*/_A-Za-z0-9"),
            obc::intParam("pad4", "", 0.0, -2147483648.0, 2147483647.0).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::BarValue
