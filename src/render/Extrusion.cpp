#include "Extrusion.h"

#include "codec/ElementStream.h"

#include <QHash>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <tuple>

namespace obc::render {

namespace {

constexpr double Pi = 3.14159265358979323846;

const codec::Element *kid(const codec::Element *e, quint16 id) { return e ? e->child(id) : nullptr; }

std::optional<quint32> u32(const codec::Element *e)
{
    if (!e)
        return std::nullopt;
    const QByteArray p = e->payload();
    if (p.size() != 4)
        return std::nullopt;
    quint32 v = 0;
    std::memcpy(&v, p.constData(), 4);
    return v;
}

std::optional<float> f32(const codec::Element *e)
{
    if (!e)
        return std::nullopt;
    const QByteArray p = e->payload();
    if (p.size() != 4)
        return std::nullopt;
    float v = 0;
    std::memcpy(&v, p.constData(), 4);
    return v;
}

std::array<float, 4> color(const codec::Element *object, quint16 id)
{
    std::array<float, 4> c{1, 1, 1, 1};
    if (const codec::Element *v = kid(kid(kid(object, id), 0x0001), 0x0410); v && v->payloadSize() == 16)
        std::memcpy(c.data(), v->payload().constData(), 16);
    return c;
}

} // namespace

bool ExtrusionParams::operator==(const ExtrusionParams &o) const
{
    return depth == o.depth && bevelSize == o.bevelSize && bevelType == o.bevelType && closeness == o.closeness
        && shadingAngle == o.shadingAngle && backface == o.backface && bevelBack == o.bevelBack && colorPerVertex == o.colorPerVertex
        && pathMode == o.pathMode && pathDepth == o.pathDepth && front == o.front && side == o.side && back == o.back;
}

double extrusionPathDepth(const codec::Element *path, double fallback)
{
    // The points are nested by their legacy endings: the last 12-byte 0737 in pre-order.
    const codec::Element *last = nullptr;
    std::function<void(const codec::Element *)> walk = [&](const codec::Element *e) {
        for (const codec::Element &x : e->children) {
            if (x.id == 0x0737 && x.payloadSize() == 12)
                last = &x;
            walk(&x);
        }
    };
    if (path)
        walk(path);
    if (!last)
        return fallback;
    float z = 0;
    std::memcpy(&z, last->payload().constData() + 8, 4);
    return -double(z);
}

std::optional<ExtrusionParams> extrusionOf(const codec::Element *container)
{
    const codec::Element *flag = kid(container, 0x030B);
    const codec::Element *object = kid(kid(container, 0x030A), 0x0470);
    if (!object || !flag || flag->payloadSize() < 1 || flag->payload().at(0) == 0)
        return std::nullopt;
    ExtrusionParams p;
    const quint32 flags = u32(kid(object, 0x047A)).value_or(0x11);
    p.backface = flags & ExtrusionBackface;
    p.bevelBack = flags & ExtrusionBevelBack;
    p.colorPerVertex = flags & ExtrusionColorPerVertex;
    p.pathMode = flags & ExtrusionPathMode;
    p.shadingAngle = f32(kid(object, 0x0477)).value_or(30);
    p.closeness = f32(kid(object, 0x0472)).value_or(2);
    const quint32 type = u32(kid(object, 0x0474)).value_or(0);
    p.bevelType = type <= 8 ? int(type) : 0; // −1 (an invalid name, PB4A§1.2) draws as TYPE1 [I]
    p.bevelSize = f32(kid(object, 0x0473)).value_or(0);
    p.depth = extrusionPathDepth(kid(object, 0x0479), 10);
    p.pathDepth = extrusionPathDepth(kid(object, 0x0476), 10);
    p.front = color(object, 0x0475);
    p.back = color(object, 0x0471);
    p.side = color(object, 0x0478);
    return p;
}

double bevelSlope(int type)
{
    switch (type) {
    case 0: return 1.0 / (2.0 * std::sqrt(3.0)); // 0.288675
    case 2: return std::sqrt(3.0) / 2.0;          // 0.866025
    default: return 0.5;
    }
}

namespace {

// Curved bevels (TYPE4–9): the measured strip counts (both bevels together) on a
// Rectangle at depth 50 / 100 (PB4A§1.3 table and b4a_extrude.json), by (w, BCLOSENESS).
struct StripPoint {
    double w, closeness;
    int total;
};
constexpr StripPoint kStripsRound[] = { // TYPE4 (TYPE5, 7, 8 measured equal at w 5 / closeness 2)
    {5, 5, 6}, {5, 2, 10}, {5, 1, 14}, {5, 0.5, 18}, {5, 0.1, 38}, {2, 0.5, 8}, {2, 2, 4}, {2, 8, 4},
    {10, 0.5, 18}, {10, 2, 10}, {10, 8, 6}, {20, 0.5, 26}, {20, 2, 14}, {20, 8, 10},
};
constexpr StripPoint kStripsType6[] = {
    {5, 2, 14}, {2, 0.5, 8}, {2, 2, 4}, {2, 8, 4}, {10, 0.5, 22}, {10, 2, 14}, {10, 8, 6}, {20, 0.5, 34}, {20, 2, 18}, {20, 8, 10},
};
constexpr StripPoint kStripsType9[] = { // one odd strip: the profile's flat cap [I]
    {5, 2, 13}, {2, 0.5, 8}, {2, 2, 4}, {2, 8, 4}, {10, 0.5, 21}, {10, 2, 14}, {10, 8, 6}, {20, 0.5, 33}, {20, 2, 18}, {20, 8, 10},
};
// Front and back bevels meeting (width clamped by the depth), BCLOSENESS 2, by type index 3 … 8.
constexpr int kStripsMeet[] = {20, 16, 32, 20, 16, 30};

// The table value at (w, closeness), or an inverse-distance blend in (ln w, ln closeness).
int tableStrips(const StripPoint *table, size_t n, double w, double closeness, bool *exact)
{
    const double lw = std::log(std::max(w, 1e-6)), lc = std::log(std::max(closeness, 1e-6));
    double num = 0, den = 0;
    for (size_t i = 0; i < n; ++i) {
        const double dw = lw - std::log(table[i].w), dc = lc - std::log(table[i].closeness);
        const double d2 = dw * dw + dc * dc;
        if (d2 < 1e-12) {
            *exact = true;
            return table[i].total;
        }
        num += table[i].total / d2;
        den += 1 / d2;
    }
    *exact = false;
    return std::max(2, int(std::lround(num / den)));
}

} // namespace

BevelPlan bevelPlan(const ExtrusionParams &p)
{
    BevelPlan b;
    b.depth = std::abs(p.pathMode ? p.pathDepth : p.depth);
    if (p.pathMode || !(p.bevelSize > 0) || !(b.depth > 0) || !std::isfinite(b.depth))
        return b; // MODE 1 ignores the bevel (PB4A§1.3 item 7)
    const int type = std::clamp(p.bevelType, 0, 8);
    const double limit = b.depth * bevelSlope(type);
    b.width = std::min(p.bevelSize, limit);
    b.meet = p.bevelSize >= limit * (1 - 1e-9);
    // Rise per bevel: TYPE1 60° (√3·w), TYPE2 45° (w), TYPE3 30° (w/√3), curved 45° extent (w) [I].
    b.rise = type == 0 ? b.width * std::sqrt(3.0) : type == 2 ? b.width / std::sqrt(3.0) : b.width;
    if (b.meet)
        b.rise = b.depth / 2;
    b.curved = type >= 3;
    if (!b.curved) {
        b.frontStrips = b.backStrips = 1;
        return b;
    }
    bool exact = false;
    int total = 0;
    const double bc = p.closeness > 0 ? p.closeness : 2;
    if (b.meet) {
        total = kStripsMeet[type - 3];
        exact = std::abs(bc - 2) < 1e-9;
        if (!exact) { // scaled like the Rectangle table at w 5 [I]
            bool e1 = false, e2 = false;
            const double r = double(tableStrips(kStripsRound, std::size(kStripsRound), 5, bc, &e1))
                           / tableStrips(kStripsRound, std::size(kStripsRound), 5, 2, &e2);
            total = std::max(2, int(std::lround(total * r)));
        }
    } else if (type == 5) {
        total = tableStrips(kStripsType6, std::size(kStripsType6), b.width, bc, &exact);
    } else if (type == 8) {
        total = tableStrips(kStripsType9, std::size(kStripsType9), b.width, bc, &exact);
    } else {
        total = tableStrips(kStripsRound, std::size(kStripsRound), b.width, bc, &exact);
        if (type != 3 && !(std::abs(b.width - 5) < 1e-9 && std::abs(bc - 2) < 1e-9))
            exact = false; // TYPE5, 7, 8 measured at one pair only
    }
    b.approximate = !exact;
    b.frontStrips = (total + 1) / 2;
    b.backStrips = total - b.frontStrips;
    return b;
}

bool isFlatMesh(const Mesh &m)
{
    if (m.vertices.isEmpty())
        return false;
    for (const MeshVertex &v : m.vertices)
        if (v.pz != 0.0f)
            return false;
    return true;
}

QList<QList<std::array<double, 2>>> meshOutlines(const Mesh &flat, const QList<int> *groups, QList<int> *loopGroups)
{
    // Weld equal positions (of one group), orient every triangle counter-clockwise,
    // keep the directed edges used once and chain them into loops.
    // Positions closer than a millionth of the extent are one point (a closing vertex
    // computed at 2π lands next to the first one).
    double extent = 1;
    for (const MeshVertex &v : flat.vertices)
        extent = std::max({extent, std::abs(double(v.px)), std::abs(double(v.py))});
    const double eps = extent * 1e-6;
    std::map<std::tuple<qint64, qint64, int>, int> weld;
    QList<std::array<double, 2>> pos;
    QList<int> posGroup;
    QList<int> id(flat.vertices.size());
    for (qsizetype i = 0; i < flat.vertices.size(); ++i) {
        const MeshVertex &v = flat.vertices[i];
        const int g = groups && i < groups->size() ? groups->at(i) : 0;
        const qint64 qx = qint64(std::llround(double(v.px) / eps)), qy = qint64(std::llround(double(v.py) / eps));
        auto [it, added] = weld.try_emplace({qx, qy, g}, int(pos.size()));
        if (added) {
            pos.append({double(v.px), double(v.py)});
            posGroup.append(g);
        }
        id[i] = it->second;
    }
    const QList<quint32> tri = flat.triangleIndices();
    struct Edge {
        int a, b;
        bool used = false;
    };
    QList<Edge> directed;
    QHash<quint64, int> count;
    auto key = [](int a, int b) { return (quint64(quint32(std::min(a, b))) << 32) | quint32(std::max(a, b)); };
    for (qsizetype t = 0; t + 2 < tri.size(); t += 3) {
        int a = id[tri[t]], b = id[tri[t + 1]], c = id[tri[t + 2]];
        if (a == b || b == c || a == c)
            continue;
        const double area = (pos[b][0] - pos[a][0]) * (pos[c][1] - pos[a][1]) - (pos[c][0] - pos[a][0]) * (pos[b][1] - pos[a][1]);
        if (std::abs(area) < 1e-12)
            continue;
        if (area < 0)
            std::swap(b, c);
        for (auto [p, q] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) {
            directed.append({p, q});
            ++count[key(p, q)];
        }
    }
    QMultiHash<int, int> outgoing;
    QList<int> boundary;
    for (qsizetype i = 0; i < directed.size(); ++i)
        if (count.value(key(directed[i].a, directed[i].b)) == 1) {
            boundary.append(int(i));
            outgoing.insert(directed[i].a, int(i));
        }
    QList<QList<std::array<double, 2>>> loops;
    for (int start : std::as_const(boundary)) {
        if (directed[start].used)
            continue;
        QList<int> chain;
        int e = start;
        bool closed = false;
        while (true) {
            directed[e].used = true;
            chain.append(directed[e].a);
            const int next = directed[e].b;
            if (next == directed[start].a) {
                closed = true;
                break;
            }
            int found = -1;
            for (auto it = outgoing.constFind(next); it != outgoing.cend() && it.key() == next; ++it)
                if (!directed[*it].used) {
                    found = *it;
                    break;
                }
            if (found < 0)
                break;
            e = found;
        }
        if (!closed || chain.size() < 3)
            continue;
        QList<std::array<double, 2>> loop;
        loop.reserve(chain.size());
        for (int v : std::as_const(chain))
            loop.append(pos[v]);
        loops.append(loop);
        if (loopGroups)
            loopGroups->append(posGroup[chain.first()]);
    }
    return loops;
}

namespace {

struct Builder {
    Mesh mesh;
    QList<int> groups;

