// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// The Toggle function: a Transition Logic layer (specs/plugins/transition-logic.md, cited TL§n;
// structure PB2T§5). The container is the layer; its two sides `<p>,A` and `<p>,B` hold the objects,
// `current` (shown) on one side and `other` (the next one) on the other; the directors `<p>,AX` /
// `<p>,BX` fade a side in and out, `<p>,AO` / `<p>,BO` hold the directors of the side's object.
//
// Everything is done through the command language (CMND.execute_command, TL§6.1), so the document,
// undo and the clients' notifications stay right; the plugin keeps no state of its own. It is read
// from the tree each time: which side holds `current`, and which containers are loaded objects (the
// OBC command `#c*OBC_TL_OBJECT GET` answers the location a container was loaded from, "" for any
// other one; loaded containers are not saved with the scene, TL§1.6). A side's placeholder is its
// first child that is not a loaded object.
//
// The keys on the layer director that press `out` and `switch_in` are fired by the host (ABI 1.21:
// a key on a button's animation channel calls on_button when a run passes it, TL§1.5).
#include "ToggleParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::Toggle;

namespace {

struct Child {
    std::string handle; // "#123"
    std::string name;
    std::string location; // the loaded object's location; "" for a placeholder or other content
};

struct Director {
    std::string handle; // "#123"
    std::string path;   // "0/1"
    std::string name;   // "lay,AO$other$Default"
};

struct Event {
    std::string name;
    std::string type;
    double time = 0;
};

// Rows " {<path> <handle> <name> …}" of `#c GET 0` (T-04): path, handle and name of each row.
struct Row {
    std::string path, handle, name;
};

std::vector<Row> rows(std::string_view reply)
{
    std::vector<Row> out;
    size_t at = 0;
    while ((at = reply.find('{', at)) != std::string_view::npos) {
        const size_t end = reply.find_first_of("{}", at + 1);
        const std::string_view body = reply.substr(at + 1, (end == std::string_view::npos ? reply.size() : end) - at - 1);
        at = at + 1;
        std::vector<std::string> w = split(body, " ");
        w.erase(std::remove(w.begin(), w.end(), std::string()), w.end());
        if (w.size() < 3 || w[1].empty() || !std::isdigit(static_cast<unsigned char>(w[1][0])))
            continue;
        out.push_back({w[0], "#" + w[1], w[2]});
    }
    return out;
}

// Numbers in replies and commands are C-locale text whatever the process locale.
double number(std::string_view s, double fallback = 0)
{
    double v = 0;
    return parseNumber(trim(s), &v) && std::isfinite(v) ? v : fallback;
}

std::string text(double v) { return general(v, 12); }

class Toggle
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Toggle.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_LOGIC_DOMAIN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Toggle::params(); }

    void onSceneEvent(obc::Context &ctx, uint32_t event)
    {
        if (event == OBC_EVENT_ADDED)
            build(ctx);
    }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_object)
            load(ctx, std::string(ctx.params().str(P_object)));
        else if (index == P_controls_video && ctx.params().b(P_controls_video))
            ctx.approximate("Toggle: video channel control is not available");
    }

    // `advanced` (Show advanced) shows the advanced parameters (TL§2). The everyday ones stay: the
    // object, the switches, continue and the default keys [I: the descriptor names no group].
    void guiStatus(obc::Context &ctx, OBCGuiFlags *flags)
    {
        const bool advanced = ctx.params().b(P_advanced);
        for (uint32_t i : {P_controls_video, P_preload, P_director_command, P_position, P_director_other, P_director_current,
                           P_sitch_no_anim, P_dummy, P_switch_preview, P_initialize, P_continue_noanim, P_show_position,
                           P_show_next, P_delete_cached, P_delete_inactive})
            flags[i].show = advanced ? 1 : 0;
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        const obc::Params p = ctx.params();
        if (p.b(P_state_control_only))
            return; // TL§1.11: every command to Toggle is ignored
        if (p.b(P_controls_video) && (index == P_switch || index == P_in || index == P_out || index == P_switch_in))
            ctx.approximate("Toggle: video channel control is not available");
        switch (index) {
        case P_switch: swapAnimated(ctx, true); break;
        case P_switch_in: swapAnimated(ctx, false); break;
        case P_in: in(ctx); break;
        case P_out: out(ctx); break;
        case P_sitch_no_anim: swapStill(ctx, false); break;
        case P_switch_preview: swapStill(ctx, true); break;
        case P_continue: continueObject(ctx, false); break;
        case P_continue_noanim: continueObject(ctx, true); break;
        case P_show_next: showNext(ctx); break;
        case P_show_position: showPosition(ctx); break;
        case P_director_current: directorCommand(ctx, true); break;
        case P_director_other: directorCommand(ctx, false); break;
        case P_default_keyframes: defaultKeyframes(ctx); break;
        case P_delete_default_keyframes: deleteDefaultKeyframes(ctx); break;
        case P_initialize: initialize(ctx); break;
        case P_delete_cached: deleteCached(ctx); break;
        case P_delete_inactive: deleteInactive(ctx); break;
        case P_clear: clear(ctx, true); break;
        case P_clear_other: clear(ctx, false); break;
        case P_reset:
        case P_reset_current: reset(ctx); break;
        default: break; // director buttons without a director command, `info`
        }
    }

