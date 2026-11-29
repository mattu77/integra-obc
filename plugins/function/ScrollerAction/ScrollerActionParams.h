// Written by a B4m generator from the recorded descriptor (specs/plugins/vectors/b4m/descriptors.json,
// BUILT_IN*FUNCTION*ScrollerAction) and the stored block (storage.json, PB4M§14): stored order = declaration order,
// the hidden stored parameters flagged; the INFO entry is the host's trailing one; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::ScrollerAction {

constexpr const char *Name = "ScrollerAction";
constexpr const char *DisplayName = "Scroller Action";
constexpr const char *Folder = "Ticker";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t {
    P_DELAY,
    P_ON_INSIDE_ACTION,
    P_ON_INSIDE_DIRECTOR,
    P_ON_INSIDE_TAG_FROM,
    P_ON_INSIDE_TAG_TO,
    P_AFTER_DELAY_ACTION,
    P_AFTER_DELAY_DIRECTOR,
    P_AFTER_DELAY_TAG_FROM,
    P_AFTER_DELAY_TAG_TO,
    ParamCount = 9
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::intParam("DELAY", "Delay (frames)", 0.0, 0.0, 100000.0),
            obc::radioParam("ON_INSIDE_ACTION", "On Inside: action", 0, {" NONE ", " ANIMATE "}),
            obc::stringParam("ON_INSIDE_DIRECTOR", "On Inside: director", "scroller", 32, 2048, ""),
            obc::stringParam("ON_INSIDE_TAG_FROM", "On Inside: from tag", "play", 32, 2048, ""),
            obc::stringParam("ON_INSIDE_TAG_TO", "On Inside: to tag", "stop", 32, 2048, ""),
            obc::radioParam("AFTER_DELAY_ACTION", "After Delay: action", 0, {" NONE ", " ANIMATE "}),
            obc::stringParam("AFTER_DELAY_DIRECTOR", "After Delay: director", "scroller", 32, 2048, ""),
            obc::stringParam("AFTER_DELAY_TAG_FROM", "After Delay: from tag", "stop", 32, 2048, ""),
            obc::stringParam("AFTER_DELAY_TAG_TO", "After Delay: to tag", "play", 32, 2048, ""),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::ScrollerAction
