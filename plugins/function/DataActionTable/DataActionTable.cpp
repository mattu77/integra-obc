// DataActionTable (specs/plugins/b4k.md PB4K§4): on every assignment of its field (with ValChangeNotify
// only a changed value) rows 1 … 20 are searched in order; the first row whose Value matches and whose
// Action is non-empty runs its Action (the action runner of DataAction, DataKit runFieldAction) and the
// search stops; when no row ran, DefaultAction runs (when non-empty) [V]. isNumeric 0: exact,
// case-sensitive string equality (an empty Value never matches); isNumeric 1: the value's strtod prefix
// (`5.0`, `05`, `5x`, `0x5` match `5`) against the rows whose Value is a number; a non-numeric value
// matches nothing [V]. The hidden `DefaultValue` is stored, not used [D].
#include "DataActionTableParams.h"

#include <DataKit.h>

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataActionTable;

namespace {

// strtod in the C locale: the leading number of `s` (decimal, exponent, hexadecimal `0x`), false when
// none; *all: the whole (trimmed) text is the number.
bool strtodNumber(std::string_view s, double *out, bool *all = nullptr)
{
    const std::string t = trim(s);
    size_t i = 0;
    bool neg = false;
    if (i < t.size() && (t[i] == '+' || t[i] == '-'))
        neg = t[i++] == '-';
    if (i + 1 < t.size() && t[i] == '0' && (t[i + 1] == 'x' || t[i + 1] == 'X') && i + 2 < t.size() && std::isxdigit(static_cast<unsigned char>(t[i + 2]))) {
        size_t j = i + 2;
        double v = 0;
        while (j < t.size() && std::isxdigit(static_cast<unsigned char>(t[j]))) {
            const char c = t[j++];
            v = v * 16 + (std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : (std::tolower(c) - 'a' + 10));
        }
        *out = neg ? -v : v;
        if (all)
            *all = j == t.size();
        return true;
    }
    std::string_view rest = t;
    if (!nextNumber(rest, out))
        return false;
    if (all)
        *all = rest.empty();
    return true;
}

class DataActionTable : public FieldReader<DataActionTable>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false; // a parameter change runs nothing

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataActionTable.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataActionTable::params(); }

    void apply(obc::Context &, std::string_view) {} // replaced by onData (the field name is needed)

    OBCResult onData(obc::Context &ctx, std::string_view field, std::string_view value, uint32_t flags)
    {
        const obc::Params p = ctx.params();
        if (p.b(P_ValChangeNotify) && !(flags & OBC_DATA_CHANGED))
            return OBC_OK;
        const bool numeric = p.b(P_isNumeric);
        double x = 0;
        const bool hasNumber = numeric && strtodNumber(value, &x);
        for (uint32_t k = 0; k < 20; ++k) {
            const uint32_t vi = P_Value1 + 2 * k, ai = vi + 1;
            const std::string_view row = p.str(vi), action = p.str(ai);
            if (row.empty() || action.empty())
                continue;
            bool match = false;
            if (!numeric) {
                match = row == value;
            } else if (hasNumber) {
                double y = 0;
                bool all = false;
                match = strtodNumber(row, &y, &all) && all && y == x;
            }
            if (match) {
                runFieldAction(ctx, action, field, value);
                return OBC_OK;
            }
        }
        runFieldAction(ctx, p.str(P_DefaultAction), field, value);
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataactiontable", OBC_VERSION(1, 0, 0), "DataActionTable (runs the action of the row a data value matches)", DataActionTable)
