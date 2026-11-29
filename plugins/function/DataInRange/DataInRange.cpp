// DataInRange (specs/plugins/b4i.md PB4I§9): `result` = the value of the first range of `ranges`
// the field value (atof) falls in [V]. A range is `[a,b]`, `(a,b)` or mixed, then `=`, then the
// value verbatim up to `;` (spaces kept); white space inside the brackets is allowed; lines
// starting with `#` are comments; no match leaves `result` unchanged. Written when resScope is
// Global (Local: invisible, PB4I§0). The parser makes one bounded pass and skips what it does not
// understand (the original loops on long malformed text, PB4I-Q1).
#include "DataInRangeParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataInRange;

namespace {

struct Range {
    double lo = 0, hi = 0;
    bool loClosed = false, hiClosed = false;
    std::string value;
};

// One bounded pass over `text`: every position is consumed once.
std::vector<Range> parseRanges(std::string_view text)
{
    std::string body;
    for (const std::string &line : split(text, "\n")) {
        const std::string t = trim(line);
        if (!t.empty() && t[0] == '#')
            continue;
        body += line;
        body += '\n';
    }
    std::vector<Range> out;
    std::string_view s = body;
    while (!s.empty()) {
        const size_t open = s.find_first_of("[(");
        if (open == std::string_view::npos)
            break;
        Range r;
        r.loClosed = s[open] == '[';
        std::string_view rest = s.substr(open + 1);
        const size_t end = rest.find(';');
        const std::string_view item = rest.substr(0, end);
        s = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        // a, b ] = value
        std::string_view q = item;
        double a = 0, b = 0;
        if (!nextNumber(q, &a))
            continue;
        const size_t comma = q.find(',');
        if (comma == std::string_view::npos || !trim(q.substr(0, comma)).empty())
            continue;
        q.remove_prefix(comma + 1);
        if (!nextNumber(q, &b))
            continue;
        const size_t close = q.find_first_of("])");
        if (close == std::string_view::npos || !trim(q.substr(0, close)).empty())
            continue;
        r.hiClosed = q[close] == ']';
        q.remove_prefix(close + 1);
        const size_t eq = q.find('=');
        if (eq == std::string_view::npos || !trim(q.substr(0, eq)).empty())
            continue;
        r.lo = a;
        r.hi = b;
        r.value = std::string(q.substr(eq + 1));
        out.push_back(std::move(r));
    }
    return out;
}

class DataInRange : public FieldReader<DataInRange>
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
        s.icon = "icons/DataInRange.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataInRange::params(); }

    void loaded(obc::Context &ctx) { m_ranges = parseRanges(ctx.params().str(P_ranges)); }
    void changed(obc::Context &ctx, uint32_t index)
    {
        if (index == P_ranges)
            m_ranges = parseRanges(ctx.params().str(P_ranges));
    }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const double v = leadingNumber(value);
        for (const Range &r : m_ranges) {
            const bool above = r.loClosed ? v >= r.lo : v > r.lo;
            const bool below = r.hiClosed ? v <= r.hi : v < r.hi;
            if (above && below) {
                writeField(ctx, p.str(P_result), r.value, p.i(P_resScope) == 1);
                return;
            }
        }
    }

private:
    std::vector<Range> m_ranges;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datainrange", OBC_VERSION(1, 0, 0), "DataInRange (the text of the range a data field falls in)", DataInRange)
