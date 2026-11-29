// Written by a B4m generator from the recorded descriptor (specs/plugins/vectors/b4m/descriptors.json,
// BUILT_IN*FUNCTION*TransitionLayers) and the stored block (storage.json, PB4M§14): stored order = declaration order,
// the hidden stored parameters flagged; the INFO entry is the host's trailing one; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::TransitionLayers {

constexpr const char *Name = "TransitionLayers";
constexpr const char *DisplayName = "TransitionLayer";
constexpr const char *Folder = "Tools";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t {
    P_Layer1,
    P_Layer2,
    ParamCount = 2
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::containerParam("Layer1", "Layer1 Container"),
            obc::containerParam("Layer2", "Layer2 Container"),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::TransitionLayers
