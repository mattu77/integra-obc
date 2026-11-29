// DataMultiParam (specs/plugins/b4i.md PB4I§15): the field value is split at `Separator`; item i
// sets the parameter named by line i of `Format` on the target [V single line]. A line is
// `GEOMETRY <geometry> <param>` (tokens separated by white space or `|`) → GEOM*<param>; also
// `FUNCTION <plugin> <param>` → FUNCTION*<plugin>*<param> [?]; other keywords do nothing [V
// `GEOM …`]. Items without a line are ignored [V]; items are trimmed [?]. A Separator SET keeps
// its first token (`a b c` → `a`, cut to 2 characters by the descriptor) [V].
#include "DataMultiParamParams.h"

#include <DataKit.h>

#include <cctype>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataMultiParam;

namespace {

std::vector<std::string> tokens(std::string_view line)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : line) {
        if (std::isspace(static_cast<unsigned char>(c)) || c == '|') {
            if (!cur.empty())
                out.push_back(std::move(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty())
        out.push_back(std::move(cur));
    return out;
}

class DataMultiParam : public FieldReader<DataMultiParam>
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
        s.icon = "icons/DataMultiParam.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataMultiParam::params(); }

    void loaded(obc::Context &ctx)
    {
        if (ctx.params().b(P_UseConvTable))
            ctx.approximate("conversion tables (DP_ConvTable.csv) are not read");
    }
    void changed(obc::Context &ctx, uint32_t index)
    {
        if (index != P_Separator)
            return;
        const std::string s(ctx.params().str(P_Separator));
        if (s.find_first_of(" \t\r\n") == std::string::npos)
            return;
        const std::string t = trim(s);
        ctx.setParamText(P_Separator, t.substr(0, t.find_first_of(" \t\r\n")));
    }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx, P_IsOther);
        if (!t.h)
            return;
        const std::vector<std::string> lines = split(p.str(P_Format), "\n");
        const std::vector<std::string> items = split(value, p.str(P_Separator));
        for (size_t i = 0; i < items.size() && i < lines.size(); ++i) {
            const std::vector<std::string> k = tokens(lines[i]);
            if (k.size() == 3 && k[0] == "GEOMETRY")
                setProperty(ctx, t, "GEOM*" + k[2], trim(items[i]));
            else if (k.size() == 3 && k[0] == "FUNCTION")
                setProperty(ctx, t, "FUNCTION*" + k[1] + "*" + k[2], trim(items[i]));
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datamultiparam", OBC_VERSION(1, 0, 0), "DataMultiParam (several parameters from one data field)", DataMultiParam)
