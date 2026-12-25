// The ControlObject plugin (specs/plugins/control.md PCT§1, §2): the field table of the
// template below its container and the `in` → `result` / `error` command interface.
// Fields [V]: the Control plugins of its container and of the subtree down to a nested
// ControlObject (which keeps its own subtree), with their sub-fields, plus the manual lines
// of `entries`; LIST is that table sorted byte-wise by id (one line per id, the first in
// tree order). Verbs [V]: `ON <id> SET <v>` (every field with that id), `ON <id> GET`,
// `ON <id> <verb> …` forwarded to the field's location (the engine's answer in `result`),
// `LIST`; anything else answers "" / "". Every request clears `result` and `error` first
// and runs synchronously: reads and writes go through the owning interpreter's command
// path (CMND.execute_command, SKA§22), in a draw-only host through the plugin parameters.
// C2 (specs/plugins/c2.md PC2§6): a plugin may register several lines (ControlContainer's
// sub-fields, read and written here: triplets need three numbers, ACTIVE takes 0 / 1 / false /
// true, a GEOM SET answers in `result`); a ControlList is a list field whose LIST line (an XML
// schema of its first row), table GET and table SET (row count, visibility, cell data) are built
// here from its rows, the ControlObjects below it; a ControlCondition with ControlObject Command
// actions runs them here, re-entering this interpreter, when its input arrived through `ON`.
// C3 (specs/plugins/c3.md PC3§13): fields whose location is another plugin of the container
// (ControlOmo → Omo*vis_con, ControlSoftclip → SoftClip*clipFile), fixed odd columns
// (ControlHideInRange `float : `, its `%.8f` range sub-fields), ControlMaterial's `.material` id with
// its normalised, XML-escaped GET; a plugin renamed by FieldRenamer (a quiet `field_id` write the
// native interpreter remembers, `field_id GET_REGISTERED`) keeps its old line and adds an empty,
// unaddressable line for the new id until it re-registers (PC3§10).
// C4 (specs/plugins/c4.md PC4C§2 … §8): the seven data / action fields (ControlDatapool's type column
// per variable type and its DataStructure location in Field Name mode, ControlDataAction `text`,
// ControlMultiHop addressable without a line); a request that arrives while one runs (the
// ControlObject Command actions of ControlAction / ControlActionTable) runs at once and its result /
// error become the outer request's.
// B4n (specs/plugins/b4n.md PB4N§13, §14): ControlBars / ControlPie (one float line per field of
// start_field … end_field, `%02d` ids, the `.max` line, ControlPie's stray unaddressable `max` line) and
// ControlChart (a list field whose location is the bare container handle: the XML schema of its
// target's columns, mincount / maxcount or count; the table GET `%.8f` per cell; the table SET writes
// the target's data parameters, `%.8f` joined with `,`, a missing cell 1 [I], then presses `refresh`).
#include "ControlObjectParams.h"
#include "ControlXml.h"
#include "../ControlCondition/ControlConditionRule.h"
#include "../ControlChart/ChartTable.h"

#include <DataKit.h>

#include <algorithm>
#include <obc/charconv.hpp>

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

using namespace obc::controlxml;
using namespace obc::datakit;
using namespace obc::plugins::ControlObject;

namespace {

// One line of the table and how ON reaches it.
struct Field {
    std::string id, line;
    std::string location;    // the LIST location: where other verbs are forwarded
    std::string setTarget;   // ON SET: this location is SET with the value
    std::string getTarget;   // ON GET: this location's GET
    bool wrap = false;       // ON GET wraps the value as XSL-FO (classic formatted text, PCT§3.1)
    bool pluginInput = false; // setTarget is a Control plugin parameter: its errors go to `error`
    std::string emptyTarget;  // ON SET with an empty value: this location instead (V4 text: the text, utf8_input stays [V])
    // The draw-only fallback: the instance parameter (or the node's text) behind the targets.
    OBCInstance instance{0};
    OBCNode node{0};
    std::string param; // "" with node: the text
    // C2 (PC2§2, §4): how ON reaches the field when it is not a plain location.
    // C3 (PC3§3, §5, §7): `%.8f` sub-fields, a foreign Omo / SoftClip location, the material GET.
    enum class Kind { Plain, Triplet, Active, Geom, List, Fixed8, Omo, SoftClip, Material, Silent, Chart } kind = Kind::Plain;
    bool dead = false; // the empty line of a renamed plugin (PC3§10): listed, not addressable
    bool unlisted = false; // addressable without a LIST line (ControlMultiHop, PC4C§7)
    std::string type, min, max, maxchar, desc; // the LIST columns (a list cell's schema, PC2§2.3)
    OBCInstance condition{0};                  // a ControlCondition: its ControlObject Command actions (PC2§3.4)
};

// The numbers of a value, all of it ("1 2 3"); false when a word is not one. Locale-free.
bool numbers(std::string_view s, std::vector<double> *out)
{
    for (const std::string &w : split(s, " ")) {
        if (w.empty())
            continue;
        const size_t from = w[0] == '+' ? 1 : 0;
        double v = 0;
        const auto r = obc::from_chars(w.data() + from, w.data() + w.size(), v, std::chars_format::general);
        if (r.ec != std::errc() || r.ptr != w.data() + w.size())
            return false;
        out->push_back(v);
    }
    return true;
}

constexpr const char *const XslFo = "<fo:wrapper xmlns:fo=\"http://www.w3.org/1999/XSL/Format\"><![CDATA[";

std::string fmtG(double v) { return general(v, 6); }
std::string fmt8(double v) { return fixed(v, 8); }
std::string fmt9(double v) { return general(v, 9); }

class ControlObject
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlObject.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlObject::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }

    // Transition Logic (TL§3.1): with it on, the layer, state, background and Filter Continues
    // fields are used and shown, and Viz Layer / Use All Directors are not used and hidden; with it
    // off the other way round [I: the documented use of the fields; no measured panel].
    void guiStatus(obc::Context &ctx, OBCGuiFlags *flags)
    {
        const bool tl = ctx.params().b(P_trio_loadable);
        for (uint32_t i : {P_layer, P_state, P_background, P_cancel_continues})
            flags[i].show = tl ? 1 : 0;
        for (uint32_t i : {P_viz_layer, P_use_all_directors})
            flags[i].show = tl ? 0 : 1;
    }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index != P_in || m_restoring)
            return;
        if (m_running) {
            // A request that arrives while one runs: a ControlObject Command action of a field the
            // running request set (ControlAction / ControlActionTable, PC4C§4). It runs at once; the
            // outer request answers with the result / error of the last of them [V].
            if (m_depth >= 8)
                return;
            ++m_depth;
            std::string result, error;
            run(ctx, std::string(ctx.params().str(P_in)), &result, &error);
            m_nested = {result, error};
            m_hasNested = true;
            --m_depth;
            return;
        }
        m_running = true;
        m_hasNested = false;
        const std::string in(ctx.params().str(P_in));
        // Both are cleared by every request (PCT§2.2); at most one is filled.
        ctx.setParamText(P_result, "");
        ctx.setParamText(P_error, "");
        std::string result, error;
        run(ctx, in, &result, &error);
        if (m_hasNested)
            std::tie(result, error) = m_nested;
        if (ctx.params().str(P_in) != in) { // the nested requests went through `in`: the request stays
            m_restoring = true;
            ctx.setParamText(P_in, in);
            m_restoring = false;
        }
        ctx.setParamText(P_result, result);
        ctx.setParamText(P_error, error);
        m_running = false;
    }

