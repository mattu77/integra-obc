// Shared helpers of the geometry modules (moved from the renderer's
// Geometry.cpp, SKM§2.1): vertices, the planar modes, a polygon clipper, a
// bounding box, and a mesh writer that keeps the field names the generators
// were written with. No Qt.
#pragma once

#include <obc/math.hpp>
#include <obc/plugin.hpp>

#include <algorithm>
#include <array>
#include <obc/charconv.hpp>

#include <charconv>
#include <cmath>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace obc::geomkit {

using Vec3d = obc::math::Vec3;
using obc::math::dot;
using obc::math::Pi;
using obc::math::radians;

// The primitive types of the generators (render::MeshPrimitive).
struct P {
    enum Type { TriangleStrip = OBC_PRIM_TRIANGLE_STRIP, TriangleFan = OBC_PRIM_TRIANGLE_FAN, Triangles = OBC_PRIM_TRIANGLES };
};

inline OBCVertex vtx(double x, double y, double z, double u, double v, Vec3d n = {0, 0, 1})
{
    OBCVertex m;
    m.px = float(x);
    m.py = float(y);
    m.pz = float(z);
    m.nx = float(n.x);
    m.ny = float(n.y);
    m.nz = float(n.z);
    m.u = float(u);
    m.v = float(v);
    m.r = m.g = m.b = m.a = 1;
    return m;
}

// Planar plugins: Mode 0 XY (normal +z), 1 XZ (normal +y, v grows with +z),
// 2 YZ (normal +x) (RP§0.2). XZ maps the xy plane by a reflection: its
// triangles need the opposite winding (MeshOut::reverseWinding, PRX§1.5).
inline bool planarMirrored(int mode) { return mode == 1; }
inline OBCVertex planar(double x, double y, double u, double v, int mode)
{
    switch (mode) {
    case 1: return vtx(x, 0, y, u, v, {0, 1, 0});
    case 2: return vtx(0, y, -x, u, v, {1, 0, 0});
    default: return vtx(x, y, 0, u, v);
    }
}

inline int roundInt(double v) { return int(std::lround(v)); }

// Number text independent of the process locale (the host may run under a locale with a
// decimal comma): `fixed` decimals as printf %.Nf, otherwise the shortest round-trip form.
inline std::string numberText(double v, int fixed = -1)
{
    char buf[64];
    const auto r = fixed >= 0 ? std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, fixed) : std::to_chars(buf, buf + sizeof buf, v);
    return std::string(buf, r.ptr);
}
// Parses one number (leading / trailing blanks allowed); false when the text is not exactly a number.
inline bool parseNumber(std::string_view s, double *out)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t'))
        ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t'))
        --b;
    if (a >= b)
        return false;
    const char *begin = s.data() + a, *end = s.data() + b;
    if (*begin == '+')
        ++begin;
    const auto r = obc::from_chars(begin, end, *out);
    return r.ec == std::errc() && r.ptr == end;
}
// All blank-separated numbers of a text; empty when any token is not a number.
inline std::vector<double> numberList(std::string_view s)
{
    std::vector<double> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
            ++i;
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\t')
            ++j;
        if (j > i) {
            double v = 0;
            if (!parseNumber(s.substr(i, j - i), &v))
                return {};
            out.push_back(v);
        }
        i = j;
    }
    return out;
}

struct Pt {
    double x = 0, y = 0;
};

std::vector<Pt> clipPolygon(const std::vector<Pt> &poly, double l, double r, double b, double t);

struct BoundingBox {
    std::array<double, 3> min{0, 0, 0}, max{0, 0, 0};
    bool valid = false;
    void add(double x, double y, double z)
    {
        const double p[3] = {x, y, z};
        for (int i = 0; i < 3; ++i) {
            if (!valid || p[i] < min[size_t(i)])
                min[size_t(i)] = p[i];
            if (!valid || p[i] > max[size_t(i)])
                max[size_t(i)] = p[i];
        }
        valid = true;
    }
};

// The parameter block with the generators' reads: number(i) the value as the
// host stores it (no rounding), flag(i) != 0, color(i) the RGBA floats.
class Values
{
public:
    explicit Values(const obc::Params &p) : m_p(p) {}
    double number(uint32_t i) const { return m_p.f(i); }
    bool flag(uint32_t i) const { return m_p.f(i) != 0; }
    std::array<float, 4> color(uint32_t i) const
    {
        const OBCColor c = m_p.color(i);
        return {c.r, c.g, c.b, c.a};
    }

private:
    const obc::Params &m_p;
};

// A mesh in the making with the renderer Mesh's members: the flags and the
// note are handed to the host builder by finish().
class MeshOut
{
public:
    explicit MeshOut(obc::MeshBuilder &b) : m_b(b) {}
    bool vertexColors = false; // the vertex colour replaces the material colour
    bool layoutKnown = true;   // false: counts / layout not specified
    std::string note;          // why the geometry is approximate, if it is
    // The primitives are emitted with the opposite winding (front = counter-clockwise seen
    // from the normals' side, PRX§1.5) for generators written for a mirrored plane: fans
    // and triangle lists keep their triangles; a strip of odd length is reversed, one of
    // even length swaps each pair (the other diagonal of each quad). Counts are unchanged.
    bool reverseWinding = false;

    void beginPrimitive(int type)
    {
        m_type = type;
        m_pending.clear();
        m_b.begin(uint32_t(type));
    }
    void endPrimitive()
    {
        if (reverseWinding)
            flush();
        m_b.end();
    }
    int add(const OBCVertex &v)
    {
        if (reverseWinding) {
            m_pending.push_back(v);
            return -1;
        }
        return int(m_b.add(v));
    }
    obc::MeshBuilder &builder() { return m_b; }
    void finish()
    {
        m_b.setFlags((vertexColors ? uint32_t(OBC_MESH_VERTEX_COLORS) : 0u) | (layoutKnown ? 0u : uint32_t(OBC_MESH_LAYOUT_UNKNOWN)));
        if (!note.empty())
            m_b.setNote(note);
    }

private:
    void flush()
    {
        std::vector<OBCVertex> &v = m_pending;
        const size_t n = v.size();
        if (m_type == P::TriangleFan) {
            if (n > 2)
                std::reverse(v.begin() + 1, v.end());
        } else if (m_type == P::Triangles) {
            for (size_t i = 0; i + 2 < n; i += 3)
                std::swap(v[i + 1], v[i + 2]);
        } else if (n % 2 == 1) {
            std::reverse(v.begin(), v.end());
        } else {
            for (size_t i = 0; i + 1 < n; i += 2)
                std::swap(v[i], v[i + 1]);
        }
        for (const OBCVertex &x : v)
            m_b.add(x);
        v.clear();
    }

    obc::MeshBuilder &m_b;
    int m_type = P::TriangleStrip;
    std::vector<OBCVertex> m_pending;
};

} // namespace obc::geomkit
