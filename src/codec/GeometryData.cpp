// Geometry objects and meshes (asset-data.md §3, AD§3; S§8.2).
#include "GeometryData.h"

#include "Bytes.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QDir>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace obc::codec {

namespace {

QByteArray u32le(quint32 v)
{
    QByteArray b(4, '\0');
    writeU32(b.data(), v);
    return b;
}

// <X <2003 <2004 [u32 count, u32 0]> <2005 <0005 data>>>> (AD§3.1, ES§4).
template<typename T> QList<T> readArray(const Element *holder, bool *present)
{
    QList<T> out;
    if (present)
        *present = holder != nullptr;
    const Element *list = holder ? holder->child(0x2003) : nullptr;
    const Element *data = list ? list->child(0x2005) : nullptr;
    const Element *blob = data ? data->child(Element::BlobId) : nullptr;
    if (!data)
        return out;
    // In a blob, or inline in 2005 (the bones and weights, 0764 / 0765).
    const QByteArray bytes = blob && blob->hasBlob ? blob->blob : data->payload();
    const qsizetype n = bytes.size() / qsizetype(sizeof(T));
    out.resize(n);
    if (n)
        std::memcpy(out.data(), bytes.constData(), size_t(n) * sizeof(T));
    return out;
}

template<typename T> Element writeArray(quint16 id, const QList<T> &values, qsizetype count)
{
    Element x(id);
    Element list(0x2003);
    list.appendChild(Element::leaf(0x2004, u32le(quint32(count)) + u32le(0)));
    Element data(0x2005);
    data.appendChild(Element::blobElement(QByteArray(reinterpret_cast<const char *>(values.constData()),
                                                     values.size() * qsizetype(sizeof(T)))));
    list.appendChild(std::move(data));
    x.appendChild(std::move(list));
    return x;
}

// As writeArray, with the data inline in 2005.
template<typename T> Element writeInlineArray(quint16 id, const QList<T> &values, qsizetype count)
{
    Element x(id);
    Element list(0x2003);
    list.appendChild(Element::leaf(0x2004, u32le(quint32(count)) + u32le(0)));
    list.appendChild(Element::leaf(0x2005, QByteArray(reinterpret_cast<const char *>(values.constData()), values.size() * qsizetype(sizeof(T)))));
    x.appendChild(std::move(list));
    return x;
}

using V3 = std::array<double, 3>;
V3 sub(const V3 &a, const V3 &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 cross(const V3 &a, const V3 &b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double len(const V3 &a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

V3 at3(const QList<float> &a, qsizetype i)
{
    return 3 * i + 2 < a.size() ? V3{a[3 * i], a[3 * i + 1], a[3 * i + 2]} : V3{0, 0, 0};
}

void set3(QList<float> &a, qsizetype i, const V3 &v)
{
    a[3 * i] = float(v[0]);
    a[3 * i + 1] = float(v[1]);
    a[3 * i + 2] = float(v[2]);
}

} // namespace

// --- mesh --------------------------------------------------------------------------

qint16 GeomMesh::snorm(float v)
{
    // Truncated toward zero, not rounded (0.99997 → 32766 in the store's
    // buffers; AD§3.2 says round, QUESTIONS.md R2i-1).
    return qint16(std::clamp(v, -1.0f, 1.0f) * 32767.0f); // in f32
}

std::optional<GeomMesh> GeomMesh::decode(const Element *e)
{
    if (!e || e->id != 0x0750)
        return std::nullopt;
    GeomMesh m;
    bool present = false;
    m.indices = readArray<quint32>(e->child(0x0755), &present);
    m.positions = readArray<float>(e->child(0x0756), &present);
    if (!present)
        return std::nullopt;
    m.normals = readArray<float>(e->child(0x0757), &m.hasNormals);
    m.tangents = readArray<float>(e->child(0x0758), &m.hasTangents);
    m.uv1 = readArray<float>(e->child(0x075A), &m.hasUv1);
    m.uv2 = readArray<float>(e->child(0x075B), &m.hasUv2);
    bool coloured = false;
    m.vertexColors = readArray<float>(e->child(0x7F08), &coloured);
    bool skinned = false;
    m.skinBones = readArray<qint32>(e->child(0x0764), &skinned);
    m.skinWeights = readArray<float>(e->child(0x0765), &skinned);
    if (const Element *x = e->child(0x0766); x && x->payloadSize() >= 1)
        m.unknown0766 = quint8(x->payload().at(0));
    if (const Element *f = e->child(0x0751); f && f->payloadSize() >= 1)
        m.flags = quint8(f->payload().at(0));
    if (const Element *n = e->child(0x0610); n && n->payloadSize() >= 6) {
        const QByteArray p = n->payload();
        for (int i = 0; i < 3; ++i)
            m.meanNormal[size_t(i)] = qint16(quint16(quint8(p[2 * i])) | quint16(quint8(p[2 * i + 1])) << 8);
    }
    if (const Element *d = e->child(0x0752))
        if (const Element *blob = d->child(Element::BlobId); blob && blob->hasBlob)
            m.drawBuffer = blob->blob;
    return m;
}

Element GeomMesh::encode() const
{
    Element e(0x0750);
    const qsizetype n = vertexCount();
    if (arraysPresent) {
        e.appendChild(writeArray(0x0755, indices, indices.size()));
        e.appendChild(writeArray(0x0756, positions, n));
    }
    if (hasNormals)
        e.appendChild(writeArray(0x0757, normals, n));
    if (hasTangents)
        e.appendChild(writeArray(0x0758, tangents, n));
    if (hasUv1)
        e.appendChild(writeArray(0x075A, uv1, n));
    if (hasUv2)
        e.appendChild(writeArray(0x075B, uv2, n));
    if (!vertexColors.isEmpty())
        e.appendChild(writeArray(0x7F08, vertexColors, n));
    if (!skinBones.isEmpty())
        e.appendChild(writeInlineArray(0x0764, skinBones, n));
    if (!skinWeights.isEmpty())
        e.appendChild(writeInlineArray(0x0765, skinWeights, n));
    e.appendChild(Element::leaf(0x0766, QByteArray(1, char(unknown0766))));
    e.appendChild(Element::leaf(0x0751, QByteArray(1, char(flags))));
    QByteArray mn(6, '\0');
    for (int i = 0; i < 3; ++i) {
        mn[2 * i] = char(quint16(meanNormal[size_t(i)]) & 0xff);
        mn[2 * i + 1] = char(quint16(meanNormal[size_t(i)]) >> 8);
    }
    e.appendChild(Element::leaf(0x0610, mn));
    Element d = Element::leaf(0x0752, u32le(quint32(drawBuffer.size() / 4)));
    d.appendChild(Element::blobElement(drawBuffer));
    e.appendChild(std::move(d));
    return e;
}

void GeomMesh::deriveFlags()
{
    flags = FlagPositions | (hasUv1 ? FlagUvTangents : 0) | (!skinBones.isEmpty() && !skinWeights.isEmpty() ? FlagSkin : 0);
}

void GeomMesh::deriveMeanNormal()
{
    // AD§3.1 calls 0610 the mean normal; in every stored mesh (25 base meshes
    // of the store, ours, the user scene) it is the normal of the LAST
    // vertex, snorm-truncated (QUESTIONS.md R2i-1).
    const qsizetype n = vertexCount();
    const V3 v = n > 0 ? at3(normals, n - 1) : V3{0, 0, 0};
    meanNormal = {snorm(float(v[0])), snorm(float(v[1])), snorm(float(v[2]))};
}

namespace {

DrawVertex drawVertex(const GeomMesh &m, qsizetype i)
{
    DrawVertex v;
    if (2 * i + 1 < m.uv1.size()) {
        v.uv[0] = GeomMesh::snorm(m.uv1[2 * i]);
        v.uv[1] = GeomMesh::snorm(m.uv1[2 * i + 1]);
    }
    for (int k = 0; k < 3; ++k) {
        if (3 * i + k < m.normals.size())
            v.normal[size_t(k)] = GeomMesh::snorm(m.normals[3 * i + k]);
        if (3 * i + k < m.tangents.size())
            v.tangent[size_t(k)] = GeomMesh::snorm(m.tangents[3 * i + k]);
        if (3 * i + k < m.positions.size())
            v.position[size_t(k)] = m.positions[3 * i + k];
    }
    if (4 * i + 3 < m.skinBones.size() && 4 * i + 3 < m.skinWeights.size())
        for (int k = 0; k < 4; ++k) {
            v.bones[size_t(k)] = qint16(m.skinBones[4 * i + k]);
            v.weights[size_t(k)] = quint16(std::lround(std::clamp(double(m.skinWeights[4 * i + k]), 0.0, 1.0) * 65535.0));
        }
    return v;
}

} // namespace

QList<DrawGroup> GeomMesh::triangleGroups() const
{
    DrawGroup g;
    g.primitive = DrawGroup::Triangles;
    g.vertices.reserve(indices.size());
    const qsizetype n = vertexCount();
    for (quint32 i : indices)
        g.vertices.append(i < quint32(n) ? drawVertex(*this, qsizetype(i)) : DrawVertex{});
    return {g};
}

void GeomMesh::deriveFields()
{
    deriveFlags();
    deriveMeanNormal();
    drawBuffer = encodeDrawBuffer(triangleGroups(), flags);
}

bool GeomMesh::normalsAllZero() const
{
    for (float v : normals)
        if (v != 0)
            return false;
    return true;
}

void GeomMesh::computeNormals()
{
    const qsizetype n = vertexCount();
    QList<double> acc(3 * n, 0.0);
    for (qsizetype t = 0; t + 2 < indices.size(); t += 3) {
        const quint32 a = indices[t], b = indices[t + 1], c = indices[t + 2];
        if (a >= quint32(n) || b >= quint32(n) || c >= quint32(n))
            continue;
        const V3 f = cross(sub(at3(positions, b), at3(positions, a)), sub(at3(positions, c), at3(positions, a)));
        for (quint32 v : {a, b, c})
            for (int k = 0; k < 3; ++k)
                acc[3 * v + k] += f[size_t(k)];
    }
    normals.resize(3 * n);
    for (qsizetype i = 0; i < n; ++i) {
        const V3 s{acc[3 * i], acc[3 * i + 1], acc[3 * i + 2]};
        const double l = len(s);
        set3(normals, i, l > 0 ? V3{s[0] / l, s[1] / l, s[2] / l} : V3{0, 0, 1});
    }
    hasNormals = true;
}

void GeomMesh::computeTangents()
{
    const qsizetype n = vertexCount();
    tangents.fill(0.0f, 3 * n);
    hasTangents = true;
    if (uv1.size() < 2 * n)
        return;
    QList<double> b(3 * n, 0.0);
    for (qsizetype t = 0; t + 2 < indices.size(); t += 3) {
        const quint32 i0 = indices[t], i1 = indices[t + 1], i2 = indices[t + 2];
        if (i0 >= quint32(n) || i1 >= quint32(n) || i2 >= quint32(n))
            continue;
        const V3 e1 = sub(at3(positions, i1), at3(positions, i0)), e2 = sub(at3(positions, i2), at3(positions, i0));
        const double du1 = double(uv1[2 * i1]) - uv1[2 * i0], dv1 = double(uv1[2 * i1 + 1]) - uv1[2 * i0 + 1];
        const double du2 = double(uv1[2 * i2]) - uv1[2 * i0], dv2 = double(uv1[2 * i2 + 1]) - uv1[2 * i0 + 1];
        const double det = du1 * dv2 - du2 * dv1;
        if (std::abs(det) < 1e-20)
            continue;
        // dP/dv (the direction of increasing v).
        const V3 bv{(e2[0] * du1 - e1[0] * du2) / det, (e2[1] * du1 - e1[1] * du2) / det, (e2[2] * du1 - e1[2] * du2) / det};
        for (quint32 v : {i0, i1, i2})
            for (int k = 0; k < 3; ++k)
                b[3 * v + k] += bv[size_t(k)];
    }
    for (qsizetype i = 0; i < n; ++i) {
        const V3 bi{b[3 * i], b[3 * i + 1], b[3 * i + 2]};
        const V3 t = cross(bi, at3(normals, i));
        const double l = len(t);
        if (l > 0)
            set3(tangents, i, {t[0] / l, t[1] / l, t[2] / l});
    }
}

QByteArray GeomMesh::encodeDrawBuffer(const QList<DrawGroup> &groups, quint8 flags)
{
    const bool uv = (flags & FlagUvTangents) != 0, skin = (flags & FlagSkin) != 0;
    const qsizetype stride = (uv ? 32 : 20) + (skin ? 16 : 0);
    qsizetype total = 0;
    for (const DrawGroup &g : groups)
        total += 8 + stride * g.vertices.size();
    QByteArray out(total, '\0');
    char *p = out.data();
    auto put16 = [&p](qint16 v) {
        p[0] = char(quint16(v) & 0xff);
        p[1] = char(quint16(v) >> 8);
        p += 2;
    };
    for (const DrawGroup &g : groups) {
        writeU32(p, g.primitive);
        writeU32(p + 4, quint32(g.vertices.size()));
        p += 8;
        for (const DrawVertex &v : g.vertices) {
            if (uv) {
                put16(v.uv[0]);
                put16(v.uv[1]);
            }
            for (qint16 c : v.normal)
                put16(c);
            if (uv)
                for (qint16 c : v.tangent)
                    put16(c);
            if (skin) {
                for (qint16 c : v.bones)
                    put16(c);
                for (quint16 c : v.weights)
                    put16(qint16(c));
            }
            std::memcpy(p, v.position.data(), 12);
            p += 12;
        }
    }
    return out;
}

QList<DrawGroup> GeomMesh::decodeDrawBuffer(const QByteArray &buffer, quint8 flags, bool *ok)
{
    const bool uv = (flags & FlagUvTangents) != 0, skin = (flags & FlagSkin) != 0;
    const qsizetype stride = (uv ? 32 : 20) + (skin ? 16 : 0);
    QList<DrawGroup> out;
    ByteReader r(buffer);
    auto get16 = [&r] { return qint16(r.u16()); };
    while (r.ok() && r.remaining() >= 8) {
        DrawGroup g;
        g.primitive = r.u32();
        const quint32 count = r.u32();
        if (!r.has(qsizetype(count) * stride)) {
            r.fail();
            break;
        }
        g.vertices.resize(count);
        for (DrawVertex &v : g.vertices) {
            if (uv) {
                v.uv[0] = get16();
                v.uv[1] = get16();
            }
            for (qint16 &c : v.normal)
                c = get16();
            if (uv)
                for (qint16 &c : v.tangent)
                    c = get16();
            if (skin) {
                for (qint16 &c : v.bones)
                    c = get16();
                for (quint16 &c : v.weights)
                    c = quint16(get16());
            }
            const QByteArrayView pos = r.bytes(12);
            if (pos.size() == 12)
                std::memcpy(v.position.data(), pos.data(), 12);
        }
        out.append(std::move(g));
    }
    const bool good = r.ok() && r.remaining() == 0;
    if (ok)
        *ok = good;
    return good ? out : QList<DrawGroup>{};
}

QList<DrawGroup> GeomMesh::drawGroups(bool *ok) const
{
    return decodeDrawBuffer(drawBuffer, flags, ok);
}

GeomMesh GeomMesh::levelZero(const GeomMesh &baseMesh)
{
    GeomMesh m = baseMesh;
    if (!m.hasNormals || m.normals.size() < m.positions.size() || m.normalsAllZero())
        m.computeNormals();
    const qsizetype nt = m.triangleCount();
    const qsizetype nv = m.vertexCount();
    // Edge → triangles, by vertex index.
    auto key = [](quint32 a, quint32 b) { return (quint64(std::min(a, b)) << 32) | std::max(a, b); };
    QHash<quint64, QList<qsizetype>> edges;
    edges.reserve(nt * 3);
    for (qsizetype t = 0; t < nt; ++t)
        for (int k = 0; k < 3; ++k)
            edges[key(m.indices[3 * t + k], m.indices[3 * t + (k + 1) % 3])].append(t);
    std::vector<char> used(size_t(nt), 0);
    std::vector<qsizetype> mark(size_t(nt), -1); // trial membership (start id)
    // The next triangle with the ordered edge a → b, its third vertex in *x.
    auto next = [&](quint32 a, quint32 b, qsizetype trial, quint32 *x) -> qsizetype {
        auto it = edges.constFind(key(a, b));
        if (it == edges.cend())
            return -1;
        for (qsizetype t : *it) {
            if (used[size_t(t)] || mark[size_t(t)] == trial)
                continue;
            for (int k = 0; k < 3; ++k)
                if (m.indices[3 * t + k] == a && m.indices[3 * t + (k + 1) % 3] == b) {
                    *x = m.indices[3 * t + (k + 2) % 3];
                    return t;
                }
        }
        return -1;
    };
    auto grow = [&](qsizetype start, int rot, qsizetype trial, QList<quint32> *strip, QList<qsizetype> *tris) {
        strip->clear();
        tris->clear();
        for (int k = 0; k < 3; ++k)
            strip->append(m.indices[3 * start + (rot + k) % 3]);
        tris->append(start);
        mark[size_t(start)] = trial;
        for (;;) {
            const quint32 p = (*strip)[strip->size() - 2], q = strip->back();
            const bool even = tris->size() % 2 == 0;
            quint32 x = 0;
            const qsizetype t = even ? next(p, q, trial, &x) : next(q, p, trial, &x);
            if (t < 0)
                break;
            strip->append(x);
            tris->append(t);
            mark[size_t(t)] = trial;
        }
    };
    QList<QList<quint32>> strips;
    qsizetype trial = 0;
    for (qsizetype t = 0; t < nt; ++t) {
        if (used[size_t(t)])
            continue;
        QList<quint32> best, strip;
        QList<qsizetype> bestTris, tris;
        for (int rot = 0; rot < 3; ++rot) {
            grow(t, rot, trial++, &strip, &tris);
            if (tris.size() > bestTris.size()) {
                best = strip;
                bestTris = tris;
            }
            if (tris.size() == 1 && rot == 0 && edges.value(key(strip[1], strip[2])).size() <= 1
                && edges.value(key(strip[0], strip[1])).size() <= 1 && edges.value(key(strip[2], strip[0])).size() <= 1)
                break; // an isolated triangle
        }
        for (qsizetype u : bestTris)
            used[size_t(u)] = 1;
        strips.append(best);
    }
    GeomMesh out;
    out.hasNormals = true;
    out.hasTangents = m.hasTangents;
    out.hasUv1 = m.hasUv1;
    out.hasUv2 = m.hasUv2;
    out.unknown0766 = m.unknown0766;
    QList<DrawGroup> groups;
    for (const QList<quint32> &s : strips) {
        const quint32 first = quint32(out.vertexCount());
        DrawGroup g;
        g.primitive = DrawGroup::TriangleStrip;
        for (quint32 v : s) {
            if (v >= quint32(nv))
                v = 0;
            for (int k = 0; k < 3; ++k) {
                out.positions.append(m.positions.value(3 * v + k));
                out.normals.append(m.normals.value(3 * v + k));
                if (out.hasTangents)
                    out.tangents.append(m.tangents.value(3 * v + k));
            }
            for (int k = 0; k < 2; ++k) {
                if (out.hasUv1)
                    out.uv1.append(m.uv1.value(2 * v + k));
                if (out.hasUv2)
                    out.uv2.append(m.uv2.value(2 * v + k));
            }
            g.vertices.append(drawVertex(m, qsizetype(v)));
        }
        for (qsizetype k = 0; k + 2 < s.size(); ++k) {
            const quint32 a = first + quint32(k);
            if (k % 2 == 0)
                out.indices << a << a + 1 << a + 2;
            else
                out.indices << a << a + 2 << a + 1;
        }
        groups.append(std::move(g));
    }
    out.deriveFlags();
    out.deriveMeanNormal();
    // Up to 4 strips are drawn as strips; more as one triangle list expanded
    // from the level-0 indices (store meshes: 1–2 strips kept, 5 … 49 strips
    // written as a triangle group; the threshold between is not sampled) [I].
    out.drawBuffer = encodeDrawBuffer(groups.size() <= MaxStripGroups ? groups : out.triangleGroups(), out.flags);
    return out;
}

// --- geometry object ------------------------------------------------------------------

std::optional<GeomObject> GeomObject::decode(const Element *g)
{
    if (!g || g->id != 0x0581)
        return std::nullopt;
    GeomObject o;
    o.el = g;
    if (const Element *n = g->child(0x0522)) {
        ByteReader r(n->payload());
        o.name = r.string16();
    }
    if (const Element *k = g->child(0x0572); k && k->payloadSize() >= 4)
        o.kind = readU32(k->payload().constData());
    if (const Element *inner = g->path({0x0580, 0x0580})) {
        if (const Element *b = inner->path({0x051E, 0x0750}))
            o.base = GeomMesh::decode(b);
        if (const Element *lod = inner->child(0x0527))
            for (const Element &e : lod->children)
                if (e.id == 0x0001 && e.payloadSize() >= 4 && readU32(e.payload().constData()) == 0)
                    if (const Element *m = e.child(0x0750))
                        o.level0 = GeomMesh::decode(m);
    }
    o.tree = g->child(0x07C0);
    o.directors = g->path({0x0587, 0x042D});
    if (const Element *pv = g->child(0x058A)) {
        // Pairs <070C string> <0709 <04E1 …>>.
        QString path;
        for (const Element &e : pv->children) {
            if (e.id == 0x070C) {
                ByteReader r(e.payload());
                path = QString::fromUtf8(r.string16());
            } else if (e.id == 0x0709) {
                o.pluginValues.append({path, e.child(0x04E1)});
                path.clear();
            }
        }
    }
    if (const Element *f = g->child(0x1820); f && f->payloadSize() >= 4)
        o.contentFlags = readU32(f->payload().constData());
    return o;
}

namespace {

void reencode(Element &e, int *count, bool *ok)
{
    for (Element &c : e.children) {
        if (c.id == 0x0750) {
            ++*count;
            if (auto m = GeomMesh::decode(&c))
                c = m->encode();
            else
                *ok = false;
            continue;
        }
        reencode(c, count, ok);
    }
}

} // namespace

QByteArray roundTripGeometryData(QByteArrayView data, int *meshes, QString *error)
{
    ParseResult pr = ElementStream::parse(data);
    if (!pr.ok) {
        if (error)
            *error = pr.error;
        return {};
    }
    int count = 0;
    bool ok = true;
    reencode(pr.root, &count, &ok);
    if (meshes)
        *meshes = count;
    if (!ok && error)
        *error = QStringLiteral("a mesh 0750 without positions");
    return ElementStream::serialize(pr.root);
}

// --- OBJ import ----------------------------------------------------------------------

namespace {

struct ObjCorner {
    int v = -1, t = -1, n = -1;
    bool operator==(const ObjCorner &o) const { return v == o.v && t == o.t && n == o.n; }
};
size_t qHash(const ObjCorner &c, size_t seed = 0) { return ::qHash((qint64(c.v) * 0x9E3779B1) ^ (qint64(c.t) << 21) ^ (qint64(c.n) << 42), seed); }

struct ObjGroupSrc {
    QString name;
    QString material;
    QList<QList<ObjCorner>> faces;
};

std::array<float, 4> rgb(const QList<QByteArray> &tok)
{
    std::array<float, 4> c{0, 0, 0, 1};
    for (int i = 0; i < 3 && i + 1 < tok.size(); ++i)
        c[size_t(i)] = tok[i + 1].toFloat();
    if (tok.size() == 2) // `Kd 0.5`: grey
        c[1] = c[2] = c[0];
    return c;
}

QHash<QString, ImportMaterial> parseMtl(const QByteArray &text)
{
    struct Raw {
        std::optional<std::array<float, 4>> ka, kd, ks;
        std::optional<float> ns;
        QString mapKd;
    };
    QHash<QString, Raw> raw;
    QString current;
    for (QByteArray line : text.split('\n')) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QList<QByteArray> tok = line.simplified().split(' ');
        const QByteArray &k = tok[0];
        if (k == "newmtl") {
            current = QString::fromUtf8(line.mid(6).trimmed());
            raw.insert(current, Raw{});
        } else if (!current.isEmpty()) {
            Raw &r = raw[current];
            if (k == "Ka")
                r.ka = rgb(tok);
            else if (k == "Kd")
                r.kd = rgb(tok);
            else if (k == "Ks")
                r.ks = rgb(tok);
            else if (k == "Ns" && tok.size() > 1)
                r.ns = tok[1].toFloat();
            else if (k == "map_Kd" && tok.size() > 1)
                r.mapKd = QString::fromUtf8(tok.last()); // options (-s …) precede the file name
            // `d` (dissolve) is ignored by the original (AD§3.3).
        }
    }
    QHash<QString, ImportMaterial> out;
    for (auto it = raw.cbegin(); it != raw.cend(); ++it) {
        const Raw &r = it.value();
        ImportMaterial m;
        const std::array<float, 4> kd = r.kd.value_or(std::array<float, 4>{0.8f, 0.8f, 0.8f, 1}); // [I] Kd missing
        m.diffuse = kd;
        m.ambient = r.ka.value_or(std::array<float, 4>{0.25f * kd[0], 0.25f * kd[1], 0.25f * kd[2], 1});
        m.specular = r.ks.value_or(std::array<float, 4>{1, 1, 1, 1});
        m.shininess = 0.64f * r.ns.value_or(100.0f);
        m.diffuseMap = r.mapKd;
        out.insert(it.key(), m);
    }
    return out;
}

int objIndex(const QByteArray &s, int count)
{
    if (s.isEmpty())
        return -1;
    bool ok = false;
    const int i = s.toInt(&ok);
    if (!ok || i == 0)
        return -1;
    const int r = i > 0 ? i - 1 : count + i;
    return r >= 0 && r < count ? r : -1;
}

} // namespace

std::optional<ImportResult> importObjText(const QByteArray &obj, const QHash<QString, QByteArray> &mtlFiles, QString *error)
{
    QList<V3> v, n;
    QList<std::array<double, 2>> t;
    QList<ObjGroupSrc> groups;
    QHash<QString, int> groupIndex;
    QHash<QString, ImportMaterial> materials;
    int current = -1;
    QString currentMaterial;
    auto groupNamed = [&](const QString &name) {
        auto it = groupIndex.constFind(name);
        if (it != groupIndex.cend())
            return *it;
        groups.append(ObjGroupSrc{name, currentMaterial, {}});
        groupIndex.insert(name, int(groups.size()) - 1);
        return int(groups.size()) - 1;
    };
    // Faces refer to the vertices read so far (relative indices too).
    for (QByteArray line : obj.split('\n')) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QList<QByteArray> tok = line.simplified().split(' ');
        const QByteArray &k = tok[0];
        if (k == "v" && tok.size() >= 4)
            v.append({tok[1].toDouble(), tok[2].toDouble(), tok[3].toDouble()}); // colours (r g b) ignored
        else if (k == "vt" && tok.size() >= 2)
            t.append({tok[1].toDouble(), tok.size() > 2 ? tok[2].toDouble() : 0.0});
        else if (k == "vn" && tok.size() >= 4)
            n.append({tok[1].toDouble(), tok[2].toDouble(), tok[3].toDouble()});
        else if (k == "g" || k == "o") {
            const QString name = tok.size() > 1 ? QString::fromUtf8(line.mid(k.size()).trimmed()) : QStringLiteral("default");
            current = groupNamed(name);
            if (!currentMaterial.isEmpty() && groups[current].faces.isEmpty())
                groups[current].material = currentMaterial;
        } else if (k == "usemtl") {
            currentMaterial = QString::fromUtf8(line.mid(6).trimmed());
            if (current >= 0)
                groups[current].material = currentMaterial;
        } else if (k == "mtllib") {
            for (int i = 1; i < tok.size(); ++i) {
                const QString file = QString::fromUtf8(tok[i]);
                if (mtlFiles.contains(file))
                    materials.insert(parseMtl(mtlFiles.value(file)));
            }
        } else if (k == "f" && tok.size() >= 4) {
            if (current < 0)
                current = groupNamed(QStringLiteral("default"));
            QList<ObjCorner> face;
            for (int i = 1; i < tok.size(); ++i) {
                const QList<QByteArray> p = tok[i].split('/');
                ObjCorner c;
                c.v = objIndex(p.value(0), int(v.size()));
                c.t = objIndex(p.value(1), int(t.size()));
                c.n = objIndex(p.value(2), int(n.size()));
                if (c.v < 0) {
                    face.clear();
                    break;
                }
                face.append(c);
            }
            if (face.size() >= 3)
                groups[current].faces.append(face);
        }
    }
    groups.removeIf([](const ObjGroupSrc &g) { return g.faces.isEmpty(); });
    if (groups.isEmpty()) {
        if (error)
            *error = QStringLiteral("the file has no faces");
        return std::nullopt;
    }
    // Bounding boxes of the whole file and of each group, over the vertices the faces use.
    auto boxOf = [&](const QList<QList<ObjCorner>> &faces, V3 *lo, V3 *hi) {
        *lo = {std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        *hi = {-lo->at(0), -lo->at(1), -lo->at(2)};
        for (const auto &f : faces)
            for (const ObjCorner &c : f)
                for (int k = 0; k < 3; ++k) {
                    (*lo)[size_t(k)] = std::min((*lo)[size_t(k)], v[c.v][size_t(k)]);
                    (*hi)[size_t(k)] = std::max((*hi)[size_t(k)], v[c.v][size_t(k)]);
                }
    };
    V3 flo, fhi;
    {
        QList<QList<ObjCorner>> all;
        for (const ObjGroupSrc &g : groups)
            all += g.faces;
        boxOf(all, &flo, &fhi);
    }
    double e = std::max({fhi[0] - flo[0], fhi[1] - flo[1], fhi[2] - flo[2]});
    if (!(e > 0))
        e = 100; // a point: no scaling [I]
    const double k = 100.0 / e;
    ImportResult out;
    for (int i = 0; i < 3; ++i) {
        out.unifyScaling[size_t(i)] = k;
        out.unifyPosition[size_t(i)] = -(flo[size_t(i)] + fhi[size_t(i)]) / 2 * k;
    }
    for (const ObjGroupSrc &src : groups) {
        ImportGroup g;
        g.name = src.name;
        V3 lo, hi;
        boxOf(src.faces, &lo, &hi);
        const V3 c{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
        g.position = c;
        g.scaling = {e / 100, e / 100, e / 100};
        g.material = materials.value(src.material, ImportMaterial{});
        bool anyUv = false;
        for (const auto &f : src.faces)
            for (const ObjCorner &cc : f)
                anyUv = anyUv || cc.t >= 0;
        GeomMesh &m = g.base;
        m.hasUv1 = anyUv;
        QHash<ObjCorner, quint32> vertexOf;
        for (const auto &f : src.faces) {
            QList<quint32> idx;
            for (const ObjCorner &cc : f) {
                auto it = vertexOf.constFind(cc);
                if (it == vertexOf.cend()) {
                    const quint32 vi = quint32(m.vertexCount());
                    for (int d = 0; d < 3; ++d) {
                        m.positions.append(float((v[cc.v][size_t(d)] - c[size_t(d)]) * k));
                        m.normals.append(cc.n >= 0 ? float(n[cc.n][size_t(d)]) : 0.0f);
                    }
                    if (anyUv) {
                        m.uv1.append(cc.t >= 0 ? float(t[cc.t][0]) : 0.0f);
                        m.uv1.append(cc.t >= 0 ? float(t[cc.t][1]) : 0.0f);
                    }
                    it = vertexOf.insert(cc, vi);
                }
                idx.append(*it);
            }
            for (qsizetype j = 1; j + 1 < idx.size(); ++j) // fan (0 1 2) (0 2 3) … (AD§3.1)
                m.indices << idx[0] << idx[j] << idx[j + 1];
        }
        if (anyUv)
            m.computeTangents();
        m.deriveFields();
        g.level0 = GeomMesh::levelZero(m);
        out.groups.append(std::move(g));
    }
    return out;
}

std::optional<ImportResult> importObj(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("cannot open %1: %2").arg(path, f.errorString());
        return std::nullopt;
    }
    const QByteArray obj = f.readAll();
    QHash<QString, QByteArray> mtl;
    const QDir dir = QFileInfo(path).absoluteDir();
    for (const QByteArray &line : obj.split('\n')) {
        const QList<QByteArray> tok = line.simplified().split(' ');
        if (tok.value(0) != "mtllib")
            continue;
        for (int i = 1; i < tok.size(); ++i) {
            QFile m(dir.filePath(QString::fromUtf8(tok[i])));
            if (m.open(QIODevice::ReadOnly))
                mtl.insert(QString::fromUtf8(tok[i]), m.readAll());
        }
    }
    return importObjText(obj, mtl, error);
}

} // namespace obc::codec
