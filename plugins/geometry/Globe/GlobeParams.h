// Written by hand (specs/plugins/b2-geometry.md PB2G§5): Globe is not installed in the recorded
// engine, so there is no descriptor. The stored parameter `GlobeRadius` [S] and the documented
// tessellation and crop parameters [D, PG:Globe]; names other than GlobeRadius [I].
#pragma once

#include <obc/plugin.hpp>

namespace obc::plugins::Globe {

constexpr const char *Name = "Globe";
constexpr const char *DisplayName = "Globe";
constexpr const char *Folder = "Maps";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t { P_GlobeRadius, P_Tessellation, P_SubTessellation, P_West, P_East, P_South, P_North, ParamCount = 7 };

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::floatParam("GlobeRadius", "Radius", 50.0, 0.0, 1000000.0),
            obc::intParam("Tessellation", "Tessellation", 36.0, 3.0, 360.0),
            obc::intParam("SubTessellation", "Sub Tessellation", 1.0, 1.0, 16.0),
            obc::floatParam("West", "West", -180.0, -180.0, 180.0),
            obc::floatParam("East", "East", 180.0, -180.0, 180.0),
            obc::floatParam("South", "South", -90.0, -90.0, 90.0),
            obc::floatParam("North", "North", 90.0, -90.0, 90.0),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::Globe
