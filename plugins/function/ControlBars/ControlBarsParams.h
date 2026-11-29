// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*ControlBars; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::ControlBars {

constexpr const char *Name = "ControlBars";
constexpr const char *DisplayName = "Control Bars";
constexpr const char *Folder = "Control";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = false;

enum Param : uint32_t {
    P_field_id,
    P_description,
    P_expert_mode,
    P_start_field,
    P_end_field,
    P_expose_bars_max,
    ParamCount = 6
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::stringParam("field_id", "Field Identifier", "", 32, 256, "\\[\\]A-Za-z0-9._-"),
            obc::stringParam("description", "Description", "", 64, 256, ""),
            obc::boolParam("expert_mode", "Show Only in Expert Mode", false),
            obc::intParam("start_field", "First Bar Field ID", 0.0, 0.0, 99.0),
            obc::intParam("end_field", "Last Bar Field ID", 10.0, 0.0, 99.0),
            obc::boolParam("expose_bars_max", "Expose Bars Max/Total value", true),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::ControlBars
