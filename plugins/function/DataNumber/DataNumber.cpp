// DataNumber (specs/plugins/b4i.md PB4I§2): the target's text = Prefix + the field value as a
// formatted number + Suffix [V, 14 configurations × 13 inputs, V3 = V4]: atof, the PDP§3 mapping
// (clamped to [valMin, valMax] after mapping), rounding half away from zero, an exact zero replaced,
// a rounded zero signed, the fraction printed only for non-integral values unless forced, the sign style, and the
// separators (System = ',' as measured on the Polish host, PB4I§2.7).
#include "DataNumberParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::datakit;
using namespace obc::plugins::DataNumber;

namespace {

char separator(long choice) { return choice == 0 ? '.' : ','; } // Point, Comma, System (',')

class DataNumber : public FieldReader<DataNumber>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = true;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataNumber.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataNumber::params(); }

    void loaded(obc::Context &ctx)
    {
        if (ctx.params().b(P_UseConvTable))
            ctx.approximate("conversion tables (DP_ConvTable.csv) are not read");
    }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx, P_IsOther);
        if (!t.h || !ctx.hasText(t))
            return;
        ctx.setText(t, format(p, leadingNumber(value)));
    }

    static std::string format(const obc::Params &p, double x)
    {
        const double dmin = p.f(P_dataMin), dmax = p.f(P_dataMax), vmin = p.f(P_valMin), vmax = p.f(P_valMax);
        x = dmax == dmin ? vmin : vmin + (x - dmin) * (vmax - vmin) / (dmax - dmin);
        if (p.b(P_clampData))
            x = std::clamp(x, std::min(vmin, vmax), std::max(vmin, vmax));
        // A value of exactly 0 is replaced (alone, no Prefix / Suffix); one that rounds to 0 is not
        // (0.125 → `0`, −0.4 → `0` with replace_zero [V]).
        if (x == 0 && p.b(P_replace_zero))
            return std::string(p.str(P_replace_zero_string));
        const int places = int(std::clamp(p.i(P_decimal_places), 0L, 6L));
        const double scale = std::pow(10.0, places);
        double r = std::round(x * scale) / scale; // half away from zero (2.5 → 3, −2.5 → −3)
        if (r == 0)
            r = 0; // −0.4 → "0", never "-0"
        // The digits of |r|: a fraction only for non-integral values unless forced.
        const bool integral = std::floor(r) == r;
        std::string digits = fixed(std::abs(r), integral && !p.b(P_force_fraction) ? 0 : places);
        std::string intPart = digits, frac;
        if (const size_t dot = digits.find('.'); dot != std::string::npos) {
            intPart = digits.substr(0, dot);
            frac = digits.substr(dot + 1);
        }
        if (p.b(P_use_1000_separator)) {
            std::string grouped;
            const char sep = separator(p.i(P_separator_1000));
            for (size_t i = 0; i < intPart.size(); ++i) {
                if (i > 0 && (intPart.size() - i) % 3 == 0)
                    grouped += sep;
                grouped += intPart[i];
            }
            intPart = grouped;
        }
        std::string number = frac.empty() ? intPart : intPart + separator(p.i(P_decimal_sep)) + frac;
        if (r < 0) {
            const long style = p.i(P_negative);
            number = style == 0 ? "-" + number : style == 1 ? "(" + number + ")" : number;
        } else if (r > 0) {
            if (p.i(P_positive) == 1)
                number = "+" + number;
        } else if (p.i(P_zero) == 1) {
            number = "+" + number;
        }
        return std::string(p.str(P_Prefix)) + number + std::string(p.str(P_Suffix));
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datanumber", OBC_VERSION(1, 0, 0), "DataNumber (a data field as a formatted number text)", DataNumber)
