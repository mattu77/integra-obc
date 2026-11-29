// The 2DLine geometry plugin (specs/plugins/b4b.md PB4B§15): polylines typed as
// `PointValues` "x y: x y: …" (colon-separated pairs; any other format builds nothing [V]).
// A line is only read after `newLine INVOKE`; `PointValues` always holds the current line
// and the box / counts reflect only it [V]; earlier lines are kept in the hidden `data`
// (the stored type-17 blob of PB4B§16, kept here as text) and `clearAll` drops them all.
// Band [I from the boxes]: n points → one strip of 2·(n + 1) vertices, mitred corners,
// half-width Width/2, no end caps. `enableOutline` changes nothing measurable [V].
#include "2DLineParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::P2DLine;

namespace {

// Hidden state: the earlier lines, the current line (parsed) and whether a line is open.
constexpr uint32_t P_data = ParamCount, P_current = ParamCount + 1, P_open = ParamCount + 2;

const obc::ParamList &allParams()
{
    static const obc::ParamList list = [] {
        obc::ParamList l = params();
        l.append(obc::Param(OBC_PARAM_STRING, "data", "data").text("").maxLength(65000).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR));
        l.append(obc::Param(OBC_PARAM_STRING, "current", "current").text("").maxLength(25000).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NOT_STORED));
        l.append(obc::Param(OBC_PARAM_BOOL, "open", "open").range(0, 0, 1).flags(OBC_PF_HIDDEN | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_NOT_STORED));
        return l;
    }();
    return list;
}

bool parseLine(std::string_view s, std::vector<Pt> *out)
{
    out->clear();
    size_t start = 0;
    while (start <= s.size()) {
        size_t end = s.find(':', start);
        if (end == std::string_view::npos)
            end = s.size();
        const std::string_view tok = s.substr(start, end - start);
        // Exactly two numbers separated by blanks.
        std::vector<double> v;
        size_t i = 0;
        while (i < tok.size()) {
            while (i < tok.size() && (tok[i] == ' ' || tok[i] == '\t'))
                ++i;
            size_t j = i;
            while (j < tok.size() && tok[j] != ' ' && tok[j] != '\t')
                ++j;
            if (j > i) {
                double d = 0;
                if (!parseNumber(tok.substr(i, j - i), &d))
                    return false;
                v.push_back(d);
            }
            i = j;
        }
        if (!v.empty() || end < s.size()) {
            if (v.size() != 2)
                return false;
            out->push_back({v[0], v[1]});
        }
        if (end >= s.size())
            break;
        start = end + 1;
    }
    return out->size() >= 2;
}

std::string serialize(const std::vector<Pt> &pts)
{
    std::string s;
    for (size_t i = 0; i < pts.size(); ++i)
        s += (i ? ": " : "") + numberText(pts[i].x) + " " + numberText(pts[i].y);
    return s;
}

void band(const std::vector<Pt> &pts, double width, MeshOut &m)
{
    const size_t n = pts.size();
    if (n < 2 || width <= 0)
        return;
    const double hw = width / 2;
    std::vector<Pt> dir(n - 1), nrm(n - 1);
    for (size_t i = 0; i + 1 < n; ++i) {
        const double ex = pts[i + 1].x - pts[i].x, ey = pts[i + 1].y - pts[i].y, l = std::hypot(ex, ey);
        dir[i] = l > 0 ? Pt{ex / l, ey / l} : Pt{1, 0};
        nrm[i] = {-dir[i].y, dir[i].x};
    }
    double total = 0;
    for (size_t i = 0; i + 1 < n; ++i)
        total += std::hypot(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y);
    m.builder().reserve(uint32_t(2 * (n + 1)), 1);
    m.beginPrimitive(P::TriangleStrip);
    double run = 0;
    auto pair = [&](size_t i) {
        Pt o;
        if (i == 0)
            o = nrm[0];
        else if (i == n - 1)
            o = nrm[n - 2];
        else {
            // Mitre: the bisector of the two normals, lengthened by 1 / cos(θ/2).
            Pt b{nrm[i - 1].x + nrm[i].x, nrm[i - 1].y + nrm[i].y};
            const double l = std::hypot(b.x, b.y);
            if (l < 1e-9) {
                o = nrm[i];
            } else {
                b = {b.x / l, b.y / l};
                const double c = b.x * nrm[i].x + b.y * nrm[i].y;
                const double k = c > 0.1 ? 1 / c : 1;
                o = {b.x * k, b.y * k};
            }
        }
        const double u = total > 0 ? run / total : 0;
        m.add(vtx(pts[i].x + hw * o.x, pts[i].y + hw * o.y, 0, u, 1));
        m.add(vtx(pts[i].x - hw * o.x, pts[i].y - hw * o.y, 0, u, 0));
    };
    for (size_t i = 0; i < n; ++i) {
        if (i > 0)
            run += std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
        pair(i);
    }
    pair(n - 1); // the measured 2·(n + 1): the end pair once more
    m.endPrimitive();
}

} // namespace

class Line2D
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/2DLine.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return allParams(); }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index != P_PointValues || m_busy)
            return;
        const obc::Params p = ctx.params();
        if (!p.b(P_open))
            return; // stored, read only after newLine [V]
        std::vector<Pt> pts;
        const std::string cur = parseLine(p.str(P_PointValues), &pts) ? serialize(pts) : std::string();
        m_busy = true;
        ctx.setParamText(P_current, cur);
        m_busy = false;
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        const obc::Params p = ctx.params();
        m_busy = true;
        if (index == P_newLine) {
            const std::string_view cur = p.str(P_current);
            if (!cur.empty()) {
                std::string data(p.str(P_data));
                data += data.empty() ? std::string(cur) : "|" + std::string(cur);
                ctx.setParamText(P_data, data);
            }
            ctx.setParamText(P_current, "");
            ctx.setParam(P_open, 1);
        } else if (index == P_clearAll) {
            ctx.setParamText(P_data, "");
            ctx.setParamText(P_current, "");
            ctx.setParam(P_open, 0);
        }
        m_busy = false;
    }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        std::vector<Pt> pts;
        if (parseLine(params.str(P_current), &pts))
            band(pts, std::clamp(params.f(P_Width), 0.0, 500.0), m);
        m.finish();
        return OBC_OK;
    }

private:
    bool m_busy = false;
};

OBC_PLUGIN_MODULE("org.integra.obc.2dline", OBC_VERSION(1, 0, 0), "2D Line geometry (mitred band along typed points)", Line2D)
