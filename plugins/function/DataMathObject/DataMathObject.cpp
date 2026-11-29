// DataMathObject (specs/plugins/b4i.md PB4I§12): `result` = A op B with A = the FieldName value and
// B = the field named by `arg2` [V]. Scopes (PB4I§0): arg2Scope Local reads no field (B = 0),
// resScope Local writes nothing visible. operOrder 1 swaps A and B. Non-numeric A → 0. Float
// results `%.<NOFDigits>f` rounded half away from zero, integer ones `%d` [V]:
// FLT + − * / ^ (/ 0 → 0); INT on truncated values DIV, MOD (C %), ++ / −− (A ± 1); BOOL AND OR XOR
// NOT(A) NAND NOR as 0 / 1; MATH COS SIN (radians), RND, ABS of A; STAT MIN MAX AVG of A and B;
// MISC Time (−2147483648, as measured [?]), TC = int(A) / 25 + B [I: fits 3661 → 148.440,
// 90.5 → 5.600, hello → 2.000], Length = strlen(A) + B; TEXT Trim: leading white space removed,
// then the trim options of DataText. RND: a uniform number in [0, |A| + 1) [? distribution].
// The hidden stored `operation` (a flat operation index [I]) is kept as stored.
#include "DataMathObjectParams.h"

#include <DataKit.h>

#include <cctype>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataMathObject;

namespace {

class DataMathObject : public FieldReader<DataMathObject>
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
        s.icon = "icons/DataMathObject.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataMathObject::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        if (p.i(P_resScope) != 1)
            return; // Local: nothing visible (PB4I§0)
        std::string_view bText;
        if (p.i(P_arg2Scope) != 1 || !ctx.field(trim(p.str(P_arg2)), &bText))
            bText = {};
        writeField(ctx, p.str(P_result), compute(p, value, bText));
    }

private:
    std::string compute(const obc::Params &p, std::string_view aText, std::string_view bText)
    {
        double a = leadingNumber(aText), b = leadingNumber(bText);
        if (p.i(P_operOrder) == 1)
            std::swap(a, b);
        const int digits = int(p.i(P_NOFDigits));
        auto flt = [&](double r) { return fixedAway(std::isfinite(r) ? r : 0.0, digits); };
        auto i32 = [](double v) { return int64_t(std::trunc(v)); };
        switch (p.i(P_OperType)) {
        case 0: // FLT
            switch (p.i(P_FltOper)) {
            case 0: return flt(a + b);
            case 1: return flt(a - b);
            case 2: return flt(a * b);
            case 3: return flt(b == 0 ? 0.0 : a / b);
            default: return flt(std::pow(a, b));
            }
        case 1: { // INT
            const int64_t x = i32(a), y = i32(b);
            switch (p.i(P_IntOper)) {
            case 0: return std::to_string(y == 0 ? 0 : x / y);
            case 1: return std::to_string(y == 0 ? 0 : x % y);
            case 2: return std::to_string(x + 1);
            default: return std::to_string(x - 1);
            }
        }
        case 2: { // BOOL
            const bool x = a != 0, y = b != 0;
            bool r = false;
            switch (p.i(P_BoolOper)) {
            case 0: r = x && y; break;
            case 1: r = x || y; break;
            case 2: r = x != y; break;
            case 3: r = !x; break;
            case 4: r = !(x && y); break;
            default: r = !(x || y); break;
            }
            return r ? "1" : "0";
        }
        case 3: // MATH
            switch (p.i(P_MathFunc)) {
            case 0: return flt(std::cos(a));
            case 1: return flt(std::sin(a));
            case 2: return flt(std::uniform_real_distribution<double>(0.0, std::abs(a) + 1.0)(m_random));
            default: return flt(std::abs(a));
            }
        case 4: // STAT
            switch (p.i(P_StatFunc)) {
            case 0: return flt(std::min(a, b));
            case 1: return flt(std::max(a, b));
            default: return flt((a + b) / 2);
            }
        case 5: // MISC
            switch (p.i(P_MiscOper)) {
            case 0: return "-2147483648";
            case 1: return flt(double(i32(a)) / 25.0 + b);
            default: return std::to_string(int64_t(aText.size()) + i32(b));
            }
        default: { // TEXT: Trim
            size_t k = 0;
            while (k < aText.size() && std::isspace(static_cast<unsigned char>(aText[k])))
                ++k;
            TrimOptions o;
            o.empty = p.b(P_Empty);
            o.removeUntil = p.b(P_RemoveUntil);
            o.until = p.str(P_Until);
            o.removeFrom = p.b(P_RemoveFrom);
            o.from = p.str(P_From);
            o.chooseEntry = p.b(P_ChooseEntry);
            o.delimiter = p.str(P_Delimiter);
            o.number = p.i(P_Number);
            o.chooseBytes = p.b(P_ChooseBytes);
            o.range = p.str(P_Range);
            o.chooseLines = p.b(P_ChooseLines);
            o.linesRange = p.str(P_LinesRange);
            return trimValue(std::string(aText.substr(k)), o);
        }
        }
    }

    std::mt19937 m_random{9473};
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datamathobject", OBC_VERSION(1, 0, 0), "DataMathObject (an operation on data fields)", DataMathObject)
