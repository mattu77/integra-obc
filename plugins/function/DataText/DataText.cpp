// The DataText reader (specs/plugins/datapool.md PDP§4): the text of the target's text
// geometry = Case(Prefix + Trim(value) + Suffix) [V prefix / suffix / upper / entry];
// the other trim steps follow the PG order [D]: remove until, remove from, choose entry,
// choose characters, choose lines; then \n and \" replacements. Case conversion is ASCII
// (UseUnicodeConv: the same, non-ASCII letters unchanged [I]).
#include "DataTextParams.h"

#include <DataKit.h>


using namespace obc::datakit;
using namespace obc::plugins::DataText;

namespace {

// "a-b" (1-based, inclusive) → [a-1, b); "a" → [a-1, a).
bool range(std::string_view r, size_t *from, size_t *to)
{
    const std::vector<std::string> ab = split(trim(r), "-");
    double a = 0, b = 0;
    if (ab.empty() || !parseNumber(ab[0], &a))
        return false;
    if (ab.size() < 2 || !parseNumber(ab[1], &b))
        b = a;
    if (a < 1 || b < a)
        return false;
    *from = size_t(a) - 1;
    *to = size_t(b);
    return true;
}

void replaceAll(std::string &s, std::string_view what, std::string_view with)
{
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + with.size()))
        s.replace(at, what.size(), with);
}

class DataText : public Reader<DataText>
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataText.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataText::params(); }

    // An element or path assignment of the field ("R[2]=…", "S/F=…") leaves the text (PC4C p2: a
    // DataText on `R[3]` kept its text at `R[2]=arr` [V]); a whole assignment applies.
    OBCResult onData(obc::Context &ctx, std::string_view field, std::string_view value, uint32_t flags)
    {
        if (field.find_first_of("[/") != std::string_view::npos)
            return OBC_OK;
        return Reader<DataText>::onData(ctx, field, value, flags);
    }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        std::string v(value);
        if (p.b(P_TrimOptions)) {
            if (p.b(P_RemoveUntil)) {
                const std::string_view u = p.str(P_Until);
                const size_t at = u.empty() ? std::string::npos : v.find(u);
                if (at != std::string::npos)
                    v.erase(0, at + u.size());
            }
            if (p.b(P_RemoveFrom)) {
                const std::string_view f = p.str(P_From);
                const size_t at = f.empty() ? std::string::npos : v.find(f);
                if (at != std::string::npos)
                    v.erase(at);
            }
            if (p.b(P_ChooseEntry)) {
                const std::vector<std::string> parts = split(v, p.str(P_Delimiter));
                const long n = p.i(P_Number);
                if (parts.size() < 2) {
                    if (p.b(P_Empty)) // no delimiter: empty (else the whole value [V b3_dp_multi])
                        v.clear();
                } else if (n >= 1 && size_t(n) <= parts.size())
                    v = parts[size_t(n) - 1];
                else if (n <= -1 && size_t(-n) <= parts.size())
                    v = parts[parts.size() - size_t(-n)];
                else
                    v.clear();
            }
            size_t a = 0, b = 0;
            if (p.b(P_ChooseBytes) && range(p.str(P_Range), &a, &b))
                v = utf8Slice(v, a, b);
            if (p.b(P_ChooseLines) && range(p.str(P_LinesRange), &a, &b)) {
                const std::vector<std::string> lines = split(v, "\n");
                std::string out;
                for (size_t i = a; i < b && i < lines.size(); ++i)
                    out += (out.empty() ? "" : "\n") + lines[i];
                v = out;
            }
        }
        std::string text = std::string(p.str(P_Prefix)) + v + std::string(p.str(P_Suffix));
        if (p.b(P_ReplaceEOL))
            replaceAll(text, "\\n", "\n");
        if (p.b(P_ReplaceQuotation))
            replaceAll(text, "\\\"", "\"");
        text = convertCase(text, int(p.i(P_ConvertCase)));
        const OBCNode t = target(ctx);
        if (!t.h)
            return;
        // Through the owning interpreter when there is one (the scene itself, PC4C§10), else the host's text.
        const OBCGeometryInfo g = ctx.geometryInfo(t);
        const bool v4 = g.source == OBC_GEOMETRY_V4_TEXT || (g.source != OBC_GEOMETRY_CLASSIC_TEXT && (ctx.renderEngine() & OBC_ENGINE_V4));
        std::string reply;
        if (ctx.hasText(t) && executeCommand(ctx, handleOf(ctx, t) + (v4 ? "*GEOM*UTF8_TEXT SET " : "*GEOM*TEXT SET ") + text, &reply) && !isError(reply))
            return;
        if (ctx.hasText(t))
            ctx.setText(t, text);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datatext", OBC_VERSION(1, 0, 0), "DataText (a data field into a text)", DataText)