    void put(const MeshVertex &v, const std::array<float, 3> &t, int g)
    {
        mesh.add(v);
        mesh.tangents.append(t);
        groups.append(g);
    }
};

// Indices of a primitive in the opposite winding (strips: the first vertex doubled).
QList<int> reversedOrder(MeshPrimitive::Type type, int count)
{
    QList<int> o;
    if (count <= 0)
        return o;
    switch (type) {
    case MeshPrimitive::Triangles:
        for (int i = 0; i + 2 < count; i += 3)
            o << i + 2 << i + 1 << i;
        break;
    case MeshPrimitive::TriangleFan:
        o << 0;
        for (int i = count - 1; i >= 1; --i)
            o << i;
        break;
    case MeshPrimitive::TriangleStrip:
        o << 0;
        for (int i = 0; i < count; ++i)
            o << i;
        break;
    }
    return o;
}

// A profile point: outward offset `o` and depth `t` (≥ 0, z = −t) from the front.
struct ProfilePoint {
    double o, t;
};

std::array<double, 2> curve(int type, double s)
{
    const double th = s * Pi / 2;
    switch (type) {
    case 4: // TYPE5
    case 7: // TYPE8: concave (cove) [I]
        return {1 - std::cos(th), std::sin(th)};
    case 5: // TYPE6: ogee [I]
        return {(1 - std::cos(Pi * s)) / 2, s};
    default: // TYPE4, 7, 9: convex quarter round [I]
        return {std::sin(th), 1 - std::cos(th)};
    }
}

} // namespace

std::optional<Mesh> extrudeMesh(const Mesh &flat, const ExtrusionParams &p, const QList<int> *groups, QList<int> *outGroups, QString *note)
{
    QList<int> loopGroups;
    const auto loops = meshOutlines(flat, groups, &loopGroups);
    if (loops.isEmpty())
        return std::nullopt;
    const double signedDepth = p.pathMode ? p.pathDepth : p.depth;
    const BevelPlan plan = bevelPlan(p);
    const double D = plan.depth;
    const int type = std::clamp(p.bevelType, 0, 8);
    if (note) {
        note->clear();
        if (plan.approximate)
            *note = QStringLiteral("extrusion: curved bevel strip count outside the measured table (PB4A-Q1)");
    }

    // The profile from the front edge (0, 0) to the back edge (0, D).
    QList<ProfilePoint> prof;
    prof.append({0, 0});
    if (plan.width > 0) {
        const double w = plan.width, h = plan.rise;
        for (int k = 1; k <= plan.frontStrips; ++k) {
            const auto c = plan.curved ? curve(type, double(k) / plan.frontStrips) : std::array<double, 2>{1, 1};
            prof.append({w * c[0], h * c[1]});
        }
        if (!p.backface) {
            prof.append({w, D}); // the back bevel goes with the back face (PB4A§1.3 item 5)
        } else {
            if (!plan.meet)
                prof.append({w, D - h});
            for (int k = 1; k <= plan.backStrips; ++k) {
                const auto c = plan.curved ? curve(type, 1 - double(k) / plan.backStrips) : std::array<double, 2>{0, 0};
                prof.append({w * c[0], D - h * c[1]});
            }
        }
    } else {
        prof.append({0, D});
    }
    const int strips = int(prof.size()) - 1;

    const double cosShade = std::cos(std::clamp(p.shadingAngle, 0.0, 180.0) * Pi / 180);
    auto smooth = [&](double dot) { return p.shadingAngle > 0 && dot > cosShade + 1e-12; };
    // Strip normals in the profile plane: (outward, z).
    QList<std::array<double, 2>> sn(strips);
    for (int k = 0; k < strips; ++k) {
        const double dO = prof[k + 1].o - prof[k].o, dT = prof[k + 1].t - prof[k].t;
        const double len = std::hypot(dO, dT);
        sn[k] = len > 0 ? std::array<double, 2>{dT / len, dO / len} : std::array<double, 2>{1, 0};
    }
    auto rowNormal = [&](int k, bool bottom) {
        const int other = bottom ? k + 1 : k - 1;
        if (other < 0 || other >= strips)
            return sn[k];
        const double dot = sn[k][0] * sn[other][0] + sn[k][1] * sn[other][1];
        if (!smooth(dot))
            return sn[k];
        const double x = sn[k][0] + sn[other][0], y = sn[k][1] + sn[other][1], l = std::hypot(x, y);
        return l > 0 ? std::array<double, 2>{x / l, y / l} : sn[k];
    };

    Builder B;
    const bool colors = p.colorPerVertex;
    auto tint = [&](MeshVertex &v, const std::array<float, 4> &c) {
        if (colors) {
            v.r = c[0];
            v.g = c[1];
            v.b = c[2];
            v.a = c[3];
        }
    };
    // Front cap: the flat primitives.
    for (const MeshPrimitive &pr : flat.primitives) {
        B.mesh.beginPrimitive(pr.type);
        for (int i = 0; i < pr.count; ++i) {
            MeshVertex v = flat.vertices[pr.first + i];
            v.pz = 0;
            v.nx = v.ny = 0;
            v.nz = 1;
            tint(v, p.front);
            B.put(v, {1, 0, 0}, groups && pr.first + i < groups->size() ? groups->at(pr.first + i) : 0);
        }
        B.mesh.endPrimitive();
    }
    // Back cap: reversed winding, u mirrored.
    if (p.backface) {
        for (const MeshPrimitive &pr : flat.primitives) {
            B.mesh.beginPrimitive(pr.type);
            for (int i : reversedOrder(pr.type, pr.count)) {
                MeshVertex v = flat.vertices[pr.first + i];
                v.pz = float(-D);
                v.nx = v.ny = 0;
                v.nz = -1;
                v.u = 1 - v.u;
                tint(v, p.back);
                B.put(v, {-1, 0, 0}, groups && pr.first + i < groups->size() ? groups->at(pr.first + i) : 0);
            }
            B.mesh.endPrimitive();
        }
    }
    // Sides and bevels: per contour one strip per profile strip.
    for (qsizetype li = 0; li < loops.size(); ++li) {
        const auto &L = loops[li];
        const int n = int(L.size());
        QList<std::array<double, 2>> e(n); // outward normal of edge i → i+1 (right of the direction)
        QList<double> arc(n + 1, 0.0);
        for (int i = 0; i < n; ++i) {
            const auto &a = L[i], &b = L[(i + 1) % n];
            const double dx = b[0] - a[0], dy = b[1] - a[1], len = std::hypot(dx, dy);
            e[i] = len > 0 ? std::array<double, 2>{dy / len, -dx / len} : std::array<double, 2>{0, 0};
            arc[i + 1] = arc[i] + len;
        }
        const double total = arc[n] > 0 ? arc[n] : 1;
        // Mitre vectors (n·m = 1 for both edges), limited at spikes [I].
        QList<std::array<double, 2>> mitre(n);
        for (int i = 0; i < n; ++i) {
            const auto &a = e[(i + n - 1) % n], &b = e[i];
            const double d = 1 + a[0] * b[0] + a[1] * b[1];
            std::array<double, 2> m = d > 1e-9 ? std::array<double, 2>{(a[0] + b[0]) / d, (a[1] + b[1]) / d} : b;
            const double len = std::hypot(m[0], m[1]);
            if (len > 8) {
                m[0] *= 8 / len;
                m[1] *= 8 / len;
            }
            mitre[i] = m;
        }
        // Columns around the contour: (point, 2D normal, u); a sharp corner gets two.
        struct Column {
            int point;
            std::array<double, 2> normal;
            double u;
        };
        QList<Column> cols;
        for (int i = 0; i <= n; ++i) {
            const int pi = i % n;
            const auto &prev = e[(pi + n - 1) % n], &next = e[pi];
            const double u = arc[i] / total;
            const double dot = prev[0] * next[0] + prev[1] * next[1];
            if (smooth(dot)) {
                const double x = prev[0] + next[0], y = prev[1] + next[1], l = std::hypot(x, y);
                cols.append({pi, l > 0 ? std::array<double, 2>{x / l, y / l} : next, u});
                continue;
            }
            if (i > 0)
                cols.append({pi, prev, u});
            if (i < n)
                cols.append({pi, next, u});
        }
        const int g = loopGroups.value(li);
        const std::array<float, 4> &sideColor = p.side;
        for (int k = 0; k < strips; ++k) {
            B.mesh.beginPrimitive(MeshPrimitive::TriangleStrip);
            const auto n0 = rowNormal(k, false), n1 = rowNormal(k, true);
            for (const Column &c : std::as_const(cols)) {
                for (int row = 0; row < 2; ++row) {
                    const ProfilePoint &pp = prof[k + row];
                    const auto &pn = row == 0 ? n0 : n1;
                    MeshVertex v;
                    v.px = float(L[c.point][0] + pp.o * mitre[c.point][0]);
                    v.py = float(L[c.point][1] + pp.o * mitre[c.point][1]);
                    v.pz = float(-pp.t);
                    double nx = pn[0] * c.normal[0], ny = pn[0] * c.normal[1], nz = pn[1];
                    const double nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                    if (nl > 0) {
                        nx /= nl;
                        ny /= nl;
                        nz /= nl;
                    }
                    v.nx = float(nx);
                    v.ny = float(ny);
                    v.nz = float(nz);
                    v.u = float(c.u);
                    v.v = float(D > 0 ? pp.t / D : 0);
                    tint(v, sideColor);
                    B.put(v, {float(-c.normal[1]), float(c.normal[0]), 0}, g);
                }
            }
            B.mesh.endPrimitive();
        }
    }

    Mesh out = std::move(B.mesh);
    QList<int> outG = std::move(B.groups);
    if (signedDepth < 0) {
        // Towards +z (PB4A§1.3 item 2): mirrored in z, every winding reversed.
        Mesh m;
        QList<int> mg;
        for (const MeshPrimitive &pr : std::as_const(out.primitives)) {
            m.beginPrimitive(pr.type);
            for (int i : reversedOrder(pr.type, pr.count)) {
                MeshVertex v = out.vertices[pr.first + i];
                v.pz = -v.pz;
                v.nz = -v.nz;
                m.add(v);
                m.tangents.append(out.tangents[pr.first + i]);
                mg.append(outG[pr.first + i]);
            }
            m.endPrimitive();
        }
        out = std::move(m);
        outG = std::move(mg);
    }
    out.vertexColors = flat.vertexColors && !colors;
    out.layoutKnown = flat.layoutKnown;
    out.note = flat.note;
    if (note && !note->isEmpty())
        out.note = out.note.isEmpty() ? *note : out.note + QStringLiteral("; ") + *note;
    if (outGroups)
        *outGroups = std::move(outG);
    return out;
}

} // namespace obc::render