private:
    // --- commands -------------------------------------------------------------------------------

    static std::string run(const obc::Context &ctx, const std::string &command)
    {
        std::string reply;
        if (!executeCommand(ctx, command, &reply))
            return "ERROR <" + command + " > : not available";
        return reply;
    }
    static bool ok(const obc::Context &ctx, const std::string &command) { return !isError(run(ctx, command)); }

    static std::string self(const obc::Context &ctx) { return handleOf(ctx, ctx.self()); }
    static std::string scene(const obc::Context &ctx) { return sceneHandle(ctx).empty() ? "THIS_SCENE" : "SCENE*" + sceneHandle(ctx); }

    // TL§1.2 [V]: the comma-joined names of the container's ancestors and itself, its last 19 characters.
    static std::string prefix(const obc::Context &ctx)
    {
        const std::string path = trim(run(ctx, self(ctx) + "*ABSOLUTE_PATH GET"));
        if (path.empty() || isError(path))
            return trim(run(ctx, self(ctx) + "*NAME GET"));
        std::string joined, at;
        for (const std::string &part : split(path, "/")) {
            at += (at.empty() ? "" : "/") + part;
            const std::string n = trim(run(ctx, scene(ctx) + "*TREE*/" + at + "*NAME GET"));
            joined += (joined.empty() ? "" : ",") + n;
        }
        return joined.size() > 19 ? joined.substr(joined.size() - 19) : joined;
    }

    static std::vector<Child> children(const obc::Context &ctx, const std::string &c, bool locations = true)
    {
        std::vector<Child> out;
        const std::vector<Row> all = rows(run(ctx, c + " GET 0"));
        if (all.empty())
            return out;
        const size_t depth = std::count(all.front().path.begin(), all.front().path.end(), '/');
        for (size_t i = 1; i < all.size(); ++i)
            if (size_t(std::count(all[i].path.begin(), all[i].path.end(), '/')) == depth + 1) {
                Child k{all[i].handle, all[i].name, {}};
                if (locations) {
                    const std::string l = run(ctx, k.handle + "*OBC_TL_OBJECT GET");
                    k.location = isError(l) ? std::string() : l;
                }
                out.push_back(k);
            }
        return out;
    }

    static std::optional<Child> named(const std::vector<Child> &kids, std::string_view name)
    {
        for (const Child &k : kids)
            if (k.name == name)
                return k;
        return std::nullopt;
    }

    // A new last child of `parent`, named `name` ("#<n>"; "" on failure).
    static std::string createChild(const obc::Context &ctx, const std::string &parent, const std::string &name)
    {
        const std::vector<Child> kids = children(ctx, parent, false);
        const std::string r = kids.empty() ? run(ctx, scene(ctx) + "*TREE CREATE RIGHT " + parent) : run(ctx, scene(ctx) + "*TREE CREATE BOTTOM " + kids.back().handle);
        const std::string h = trim(r);
        if (isError(h) || h.empty() || h[0] != '#')
            return {};
        run(ctx, h + "*NAME SET " + name);
        return h;
    }

    static std::vector<Director> directors(const obc::Context &ctx)
    {
        std::vector<Director> out;
        const std::string r = run(ctx, scene(ctx) + "*STAGE GET_ALL_DIRECTORS");
        size_t at = 0;
        while ((at = r.find('{', at)) != std::string::npos) {
            const size_t end = r.find('}', at);
            if (end == std::string::npos)
                break;
            const std::string body = r.substr(at + 1, end - at - 1);
            at = end;
            const size_t a = body.find(' ');
            const size_t b = a == std::string::npos ? std::string::npos : body.find(' ', a + 1);
            if (b != std::string::npos)
                out.push_back({body.substr(0, a), body.substr(a + 1, b - a - 1), body.substr(b + 1)});
        }
        return out;
    }

    static std::string director(const obc::Context &ctx, std::string_view name)
    {
        for (const Director &d : directors(ctx))
            if (d.name == name && d.path.find('/') == std::string::npos)
                return d.handle; // a top-level director
        return {};
    }

    static std::string addDirector(const obc::Context &ctx, const std::string &name)
    {
        run(ctx, scene(ctx) + "*STAGE ADD " + name);
        return director(ctx, name);
    }

    // The direct sub-directors of `d` (by its name path).
    static std::vector<Director> subDirectors(const obc::Context &ctx, const std::string &d)
    {
        std::vector<Director> all = directors(ctx), out;
        std::string base;
        for (const Director &x : all)
            if (x.handle == d)
                base = x.path;
        if (base.empty())
            return out;
        for (const Director &x : all)
            if (x.path.size() > base.size() + 1 && x.path.compare(0, base.size() + 1, base + "/") == 0
                && x.path.find('/', base.size() + 1) == std::string::npos)
                out.push_back(x);
        return out;
    }

    // Every event of director `d` (stops, pauses, tags), by time.
    static std::vector<Event> events(const obc::Context &ctx, const std::string &d)
    {
        std::vector<Event> out;
        for (int i = 0; i < 10000; ++i) {
            const std::string e = d + "*EVENT_CHANNEL*KEYN*" + std::to_string(i) + "*";
            const std::string type = run(ctx, e + "VALUE GET");
            if (isError(type))
                break;
            out.push_back({run(ctx, e + "NAME GET"), type, number(run(ctx, e + "TIME GET"))});
        }
        std::stable_sort(out.begin(), out.end(), [](const Event &a, const Event &b) { return a.time < b.time; });
        return out;
    }

    static double directorTime(const obc::Context &ctx, const std::string &d) { return number(run(ctx, d + "*TIME GET")); }

    // --- the layer --------------------------------------------------------------------------------

    struct Layer {
        std::string p;                 // the name prefix (TL§1.2)
        Child side[2];                 // A, B
        std::vector<Child> kids[2];    // their children
        int current = 0;               // the side holding `current`
        bool valid = false;
        std::string x(int s) const { return p + (s == 0 ? ",AX" : ",BX"); }
        std::string o(int s) const { return p + (s == 0 ? ",AO" : ",BO"); }
    };

    static Layer layer(const obc::Context &ctx)
    {
        Layer l;
        l.p = prefix(ctx);
        const std::vector<Child> kids = children(ctx, self(ctx), false);
        const auto a = named(kids, l.p + ",A"), b = named(kids, l.p + ",B");
        if (!a || !b)
            return l;
        l.side[0] = *a;
        l.side[1] = *b;
        for (int s = 0; s < 2; ++s)
            l.kids[s] = children(ctx, l.side[s].handle);
        const bool aCur = named(l.kids[0], "current").has_value(), bCur = named(l.kids[1], "current").has_value();
        const bool bOther = named(l.kids[1], "other").has_value();
        if (!aCur && !bCur) {
            // A saved master keeps only the placeholders, under the names they had (TL§1.6 [I]):
            // without a `current` they become `current` (A) and `other` (B) again.
            for (int s = 0; s < 2; ++s)
                if (const Child *ph = placeholder(l, s)) {
                    run(ctx, ph->handle + "*NAME SET " + (s == 0 ? "current" : "other"));
                    l.kids[s] = children(ctx, l.side[s].handle);
                }
            l.current = 0;
        } else {
            l.current = aCur || (!bCur && bOther) ? 0 : 1;
        }
        l.valid = true;
        return l;
    }

    static const Child *placeholder(const Layer &l, int s)
    {
        for (const Child &k : l.kids[s])
            if (k.location.empty())
                return &k;
        return nullptr;
    }

    // Builds the sides and their directors when missing (TL§1.2 [V]): reuses a child as side A,
    // creates nothing that is there already.
    void build(obc::Context &ctx)
    {
        const std::string t = self(ctx);
        const std::string p = prefix(ctx);
        std::vector<Child> kids = children(ctx, t, false);
        std::string side[2];
        bool made[2] = {false, false};
        if (const auto a = named(kids, p + ",A")) {
            side[0] = a->handle;
        } else {
            for (const Child &k : kids)
                if (k.name != p + ",B") {
                    side[0] = k.handle;
                    run(ctx, k.handle + "*NAME SET " + p + ",A");
                    break;
                }
            if (side[0].empty()) {
                side[0] = createChild(ctx, t, p + ",A");
                made[0] = true;
            }
        }
        if (const auto b = named(children(ctx, t, false), p + ",B")) {
            side[1] = b->handle;
        } else {
            side[1] = createChild(ctx, t, p + ",B");
            made[1] = true;
            // [V obc_tl_m_oabo]: the B side lies a little behind and is a little larger.
            run(ctx, side[1] + "*TRANSFORMATION*POSITION*Z SET -0.2");
            run(ctx, side[1] + "*TRANSFORMATION*SCALING SET 1.0004 1.0004 1.0004");
        }
        if (side[0].empty() || side[1].empty())
            return;
        for (int s = 0; s < 2; ++s)
            if (made[s] || isError(run(ctx, side[s] + "*ALPHA*ALPHA GET"))) {
                run(ctx, side[s] + "*ALPHA SET ALPHA*ALPHA");
                run(ctx, side[s] + "*ALPHA*ALPHA SET 0");
            }
        std::string placeholder[2];
        const std::vector<Child> a = children(ctx, side[0], false), b = children(ctx, side[1], false);
        const bool swapped = named(a, "other").has_value() || named(b, "current").has_value();
        for (int s = 0; s < 2; ++s) {
            const std::vector<Child> &k = s == 0 ? a : b;
            const std::string mine = (s == 0) != swapped ? "current" : "other";
            if (const auto ph = named(k, mine))
                placeholder[s] = ph->handle;
            else
                placeholder[s] = createChild(ctx, side[s], mine);
        }
        // AX, AO, BX, BO, appended after the existing directors, each only when missing.
        for (int s = 0; s < 2; ++s) {
            const std::string x = p + (s == 0 ? ",AX" : ",BX"), o = p + (s == 0 ? ",AO" : ",BO");
            if (director(ctx, x).empty() && !addDirector(ctx, x).empty()) {
                const std::string ch = trim(run(ctx, side[s] + "*ALPHA CREATE_ANIMATION_CHANNEL ALPHA " + x));
                if (!isError(ch)) {
                    run(ctx, ch + " ADD_VALUE 0 0");
                    run(ctx, ch + " ADD_VALUE 1 100");
                }
                run(ctx, side[s] + "*ALPHA*ALPHA SET 0");
            }
            if (director(ctx, o).empty() && !addDirector(ctx, o).empty() && !placeholder[s].empty()) {
                const std::string ch = trim(run(ctx, placeholder[s] + "*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION " + o));
                if (!isError(ch)) {
                    run(ctx, ch + " ADD_VALUE 0 0 0 0");
                    run(ctx, ch + " ADD_VALUE 1 0 0 0");
                }
            }
        }
    }

    // --- objects ----------------------------------------------------------------------------------

    static std::string objectDirector(const obc::Context &ctx, const std::string &c)
    {
        const std::string m = trim(run(ctx, c + "*MERGED_DIRECTOR GET"));
        return isError(m) ? std::string() : m;
    }

    // The directors of the object in `c` (below its merged director).
    static std::vector<Director> objectDirectors(const obc::Context &ctx, const std::string &c)
    {
        const std::string m = objectDirector(ctx, c);
        return m.empty() ? std::vector<Director>{} : subDirectors(ctx, m);
    }

    // Renames an object container and its merged director with it (TL§1.2 [V p18]).
    static void rename(const obc::Context &ctx, const std::string &c, const std::string &name)
    {
        run(ctx, c + "*NAME SET " + name);
        if (const std::string m = objectDirector(ctx, c); !m.empty())
            run(ctx, m + "*NAME SET " + name);
    }

    // Puts the object directors of `c` under `parent` (a side's O director, or `ignore`).
    static void place(const obc::Context &ctx, const std::string &c, const std::string &parent)
    {
        const std::string m = objectDirector(ctx, c);
        if (!m.empty() && !parent.empty())
            run(ctx, scene(ctx) + "*STAGE OBC_MOVE_DIRECTOR " + m + " " + parent + " UNDER");
    }

    static std::string ignoreDirector(const obc::Context &ctx)
    {
        const std::string d = director(ctx, "ignore");
        return d.empty() ? addDirector(ctx, "ignore") : d;
    }

    // `c` stops being shown: `inactive`, switched off, its directors parked under `ignore` [I].
    static void retire(const obc::Context &ctx, const Child &c)
    {
        if (c.location.empty()) {
            run(ctx, c.handle + "*NAME SET inactive");
        } else {
            rename(ctx, c.handle, "inactive");
            place(ctx, c.handle, ignoreDirector(ctx));
        }
        run(ctx, c.handle + "*ACTIVE SET 0");
    }

    // `c` becomes the side's `other`, switched on, its directors under the side's O director.
    static void promote(const obc::Context &ctx, const Layer &l, int s, const Child &c)
    {
        if (c.location.empty()) {
            run(ctx, c.handle + "*NAME SET other");
        } else {
            rename(ctx, c.handle, "other");
            place(ctx, c.handle, director(ctx, l.o(s)));
        }
        run(ctx, c.handle + "*ACTIVE SET 1");
    }

    // A new loaded container on side `s`: "" when the object could not be loaded (nothing stays).
    static std::string loadInto(const obc::Context &ctx, const Layer &l, int s, const std::string &location, const std::string &name)
    {
        const std::string c = createChild(ctx, l.side[s].handle, name);
        if (c.empty())
            return {};
        if (!ok(ctx, c + "*OBC_TL_OBJECT SET " + location)) {
            run(ctx, c + " DELETE");
            return {};
        }
        rename(ctx, c, name);
        return c;
    }

    // `object` SET (TL§1.6): the object goes into `other`; an empty location brings the side's
    // placeholder back.
    void load(obc::Context &ctx, const std::string &location)
    {
        if (ctx.params().b(P_state_control_only))
            return;
        Layer l = layer(ctx);
        if (!l.valid)
            return;
        const int os = 1 - l.current;
        const auto other = named(l.kids[os], "other");
        const std::string loc = trim(location);
        if (loc.empty()) {
            const Child *ph = placeholder(l, os);
            if (!ph || (other && other->handle == ph->handle))
                return;
            const Child keep = *ph;
            if (other)
                retire(ctx, *other);
            promote(ctx, l, os, keep);
            return;
        }
        // The cache: a container of this side loaded from the same location string (TL§1.6 [V]).
        for (const Child &k : l.kids[os])
            if (k.location == loc) {
                if (other && other->handle == k.handle)
                    return;
                if (other)
                    retire(ctx, *other);
                promote(ctx, l, os, k);
                return;
            }
        const std::string c = loadInto(ctx, l, os, loc, "noname");
        if (c.empty())
            return; // a missing object: `other` keeps what it has (TL§1.6 [V])
        if (other)
            retire(ctx, *other);
        promote(ctx, l, os, Child{c, "noname", loc});
        // The copy on the other side, switched off, its directors under `ignore` (TL§1.6 [V]).
        bool cached = false;
        for (const Child &k : l.kids[l.current])
            cached = cached || k.location == loc;
        if (!cached)
            if (const std::string copy = loadInto(ctx, l, l.current, loc, "noname"); !copy.empty()) {
                run(ctx, copy + "*ACTIVE SET 0");
                place(ctx, copy, ignoreDirector(ctx));
            }
    }

    // `initialize` (TL§1.6 [V]): every `preload` line is loaded on both sides, switched off.
    void initialize(obc::Context &ctx)
    {
        Layer l = layer(ctx);
        if (!l.valid)
            return;
        for (std::string line : split(std::string(ctx.params().str(P_preload)), "\n")) {
            line = trim(line);
            if (line.empty() || line[0] == '#')
                continue;
            for (int s = 0; s < 2; ++s) {
                bool have = false;
                for (const Child &k : l.kids[s])
                    have = have || k.location == line;
                if (have)
                    continue;
                if (const std::string c = loadInto(ctx, l, s, line, "noname"); !c.empty()) {
                    run(ctx, c + "*ACTIVE SET 0");
                    place(ctx, c, ignoreDirector(ctx));
                    l.kids[s].push_back({c, "noname", line});
                }
            }
        }
    }

    static void removeObject(const obc::Context &ctx, const Child &c)
    {
        if (const std::string m = objectDirector(ctx, c.handle); !m.empty())
            run(ctx, scene(ctx) + "*STAGE DELETE_DIRECTOR " + m);
        run(ctx, c.handle + " DELETE");
    }

    // `delete_cached` (TL§1.6 [V]): every loaded container goes; the placeholders get their names
    // back, switched off.
    void deleteCached(obc::Context &ctx)
    {
        Layer l = layer(ctx);
        if (!l.valid)
            return;
        for (int s = 0; s < 2; ++s) {
            for (const Child &k : l.kids[s])
                if (!k.location.empty())
                    removeObject(ctx, k);
            l.kids[s] = children(ctx, l.side[s].handle);
            if (const Child *ph = placeholder(l, s)) {
                run(ctx, ph->handle + "*NAME SET " + (s == 0 ? "current" : "other"));
                run(ctx, ph->handle + "*ACTIVE SET 0");
            }
        }
    }

    // `delete_inactive` (TL§1.6 [V]): the loaded containers of objects that are neither the current
    // nor the other one; the copies of a shown object stay.
    void deleteInactive(obc::Context &ctx)
    {
        Layer l = layer(ctx);
        if (!l.valid)
            return;
        std::vector<std::string> shown;
        for (int s = 0; s < 2; ++s)
            for (const Child &k : l.kids[s])
                if ((k.name == "current" || k.name == "other") && !k.location.empty())
                    shown.push_back(k.location);
        for (int s = 0; s < 2; ++s)
            for (const Child &k : l.kids[s])
                if (!k.location.empty() && k.name != "current" && k.name != "other"
                    && std::find(shown.begin(), shown.end(), k.location) == shown.end())
                    removeObject(ctx, k);
    }

    // --- playing ----------------------------------------------------------------------------------

    // The ControlObject of a loaded object asks for no continues (`cancel_continues`, TL§1.7 [V]).
    static bool cancelsContinues(const obc::Context &ctx, const Child &c)
    {
        if (c.location.empty())
            return false;
        for (const Row &r : rows(run(ctx, c.handle + "*GEOM*TREE GET"))) {
            const std::string v = run(ctx, r.handle + "*FUNCTION*ControlObject*cancel_continues GET");
            if (!isError(v))
                return trim(v) == "1";
        }
        const std::string v = run(ctx, c.handle + "*FUNCTION*ControlObject*cancel_continues GET");
        return !isError(v) && trim(v) == "1";
    }

    // The side's object starts from 0 and runs to its first stop (TL§2 `in`): its own directors
    // (below the side's O director) run, each to its next stop [I].
    static void startObject(const obc::Context &ctx, const Layer &l, int s, const Child &c)
    {
        (void)l;
        (void)s;
        for (const Director &d : objectDirectors(ctx, c.handle))
            run(ctx, d.handle + " START");
    }

    // The object continues to its next stop or its end (TL§1.7).
    static void continueDirectors(const obc::Context &ctx, const Child &c)
    {
        for (const Director &d : objectDirectors(ctx, c.handle))
            run(ctx, d.handle + " CONTINUE");
    }

    static void fadeIn(const obc::Context &ctx, const Layer &l, int s)
    {
        if (const std::string x = director(ctx, l.x(s)); !x.empty())
            run(ctx, x + " START");
    }

    static void fadeOut(const obc::Context &ctx, const Layer &l, int s)
    {
        if (const std::string x = director(ctx, l.x(s)); !x.empty())
            run(ctx, x + " START REVERSE");
    }

    // `current` and `other` exchange their names (TL§1.2 [V p6]); returns the new current side.
    static int swapNames(const obc::Context &ctx, const Layer &l)
    {
        const auto cur = named(l.kids[l.current], "current");
        const auto oth = named(l.kids[1 - l.current], "other");
        if (cur)
            rename(ctx, cur->handle, "other");
        if (oth)
            rename(ctx, oth->handle, "current");
        return 1 - l.current;
    }

    void in(obc::Context &ctx)
    {
        const Layer l = layer(ctx);
        if (!l.valid)
            return;
        fadeIn(ctx, l, l.current);
        if (const auto cur = named(l.kids[l.current], "current"))
            startObject(ctx, l, l.current, *cur);
    }

    void out(obc::Context &ctx)
    {
        const Layer l = layer(ctx);
        if (!l.valid)
            return;
        fadeOut(ctx, l, l.current);
        if (const auto cur = named(l.kids[l.current], "current"); cur && !cancelsContinues(ctx, *cur))
            continueDirectors(ctx, *cur);
    }

    // `switch` (out of the old, in of the new) and `switch_in` (only the in) (TL§2 [V]).
    void swapAnimated(obc::Context &ctx, bool withOut)
    {
        const Layer l = layer(ctx);
        if (!l.valid)
            return;
        const auto old = named(l.kids[l.current], "current");
        const auto next = named(l.kids[1 - l.current], "other");
        const int now = swapNames(ctx, l);
        if (withOut) {
            fadeOut(ctx, l, 1 - now);
            if (old && ctx.params().b(P_auto_continue) && !cancelsContinues(ctx, *old))
                continueDirectors(ctx, *old);
        }
        fadeIn(ctx, l, now);
        if (next)
            startObject(ctx, l, now, *next);
    }

    // `sitch_no_anim` and `switch_preview` (TL§2, §1.8 [V]): names swap, the X directors jump.
    void swapStill(obc::Context &ctx, bool preview)
    {
        const Layer l = layer(ctx);
        if (!l.valid)
            return;
        const auto next = named(l.kids[1 - l.current], "other");
        const int now = swapNames(ctx, l);
        if (const std::string x = director(ctx, l.x(now)); !x.empty())
            run(ctx, x + " SHOW " + trim(run(ctx, x + "*LENGTH GET")));
        if (const std::string x = director(ctx, l.x(1 - now)); !x.empty())
            run(ctx, x + " SHOW 0");
        if (!preview || !next)
            return;
        // The new object at its `pilot1` tag (TL§1.8 [V p23]).
        for (const Director &d : objectDirectors(ctx, next->handle))
            for (const Event &e : events(ctx, d.handle))
                if (e.name == "pilot1") {
                    showObject(ctx, l, now, *next, text(e.time));
                    return;
                }
    }

    static void showObject(const obc::Context &ctx, const Layer &l, int s, const Child &c, const std::string &time)
    {
        if (const std::string o = director(ctx, l.o(s)); !o.empty())
            run(ctx, o + " SHOW " + time);
        for (const Director &d : objectDirectors(ctx, c.handle))
            run(ctx, d.handle + " SHOW " + time);
    }

    // `continue` / `continue_noanim` (TL§1.7 [V]): not for an object that filters continues.
    void continueObject(obc::Context &ctx, bool jump)
    {
        const Layer l = layer(ctx);
        if (!l.valid)
            return;
        const auto cur = named(l.kids[l.current], "current");
        if (!cur || cancelsContinues(ctx, *cur))
            return;
        if (jump)
            jumpNext(ctx, *cur);
        else
            continueDirectors(ctx, *cur);
    }

    // Each object director jumps to its next event, tags included (TL§1.7 [V p22]).
    static void jumpNext(const obc::Context &ctx, const Child &c)
    {
        for (const Director &d : objectDirectors(ctx, c.handle)) {
            const double t = directorTime(ctx, d.handle);
            for (const Event &e : events(ctx, d.handle))
                if (e.time > t + 1e-6) {
                    run(ctx, d.handle + " SHOW " + text(e.time));
                    break;
                }
        }
    }

    void showNext(obc::Context &ctx)
    {
        const Layer l = layer(ctx);
        if (!l.valid)
            return;
        if (const auto cur = named(l.kids[l.current], "current"))
            jumpNext(ctx, *cur);
    }

    // `show_position` (TL§1.8 [V p22]): a time in `position` shows the current side's O director
    // there; `$<tag>` or an empty value moves nothing.
    void showPosition(obc::Context &ctx)
    {
        const std::string pos = trim(std::string(ctx.params().str(P_position)));
        if (pos.empty() || pos[0] == '$')
            return;
        const Layer l = layer(ctx);
        if (!l.valid)
            return;
        if (const auto cur = named(l.kids[l.current], "current"))
            showObject(ctx, l, l.current, *cur, text(number(pos)));
    }

    // `director_current` / `director_other` (TL§1.8 [V p22]): the command text on the side's O director.
    void directorCommand(obc::Context &ctx, bool current)
    {
        const std::string command = trim(std::string(ctx.params().str(P_director_command)));
        if (command.empty())
            return;
        const Layer l = layer(ctx);
        if (!l.valid)
            return;
        if (const std::string o = director(ctx, l.o(current ? l.current : 1 - l.current)); !o.empty())
            run(ctx, o + " " + command);
    }

    // `clear` (switch to the side's empty placeholder) and `clear_other` (the placeholder back as
    // `other`) (TL§2 [V p40]; clear_other [I]).
    void clear(obc::Context &ctx, bool switchIn)
    {
        load(ctx, std::string());
        if (switchIn)
            swapAnimated(ctx, true);
    }

    // `reset` / `reset_current` (TL§2 [V p40]): directors at 0, sides transparent, the placeholders
    // back as `current` (A) and `other` (B), both on, the loaded objects off.
    void reset(obc::Context &ctx)
    {
        const Layer l = layer(ctx);
        if (!l.valid)
            return;
        for (int s = 0; s < 2; ++s) {
            for (const std::string &name : {l.x(s), l.o(s)})
                if (const std::string d = director(ctx, name); !d.empty())
                    run(ctx, d + " SHOW 0");
            run(ctx, l.side[s].handle + "*ALPHA*ALPHA SET 0");
            const Child *ph = placeholder(l, s);
            for (const Child &k : l.kids[s])
                if (!k.location.empty() && (k.name == "current" || k.name == "other"))
                    retire(ctx, k);
            if (ph) {
                run(ctx, ph->handle + "*NAME SET " + (s == 0 ? "current" : "other"));
                run(ctx, ph->handle + "*ACTIVE SET 1");
            }
        }
    }

    // --- keys ---------------------------------------------------------------------------------------

    // The channel of button `b` in the layer director `dname`; `create`: made when missing
    // (CHANNEL_FORCED). "" when there is none.
    static std::string channel(const obc::Context &ctx, const std::string &dname, const char *b, bool create)
    {
        const std::string loc = self(ctx) + "*FUNCTION*Toggle*ANIMATION*" + (create ? "CHANNEL_FORCED" : "CHANNEL") + "*$" + dname + "$" + b;
        return isError(run(ctx, loc + " GET_SPLINE_INFO")) ? std::string() : self(ctx) + "*FUNCTION*Toggle*ANIMATION*CHANNEL*$" + dname + "$" + b;
    }

    // `default_keyframes` (TL§1.5 [V p7, p13, p30]): for every pair of adjacent stops of the layer
    // director, `out` NORMAL just after the first and REVERSE just before the second, `switch_in`
    // the other way round; `switch` gets its channel only. Not idempotent, as on the engine.
    void defaultKeyframes(obc::Context &ctx)
    {
        const std::string name = trim(run(ctx, self(ctx) + "*NAME GET"));
        const std::string d = director(ctx, name);
        if (d.empty())
            return; // without a layer director nothing is made (TL§1.5 [V p7])
        std::string ch[3];
        const char *buttons[3] = {"switch", "out", "switch_in"};
        for (int i = 0; i < 3; ++i)
            ch[i] = channel(ctx, name, buttons[i], true);
        std::vector<double> stops;
        for (const Event &e : events(ctx, d))
            if (e.type == "STOP")
                stops.push_back(e.time);
        auto key = [&](const std::string &c, double t, const char *direction) {
            const std::string k = trim(run(ctx, c + " ADD_KEYFRAME_AT_TIME " + text(std::max(0.0, t))));
            if (!isError(k) && !k.empty())
                run(ctx, k + "*DIRECTION SET " + direction);
        };
        for (size_t i = 0; i + 1 < stops.size(); ++i) {
            if (!ch[1].empty()) {
                key(ch[1], stops[i] + 0.02, "NORMAL");
                key(ch[1], stops[i + 1] - 0.02, "REVERSE");
            }
            if (!ch[2].empty()) {
                key(ch[2], stops[i + 1] - 0.02, "NORMAL");
                key(ch[2], stops[i] + 0.02, "REVERSE");
            }
        }
    }

    // `delete_default_keyframes` (TL§1.5 [V p30]): every key of the three channels; they stay.
    void deleteDefaultKeyframes(obc::Context &ctx)
    {
        const std::string name = trim(run(ctx, self(ctx) + "*NAME GET"));
        for (const char *b : {"switch", "out", "switch_in"})
            if (const std::string c = channel(ctx, name, b, false); !c.empty())
                run(ctx, c + " DELETE");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.toggle", OBC_VERSION(1, 1, 0), "Toggle (Transition Logic layer object)", Toggle)
