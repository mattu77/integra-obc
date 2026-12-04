// The FieldRenamer plugin (specs/plugins/c3.md PC3§10). `execute` renames the field ids of every
// Control plugin with a `field_id` on its container and all its descendants [V] whose id is all
// digits and lies numerically in from_begin … from_end (begin > end: nothing):
// Set → id + (set_begin − from_begin), Shift → id + shift_by; the new ids are decimal, zero-padded
// to `padding` digits (0: none; never cut) [V]. When any new id would be < 1, nothing is renamed
// [V]. The Set offset base is from_begin (PC3-Q3 [I]); `follow` changes nothing (PC3-Q4 [I]).
// The rename is a quiet write (`field_id SET_QUIET`, an OBC-internal verb of the native
// interpreter): the plugin is not re-registered with its ControlObject, whose LIST keeps the old
// line and adds an empty one for the new id until the plugin's next LIST-relevant change [V].
// The `0-9` character class of the strings is the GUI's only (SET stores `12a`).
#include "FieldRenamerParams.h"

#include <DataKit.h>

#include <obc/charconv.hpp>

#include <charconv>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::FieldRenamer;

namespace {

// The Control plugins that register a field (C1 … C3).
constexpr const char *FieldClasses[] = {"ControlText",       "ControlParameter",   "ControlKeyframe",  "ControlImage",         "ControlGeom",
                                        "ControlNum",        "ControlCondition",   "ControlContainer", "ControlList",          "ControlHideOnEmpty",
                                        "ControlHideInRange", "ControlOmo",        "ControlMaterial",  "ControlScaling",       "ControlSoftclip",
                                        "ControlStoppoint",  "ControlClock",       "ControlSignContainer"};

// The leading integer of s (`0100` → 100, `-5`, `12a` → 12); false without one. Locale-free.
bool integer(std::string_view s, long long *v)
{
    const size_t from = !s.empty() && s[0] == '+' ? 1 : 0;
    return obc::from_chars(s.data() + from, s.data() + s.size(), *v).ec == std::errc();
}

class FieldRenamer
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/FieldRenamer.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::FieldRenamer::params(); }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index != P_execute)
            return;
        const obc::Params p = ctx.params();
        long long begin = 0, end = 0, base = 0;
        if (!integer(p.str(P_from_begin), &begin) || !integer(p.str(P_from_end), &end) || begin > end)
            return;
        long long offset = p.i(P_shift_by);
        if (p.i(P_method) == 0) {
            if (!integer(p.str(P_set_begin), &base))
                return;
            offset = base - begin;
        }
        const OBCNode n = ctx.self();
        if (!n.h)
            return;
        std::vector<Candidate> found;
        collect(ctx, n, found);
        for (Candidate &c : found) {
            long long id = 0;
            if (!integer(c.id, &id))
                continue;
            c.renamed = id + offset;
            if (c.renamed < 1)
                return; // all or nothing [V]
        }
        const int padding = int(p.i(P_padding));
        for (const Candidate &c : found) {
            std::string id = std::to_string(c.renamed);
            if (int(id.size()) < padding)
                id.insert(0, size_t(padding) - id.size(), '0');
            if (!executeCommand(ctx, c.location + "*field_id SET_QUIET " + id)) {
                const obc::Host &h = obc::Host::get();
                const int32_t k = h.params().param_index(h.scene().instance_class(ctx.raw(), c.instance), obc::str("field_id"));
                if (k >= 0)
                    ctx.setParamTextOf(c.instance, uint32_t(k), id);
            }
        }
    }

private:
    struct Candidate {
        std::string location, id;
        OBCInstance instance{0};
        long long renamed = 0;
    };

    // The in-range candidates of n and its subtree, in tree order.
    void collect(obc::Context &ctx, OBCNode n, std::vector<Candidate> &out) const
    {
        const obc::Params p = ctx.params();
        long long begin = 0, end = 0;
        integer(p.str(P_from_begin), &begin);
        integer(p.str(P_from_end), &end);
        const obc::Host &h = obc::Host::get();
        for (const char *cls : FieldClasses) {
            const OBCInstance i = ctx.functionInstance(n, cls);
            if (!i.h)
                continue;
            const int32_t k = h.params().param_index(h.scene().instance_class(ctx.raw(), i), obc::str("field_id"));
            if (k < 0)
                continue;
            const std::string id(ctx.paramsOf(i).str(uint32_t(k)));
            bool digits = !id.empty();
            for (char c : id)
                digits = digits && c >= '0' && c <= '9';
            long long v = 0;
            if (!digits || !integer(id, &v) || v < begin || v > end)
                continue;
            out.push_back({handleOf(ctx, n) + "*FUNCTION*" + cls, id, i, 0});
        }
        const uint32_t count = ctx.childCount(n);
        for (uint32_t c = 0; c < count; ++c)
            collect(ctx, ctx.child(n, c), out);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.fieldrenamer", OBC_VERSION(1, 0, 0), "FieldRenamer (renames the Control plugins' field ids)", FieldRenamer)
