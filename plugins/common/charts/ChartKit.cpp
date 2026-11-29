// The VisualDataTools chart kit (specs/plugins/b4m.md PB4M§3, §15).
#include "ChartKit.h"

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;

namespace obc::charts {

namespace {

std::string_view trimmed(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
        s.remove_suffix(1);
    return s;
}

OBCVertex vc(double x, double y, double z, double u, double v, Vec3d n, const Rgba *c)
{
    OBCVertex o = vtx(x, y, z, u, v, n);
    if (c) {
        o.r = (*c)[0];
        o.g = (*c)[1];
        o.b = (*c)[2];
        o.a = (*c)[3];
    }
    return o;
}

// One quad as a strip: a, b, d, c (a b along the bottom, d c along the top).
void quad(MeshOut &m, const Vec3d &a, const Vec3d &b, const Vec3d &c, const Vec3d &d, Vec3d n, const Rgba *col)
{
    m.beginPrimitive(P::TriangleStrip);
    m.add(vc(a.x, a.y, a.z, 0, 0, n, col));
    m.add(vc(b.x, b.y, b.z, 1, 0, n, col));
    m.add(vc(d.x, d.y, d.z, 0, 1, n, col));
    m.add(vc(c.x, c.y, c.z, 1, 1, n, col));
    m.endPrimitive();
}

} // namespace

std::vector<double> parseData(std::string_view text, std::string_view delim, bool custom, std::string_view decimal)
{
    std::vector<double> out;
    if (delim.empty())
        delim = ",";
    bool any = false;
    size_t at = 0;
    while (true) {
        const size_t end = text.find(delim, at);
        const std::string_view item = trimmed(text.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
        std::string s(item);
        if (custom && !decimal.empty() && decimal != ".") {
            std::string r;
            for (size_t i = 0; i < s.size();) {
                if (s.compare(i, decimal.size(), decimal) == 0) {
                    r += '.';
                    i += decimal.size();
                } else {
                    r += s[i++];
                }
            }
            s = r;
        }
        double v = 0;
        if (!s.empty() && parseNumber(s, &v) && std::isfinite(v))
            any = true;
        else
            v = 0;
        out.push_back(v);
        if (end == std::string_view::npos)
            break;
        at = end + delim.size();
    }
    if (!any)
        out.clear();
    return out;
}

std::vector<double> applyFit(std::vector<double> v, const Fit &f)
{
    if (!f.fit || v.empty())
        return v;
    if (!f.autoScale) {
        for (double &x : v)
            x = x * f.scale + f.offset;
        return v;
    }
    double lo = *std::min_element(v.begin(), v.end()), hi = *std::max_element(v.begin(), v.end());
    if (!f.detect) {
        lo = std::min(0.0, lo);
        hi = std::max(0.0, hi);
    }
    for (double &x : v)
        x = hi > lo ? f.start + (x - lo) / (hi - lo) * (f.stop - f.start) : f.start; // hi == lo: Start [I]
    return v;
}

double alignShift(int alignment, double total)
{
    switch (alignment) {
    case 1: return -total / 2;
    case 2: return -total;
    default: return 0;
    }
}

std::pair<double, double> limits(const std::vector<double> &v)
{
    if (v.empty())
        return {0, 0};
    return {*std::min_element(v.begin(), v.end()), *std::max_element(v.begin(), v.end())};
}

void box(MeshOut &m, double x0, double x1, double y0, double y1, double z0, double z1, const Rgba *c, bool sides)
{
    if (x0 > x1)
        std::swap(x0, x1);
    if (y0 > y1)
        std::swap(y0, y1);
    if (z0 > z1)
        std::swap(z0, z1);
    const Vec3d p000{x0, y0, z0}, p100{x1, y0, z0}, p010{x0, y1, z0}, p110{x1, y1, z0};
    const Vec3d p001{x0, y0, z1}, p101{x1, y0, z1}, p011{x0, y1, z1}, p111{x1, y1, z1};
    quad(m, p001, p101, p111, p011, {0, 0, 1}, c);  // front
    if (z1 > z0) {
        quad(m, p100, p000, p010, p110, {0, 0, -1}, c); // back
        if (sides) {
            quad(m, p000, p001, p011, p010, {-1, 0, 0}, c); // left
            quad(m, p101, p100, p110, p111, {1, 0, 0}, c);  // right
        }
        quad(m, p011, p111, p110, p010, {0, 1, 0}, c);  // top
        quad(m, p000, p100, p101, p001, {0, -1, 0}, c); // bottom
    }
}

void prism(MeshOut &m, const std::vector<Pt> &o, double z0, double z1, const Rgba *c)
{
    if (o.size() < 3)
        return;
    if (z0 > z1)
        std::swap(z0, z1);
    m.beginPrimitive(P::TriangleFan);
    for (const Pt &p : o)
        m.add(vc(p.x, p.y, z1, 0, 0, {0, 0, 1}, c));
    m.endPrimitive();
    if (z1 <= z0)
        return;
    m.beginPrimitive(P::TriangleFan);
    for (auto it = o.rbegin(); it != o.rend(); ++it)
        m.add(vc(it->x, it->y, z0, 0, 0, {0, 0, -1}, c));
    m.endPrimitive();
    m.beginPrimitive(P::TriangleStrip);
    for (size_t i = 0; i <= o.size(); ++i) {
        const Pt &p = o[i % o.size()], &q = o[(i + 1) % o.size()];
        Vec3d n{q.y - p.y, p.x - q.x, 0};
        const double l = std::hypot(n.x, n.y);
        if (l > 0)
            n = {n.x / l, n.y / l, 0};
        m.add(vc(p.x, p.y, z1, 0, 0, n, c));
        m.add(vc(p.x, p.y, z0, 0, 1, n, c));
    }
    m.endPrimitive();
}

void band(MeshOut &m, const std::vector<Pt> &lower, const std::vector<Pt> &upper)
{
    const size_t n = std::min(lower.size(), upper.size());
    if (n < 2)
        return;
    m.beginPrimitive(P::TriangleStrip);
    for (size_t i = 0; i < n; ++i) {
        m.add(vtx(lower[i].x, lower[i].y, 0, 0, 0, {0, 0, 1.0}));
        m.add(vtx(upper[i].x, upper[i].y, 0, 0, 1, {0, 0, 1.0}));
    }
    m.endPrimitive();
}

void area(MeshOut &m, const std::vector<Pt> &lineIn, double z1)
{
    if (lineIn.size() < 2)
        return;
    // Split at the zero crossings.
    std::vector<Pt> line;
    for (size_t i = 0; i < lineIn.size(); ++i) {
        if (i > 0) {
            const Pt &a = lineIn[i - 1], &b = lineIn[i];
            if ((a.y < 0 && b.y > 0) || (a.y > 0 && b.y < 0)) {
                const double t = a.y / (a.y - b.y);
                line.push_back({a.x + t * (b.x - a.x), 0});
            }
        }
        line.push_back(lineIn[i]);
    }
    const double zf = std::max(0.0, z1), zb = std::min(0.0, z1);
    // Front (and back) faces: strips over the region.
    for (int face = 0; face < (z1 == 0 ? 1 : 2); ++face) {
        const double z = face == 0 ? zf : zb;
        m.beginPrimitive(P::TriangleStrip);
        for (const Pt &p : line) {
            m.add(vtx(p.x, 0, z, 0, 0, {0, 0, z == zf ? 1.0 : -1.0}));
            m.add(vtx(p.x, p.y, z, 0, 1, {0, 0, z == zf ? 1.0 : -1.0}));
        }
        m.endPrimitive();
    }
    if (z1 == 0)
        return;
    // The top surface along the polyline, the bottom and the two ends.
    m.beginPrimitive(P::TriangleStrip);
    for (const Pt &p : line) {
        m.add(vtx(p.x, p.y, zf, 0, 0, {0, 1, 0}));
        m.add(vtx(p.x, p.y, zb, 0, 1, {0, 1, 0}));
    }
    m.endPrimitive();
    quad(m, {line.front().x, 0, zb}, {line.back().x, 0, zb}, {line.back().x, 0, zf}, {line.front().x, 0, zf}, {0, -1, 0}, nullptr);
    for (const Pt *p : {&line.front(), &line.back()})
        quad(m, {p->x, 0, zb}, {p->x, 0, zf}, {p->x, p->y, zf}, {p->x, p->y, zb}, {p == &line.front() ? -1.0 : 1.0, 0, 0}, nullptr);
}

void ribbon(MeshOut &m, const std::vector<Pt> &lineIn, double width, bool miter, double depth)
{
    std::vector<Pt> line;
    for (const Pt &p : lineIn)
        if (line.empty() || std::hypot(p.x - line.back().x, p.y - line.back().y) > 1e-9)
            line.push_back(p);
    if (line.size() < 2 || width <= 0)
        return;
    const size_t n = line.size();
    std::vector<Pt> normal(n - 1);
    for (size_t i = 0; i + 1 < n; ++i) {
        const double dx = line[i + 1].x - line[i].x, dy = line[i + 1].y - line[i].y, l = std::hypot(dx, dy);
        normal[i] = {-dy / l, dx / l};
    }
    // The offset at each point: perpendicular at the ends, the averaged normal inside.
    std::vector<Pt> off(n);
    const double h = width / 2;
    for (size_t i = 0; i < n; ++i) {
        if (i == 0 || i + 1 == n) {
            const Pt &nn = normal[i == 0 ? 0 : n - 2];
            off[i] = {nn.x * h, nn.y * h};
            continue;
        }
        Pt a = normal[i - 1], b = normal[i];
        Pt mm{a.x + b.x, a.y + b.y};
        const double l = std::hypot(mm.x, mm.y);
        if (l < 1e-9) {
            off[i] = {a.x * h, a.y * h};
            continue;
        }
        mm = {mm.x / l, mm.y / l};
        double k = h;
        if (miter) {
            const double c = mm.x * a.x + mm.y * a.y;
            k = h / std::max(0.25, c);
        }
        off[i] = {mm.x * k, mm.y * k};
    }
    const double zf = std::max(0.0, depth), zb = 0;
    for (int face = 0; face < (depth > 0 ? 2 : 1); ++face) {
        const double z = face == 0 ? zf : zb;
        // Counter-clockwise seen from the face's normal side (PRX§1.5): the left edge first on
        // the front (+z), the right edge first on the back.
        const double first = face == 0 ? 1.0 : -1.0;
        m.beginPrimitive(P::TriangleStrip);
        for (size_t i = 0; i < n; ++i) {
            m.add(vtx(line[i].x + first * off[i].x, line[i].y + first * off[i].y, z, double(i) / (n - 1), face == 0 ? 1 : 0, {0, 0, z == zf ? 1.0 : -1.0}));
            m.add(vtx(line[i].x - first * off[i].x, line[i].y - first * off[i].y, z, double(i) / (n - 1), face == 0 ? 0 : 1, {0, 0, z == zf ? 1.0 : -1.0}));
        }
        m.endPrimitive();
    }
    if (depth <= 0)
        return;
    for (const double s : {1.0, -1.0}) {
        m.beginPrimitive(P::TriangleStrip);
        for (size_t i = 0; i < n; ++i) {
            const Pt nn = normal[std::min(i, n - 2)];
            // Counter-clockwise seen from outside (PRX§1.5): the back edge first on the left side.
            const double za = s > 0 ? zb : zf, zc = s > 0 ? zf : zb;
            m.add(vtx(line[i].x + s * off[i].x, line[i].y + s * off[i].y, za, 0, za == zf ? 0 : 1, {s * nn.x, s * nn.y, 0}));
            m.add(vtx(line[i].x + s * off[i].x, line[i].y + s * off[i].y, zc, 0, zc == zf ? 0 : 1, {s * nn.x, s * nn.y, 0}));
        }
        m.endPrimitive();
    }
}

std::vector<Pt> spline(const std::vector<Pt> &p, int segments)
{
    if (p.size() < 3 || segments <= 0)
        return p;
    std::vector<Pt> out;
    const size_t n = p.size();
    for (size_t i = 0; i + 1 < n; ++i) {
        const Pt &p0 = p[i == 0 ? 0 : i - 1], &p1 = p[i], &p2 = p[i + 1], &p3 = p[i + 2 < n ? i + 2 : n - 1];
        for (int s = 0; s < segments; ++s) {
            const double t = double(s) / segments, t2 = t * t, t3 = t2 * t;
            auto cr = [&](double a, double b, double c, double d) {
                return 0.5 * (2 * b + (-a + c) * t + (2 * a - 5 * b + 4 * c - d) * t2 + (-a + 3 * b - 3 * c + d) * t3);
            };
            out.push_back({cr(p0.x, p1.x, p2.x, p3.x), cr(p0.y, p1.y, p2.y, p3.y)});
        }
    }
    out.push_back(p.back());
    return out;
}

std::vector<Pt> clipX(const std::vector<Pt> &line, double x0, double x1)
{
    std::vector<Pt> out;
    if (line.empty() || x1 < x0)
        return out;
    auto lerp = [](const Pt &a, const Pt &b, double x) {
        const double t = b.x != a.x ? (x - a.x) / (b.x - a.x) : 0;
        return Pt{x, a.y + t * (b.y - a.y)};
    };
    for (size_t i = 0; i < line.size(); ++i) {
        const Pt &b = line[i];
        const bool bin = b.x >= x0 - 1e-9 && b.x <= x1 + 1e-9;
        if (i > 0) {
            const Pt &a = line[i - 1];
            const bool ain = a.x >= x0 - 1e-9 && a.x <= x1 + 1e-9;
            // Crossings of the window edges between a and b, in the order met.
            std::vector<double> xs;
            for (const double e : {x0, x1})
                if ((a.x < e && b.x > e) || (a.x > e && b.x < e))
                    xs.push_back(e);
            if (xs.size() == 2 && ((a.x < b.x) != (xs[0] < xs[1])))
                std::swap(xs[0], xs[1]);
            for (const double e : xs) {
                const Pt q = lerp(a, b, e);
                if (out.empty() || out.back().x != q.x || out.back().y != q.y)
                    out.push_back(q);
            }
            (void)ain;
        }
        if (bin)
            out.push_back(b);
    }
    return out;
}

} // namespace obc::charts

namespace obc::charts {

namespace {

bool isChart(const obc::Context &ctx, OBCNode n, std::string_view chart)
{
    const OBCGeometryInfo g = ctx.geometryInfo(n);
    return g.source == OBC_GEOMETRY_PLUGIN && std::string_view(g.plugin_name.ptr ? g.plugin_name.ptr : "", g.plugin_name.len) == chart;
}

} // namespace

std::vector<OBCNode> stackSiblings(const obc::Context &ctx, OBCNode self, std::string_view manager, std::string_view chart)
{
    std::vector<OBCNode> out;
    if (!self.h)
        return out;
    const OBCNode parent = ctx.parent(self);
    if (!parent.h || !ctx.functionInstance(parent, manager).h)
        return out;
    const uint32_t n = ctx.childCount(parent);
    for (uint32_t i = 0; i < n; ++i) {
        const OBCNode k = ctx.child(parent, i);
        if (isChart(ctx, k, chart))
            out.push_back(k);
    }
    return out;
}

Stack stackOf(const obc::Context &ctx, OBCNode self, std::string_view manager, std::string_view chart, ValuesFn values)
{
    Stack st;
    const std::vector<OBCNode> sib = stackSiblings(ctx, self, manager, chart);
    size_t at = sib.size();
    for (size_t i = 0; i < sib.size(); ++i)
        if (sib[i].h == self.h)
            at = i;
    if (at == sib.size())
        return st;
    st.managed = true;
    const obc::Params own = ctx.geometryParams(self);
    if (!own.valid())
        return st;
    const std::vector<double> raw = values(own, false);
    std::vector<double> rawBase(raw.size(), 0.0);
    for (size_t m = at + 1; m < sib.size(); ++m) {
        const obc::Params q = ctx.geometryParams(sib[m]);
        if (!q.valid())
            continue;
        const std::vector<double> f = values(q, true), r = values(q, false);
        if (st.base.size() < f.size())
            st.base.resize(f.size(), 0.0);
        for (size_t j = 0; j < f.size(); ++j)
            st.base[j] += f[j];
        for (size_t j = 0; j < r.size() && j < rawBase.size(); ++j)
            rawBase[j] += r[j];
    }
    for (size_t j = 0; j < raw.size(); ++j) {
        const double c = raw[j] + rawBase[j];
        if (j == 0 || c < st.cumMin)
            st.cumMin = c;
        if (j == 0 || c > st.cumMax)
            st.cumMax = c;
    }
    return st;
}

void restack(const obc::Context &ctx, OBCNode self, std::string_view manager, std::string_view chart, ValuesFn values)
{
    for (const OBCNode k : stackSiblings(ctx, self, manager, chart)) {
        const Stack st = stackOf(ctx, k, manager, chart, values);
        const obc::Params q = ctx.geometryParams(k);
        const OBCGeometryInfo g = ctx.geometryInfo(k);
        const int32_t lo = ctx.paramIndex(g.cls, "DataMin"), hi = ctx.paramIndex(g.cls, "DataMax");
        if (!q.valid() || lo < 0 || hi < 0)
            continue;
        if (q.f(uint32_t(lo)) != st.cumMin)
            ctx.setGeometryParam(k, "DataMin", st.cumMin);
        if (q.f(uint32_t(hi)) != st.cumMax)
            ctx.setGeometryParam(k, "DataMax", st.cumMax);
    }
}

} // namespace obc::charts
