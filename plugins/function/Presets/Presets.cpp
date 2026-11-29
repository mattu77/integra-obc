// The Presets scene plugin (specs/plugins/c3.md PC3§11): named presets as top-level directors.
// The presets are the directors `preset:<n>` (`preset:<n>:transitionless`), in stage order (= add
// order). `add_preset` with a new name n creates `preset:<n>` (+ `:transitionless`) and, for a
// transition preset, `transition:<n>:<n>` and for each earlier transition preset p in order
// `transition:<p>:<n>`, `transition:<n>:<p>`; current_preset = n, selected_preset = its 1-based
// index; a duplicate (or empty [I]) name does nothing [V]. `remove` deletes the preset at
// selected_preset and every director naming it; current_preset stays [V]. The `in` channel
// (synchronous; `result` / `error` cleared per request): `LIST` → the names comma-joined, `TAKE n` /
// `CUT n` → current_preset = n (the directors are not run: PC3-Q5 [I]), with the errors
// `Failed to parse preset name.` and `No preset named "<n>".`; any other first word →
// `Unknown command: <word>`; empty → nothing [V]. Super Channels, reset / update and the
// transitions' content are not built (PC3-Q5, [D]). All stage reads and writes go through the
// owning interpreter (`THIS_SCENE*STAGE …`).
#include "PresetsParams.h"

#include <DataKit.h>

#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::Presets;

namespace {

bool startsWith(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
bool endsWith(std::string_view s, std::string_view p) { return s.size() >= p.size() && s.substr(s.size() - p.size()) == p; }

struct Director {
    std::string handle, name;
};
struct Preset {
    std::string name;
    bool transitionless = false;
};

class Presets
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SCENE_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Presets.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Presets::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index != P_in || m_running)
            return;
        m_running = true;
        ctx.setParamText(P_result, "");
        ctx.setParamText(P_error, "");
        std::string result, error;
        request(ctx, std::string(ctx.params().str(P_in)), &result, &error);
        ctx.setParamText(P_result, result);
        ctx.setParamText(P_error, error);
        m_running = false;
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_add_preset)
            add(ctx);
        else if (index == P_remove)
            remove(ctx);
    }

private:
    static std::vector<Director> directors(obc::Context &ctx)
    {
        std::vector<Director> out;
        std::string reply;
        if (!executeCommand(ctx, "THIS_SCENE*STAGE GET_TOPLEVEL_DIRECTORS", &reply) || isError(reply))
            return out;
        // `{#<handle> <path> <name>} …`
        for (size_t at = reply.find('{'); at != std::string::npos; at = reply.find('{', at + 1)) {
            const size_t end = reply.find('}', at);
            if (end == std::string::npos)
                break;
            const std::string group = reply.substr(at + 1, end - at - 1);
            const size_t a = group.find(' ');
            const size_t b = a == std::string::npos ? std::string::npos : group.find(' ', a + 1);
            if (b != std::string::npos)
                out.push_back({group.substr(0, a), group.substr(b + 1)});
        }
        return out;
    }
    static std::vector<Preset> presets(const std::vector<Director> &dirs)
    {
        std::vector<Preset> out;
        for (const Director &d : dirs) {
            if (!startsWith(d.name, "preset:"))
                continue;
            Preset p;
            p.name = d.name.substr(7);
            if (endsWith(p.name, ":transitionless")) {
                p.name.resize(p.name.size() - 15);
                p.transitionless = true;
            }
            out.push_back(p);
        }
        return out;
    }
    static void addDirector(obc::Context &ctx, const std::string &name) { executeCommand(ctx, "THIS_SCENE*STAGE ADD " + name); }

    void add(obc::Context &ctx)
    {
        const std::string name(ctx.params().str(P_new_preset_name));
        if (name.empty())
            return;
        const std::vector<Preset> all = presets(directors(ctx));
        for (const Preset &p : all)
            if (p.name == name)
                return; // a duplicate: nothing, no error [V]
        const bool transitionless = ctx.params().b(P_transitionless);
        addDirector(ctx, "preset:" + name + (transitionless ? ":transitionless" : ""));
        if (!transitionless) {
            addDirector(ctx, "transition:" + name + ":" + name);
            for (const Preset &p : all)
                if (!p.transitionless) {
                    addDirector(ctx, "transition:" + p.name + ":" + name);
                    addDirector(ctx, "transition:" + name + ":" + p.name);
                }
        }
        ctx.setParamText(P_current_preset, name);
        ctx.setParam(P_selected_preset, double(all.size() + 1));
    }

    void remove(obc::Context &ctx)
    {
        const std::vector<Director> dirs = directors(ctx);
        const std::vector<Preset> all = presets(dirs);
        const long index = long(ctx.params().i(P_selected_preset));
        if (index < 1 || index > long(all.size()))
            return;
        const std::string name = all[size_t(index - 1)].name;
        for (const Director &d : dirs) {
            bool named = d.name == "preset:" + name || d.name == "preset:" + name + ":transitionless";
            if (startsWith(d.name, "transition:")) {
                const std::string pair = d.name.substr(11);
                named = named || startsWith(pair, name + ":") || endsWith(pair, ":" + name);
            }
            if (named)
                executeCommand(ctx, "THIS_SCENE*STAGE DELETE_DIRECTOR " + d.handle);
        }
    }

    void request(obc::Context &ctx, const std::string &in, std::string *result, std::string *error)
    {
        const std::string t = trim(in);
        if (t.empty())
            return;
        const size_t space = t.find(' ');
        const std::string verb = t.substr(0, space);
        const std::string arg = space == std::string::npos ? std::string() : trim(t.substr(space + 1));
        if (verb == "LIST") {
            std::string out;
            for (const Preset &p : presets(directors(ctx)))
                out += (out.empty() ? "" : ",") + p.name;
            *result = out;
            return;
        }
        if (verb == "TAKE" || verb == "CUT") {
            if (arg.empty()) {
                *error = "Failed to parse preset name.";
                return;
            }
            for (const Preset &p : presets(directors(ctx)))
                if (p.name == arg) {
                    ctx.setParamText(P_current_preset, arg);
                    return;
                }
            *error = "No preset named \"" + arg + "\".";
            return;
        }
        *error = "Unknown command: " + verb;
    }

    bool m_loaded = false;
    bool m_running = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.presets", OBC_VERSION(1, 0, 0), "Presets scene plugin (named preset directors)", Presets)
