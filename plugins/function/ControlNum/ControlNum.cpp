// The ControlNum template field (specs/plugins/c2.md PC2§1): `input` is the value (ControlObject
// `ON id SET v` writes it); on every input SET and on every other parameter change the plugin
// writes the formatted number into the text of its own container (V4 GEOM*UTF8_TEXT, classic
// GEOM*TEXT) [V]. Format (PC2§1.3): "" → `N/A`; verbatim → the input; a string with a character
// outside `0-9 + - . , space` → the input; else its C atof prefix value r, then zero / under /
// over replacement, the clamp to input_min … input_max, the sign prefix (minus when the clamped
// value has the sign bit, plus unless r is 0), the digits rounded half away from zero on the
// 15-significant-digit decimal value [I fitting every case], grouping by 3 with
// thousand_separator, leading_zero, decimal_point, suffix. Writes go through the owning
// interpreter, in a draw-only host through SCEN.set_text.
#include "ControlNumParams.h"

#include <DataKit.h>

#include <algorithm>
#include <obc/charconv.hpp>

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlNum;

namespace {

// |v| with d decimals, rounded half up on its 15-significant-digit decimal form: the integer
// digits and the d fraction digits.
void digitsOf(double v, int d, std::string *integer, std::string *fraction)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.14e", std::fabs(v)); // d.dddddddddddddde±x
    std::string mantissa;
    const char *p = buf;
    for (; *p && *p != 'e'; ++p)
        if (*p >= '0' && *p <= '9')
            mantissa += *p;
    const int exponent = *p == 'e' ? std::atoi(p + 1) : 0;
    // The digits before the decimal point: exponent + 1 (≤ 0: none).
    std::string ip, fp;
    const int point = exponent + 1;
    if (point <= 0) {
        ip = "0";
        fp = std::string(size_t(-point), '0') + mantissa;
    } else if (size_t(point) >= mantissa.size()) {
        ip = mantissa + std::string(size_t(point) - mantissa.size(), '0');
    } else {
        ip = mantissa.substr(0, size_t(point));
        fp = mantissa.substr(size_t(point));
    }
    if (fp.size() < size_t(d) + 1)
        fp += std::string(size_t(d) + 1 - fp.size(), '0');
    const bool up = fp[size_t(d)] >= '5';
    std::string all = ip + fp.substr(0, size_t(d));
    if (up) {
        size_t k = all.size();
        while (k > 0) {
            --k;
            if (all[k] == '9') {
                all[k] = '0';
            } else {
                ++all[k];
                break;
            }
            if (k == 0)
                all.insert(all.begin(), '1');
        }
        if (all.empty())
            all = "1";
    }
    *integer = all.substr(0, all.size() - size_t(d));
    *fraction = all.substr(all.size() - size_t(d));
    while (integer->size() > 1 && (*integer)[0] == '0')
        integer->erase(integer->begin());
    if (integer->empty())
        *integer = "0";
}

// C atof's prefix value, locale-free: spaces, one sign, the longest number ("" / "--5" → 0).
double atofPrefix(std::string_view s)
{
    size_t k = 0;
    while (k < s.size() && s[k] == ' ')
        ++k;
    const bool negative = k < s.size() && s[k] == '-';
    if (k < s.size() && (s[k] == '-' || s[k] == '+'))
        ++k;
    if (k >= s.size() || !((s[k] >= '0' && s[k] <= '9') || s[k] == '.'))
        return 0;
    double v = 0;
    if (obc::from_chars(s.data() + k, s.data() + s.size(), v, std::chars_format::fixed).ec != std::errc())
        return 0;
    return negative ? -v : v;
}

class ControlNum
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlNum.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlNum::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    // Every parameter change re-formats the current input [V].
    void onParamChanged(obc::Context &ctx, uint32_t)
    {
        if (!m_loaded)
            return;
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        const OBCGeometryInfo g = ctx.geometryInfo(n);
        const bool v4 = g.source == OBC_GEOMETRY_V4_TEXT || (g.source != OBC_GEOMETRY_CLASSIC_TEXT && (ctx.renderEngine() & OBC_ENGINE_V4));
        const std::string text = format(ctx.params());
        if (!executeCommand(ctx, handleOf(ctx, n) + (v4 ? "*GEOM*UTF8_TEXT SET " : "*GEOM*TEXT SET ") + text) && ctx.hasText(n))
            ctx.setText(n, text);
    }

    static std::string format(const obc::Params &p)
    {
        const std::string input(p.str(P_input));
        if (input.empty())
            return "N/A";
        if (p.b(P_verbatim))
            return input;
        for (char c : input)
            if (!((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.' || c == ',' || c == ' '))
                return input; // not a number: verbatim, nothing else applies [V]
        const double r = atofPrefix(input); // the atof prefix ("1,5" → 1, "--5" → 0)
        const double lo = p.f(P_input_min), hi = p.f(P_input_max);
        if (r == 0 && !p.str(P_zero_replacement).empty())
            return std::string(p.str(P_zero_replacement));
        if (r < lo && !p.str(P_under_replacement).empty())
            return std::string(p.str(P_under_replacement));
        if (r > hi && !p.str(P_over_replacement).empty())
            return std::string(p.str(P_over_replacement));
        double v = r;
        if (v < lo)
            v = lo;
        if (v > hi)
            v = hi;
        const bool negative = std::signbit(v);
        std::string out = negative ? std::string(p.str(P_minus_prefix)) : (r == 0 ? std::string() : std::string(p.str(P_plus_prefix)));
        const int d = int(std::clamp<long>(p.i(P_decimal_places), 0, 8));
        std::string integer, fraction;
        digitsOf(v, d, &integer, &fraction);
        if (integer == "0" && !p.b(P_leading_zero))
            integer.clear();
        const std::string separator(p.str(P_thousand_separator));
        std::string grouped;
        for (size_t k = 0; k < integer.size(); ++k) {
            if (k > 0 && (integer.size() - k) % 3 == 0)
                grouped += separator;
            grouped += integer[k];
        }
        out += grouped;
        if (d > 0)
            out += std::string(p.str(P_decimal_point)) + fraction;
        return out + std::string(p.str(P_suffix));
    }

private:
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlnum", OBC_VERSION(1, 0, 0), "ControlNum (a template field for a formatted number)", ControlNum)