private:
    static int32_t indexOf(obc::Context &ctx, OBCInstance i, const char *name)
    {
        const obc::Host &h = obc::Host::get();
        return h.params().param_index(h.scene().instance_class(ctx.raw(), i), obc::str(name));
    }
    static std::string text(obc::Context &ctx, OBCInstance i, const char *name)
    {
        const int32_t k = indexOf(ctx, i, name);
        return k < 0 ? std::string() : std::string(ctx.paramsOf(i).str(uint32_t(k)));
    }
    static double number(obc::Context &ctx, OBCInstance i, const char *name, double fallback)
    {
        const int32_t k = indexOf(ctx, i, name);
        return k < 0 ? fallback : ctx.paramsOf(i).f(uint32_t(k));
    }
    static bool flag(obc::Context &ctx, OBCInstance i, const char *name) { return number(ctx, i, name, 0) != 0; }

    // The container's 1-based index path from the scene root ("1/4", "2/1/7").
    static std::string indexPath(obc::Context &ctx, OBCNode n)
    {
        std::string path(obc::view(obc::Host::get().scene().tree_path(ctx.raw(), n)));
        const size_t slash = path.find('/');
        return slash == std::string::npos ? path : path.substr(slash + 1);
    }

    static Field plain(const std::string &id, const std::string &location, const std::string &rest)
    {
        Field f;
        f.id = id;
        f.location = f.setTarget = f.getTarget = location;
        f.line = id + ":" + location + ":" + rest;
        return f;
    }
    static Field pluginParam(const std::string &id, const std::string &h, const char *cls, const char *param, const std::string &rest,
                             OBCInstance i)
    {
        Field f = plain(id, h + "*FUNCTION*" + cls + "*" + param, rest);
        f.pluginInput = true;
        f.instance = i;
        f.param = param;
        return f;
    }

    void addText(obc::Context &ctx, OBCNode n, OBCInstance i, const std::string &id, const std::string &desc, std::vector<Field> &out) const
    {
        const std::string h = handleOf(ctx, n);
        const OBCGeometryInfo g = ctx.geometryInfo(n);
        const bool v4 = g.source == OBC_GEOMETRY_V4_TEXT || (g.source != OBC_GEOMETRY_CLASSIC_TEXT && (ctx.renderEngine() & OBC_ENGINE_V4));
        const bool rich = flag(ctx, i, "richtext");
        const std::string maxchar = std::to_string(std::lround(number(ctx, i, "maxchar", -1)));
        const std::string aux = std::string(flag(ctx, i, "upper_case") ? "upper, " : "") + (flag(ctx, i, "single_line") ? "single_line, " : "")
                              + "location_id=" + h + ", location=" + indexPath(ctx, n);
        const std::string input = v4 ? "utf8_input" : "input";
        Field f;
        if (rich) {
            f = plain(id, h + "*FUNCTION*ControlText*" + input, "richtext:::" + maxchar + ":" + desc + ":" + aux);
        } else {
            f = plain(id, h + (v4 ? "*GEOM*FUSION_TEXT*UTF8_TEXT" : "*GEOM*TEXT"), "text:::" + maxchar + ":" + desc + ":" + aux);
            f.setTarget = h + "*FUNCTION*ControlText*" + input;
        }
        f.pluginInput = true;
        f.instance = i;
        f.node = n;
        if (v4) {
            f.getTarget = f.emptyTarget = h + "*GEOM*UTF8_TEXT"; // read live (PCT§3.1)
        } else {
            f.getTarget = h + "*FUNCTION*ControlText*input";
            f.param = "input";
            f.wrap = rich;
        }
        out.push_back(f);
        // Sub-fields (PCT§3.1). The labels are the clean ones also when the description is the
        // container name (the engine then garbled their first letter, PCT-Q3).
        auto sub = [&](const std::string &suffix, const std::string &location, const std::string &rest) {
            out.push_back(plain(id + "." + suffix, h + location, rest));
        };
        const std::string kerning = fmt8(number(ctx, i, "kerning_min", -25)) + ":" + fmt8(number(ctx, i, "kerning_max", 25));
        if (flag(ctx, i, "expose_kerning")) {
            if (v4 && flag(ctx, i, "expose_full_letter_spacing")) {
                sub("letter_spacing.extend_abs", "*GEOM*TEXT*EDITOR*LETTER_SPACING*EXTEND_ABS*EXTEND_ABS",
                    "float:" + kerning + "::Extend Absolute Letter Spacing");
                sub("letter_spacing.extend_rel", "*GEOM*TEXT*EDITOR*LETTER_SPACING*EXTEND_ABS*EXTEND_REL",
                    "float:" + fmt8(number(ctx, i, "letter_spacing_rel_min", -5)) + ":" + fmt8(number(ctx, i, "letter_spacing_rel_max", 5))
                        + "::Extend Relative Letter Spacing");
                sub("letter_spacing.percentage", "*GEOM*TEXT*EDITOR*LETTER_SPACING*EXTEND_ABS*SCALE",
                    "float:" + fmt8(number(ctx, i, "letter_spacing_per_min", 0)) + ":" + fmt8(number(ctx, i, "letter_spacing_per_max", 500))
                        + "::Percentage Letter Spacing");
            } else {
                sub("kerning", v4 ? "*GEOM*TEXT*EDITOR*LETTER_SPACING*EXTEND_ABS" : "*GEOM*KERNING", "float:" + kerning + "::Letter Spacing");
            }
        }
        if (flag(ctx, i, "expose_line_spacing"))
            sub("line_spacing", "*GEOM*LINE_SPACING",
                "float:" + fmt8(number(ctx, i, "line_spacing_min", -250)) + ":" + fmt8(number(ctx, i, "line_spacing_max", 250)) + "::Line Spacing");
        if (flag(ctx, i, "expose_font")) {
            if (v4)
                sub("font_face", "*GEOM*TEXT*FONT_FACE", "font_face::::Font Face");
            else
                sub("font", "*GEOM*FONT", "font::::Font");
        }
        if (flag(ctx, i, "expose_justification"))
            sub("justification", "*GEOM*ORIENTATION", "justification::::Alignment");
    }

    // A location's reading of three numbers (`x y z`); `executed` false without an interpreter.
    static bool triplet(obc::Context &ctx, const std::string &location, double v[3], bool *executed = nullptr)
    {
        std::string reply;
        std::vector<double> n;
        const bool ran = executeCommand(ctx, location + " GET", &reply);
        if (executed)
            *executed = ran;
        if (!ran || isError(reply) || !numbers(reply, &n) || n.size() < 3)
            return false;
        std::copy(n.begin(), n.begin() + 3, v);
        return true;
    }

    // ControlContainer (PC2§4.2): one sub-field per exposed switch / transformation group; the
    // range of a disabled axis is the axis' current value (the stop key's, 0 without that key).
    void addContainer(obc::Context &ctx, OBCNode n, OBCInstance i, const std::string &id, std::vector<Field> &out) const
    {
        const std::string h = handleOf(ctx, n);
        if (flag(ctx, i, "active")) {
            Field f = plain(id + ".active", h + "*ACTIVE", "bool::::Visibility");
            f.kind = Field::Kind::Active;
            out.push_back(f);
        }
        if (flag(ctx, i, "geom")) {
            Field f = plain(id + ".geom", h + "*GEOM", "geom::::Object");
            f.kind = Field::Kind::Geom;
            out.push_back(f);
        }
        struct Group {
            const char *name, *upper, *label;
            double value;
        };
        static const Group groups[] = {{"position", "POSITION", "Position", 0}, {"rotation", "ROTATION", "Rotation", 0}, {"scaling", "SCALING", "Scaling", 1}};
        for (const Group &g : groups) {
            const std::string name = g.name;
            bool on[3], any = false;
            for (int k = 0; k < 3; ++k) {
                on[k] = flag(ctx, i, (name + "_" + "xyz"[k]).c_str());
                any = any || on[k];
            }
            if (!any)
                continue;
            const std::string key = trim(text(ctx, i, (name + "_kframe").c_str()));
            const std::string live = h + "*TRANSFORMATION*" + g.upper;
            const std::string location = key.empty() ? live : live + "*ANIMATION*KEY*$" + key + "*VALUE";
            double current[3] = {g.value, g.value, g.value};
            bool executed = false;
            if (!triplet(ctx, location, current, &executed) && executed && !key.empty())
                current[0] = current[1] = current[2] = 0; // no such key [V]
            std::string lo, hi;
            for (int k = 0; k < 3; ++k) {
                const std::string axis = name + "_" + "xyz"[k];
                lo += (k ? " " : "") + fmt9(on[k] ? number(ctx, i, (axis + "_min").c_str(), 0) : current[k]);
                hi += (k ? " " : "") + fmt9(on[k] ? number(ctx, i, (axis + "_max").c_str(), 0) : current[k]);
            }
            Field f = plain(id + "." + name, location, "triplet:" + lo + ":" + hi + "::" + g.label);
            f.kind = Field::Kind::Triplet;
            f.getTarget = live; // GET reads the live value, also with a stop key [V]
            out.push_back(f);
        }
    }

    // The rows of a ControlList on n (PC2§2.2): the ControlObjects below it in tree order, a row's
    // subtree its own.
    static void rowsOf(obc::Context &ctx, OBCNode n, std::vector<OBCNode> &out)
    {
        const uint32_t k = ctx.childCount(n);
        for (uint32_t c = 0; c < k; ++c) {
            const OBCNode child = ctx.child(n, c);
            if (ctx.functionInstance(child, Name).h)
                out.push_back(child);
            else
                rowsOf(ctx, child, out);
        }
    }
    static std::vector<OBCNode> rowsOf(obc::Context &ctx, OBCNode n)
    {
        std::vector<OBCNode> out;
        rowsOf(ctx, n, out);
        return out;
    }

    // A cell of the list schema: the cell field's LIST columns (PC2§2.3).
    static std::string cellSchema(const Field &c)
    {
        std::string x = "<field name=\"" + xmlAttribute(c.id) + "\" type=\"" + xmlAttribute(c.type) + "\"";
        if (!c.min.empty())
            x += " min=\"" + xmlAttribute(c.min) + "\"";
        if (!c.max.empty())
            x += " max=\"" + xmlAttribute(c.max) + "\"";
        if (!c.maxchar.empty())
            x += " charlimit=\"" + xmlAttribute(c.maxchar) + "\"";
        return x + " description=\"" + xmlAttribute(c.desc) + "\"/>";
    }

    // ControlList (PC2§2.3): the list field; the plugin's structure scan first (`refresh`).
    void addList(obc::Context &ctx, OBCNode n, OBCInstance i, const std::string &id, const std::string &desc, std::vector<Field> &out) const
    {
        const std::string h = handleOf(ctx, n);
        executeCommand(ctx, h + "*FUNCTION*ControlList*refresh INVOKE");
        Field f;
        f.id = id;
        f.kind = Field::Kind::List;
        f.instance = i;
        f.node = n;
        f.type = "list";
        f.desc = desc;
        const std::string_view where = ctx.instanceLocation(i);
        f.location = f.setTarget = f.getTarget = where.empty() ? h + "*FUNCTION*ControlList" : std::string(where);
        const std::vector<OBCNode> rows = rowsOf(ctx, n);
        std::string x = "<?xml version=\"1.0\"?><field name=\"" + xmlAttribute(id) + "\" type=\"list\" description=\"" + xmlAttribute(desc) + "\">";
        if (rows.empty()) {
            x += "<schema/>";
        } else {
            if (flag(ctx, i, "mutable_count")) {
                const long lo = flag(ctx, i, "custom_min_count") ? std::lround(number(ctx, i, "min_count", 0)) : 0;
                const long hi = flag(ctx, i, "custom_max_count") ? std::lround(number(ctx, i, "max_count", 65536)) : long(rows.size());
                x += "<mincount>" + std::to_string(lo) + "</mincount><maxcount>" + std::to_string(hi) + "</maxcount>";
            } else {
                x += "<count>" + std::to_string(std::lround(number(ctx, i, "exposed_count", 0))) + "</count>";
            }
            x += "<schema>";
            for (const Field &c : listed(fields(ctx, rows.front())))
                x += cellSchema(c); // the first row only [V]
            x += "</schema>";
        }
        f.line = id + ":" + f.location + ":" + x + "</field>::::" + desc + ":";
        out.push_back(f);
    }

    // The C3 fields (PC3§2 … §8).
    void addC3(obc::Context &ctx, OBCNode n, OBCInstance i, const std::string &kind, const std::string &id, const std::string &desc,
               std::vector<Field> &out) const
    {
        const std::string h = handleOf(ctx, n);
        const char *cls = kind.c_str();
        if (kind == "ControlHideOnEmpty") {
            out.push_back(pluginParam(id, h, cls, "input", "::::" + desc, i));
        } else if (kind == "ControlHideInRange") {
            out.push_back(pluginParam(id, h, cls, "input", "float : :::" + desc, i)); // exactly so [V]
            if (flag(ctx, i, "expose_range")) {
                Field lo = plain(id + ".lower", h + "*FUNCTION*ControlHideInRange*input_min", "float::::Lower range bound");
                Field hi = plain(id + ".upper", h + "*FUNCTION*ControlHideInRange*input_max", "float::::Upper range bound");
                lo.kind = hi.kind = Field::Kind::Fixed8;
                out.push_back(lo);
                out.push_back(hi);
            }
        } else if (kind == "ControlSignContainer") {
            out.push_back(pluginParam(id, h, cls, "input", "float::::" + desc, i));
        } else if (kind == "ControlMaterial") {
            Field f = pluginParam(id + ".material", h, cls, "material", "material::::" + desc + (flag(ctx, i, "deny_browsing_upwards") ? ":denybrowseup" : ""), i);
            f.kind = Field::Kind::Material;
            out.push_back(f);
        } else if (kind == "ControlScaling") {
            out.push_back(pluginParam(id, h, cls, "input", "float:" + fmtG(number(ctx, i, "input_min", 0)) + ":" + fmtG(number(ctx, i, "input_max", 100)) + "::" + desc, i));
        } else if (kind == "ControlOmo") {
            // The Omo of the same container, also when there is none (PC3§7.1 [V]).
            Field f = plain(id, h + "*FUNCTION*Omo*vis_con",
                            "integer:" + std::to_string(std::lround(number(ctx, i, "omo_min", 0))) + ":" + std::to_string(std::lround(number(ctx, i, "omo_max", 1000))) + "::" + desc);
            f.kind = Field::Kind::Omo;
            out.push_back(f);
        } else if (kind == "ControlSoftclip") {
            Field f = plain(id, h + "*FUNCTION*SoftClip*clipFile", "avi::::" + desc);
            f.kind = Field::Kind::SoftClip;
            out.push_back(f);
        } else if (kind == "ControlStoppoint") {
            Field f = pluginParam(id, h, cls, "time", "float:0:1000000::" + desc, i); // fixed range [V]
            f.pluginInput = false; // the float parser's refusal (`abc`, "") is no error [V]
            out.push_back(f);
        } else if (kind == "ControlClock") {
            // The generator: CLOCK0 (classic text, no text; PC3§8 [I] for a V4 text).
            out.push_back(pluginParam(id, h, cls, "input", "clock::::" + desc + ":location=" + indexPath(ctx, n) + ", generator=CLOCK0", i));
        }
    }

    // The C4 fields (PC4C§2 … §8).
    static void addC4(obc::Context &ctx, OBCNode n, OBCInstance i, const std::string &kind, const std::string &id, const std::string &desc,
                      std::vector<Field> &out)
    {
        const std::string h = handleOf(ctx, n);
        const char *cls = kind.c_str();
        if (kind == "ControlDatapool") {
            if (std::lround(number(ctx, i, "control", 0)) == 1) {
                // Field Name mode: the DataStructure of the container (also without one), type column empty [V].
                out.push_back(plain(id, h + "*FUNCTION*DataStructure*FieldName", "::::" + desc));
                return;
            }
            static const char *const types[] = {"", "float", "image", "geom", "material"};
            const long t = std::clamp(std::lround(number(ctx, i, "action", 0)), 0l, 4l);
            const std::string range = t == 1 ? fmtG(number(ctx, i, "number_min", -25)) + ":" + fmtG(number(ctx, i, "number_max", 25)) : ":";
            out.push_back(pluginParam(id, h, cls, "input", std::string(types[t]) + ":" + range + "::" + desc, i));
        } else if (kind == "ControlDataAction") {
            out.push_back(pluginParam(id, h, cls, "input", "text::::" + desc, i));
        } else if (kind == "ControlMultiHop") {
            // No HopsManager: no LIST line; ON GET answers "", ON SET changes nothing, no error [V].
            Field f = plain(id, h + "*FUNCTION*ControlMultiHop*XML", "::::" + desc);
            f.kind = Field::Kind::Silent;
            f.unlisted = true;
            out.push_back(f);
        } else { // ControlDPObject, ControlAction, ControlActionTable, ControlPayload
            out.push_back(pluginParam(id, h, cls, "input", "::::" + desc, i));
        }
    }

    // The B4n fields (PB4N§13, §14).
    static void addB4n(obc::Context &ctx, OBCNode n, OBCInstance i, const std::string &kind, const std::string &id, const std::string &desc,
                       std::vector<Field> &out)
    {
        const std::string h = handleOf(ctx, n);
        if (kind == "ControlChart") {
            namespace ct = obc::charttable;
            const ct::Table t = ct::read(ctx, n);
            Field f;
            f.id = id;
            f.kind = Field::Kind::Chart;
            f.instance = i;
            f.node = n;
            f.type = "list";
            f.desc = desc;
            f.location = f.setTarget = f.getTarget = h;
            std::string x = "<?xml version=\"1.0\"?><field name=\"" + xmlAttribute(id) + "\" type=\"list\" description=\"" + xmlAttribute(desc) + "\">";
            if (t.kind == ct::Kind::None) {
                x += "<schema/>";
            } else {
                if (flag(ctx, i, "mutable_count")) {
                    const long lo = flag(ctx, i, "custom_min_count") ? std::lround(number(ctx, i, "min_count", 0)) : 0;
                    const long hi = flag(ctx, i, "custom_max_count") ? std::lround(number(ctx, i, "max_count", 65536)) : t.maxCount;
                    x += "<mincount>" + std::to_string(lo) + "</mincount><maxcount>" + std::to_string(hi) + "</maxcount>";
                } else {
                    const long c = flag(ctx, i, "custom_exposed_count") ? std::lround(number(ctx, i, "exposed_count", 0)) : long(t.rows.size());
                    x += "<count>" + std::to_string(c) + "</count>";
                }
                if (t.columns.empty()) {
                    x += "<schema/>";
                } else {
                    x += "<schema>";
                    for (const std::string &c : t.columns)
                        x += "<field name=\"" + xmlAttribute(c) + "\" type=\"float\"/>";
                    x += "</schema>";
                }
            }
            f.line = id + ":" + h + ":" + x + "</field>::::" + desc + ":";
            out.push_back(f);
            return;
        }
        const bool bars = kind == "ControlBars";
        const char *target = bars ? "BarValues" : "PieValues";
        const long from = std::lround(number(ctx, i, "start_field", 0)), to = std::lround(number(ctx, i, "end_field", 10));
        for (long k = from; k <= to; ++k) {
            char fid[16];
            std::snprintf(fid, sizeof fid, "%02ld", k);
            const std::string param = bars ? "Bar_Value__" + std::to_string(k - from + 1) : "value" + std::to_string(k - from);
            out.push_back(plain(fid, h + "*FUNCTION*" + target + "*" + param, "float:0:::" + desc + "-" + std::to_string(k - from + 1)));
        }
        if (!flag(ctx, i, bars ? "expose_bars_max" : "expose_pie_max"))
            return;
        out.push_back(plain(id + ".max", h + "*FUNCTION*" + target + "*BarMax", std::string("float:0:::") + (bars ? "Bars" : "Pie") + " Max/Total value"));
        if (!bars) { // the stray line: listed, not addressable [V]
            Field f;
            f.id = "max";
            f.line = "max::::::Pie Max/Total value:";
            f.dead = true;
            out.push_back(f);
        }
    }

    // ControlChart's table GET (PB4N§14): `<entry>` with one element per shown row, `%.8f` cells.
    static std::string chartValue(obc::Context &ctx, const Field &f)
    {
        namespace ct = obc::charttable;
        const ct::Table t = ct::read(ctx, f.node);
        size_t shown = t.rows.size();
        if (flag(ctx, f.instance, "custom_exposed_count"))
            shown = size_t(std::max(0l, std::lround(number(ctx, f.instance, "exposed_count", 0))));
        if (t.columns.empty() || t.shm || shown == 0)
            return "<?xml version=\"1.0\"?><entry/>";
        std::string x = "<?xml version=\"1.0\"?><entry>";
        for (size_t r = 0; r < shown; ++r) {
            x += "<element description=\"\"><entry name=\"data\">";
            for (size_t c = 0; c < t.columns.size(); ++c) {
                const double v = r < t.rows.size() && c < t.rows[r].size() ? t.rows[r][c] : 0.0;
                x += "<entry name=\"" + xmlAttribute(t.columns[c]) + "\">" + fmt8(v) + "</entry>";
            }
            x += "</entry></element>";
        }
        return x + "</entry>";
    }

    // ControlChart's table SET (PB4N§14 [I] beyond the measured `<entry/>` / `<entry><element/></entry>`):
    // the rows' cells into the target's parameters; not XML: nothing.
    static void setChart(obc::Context &ctx, const Field &f, const std::string &value)
    {
        namespace ct = obc::charttable;
        XmlNode root;
        if (!XmlReader(value).document(&root) || root.name != "entry")
            return;
        const ct::Table t = ct::read(ctx, f.node);
        if (t.kind == ct::Kind::None || t.shm)
            return;
        std::vector<std::vector<double>> rows;
        for (const XmlNode &e : root.children) {
            if (e.name != "element")
                continue;
            std::vector<double> row(t.columns.size(), 1.0); // a missing cell [V one case, I]
            for (const XmlNode &data : e.children)
                if (data.name == "entry" && data.attribute("name") == "data")
                    for (const XmlNode &cell : data.children)
                        for (size_t c = 0; c < t.columns.size(); ++c)
                            if (cell.name == "entry" && cell.attribute("name") == t.columns[c]) {
                                std::vector<double> v;
                                row[c] = numbers(trim(cell.text), &v) && !v.empty() ? v[0] : 0.0;
                            }
            rows.push_back(std::move(row));
        }
        const std::string h = handleOf(ctx, f.node);
        if (t.kind == ct::Kind::BarValues || t.kind == ct::Kind::PieValues) {
            const bool bars = t.kind == ct::Kind::BarValues;
            for (size_t r = 0; r < rows.size() && r < size_t(t.maxCount); ++r)
                executeCommand(ctx, h + "*FUNCTION*" + (bars ? "BarValues*Bar_Value__" + std::to_string(r + 1) : "PieValues*value" + std::to_string(r)) + " SET "
                                        + fmt8(rows[r][0]));
        } else if (t.kind == ct::Kind::Graph) {
            for (size_t r = 0; r < rows.size() && r < 50; ++r) {
                executeCommand(ctx, h + "*GEOM*X" + std::to_string(r) + " SET " + fmt8(rows[r][0]));
                executeCommand(ctx, h + "*GEOM*Y" + std::to_string(r) + " SET " + fmt8(rows[r][1]));
            }
        } else {
            for (size_t c = 0; c < t.params.size(); ++c) {
                std::string joined;
                for (size_t r = 0; r < rows.size(); ++r)
                    joined += (r ? "," : "") + fmt8(rows[r][c]);
                executeCommand(ctx, h + "*GEOM*" + t.params[c] + " SET " + joined);
            }
        }
        executeCommand(ctx, h + "*FUNCTION*ControlChart*refresh INVOKE");
    }

    // The fields of the Control plugins on n.
    void addNode(obc::Context &ctx, OBCNode n, std::vector<Field> &out) const
    {
        static const char *const classes[] = {"ControlText",          "ControlParameter",   "ControlKeyframe",  "ControlImage",    "ControlGeom",
                                              "ControlNum",           "ControlCondition",   "ControlContainer", "ControlList",     "ControlHideOnEmpty",
                                              "ControlHideInRange",   "ControlOmo",         "ControlMaterial",  "ControlScaling",  "ControlSoftclip",
                                              "ControlStoppoint",     "ControlClock",       "ControlSignContainer", "ControlDatapool", "ControlDPObject",
                                              "ControlAction",        "ControlActionTable", "ControlDataAction", "ControlMultiHop", "ControlPayload",
                                              "ControlBars",          "ControlPie",         "ControlChart"};
        const std::string h = handleOf(ctx, n);
        for (const char *cls : classes) {
            const OBCInstance i = ctx.functionInstance(n, cls);
            if (!i.h)
                continue;
            const std::string current = trim(text(ctx, i, "field_id"));
            std::string desc = text(ctx, i, "description");
            if (desc.empty())
                desc = std::string(ctx.name(n));
            // A plugin renamed without re-registering (PC3§10): its lines keep the registered id.
            std::string registered;
            const bool stale = executeCommand(ctx, h + "*FUNCTION*" + cls + "*field_id GET_REGISTERED", &registered) && !isError(registered)
                            && registered != current;
            const std::string id = stale ? registered : current;
            const std::string kind = cls;
            const size_t first = out.size();
            if (kind == "ControlText") {
                addText(ctx, n, i, id, desc, out);
            } else if (kind == "ControlParameter") {
                static const char *const types[] = {"text", "integer", "float", "image", "geom", "material"};
                const long t = std::clamp(std::lround(number(ctx, i, "type", 2)), 0l, 5l);
                const std::string range = flag(ctx, i, "normalize") ? fmtG(number(ctx, i, "input_min", 0)) + ":" + fmtG(number(ctx, i, "input_max", 100)) : ":";
                out.push_back(pluginParam(id, h, cls, "input", std::string(types[t]) + ":" + range + "::" + desc, i));
            } else if (kind == "ControlKeyframe") {
                std::string key = trim(text(ctx, i, "keyframe"));
                if (key.empty())
                    key = "noname";
                const std::string range = fmtG(number(ctx, i, "input_min", 0)) + ":" + fmtG(number(ctx, i, "input_max", 100));
                out.push_back(pluginParam(id + "." + key, h, cls, "input", "float:" + range + "::" + desc, i));
                if (flag(ctx, i, "expose_time"))
                    out.push_back(pluginParam(id + "." + key + "_time", h, cls, "key_time", "float:0:100000::" + desc, i));
            } else if (kind == "ControlImage") {
                const std::string where = ":location=" + indexPath(ctx, n);
                out.push_back(pluginParam(id, h, cls, "input", std::string(flag(ctx, i, "expose_as_text") ? "text" : "image") + "::::" + desc + where, i));
                if (flag(ctx, i, "expose_image_pos"))
                    out.push_back(pluginParam(id + ".image_position", h, cls, "input_texture_position",
                                              "duplet:-1000.0 -1000.0:1000.0 1000.0::" + desc + " (Texture Position)", i));
                if (flag(ctx, i, "expose_image_scaling"))
                    out.push_back(pluginParam(id + ".image_scaling", h, cls, "input_texture_scaling",
                                              "duplet:0.0 0.0:1000.0 1000.0::" + desc + " (Texture Scaling)", i));
            } else if (kind == "ControlGeom") {
                out.push_back(pluginParam(id, h, cls, "input", "geom::::" + desc + ":location=" + indexPath(ctx, n), i));
            } else if (kind == "ControlNum") { // PC2§1.2
                out.push_back(pluginParam(id, h, cls, "input",
                                          "double:" + fmt9(number(ctx, i, "input_min", 0)) + ":" + fmt9(number(ctx, i, "input_max", 100)) + "::" + desc, i));
            } else if (kind == "ControlCondition") { // PC2§3.2
                Field f = pluginParam(id, h, cls, "input", std::string(std::lround(number(ctx, i, "format", 1)) == 1 ? "text" : "float") + "::::" + desc, i);
                f.condition = i;
                out.push_back(f);
            } else if (kind == "ControlContainer") {
                addContainer(ctx, n, i, id, out);
            } else if (kind == "ControlList") {
                addList(ctx, n, i, id, desc, out);
            } else if (kind == "ControlBars" || kind == "ControlPie" || kind == "ControlChart") {
                addB4n(ctx, n, i, kind, id, desc, out);
            } else if (kind.compare(0, 9, "ControlDa") == 0 || kind == "ControlDPObject" || kind.compare(0, 13, "ControlAction") == 0
                       || kind == "ControlMultiHop" || kind == "ControlPayload") {
                addC4(ctx, n, i, kind, id, desc, out);
            } else {
                addC3(ctx, n, i, kind, id, desc, out);
            }
            for (size_t k = first; k < out.size(); ++k)
                columns(out[k]);
            if (stale) {
                Field f;
                f.id = current;
                f.line = current + "::::::" + desc + ":";
                f.dead = true;
                out.push_back(f);
            }
        }
    }

    // The LIST columns of a line (`id:location:type:min:max:maxchar:description[:aux]`).
    static void columns(Field &f)
    {
        if (f.kind == Field::Kind::List || f.kind == Field::Kind::Chart)
            return;
        const std::string head = f.id + ":" + f.location + ":";
        const std::vector<std::string> c = split(f.line.compare(0, head.size(), head) == 0 ? f.line.substr(head.size()) : f.line, ":");
        auto at = [&](size_t k) { return k < c.size() ? c[k] : std::string(); };
        f.type = at(0);
        f.min = at(1);
        f.max = at(2);
        f.maxchar = at(3);
        f.desc = at(4);
    }

    // n's subtree below it; a nested ControlObject keeps its own (PCT§1).
    void collect(obc::Context &ctx, OBCNode n, std::vector<Field> &out) const
    {
        const uint32_t k = ctx.childCount(n);
        for (uint32_t c = 0; c < k; ++c) {
            const OBCNode child = ctx.child(n, c);
            if (ctx.functionInstance(child, Name).h)
                continue;
            addNode(ctx, child, out);
            collect(ctx, child, out);
        }
    }

    // The fields of the ControlObject on root (this one, or a ControlList row's).
    std::vector<Field> fields(obc::Context &ctx, OBCNode root) const
    {
        std::vector<Field> out;
        const bool own = root.h == ctx.self().h;
        const OBCInstance co = own ? OBCInstance{0} : ctx.functionInstance(root, Name);
        if (own ? ctx.params().b(P_remap) : flag(ctx, co, "remap"))
            return out; // the map syntax is unknown: no field answers (PCT§2.2, PCT-Q2)
        addNode(ctx, root, out);
        collect(ctx, root, out);
        const std::string entries = own ? std::string(ctx.params().str(P_entries)) : text(ctx, co, "entries");
        for (const std::string &raw : split(entries, "\n")) {
            const std::string l = trim(raw);
            if (l.empty() || l[0] == '#')
                continue;
            const size_t a = l.find(':');
            const size_t b = a == std::string::npos ? std::string::npos : l.find(':', a + 1);
            Field f;
            f.id = l.substr(0, a);
            f.location = f.setTarget = f.getTarget = a == std::string::npos ? std::string() : l.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
            f.line = l;
            columns(f);
            out.push_back(f);
        }
        return out;
    }
    std::vector<Field> fields(obc::Context &ctx) const { return fields(ctx, ctx.self()); }

    // LIST order: byte-wise by id, one field per id (the first registered, PCT§2.2).
    static std::vector<Field> listed(std::vector<Field> all)
    {
        all.erase(std::remove_if(all.begin(), all.end(), [](const Field &f) { return f.unlisted; }), all.end());
        std::stable_sort(all.begin(), all.end(), [](const Field &a, const Field &b) { return a.id < b.id; });
        all.erase(std::unique(all.begin(), all.end(), [](const Field &a, const Field &b) { return a.id == b.id; }), all.end());
        return all;
    }

    // ON <id> SET <value>: the field's target SET with the value verbatim.
    void set(obc::Context &ctx, const Field &f, const std::string &value, std::string *result, std::string *error) const
    {
        switch (f.kind) {
        case Field::Kind::Triplet: {
            std::vector<double> n;
            if (numbers(value, &n) && n.size() >= 3) // `1`, `1 2`, `abc` are ignored, no clamping [V]
                executeCommand(ctx, f.setTarget + " SET " + value);
            return;
        }
        case Field::Kind::Active: {
            // The engine's ACTIVE words; anything else (also "") keeps the value [V, I for ""].
            const char *on = value == "0" || value == "false" ? "0" : (value == "1" || value == "true" ? "1" : nullptr);
            if (on)
                executeCommand(ctx, f.setTarget + " SET " + on);
            return;
        }
        case Field::Kind::Geom: {
            std::string reply;
            if (executeCommand(ctx, f.setTarget + (value.empty() ? " SET" : " SET " + value), &reply))
                *result = reply; // the engine's answer, also an error [V]
            return;
        }
        case Field::Kind::List:
            setList(ctx, f, value);
            return;
        case Field::Kind::Chart:
            setChart(ctx, f, value);
            return;
        case Field::Kind::Silent:
            return;
        case Field::Kind::Omo:
            // Only a plain decimal integer is written (`-1`, `+2`, `2.7`, `1e1`, `5x`, "" leave
            // vis_con) and it is not clamped to omo_min / omo_max (PC3§7.1 [V]).
            if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
                return;
            break;
        case Field::Kind::Plain:
        case Field::Kind::Fixed8:
        case Field::Kind::SoftClip:
        case Field::Kind::Material:
            break;
        }
        std::string reply;
        const std::string &target = value.empty() && !f.emptyTarget.empty() ? f.emptyTarget : f.setTarget;
        if (executeCommand(ctx, target + " SET " + value, &reply)) {
            if (f.pluginInput && error->empty() && isError(reply))
                *error = errorReason(reply);
            return;
        }
        if (!f.instance.h)
            return;
        const std::string param = f.setTarget.substr(f.setTarget.rfind('*') + 1);
        const int32_t k = indexOf(ctx, f.instance, param.c_str());
        if (k >= 0)
            ctx.setParamTextOf(f.instance, uint32_t(k), value);
    }

    std::string get(obc::Context &ctx, const Field &f) const
    {
        std::string v;
        switch (f.kind) {
        case Field::Kind::Triplet: {
            double t[3];
            return triplet(ctx, f.getTarget, t) ? fmtG(t[0]) + " " + fmtG(t[1]) + " " + fmtG(t[2]) : std::string();
        }
        case Field::Kind::Active:
            executeCommand(ctx, f.getTarget + " GET", &v);
            return trim(v) == "1" ? "true" : "false";
        case Field::Kind::Geom:
            executeCommand(ctx, f.getTarget + " GET", &v);
            return v;
        case Field::Kind::List:
            return listValue(ctx, f);
        case Field::Kind::Chart:
            return chartValue(ctx, f);
        case Field::Kind::Fixed8: {
            std::vector<double> n;
            return executeCommand(ctx, f.getTarget + " GET", &v) && numbers(v, &n) && n.size() == 1 ? fmt8(n[0]) : v;
        }
        case Field::Kind::Omo:
            executeCommand(ctx, f.getTarget + " GET", &v);
            return isError(v) ? std::string("0") : v; // no Omo: 0 [V]
        case Field::Kind::SoftClip:
            executeCommand(ctx, f.getTarget + " GET", &v);
            if (isError(v)) // no SoftClip: the engine's text for an uninitialised location [V]
                return "ERROR <" + f.getTarget + " GET > : Property ... has not been intialized, or it is invalid location";
            return v;
        case Field::Kind::Material:
            return materialValue(ctx, f);
        case Field::Kind::Silent:
            return {};
        case Field::Kind::Plain:
            break;
        }
        if (!executeCommand(ctx, f.getTarget + " GET", &v)) {
            if (f.instance.h && !f.param.empty())
                v = text(ctx, f.instance, f.param.c_str());
            else if (f.node.h)
                v = std::string(ctx.text(f.node));
        }
        return f.wrap ? XslFo + v + "]]></fo:wrapper>" : v;
    }

    // ControlMaterial's ON GET (PC3§5 [V]): the parameter, not the container; "" stays, `MATERIAL*…`
    // as is, otherwise `MATERIAL*` (V3) / `MATERIAL_DEFINITION*` (V4) before it; XML-escaped.
    static std::string materialValue(obc::Context &ctx, const Field &f)
    {
        std::string v;
        if (!executeCommand(ctx, f.getTarget + " GET", &v))
            v = text(ctx, f.instance, "material");
        if (v.empty())
            return v;
        const bool v4 = (ctx.renderEngine() & OBC_ENGINE_V4) != 0;
        if (v.compare(0, 9, "MATERIAL*") != 0 && !(v4 && v.compare(0, 20, "MATERIAL_DEFINITION*") == 0))
            v = (v4 ? "MATERIAL_DEFINITION*" : "MATERIAL*") + v;
        return xmlText(v);
    }

    // The table GET (PC2§2.4): the first exposed_count rows, each with its own fields.
    std::string listValue(obc::Context &ctx, const Field &f) const
    {
        const std::vector<OBCNode> rows = rowsOf(ctx, f.node);
        const size_t shown = std::min(rows.size(), size_t(std::max(0l, std::lround(number(ctx, f.instance, "exposed_count", 0)))));
        std::string x = "<?xml version=\"1.0\"?><entry>";
        for (size_t r = 0; r < shown; ++r) {
            x += "<element description=\"\"><entry name=\"data\">";
            for (const Field &c : listed(fields(ctx, rows[r])))
                x += "<entry name=\"" + xmlAttribute(c.id) + "\">" + xmlText(get(ctx, c)) + "</entry>";
            x += "</entry></element>";
        }
        return x + "</entry>";
    }

    // The table SET (PC2§2.4): n = the <element> children of a root <entry>, clamped to the
    // stored min_count … max_count (and the rows); the first n rows shown; cell data per element
    // [I]. Not XML (also ""): nothing changes; mutable_count 0 keeps the row count.
    void setList(obc::Context &ctx, const Field &f, const std::string &value) const
    {
        XmlNode root;
        if (!XmlReader(value).document(&root))
            return;
        const std::vector<OBCNode> rows = rowsOf(ctx, f.node);
        std::vector<const XmlNode *> elements;
        if (root.name == "entry")
            for (const XmlNode &c : root.children)
                if (c.name == "element")
                    elements.push_back(&c);
        if (flag(ctx, f.instance, "mutable_count")) {
            long n = long(elements.size());
            n = std::max(n, std::lround(number(ctx, f.instance, "min_count", 0)));
            n = std::min(n, std::lround(number(ctx, f.instance, "max_count", 65536)));
            n = std::clamp(n, 0l, long(rows.size()));
            for (size_t r = 0; r < rows.size(); ++r)
                executeCommand(ctx, handleOf(ctx, rows[r]) + "*ACTIVE SET " + (long(r) < n ? "1" : "0"));
            executeCommand(ctx, handleOf(ctx, f.node) + "*FUNCTION*ControlList*exposed_count SET " + std::to_string(n));
        }
        for (size_t r = 0; r < elements.size() && r < rows.size(); ++r) {
            const std::vector<Field> cells = fields(ctx, rows[r]);
            for (const XmlNode &data : elements[r]->children) {
                if (data.name != "entry" || data.attribute("name") != "data")
                    continue;
                for (const XmlNode &cell : data.children) {
                    if (cell.name != "entry")
                        continue;
                    const std::string id = cell.attribute("name");
                    std::string result, error;
                    for (const Field &c : cells)
                        if (c.id == id && !id.empty())
                            set(ctx, c, cell.text, &result, &error);
                }
            }
        }
    }

    // A ControlCondition set through ON with ControlObject Command actions (PC2§3.4): each command
    // runs in this interpreter, its answer replacing the request's; nested runs stop at 8 [I].
    void conditionActions(obc::Context &ctx, const Field &f, std::string *result, std::string *error)
    {
        const OBCInstance i = f.condition;
        if (std::lround(number(ctx, i, "action_method", 0)) != 1 || m_depth >= 8)
            return;
        namespace cc = obc::plugins::ControlCondition;
        const cc::Outcome o = cc::evaluate(std::lround(number(ctx, i, "format", 1)), std::lround(number(ctx, i, "condition", 4)), text(ctx, i, "input"),
                                           text(ctx, i, "arguments"), flag(ctx, i, "use_else_action"));
        if (o == cc::Outcome::None)
            return;
        ++m_depth;
        for (const std::string &c : cc::commands(text(ctx, i, o == cc::Outcome::Action ? "action" : "else_action"))) {
            result->clear();
            error->clear();
            run(ctx, c, result, error);
        }
        --m_depth;
    }

    void run(obc::Context &ctx, const std::string &in, std::string *result, std::string *error)
    {
        size_t at = in.find_first_not_of(' ');
        if (at == std::string::npos)
            return;
        const size_t wordEnd = std::min(in.find(' ', at), in.size());
        const std::string verb0 = in.substr(at, wordEnd - at);
        if (verb0 == "LIST") {
            std::string out;
            for (const Field &f : listed(fields(ctx))) {
                if (!out.empty())
                    out += '\n';
                out += f.line;
            }
            *result = out;
            return;
        }
        if (verb0 != "ON")
            return; // every other request answers "" (PCT§2.2)
        // ON <id> <verb> <args>: the value is everything after "SET " verbatim.
        at = wordEnd < in.size() ? wordEnd + 1 : in.size();
        const size_t idEnd = std::min(in.find(' ', at), in.size());
        const std::string id = in.substr(at, idEnd - at);
        const std::string rest = idEnd < in.size() ? in.substr(idEnd + 1) : std::string();
        const size_t verbEnd = std::min(rest.find(' '), rest.size());
        const std::string verb = rest.substr(0, verbEnd);
        const std::string args = verbEnd < rest.size() ? rest.substr(verbEnd + 1) : std::string();
        std::vector<Field> all = fields(ctx);
        std::vector<const Field *> hits;
        for (const Field &f : all)
            if (f.id == id && !id.empty() && !f.dead)
                hits.push_back(&f);
        if (hits.empty()) {
            *error = "ControlObject error. Invoking command on invalid field id.  No plugin with field id: '" + id
                   + "' registered with ControlObject. Command: 'ON " + id + " " + rest + "'";
            return;
        }
        if (verb == "SET") {
            for (const Field *f : hits) // duplicate ids: every field is set (PCT§2.2)
                set(ctx, *f, args, result, error);
            for (const Field *f : hits)
                if (f->condition.h)
                    conditionActions(ctx, *f, result, error);
            return;
        }
        const Field &f = *hits.front();
        if (verb == "GET") {
            *result = get(ctx, f);
            return;
        }
        if (verb.empty()) {
            *result = "ERROR <" + f.location + " > : invalid command " + f.location;
            return;
        }
        // Any other verb: forwarded to the location, its answer in `result` [V].
        const std::string command = f.location + " " + rest;
        if (!executeCommand(ctx, command, result))
            *result = "ERROR <" + command + " > : invalid command " + verb;
    }

    bool m_loaded = false;
    bool m_running = false;
    bool m_restoring = false; // `in` written back after nested requests
    bool m_hasNested = false;
    std::pair<std::string, std::string> m_nested; // result / error of the last nested request
    int m_depth = 0; // nested ControlObject Command actions (PC2§3.4, PC4C§4)
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlobject", OBC_VERSION(1, 0, 0), "ControlObject (the template field table and its command interface)", ControlObject)
