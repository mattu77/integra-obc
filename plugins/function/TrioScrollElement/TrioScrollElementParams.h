// Written by a B4m generator from the recorded descriptor (specs/plugins/vectors/b4m/descriptors.json,
// BUILT_IN*FUNCTION*TrioScrollElement) and the stored block (storage.json, PB4M§14): stored order = declaration order,
// the hidden stored parameters flagged; the INFO entry is the host's trailing one; reviewed (SKM§3.2).
#pragma once

#include <obc/plugin.hpp>

#include <cmath>

namespace obc::plugins::TrioScrollElement {

constexpr const char *Name = "TrioScrollElement";
constexpr const char *DisplayName = "Trio Scroll Element";
constexpr const char *Folder = "Default";
constexpr uint32_t EnginesListed = 0;

enum Param : uint32_t {
    P_prototype,
    P_spaceBefore,
    P_spaceAfter,
    P_ease0_enabled,
    P_ease0_id,
    P_ease0_out_length,
    P_ease0_in_length,
    P_ease0_pause_time,
    P_ease0_element_alignment,
    P_ease0_screen_alignment,
    P_ease1_enabled,
    P_ease1_id,
    P_ease1_out_length,
    P_ease1_in_length,
    P_ease1_pause_time,
    P_ease1_element_alignment,
    P_ease1_screen_alignment,
    P_ease2_enabled,
    P_ease2_id,
    P_ease2_out_length,
    P_ease2_in_length,
    P_ease2_pause_time,
    P_ease2_element_alignment,
    P_ease2_screen_alignment,
    P_ease3_enabled,
    P_ease3_id,
    P_ease3_out_length,
    P_ease3_in_length,
    P_ease3_pause_time,
    P_ease3_element_alignment,
    P_ease3_screen_alignment,
    P_ease4_enabled,
    P_ease4_id,
    P_ease4_out_length,
    P_ease4_in_length,
    P_ease4_pause_time,
    P_ease4_element_alignment,
    P_ease4_screen_alignment,
    ParamCount = 38
};

inline const obc::ParamList &params()
{
    static const obc::ParamList list = [] {
        obc::ParamList l{
            obc::stringParam("prototype", "Prototype", "", 32, 1024, ""),
            obc::floatParam("spaceBefore", "Extra Space before Element", 0.0, -1000.0, 1000.0),
            obc::floatParam("spaceAfter", "Extra Space after Element", 0.0, -1000.0, 1000.0),
            obc::boolParam("ease0_enabled", "Easepoint 0 Enabled", false),
            obc::stringParam("ease0_id", "Identifier", "0", 32, 1024, ""),
            obc::floatParam("ease0_out_length", "Slow Down Length (EaseOut)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease0_in_length", "Speed Up Length (EaseIn)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease0_pause_time", "Pause Time in Seconds, or -1 (indefinitely)", -1.0, -1.0, 10000.0),
            obc::floatParam("ease0_element_alignment", "Element Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
            obc::floatParam("ease0_screen_alignment", "Scroll Area Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
            obc::boolParam("ease1_enabled", "Easepoint 1 Enabled", false),
            obc::stringParam("ease1_id", "Identifier", "1", 32, 1024, ""),
            obc::floatParam("ease1_out_length", "Slow Down Length (EaseOut)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease1_in_length", "Speed Up Length (EaseIn)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease1_pause_time", "Pause Time in Seconds, or -1 (indefinitely)", -1.0, -1.0, 10000.0),
            obc::floatParam("ease1_element_alignment", "Element Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
            obc::floatParam("ease1_screen_alignment", "Scroll Area Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
            obc::boolParam("ease2_enabled", "Easepoint 2 Enabled", false),
            obc::stringParam("ease2_id", "Identifier", "2", 32, 1024, ""),
            obc::floatParam("ease2_out_length", "Slow Down Length (EaseOut)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease2_in_length", "Speed Up Length (EaseIn)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease2_pause_time", "Pause Time in Seconds, or -1 (indefinitely)", -1.0, -1.0, 10000.0),
            obc::floatParam("ease2_element_alignment", "Element Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
            obc::floatParam("ease2_screen_alignment", "Scroll Area Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
            obc::boolParam("ease3_enabled", "Easepoint 3 Enabled", false),
            obc::stringParam("ease3_id", "Identifier", "3", 32, 1024, ""),
            obc::floatParam("ease3_out_length", "Slow Down Length (EaseOut)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease3_in_length", "Speed Up Length (EaseIn)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease3_pause_time", "Pause Time in Seconds, or -1 (indefinitely)", -1.0, -1.0, 10000.0),
            obc::floatParam("ease3_element_alignment", "Element Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
            obc::floatParam("ease3_screen_alignment", "Scroll Area Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
            obc::boolParam("ease4_enabled", "Easepoint 4 Enabled", false),
            obc::stringParam("ease4_id", "Identifier", "4", 32, 1024, ""),
            obc::floatParam("ease4_out_length", "Slow Down Length (EaseOut)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease4_in_length", "Speed Up Length (EaseIn)", 100.0, 0.0, 10000.0),
            obc::floatParam("ease4_pause_time", "Pause Time in Seconds, or -1 (indefinitely)", -1.0, -1.0, 10000.0),
            obc::floatParam("ease4_element_alignment", "Element Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
            obc::floatParam("ease4_screen_alignment", "Scroll Area Alignment (0.5 for center)", 0.5, -1000.0, 1000.0),
        };
        return l;
    }();
    return list;
}

} // namespace obc::plugins::TrioScrollElement
