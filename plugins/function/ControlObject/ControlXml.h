// A minimal XML reader and the escaping of the Control plugins (ControlObject's table SET, PC2§2.4;
// ControlPayload, PC4C§8): elements, attributes, text, CDATA, comments; not a validating parser.
#pragma once

#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace obc::controlxml {

// A minimal XML element tree: enough for the table SET (PC2§2.4).
struct XmlNode {
    std::string name, text;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<XmlNode> children;
    std::string attribute(const std::string &n) const
    {
        for (const auto &a : attributes)
            if (a.first == n)
                return a.second;
        return {};
    }
};

class XmlReader
{
public:
    explicit XmlReader(std::string_view s)
        : m_s(s)
    {
    }
    // The document's root element; false for anything that is not well formed.
    bool document(XmlNode *root)
    {
        skipMisc();
        if (!element(root))
            return false;
        skipMisc();
        return m_at == m_s.size();
    }

private:
    bool starts(std::string_view w) const { return m_s.substr(m_at, w.size()) == w; }
    void spaces()
    {
        while (m_at < m_s.size() && (m_s[m_at] == ' ' || m_s[m_at] == '\t' || m_s[m_at] == '\n' || m_s[m_at] == '\r'))
            ++m_at;
    }
    bool skipTo(std::string_view end)
    {
        const size_t e = m_s.find(end, m_at);
        if (e == std::string_view::npos)
            return false;
        m_at = e + end.size();
        return true;
    }
    void skipMisc()
    {
        for (;;) {
            spaces();
            if (starts("<?")) {
                if (!skipTo("?>"))
                    return;
            } else if (starts("<!--")) {
                if (!skipTo("-->"))
                    return;
            } else {
                return;
            }
        }
    }
    std::string name()
    {
        const size_t from = m_at;
        while (m_at < m_s.size() && m_s[m_at] != ' ' && m_s[m_at] != '>' && m_s[m_at] != '/' && m_s[m_at] != '=' && m_s[m_at] != '<'
               && m_s[m_at] != '\t' && m_s[m_at] != '\n' && m_s[m_at] != '\r')
            ++m_at;
        return std::string(m_s.substr(from, m_at - from));
    }
    static std::string unescape(std::string_view t)
    {
        std::string out;
        for (size_t k = 0; k < t.size(); ++k) {
            if (t[k] != '&') {
                out += t[k];
                continue;
            }
            const size_t e = t.find(';', k);
            if (e == std::string_view::npos) {
                out += t[k];
                continue;
            }
            const std::string_view ent = t.substr(k + 1, e - k - 1);
            if (ent == "lt")
                out += '<';
            else if (ent == "gt")
                out += '>';
            else if (ent == "amp")
                out += '&';
            else if (ent == "quot")
                out += '"';
            else if (ent == "apos")
                out += '\'';
            else if (!ent.empty() && ent[0] == '#') {
                const long c = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? std::strtol(std::string(ent.substr(2)).c_str(), nullptr, 16)
                                                                                 : std::strtol(std::string(ent.substr(1)).c_str(), nullptr, 10);
                if (c < 0x80) {
                    out += char(c);
                } else if (c < 0x800) {
                    out += char(0xC0 | (c >> 6));
                    out += char(0x80 | (c & 0x3F));
                } else if (c < 0x10000) {
                    out += char(0xE0 | (c >> 12));
                    out += char(0x80 | ((c >> 6) & 0x3F));
                    out += char(0x80 | (c & 0x3F));
                } else {
                    out += char(0xF0 | (c >> 18));
                    out += char(0x80 | ((c >> 12) & 0x3F));
                    out += char(0x80 | ((c >> 6) & 0x3F));
                    out += char(0x80 | (c & 0x3F));
                }
            } else {
                out += std::string(t.substr(k, e - k + 1));
            }
            k = e;
        }
        return out;
    }
    bool element(XmlNode *n)
    {
        if (!starts("<") || starts("</"))
            return false;
        ++m_at;
        n->name = name();
        if (n->name.empty())
            return false;
        for (;;) {
            spaces();
            if (starts("/>")) {
                m_at += 2;
                return true;
            }
            if (starts(">")) {
                ++m_at;
                break;
            }
            std::string a = name();
            spaces();
            if (a.empty() || !starts("="))
                return false;
            ++m_at;
            spaces();
            if (m_at >= m_s.size() || (m_s[m_at] != '"' && m_s[m_at] != '\''))
                return false;
            const char q = m_s[m_at++];
            const size_t e = m_s.find(q, m_at);
            if (e == std::string_view::npos)
                return false;
            n->attributes.emplace_back(a, unescape(m_s.substr(m_at, e - m_at)));
            m_at = e + 1;
        }
        for (;;) {
            if (m_at >= m_s.size())
                return false;
            if (starts("</")) {
                m_at += 2;
                if (name() != n->name)
                    return false;
                spaces();
                if (!starts(">"))
                    return false;
                ++m_at;
                return true;
            }
            if (starts("<![CDATA[")) {
                m_at += 9;
                const size_t e = m_s.find("]]>", m_at);
                if (e == std::string_view::npos)
                    return false;
                n->text += std::string(m_s.substr(m_at, e - m_at));
                m_at = e + 3;
            } else if (starts("<!--")) {
                if (!skipTo("-->"))
                    return false;
            } else if (starts("<")) {
                XmlNode child;
                if (!element(&child))
                    return false;
                n->children.push_back(std::move(child));
            } else {
                const size_t e = std::min(m_s.find('<', m_at), m_s.size());
                n->text += unescape(m_s.substr(m_at, e - m_at));
                m_at = e;
            }
        }
    }

    std::string_view m_s;
    size_t m_at = 0;
};

// XML escaping: element text (& < >, as the engine's table GET, PC2§2.4) and attribute values.
inline std::string xmlText(std::string_view s)
{
    std::string out;
    for (char c : s) {
        if (c == '&')
            out += "&amp;";
        else if (c == '<')
            out += "&lt;";
        else if (c == '>')
            out += "&gt;";
        else
            out += c;
    }
    return out;
}
inline std::string xmlAttribute(std::string_view s)
{
    std::string out = xmlText(s);
    for (size_t at = out.find('"'); at != std::string::npos; at = out.find('"', at + 6))
        out.replace(at, 1, "&quot;");
    return out;
}

} // namespace obc::controlxml
