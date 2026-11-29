// The ControlText template field (specs/plugins/control.md PCT§3.1): the text of its own
// container's text geometry. V4 text: `utf8_input` is the value (ControlObject `ON id SET v`
// writes it), a direct `input` SET re-applies the current `utf8_input`. Classic (V3) text:
// `input` is the value (plain, or the character content of the formatted form), `utf8_input`
// is ignored. ASCII upper_case and the maxchar cut apply before the value is stored and
// written [V]. Writes go through the owning interpreter (GEOM*UTF8_TEXT / GEOM*TEXT SET),
// in a draw-only host through SCEN.set_text.
#include "ControlTextParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::ControlText;

namespace {

void replaceAll(std::string &s, std::string_view what, std::string_view with)
{
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + with.size()))
        s.replace(at, what.size(), with);
}

// The character content of the classic formatted form ("<…>text<…>"), "" otherwise.
std::string classicText(std::string_view in)
{
    const std::string t = trim(in);
    if (t.empty() || t[0] != '<')
        return {};
    std::string out;
    bool tag = false;
    for (size_t k = 0; k < t.size(); ++k) {
        const char c = t[k];
        if (!tag && t.compare(k, 9, "<![CDATA[") == 0) {
            const size_t end = t.find("]]>", k + 9);
            std::string cdata = t.substr(k + 9, end == std::string::npos ? std::string::npos : end - k - 9);
            replaceAll(cdata, "&", "&amp;"); // literal: survives the entity pass below
            replaceAll(cdata, "<", "&lt;");
            out += cdata;
            if (end == std::string::npos)
                break;
            k = end + 2;
        } else if (c == '<') {
            tag = true;
        } else if (c == '>') {
            tag = false;
        } else if (!tag) {
            out += c;
        }
    }
    replaceAll(out, "&lt;", "<");
    replaceAll(out, "&gt;", ">");
    replaceAll(out, "&quot;", "\"");
    replaceAll(out, "&amp;", "&");
    return out;
}

class ControlText
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlText.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlText::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || m_writing || (index != P_utf8_input && index != P_input))
            return;
        const OBCNode n = ctx.self();
        const OBCGeometryInfo g = ctx.geometryInfo(n);
        const bool v4 = g.source == OBC_GEOMETRY_V4_TEXT || (g.source != OBC_GEOMETRY_CLASSIC_TEXT && (ctx.renderEngine() & OBC_ENGINE_V4));
        if (!v4 && index == P_utf8_input)
            return; // classic text: utf8_input is ignored [V]
        const uint32_t value = v4 ? P_utf8_input : P_input;
        const std::string raw(ctx.params().str(value));
        std::string text = prepared(ctx, raw);
        if (text != raw) {
            m_writing = true; // stored as applied (PCT§3.1)
            ctx.setParamText(value, text);
            m_writing = false;
        }
        if (!v4 && !text.empty() && text[0] == '<')
            text = classicText(text);
        if (!n.h)
            return;
        const std::string command = handleOf(ctx, n) + (v4 ? "*GEOM*UTF8_TEXT SET " : "*GEOM*TEXT SET ") + text;
        if (!executeCommand(ctx, command) && ctx.hasText(n))
            ctx.setText(n, text);
    }

private:
    static std::string prepared(obc::Context &ctx, std::string text)
    {
        const obc::Params p = ctx.params();
        if (p.b(P_upper_case))
            text = convertCase(text, 2); // ASCII only [V]
        if (p.i(P_maxchar) >= 0)
            text = utf8Slice(text, 0, size_t(p.i(P_maxchar)));
        return text;
    }
    bool m_loaded = false;
    bool m_writing = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controltext", OBC_VERSION(1, 0, 0), "ControlText (a template field for a text)", ControlText)
