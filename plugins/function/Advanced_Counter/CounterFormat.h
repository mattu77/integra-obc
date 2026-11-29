// Number formatting of Advanced_Counter (specs/plugins/text-functions.md §1),
// moved from the renderer (SKM§3.4.4) with its unit tests. The mask is
// processed in UTF-16 code units, as the earlier QString code did.
#pragma once

#include <string>
#include <vector>

namespace obc::counter {

struct CounterFormat {
    double value = 0;            // already a 32-bit float value or an int
    std::string mask = "###########.###"; // UTF-8
    int leadingBlanks = 0;       // handlb: Cut, Blank, *, #, ., Zeros
    bool forcePrefix = false;    // fprefix
    bool deleteCommas = true;    // delcom
    bool commaSeparator = false; // decsep Comma
};

// Buffers kept between calls, reserved up front: a counter whose text grows
// (more digits) does not allocate in execute either (SKT A11).
struct CounterBuffers {
    static constexpr size_t Reserve = 128;
    CounterBuffers()
    {
        for (std::u16string *s : {&mask, &intMask, &fracMask, &digits, &intDigits, &fracDigits, &frac, &out, &kept})
            s->reserve(Reserve);
        isDigit.reserve(Reserve);
        utf8.reserve(4 * Reserve);
    }
    std::u16string mask, intMask, fracMask, digits, intDigits, fracDigits, frac, out, kept;
    std::vector<char> isDigit;
    std::string utf8;
};

// The formatted text (UTF-8), valid until the next call with the same buffers.
const std::string &formatCounter(const CounterFormat &format, CounterBuffers &b);
inline std::string formatCounter(const CounterFormat &format)
{
    CounterBuffers b;
    return formatCounter(format, b);
}

} // namespace obc::counter
