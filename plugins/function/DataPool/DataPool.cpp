// The DataPool scene plugin (specs/plugins/datapool.md PDP§1, §2, §5): the parameter
// front end of the scene's data fields, which the host owns (DATA, SKA§13, SK-Q20).
// `Data SET <assignments>` stores and notifies [V]; `DataRequest` fills `DataOutput`
// with one `name=value;` line per requested field [V]; copy / link [D]; UpdateOnLoad
// applies the stored `Data` at load [D]. UDP, multicast and shared memory feeds are
// core services that call the same entry later (SK-Q19): not opened by the module.
#include "DataPoolParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataPool;

namespace {

class DataPool
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SCENE_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataPool.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataPool::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        const obc::Params p = ctx.params();
        if (p.b(P_EnableUDP) || p.b(P_EnableMC))
            ctx.warn("DataPool UDP / multicast input is not opened by OBC yet (SK-Q19)");
        if (p.b(P_UpdateOnLoad))
            assign(ctx, p.str(P_Data));
    }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded)
            return;
        const obc::Params p = ctx.params();
        switch (index) {
        case P_Data: assign(ctx, p.str(P_Data)); break;
        case P_DataRequest: request(ctx, p.str(P_DataRequest)); break;
        case P_DataClear:
            for (const std::string &f : split(p.str(P_DataClear), ";"))
                if (!trim(f).empty())
                    ctx.setField(trim(f), "");
            break;
        default: break;
        }
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        const obc::Params p = ctx.params();
        if (index == P_Clear || index == P_Init)
            ctx.clearFields();
        else if (index == P_Copy)
            copy(ctx, p.str(P_DataCopy));
        else if (index == P_Link)
            link(ctx, p.str(P_DataLink), {});
    }

private:
    void assign(obc::Context &ctx, std::string_view text)
    {
        ctx.assign(text);
        const obc::Params p = ctx.params();
        if (p.b(P_AutoCopy))
            copy(ctx, p.str(P_DataCopy));
        if (p.b(P_AutoLink))
            link(ctx, p.str(P_DataLink), text);
    }
    // "a=b;": field a gets b's value [D].
    void copy(obc::Context &ctx, std::string_view spec)
    {
        for (const std::string &item : split(spec, ";")) {
            const std::vector<std::string> ab = split(item, "=");
            std::string_view v;
            if (ab.size() == 2 && ctx.field(trim(ab[1]), &v))
                ctx.setField(trim(ab[0]), std::string(v));
        }
    }
    // "a->b;": b follows a [D]; with an assignment text only the links of its fields.
    void link(obc::Context &ctx, std::string_view spec, std::string_view assigned)
    {
        for (const std::string &item : split(spec, ";")) {
            const std::vector<std::string> ab = split(item, "->");
            if (ab.size() != 2)
                continue;
            const std::string from = trim(ab[0]), to = trim(ab[1]);
            if (!assigned.empty() && std::string_view(assigned).find(from + "=") == std::string_view::npos)
                continue;
            std::string_view v;
            if (ctx.field(from, &v))
                ctx.setField(to, std::string(v));
        }
    }
    // DataRequest "A;B" → DataOutput "A=one;\nB=10;" [V]; a name no reader / writer registered is left
    // out (PC4C§2 [V]); an empty name after a trailing ';' reads "= ;" [V "Z;" → "Z=9.000;\n= ;"], a
    // leading one nothing; an array "R[0-2]= ,,arr;" (its elements joined by ',', PC4C§2 [V]); a
    // structure "S ={\n}" [V].
    void request(obc::Context &ctx, std::string_view names)
    {
        std::string out;
        const std::vector<std::string> list = split(names, ";");
        auto line = [&](const std::string &l) {
            if (!out.empty())
                out += '\n';
            out += l;
        };
        for (size_t i = 0; i < list.size(); ++i) {
            const std::string f = trim(list[i]);
            std::string_view v;
            if (f.empty()) {
                if (i > 0 && i + 1 == list.size())
                    line("= ;");
                continue;
            }
            if (!ctx.field(f, &v))
                continue;
            const std::string value(v); // the scratch of the next reads may reuse v's
            if (f.find('[') == std::string::npos) {
                std::vector<std::string> items;
                for (std::string_view e; items.size() < 65536 && ctx.field(f + "[" + std::to_string(items.size()) + "]", &e);)
                    items.emplace_back(e);
                if (!items.empty()) {
                    std::string joined;
                    for (size_t k = 0; k < items.size(); ++k)
                        joined += (k ? "," : "") + items[k];
                    line(f + "[0-" + std::to_string(items.size() - 1) + "]=" + joined + ";");
                    continue;
                }
            }
            if (!value.empty() && value[0] == '{')
                line(f + " =" + value);
            else
                line(f + "=" + value + ";");
        }
        ctx.setParamText(P_DataOutput, out);
    }

    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datapool", OBC_VERSION(1, 0, 0), "DataPool scene plugin (the front end of the scene's data fields)", DataPool)
