// Written from the recorded descriptor (specs/plugins/vectors/numeric/b4k_data.json `descriptors`,
// BUILT_IN*FUNCTION*DataTable) and the stored block of the keep scene (`storage`, PB4K§13, §14): stored order =
// declaration order, the hidden stored parameters flagged; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

namespace obc::plugins::DataTable {

constexpr const char *Name = "DataTable";
constexpr const char *DisplayName = "Data Table";
constexpr const char *Folder = "Data";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t {
    P_TableName,
    P_Type,
    P_TypeStr,
    P_Fields,
    ParamCount = 4
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::stringParam("TableName", "Table Name", "Table", 50, 200, ""),
            obc::Param(OBC_PARAM_LIST, "Type", "Type").range(0, 0, 0).options({"NO OBJECT TYPES DEFINED"}).descriptor("\"Type\" \"Type\" LIST 0 400 80 \"NO OBJECT TYPES DEFINED\""),
            obc::stringParam("TypeStr", "Type String (View Only)", "", 56, 200, ""),
            obc::textParam("Fields", "", "Fields", 400, 80),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataTable
