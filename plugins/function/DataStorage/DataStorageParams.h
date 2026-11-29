// Written by a B4n generator from the recorded descriptor (specs/native/vectors/catalog/catalog-5.3.json,
// BUILT_IN*FUNCTION*DataStorage; = specs/plugins/vectors/b4n/descriptors.json without INFO) and the stored block of the
// keep scene (storage.json, PB4N§15): stored order = declaration order, the hidden stored parameters flagged;
// reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::DataStorage {

constexpr const char *Name = "DataStorage";
constexpr const char *DisplayName = "Data Storage";
constexpr const char *Folder = "VisualDataTools";
constexpr uint32_t EnginesListed = 0;
constexpr bool OwnInfo = false;

enum Param : uint32_t {
    P_SharedMem,
    P_KeyData1,
    P_Data1,
    P_KeyData2,
    P_Data2,
    P_KeyData3,
    P_Data3,
    P_KeyData4,
    P_Data4,
    P_KeyData5,
    P_Data5,
    P_ResendData,
    ParamCount = 12
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::radioParam("SharedMem", "Shared Mem.", 3, {" Scene ", " Global ", " Distributed ", " Inactive "}),
            obc::stringParam("KeyData1", "Key Data1", "Data1", 50, 100, ""),
            obc::stringParam("Data1", "Data1", "", 50, 65000, ""),
            obc::stringParam("KeyData2", "Key Data2", "", 50, 100, ""),
            obc::stringParam("Data2", "Data2", "", 50, 65000, ""),
            obc::stringParam("KeyData3", "Key Data3", "", 50, 100, ""),
            obc::stringParam("Data3", "Data3", "", 50, 65000, ""),
            obc::stringParam("KeyData4", "Key Data4", "", 50, 100, ""),
            obc::stringParam("Data4", "Data4", "", 50, 65000, ""),
            obc::stringParam("KeyData5", "Key Data5", "", 50, 100, ""),
            obc::stringParam("Data5", "Data5", "", 50, 65000, ""),
            obc::buttonParam("ResendData", "Resend Data"),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::DataStorage
