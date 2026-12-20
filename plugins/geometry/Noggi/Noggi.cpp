// The Noggi geometry plugin (specs/render/geometry-plugins.md RP§1), moved
// from the renderer's built-in generators (SKM§3.3): the arithmetic is the
// earlier code unchanged; only the parameter access and the mesh output differ.
#include "NoggiParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::Noggi;

namespace {

void noggi(const Values &p, MeshOut &m)
{
    double bevel[4];
    for (int i = 0; i < 4; ++i)
        bevel[i] = std::max(0.0, p.number(P_bevel_0 + uint32_t(i)));
    // Width or height 0 / radii larger than the size (RP§1.2 [V]): the radii are never reduced,
    // the size grows to hold them — the top and bottom edges their two arcs, likewise the sides.
    // A negative size counts as 0 [?]. Nothing is built when a side stays 0.
    const double w = std::max({p.number(P_width), bevel[0] + bevel[1], bevel[2] + bevel[3]});
    const double h = std::max({p.number(P_height), bevel[0] + bevel[3], bevel[1] + bevel[2]});
    if (!(w > 0) || !(h > 0))
        return;
    const double shear = p.number(P_stretch) / 100.0;
    const int hAlign = int(p.number(P_hAlignment));
    const int vAlign = int(p.number(P_vAlignment));
    const bool outline = int(p.number(P_geomType)) == 1;
    const double outlineWidth = p.number(P_outlineWidth);
    const int edgePoints = std::max(0, int(p.number(P_noEdgePoints)));
    const bool crop = p.flag(P_doCrop);

    // 1. Outline polygon, counter-clockwise, corners 0 top-right … 3 bottom-right.
    const double sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
    std::vector<Pt> poly;
    for (int c = 0; c < 4; ++c) {
        const double b = bevel[c];
        if (b <= 0) {
            poly.push_back({sx[c] * w / 2, sy[c] * h / 2});
            continue;
        }
        const double cx = sx[c] * (w / 2 - b), cy = sy[c] * (h / 2 - b);
        for (int k = 0; k < edgePoints + 2; ++k) {
            const double a = radians(90.0 * c + 90.0 * k / (edgePoints + 1));
            poly.push_back({cx + b * std::cos(a), cy + b * std::sin(a)});
        }
    }
    // A zero-length edge (W = b0 + b1 …): its two tangent points coincide and are emitted once
    // (RP§1.2 vertex counts), also across the closing edge.
    {
        const double eps = 1e-9 * std::max(w, h);
        auto same = [eps](Pt a, Pt b) { return std::abs(a.x - b.x) <= eps && std::abs(a.y - b.y) <= eps; };
        std::vector<Pt> unique;
        for (const Pt &q : poly)
            if (unique.empty() || !same(unique.back(), q))
                unique.push_back(q);
        while (unique.size() > 1 && same(unique.front(), unique.back()))
            unique.pop_back();
        poly = std::move(unique);
    }
    // 2./3. Alignment, then shear with the aligned y.
    const double dx = hAlign == 0 ? w / 2 : (hAlign == 2 ? -w / 2 : 0);
    const double dy = vAlign == 0 ? h / 2 : (vAlign == 2 ? -h / 2 : 0);
    auto place = [&](Pt c) { return Pt{c.x + dx + (c.y + dy) * shear, c.y + dy}; };
    // 7. Texture coordinates from the unsheared, centred coordinates.
    auto uvOf = [&](Pt f) {
        const double yc = f.y - dy;
        const double xc = f.x - f.y * shear - dx;
        return Pt{xc / w + 0.5, yc / h + 0.5};
    };
    std::vector<Pt> shape;
    for (const Pt &c : poly)
        shape.push_back(place(c));

    auto putv = [&m, &uvOf](Pt f) {
        const Pt uv = uvOf(f);
        m.add(vtx(f.x, f.y, 0, uv.x, uv.y));
    };
    if (outline) {
        // 5. Strip between the sheared polygon and its outward (mitred) offset.
        const ptrdiff_t n = ptrdiff_t(shape.size());
        std::vector<Pt> outer;
        for (ptrdiff_t i = 0; i < n; ++i) {
            const Pt a = shape[size_t((i + n - 1) % n)], b = shape[size_t(i)], c = shape[size_t((i + 1) % n)];
            auto normal = [](Pt u, Pt v) {
                const double ex = v.x - u.x, ey = v.y - u.y, l = std::hypot(ex, ey);
                return l > 0 ? Pt{ey / l, -ex / l} : Pt{};
            };
            Pt n1 = normal(a, b), n2 = normal(b, c);
            if (n1.x == 0 && n1.y == 0)
                n1 = n2;
            if (n2.x == 0 && n2.y == 0)
                n2 = n1;
            Pt mdir{n1.x + n2.x, n1.y + n2.y};
            const double l = std::hypot(mdir.x, mdir.y);
            if (l > 0)
                mdir = {mdir.x / l, mdir.y / l};
            const double cosHalf = std::max(1e-6, mdir.x * n1.x + mdir.y * n1.y);
            outer.push_back({b.x + mdir.x * outlineWidth / cosHalf, b.y + mdir.y * outlineWidth / cosHalf});
        }
        m.beginPrimitive(P::TriangleStrip);
        for (ptrdiff_t i = 0; i <= n; ++i) {
            putv(shape[size_t(i % n)]);
            putv(outer[size_t(i % n)]);
        }
        m.endPrimitive();
        return;
    }
    Pt centre = place({0, 0});
    if (crop) {
        // 6. Intersect the centred, sheared shape with the (unsheared) crop box in object units,
        // then translate by the alignment (dx + dy·s, dy): the box moves with the alignment
        // (RP§1.1 [V]). An inverted box leaves nothing.
        const double cl = p.number(P_crop_left), cr = p.number(P_crop_right), cb = p.number(P_crop_bottom), ct = p.number(P_crop_top);
        if (cl > cr || cb > ct)
            return;
        std::vector<Pt> centred;
        for (const Pt &c : poly)
            centred.push_back({c.x + c.y * shear, c.y});
        shape = clipPolygon(centred, cl, cr, cb, ct);
        if (shape.empty())
            return;
        for (Pt &c : shape)
            c = {c.x + dx + dy * shear, c.y + dy};
        BoundingBox b;
        for (const Pt &s : shape)
            b.add(s.x, s.y, 0);
        centre = {(b.min[0] + b.max[0]) / 2, (b.min[1] + b.max[1]) / 2};
    }
    // 4. One fan from the centre, closed by repeating the first point.
    m.beginPrimitive(P::TriangleFan);
    putv(centre);
    for (const Pt &s : shape)
        putv(s);
    putv(shape.front());
    m.endPrimitive();
}

} // namespace

class NoggiGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Noggi.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY | OBC_CLASS_RAW_HOST_WRITES;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Noggi::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        noggi(p, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.noggi", OBC_VERSION(1, 0, 0), "Noggi geometry (rounded, bevelled, sheared rectangle)", NoggiGeometry)
