// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*ControlChart; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::ControlChart {

constexpr const char *Name = "ControlChart";
constexpr const char *DisplayName = "Control Chart";
constexpr const char *Folder = "Control";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = false;

enum Param : uint32_t {
    P_field_id,
    P_description,
    P_expert_mode,
    P_custom_axes,
    P_axes_identifiers,
    P_custom_exposed_count,
    P_exposed_count,
    P_mutable_count,
    P_custom_min_count,
    P_min_count,
    P_custom_max_count,
    P_max_count,
    P_refresh,
    ParamCount = 13
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::stringParam("field_id", "Field Identifier", "", 32, 256, "\\[\\]A-Za-z0-9._-"),
            obc::stringParam("description", "Description", "", 64, 256, ""),
            obc::boolParam("expert_mode", "Show Only in Expert Mode", false),
            obc::boolParam("custom_axes", "Custom column identifiers", false),
            obc::stringParam("axes_identifiers", "Column identifiers", "Y", 64, 65536, ""),
            obc::boolParam("custom_exposed_count", "Custom Number of exposed Rows", false),
            obc::intParam("exposed_count", "Number of exposed Rows", 0.0, 0.0, 65536.0),
            obc::boolParam("mutable_count", "Mutable Number of Rows", true),
            obc::boolParam("custom_min_count", "Custom minimum Number of Rows", false),
            obc::intParam("min_count", "Minimum Number of Rows", 0.0, 0.0, 65536.0),
            obc::boolParam("custom_max_count", "Custom maximum Number of Rows", false),
            obc::intParam("max_count", "Maximum Number of Rows", 0.0, 0.0, 65536.0) /* written from the target: 0 without one (PB4N§1, §14 [V]) */.descriptor("\"max_count\" \"Maximum Number of Rows\" INT  65536 0 65536"),
            obc::buttonParam("refresh", "Refresh"),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::ControlChart
