#include "Geometry.h"

#include "codec/GeometryData.h"

#include "RenderMath.h"

#include "codec/AssetData.h"
#include "codec/SceneData.h"

#include <QSemaphore>
#include <QSet>
#include <QThread>
#include <QThreadPool>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace obc::render {

quint64 Mesh::contentKey() const
{
    quint64 k = cachedKey.load(std::memory_order_relaxed);
    if (k)
        return k;
    k = qHashBits(vertices.constData(), size_t(vertices.size()) * sizeof(MeshVertex), 0x9E3779B97F4A7C15ull);
    k = qHashBits(primitives.constData(), size_t(primitives.size()) * sizeof(MeshPrimitive), k);
    if (!tangents.isEmpty())
        k = qHashBits(tangents.constData(), size_t(tangents.size()) * sizeof(tangents[0]), k);
    k ^= (quint64(vertices.size()) << 32) ^ quint64(primitives.size());
    k = k ? k : 1;
    cachedKey.store(k, std::memory_order_relaxed);
    return k;
}

// --- mesh basics ---------------------------------------------------------------------

void BoundingBox::add(double x, double y, double z)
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

BoundingBox Mesh::bounds() const
{
    BoundingBox b;
    for (const MeshVertex &v : vertices)
        b.add(v.px, v.py, v.pz);
    return b;
}

int Mesh::add(const MeshVertex &v)
{
    vertices.append(v);
    if (v.a < 1.0f)
        vertexAlpha = true;
    return int(vertices.size()) - 1;
}

void Mesh::beginPrimitive(MeshPrimitive::Type type)
{
    MeshPrimitive p;
    p.type = type;
    p.first = int(vertices.size());
    primitives.append(p);
}

void Mesh::endPrimitive()
{
    if (!primitives.isEmpty())
        primitives.last().count = int(vertices.size()) - primitives.last().first;
}

QList<quint32> Mesh::triangleIndices() const
{
    QList<quint32> out;
    for (const MeshPrimitive &p : primitives) {
        const quint32 f = quint32(p.first);
        switch (p.type) {
        case MeshPrimitive::TriangleStrip:
            for (int i = 0; i + 2 < p.count; ++i) {
                // Keep a consistent winding along the strip.
                if (i % 2 == 0)
                    out << f + quint32(i) << f + quint32(i + 1) << f + quint32(i + 2);
                else
                    out << f + quint32(i + 1) << f + quint32(i) << f + quint32(i + 2);
            }
            break;
        case MeshPrimitive::TriangleFan:
            for (int i = 1; i + 1 < p.count; ++i)
                out << f << f + quint32(i) << f + quint32(i + 1);
            break;
        case MeshPrimitive::Triangles:
            for (int i = 0; i + 2 < p.count; i += 3)
                out << f + quint32(i) << f + quint32(i + 1) << f + quint32(i + 2);
            break;
        }
    }
    return out;
}

QList<quint32> Mesh::edgeIndices() const
{
    const QList<quint32> tri = triangleIndices();
    QSet<quint64> seen;
    QList<quint32> out;
    auto addEdge = [&](quint32 a, quint32 b) {
        const MeshVertex &va = vertices[a], &vb = vertices[b];
        if (va.px == vb.px && va.py == vb.py && va.pz == vb.pz)
            return; // degenerate
        const quint64 key = (quint64(std::min(a, b)) << 32) | std::max(a, b);
        if (seen.contains(key))
            return;
        seen.insert(key);
        out << a << b;
    };
    for (qsizetype i = 0; i + 2 < tri.size(); i += 3) {
        addEdge(tri[i], tri[i + 1]);
        addEdge(tri[i + 1], tri[i + 2]);
        addEdge(tri[i + 2], tri[i]);
    }
    return out;
}

// --- parameters ----------------------------------------------------------------------

PluginParams PluginParams::fromPlugin(const codec::ScenePlugin &plugin)
{
    PluginParams p;
    for (const codec::ScenePluginParam &param : plugin.params) {
        const QString name = codec::fieldText(param.name);
        const QString type = param.typeName();
        if (!param.valueEl)
            continue;
        if (type == QLatin1String("float"))
            p.m_num.insert(name, param.toFloat());
        else if (type == QLatin1String("int") || type == QLatin1String("radio") || type == QLatin1String("dropdown"))
            p.m_num.insert(name, param.toInt());
        else if (type == QLatin1String("bool"))
            p.m_num.insert(name, param.toBool() ? 1 : 0);
        else if (type == QLatin1String("color") && param.value.size() == 4) // bytes r g b a (S§8.5)
            p.m_color.insert(name, {quint8(param.value[0]) / 255.0f, quint8(param.value[1]) / 255.0f,
                                    quint8(param.value[2]) / 255.0f, quint8(param.value[3]) / 255.0f});
        else if (type == QLatin1String("string") || type == QLatin1String("text") || type == QLatin1String("image")
                 || type == QLatin1String("container") || type == QLatin1String("file"))
            p.m_text.insert(name, param.toText());
        else if (type == QLatin1String("list") || type == QLatin1String("data"))
            p.m_num.insert(name, param.toInt());
    }
    return p;
}

QByteArray PluginParams::fingerprint() const
{
    QByteArray out;
    QStringList keys = m_num.keys();
    keys.sort();
    for (const QString &k : keys) {
        const double v = m_num.value(k);
        out += k.toUtf8() + '=' + QByteArray(reinterpret_cast<const char *>(&v), sizeof v) + ';';
    }
    keys = m_color.keys();
    keys.sort();
    for (const QString &k : keys) {
        const auto c = m_color.value(k);
        out += k.toUtf8() + '=' + QByteArray(reinterpret_cast<const char *>(c.data()), sizeof c) + ';';
    }
    keys = m_text.keys();
    keys.sort();
    for (const QString &k : keys)
        out += k.toUtf8() + '=' + m_text.value(k).toUtf8() + '\x1f';
    return out;
}

double PluginParams::number(const QString &name, double fallback) const
{
    return m_num.value(name, fallback);
}

std::array<float, 4> PluginParams::color(const QString &name, std::array<float, 4> fallback) const
{
    return m_color.value(name, fallback);
}

namespace {

using P = MeshPrimitive;

MeshVertex vtx(double x, double y, double z, double u, double v, Vec3d n = {0, 0, 1})
{
    MeshVertex m;
    m.px = float(x);
    m.py = float(y);
    m.pz = float(z);
    m.nx = float(n.x);
    m.ny = float(n.y);
    m.nz = float(n.z);
    m.u = float(u);
    m.v = float(v);
    return m;
}

} // namespace

Mesh imageQuad(QSize imageSize)
{
    // RP§13: the width is always 100 (also for tall images), no rounding.
    const double h = !imageSize.isEmpty() ? 50.0 * imageSize.height() / imageSize.width() : 50.0;
    Mesh m;
    m.beginPrimitive(P::TriangleStrip);
    m.add(vtx(-50, h, 0, 0, 1));
    m.add(vtx(-50, -h, 0, 0, 0));
    m.add(vtx(50, h, 0, 1, 1));
    m.add(vtx(50, -h, 0, 1, 0));
    m.endPrimitive();
    return m;
}

Mesh skinnedMesh(const Mesh &base, const QList<float> &matrices)
{
    // The vertex arrays are written by the workers (each copies its part of the base and
    // deforms it): copying them here first cost as much as the skinning itself.
    Mesh m;
    m.primitives = base.primitives;
    m.skinBones = base.skinBones;
    m.skinWeights = base.skinWeights;
    m.vertexColors = base.vertexColors;
    m.vertexAlpha = base.vertexAlpha;
    m.vertexTint = base.vertexTint;
    m.layoutKnown = base.layoutKnown;
    m.note = base.note;
    const qsizetype total = base.vertices.size();
    const qsizetype bones = matrices.size() / 16;
    const qsizetype count = std::min({total, base.skinBones.size(), base.skinWeights.size()});
    const bool tangents = base.tangents.size() == total;
    m.vertices.resizeForOverwrite(total);
    if (tangents)
        m.tangents.resizeForOverwrite(total);
    else
        m.tangents = base.tangents;
    MeshVertex *vertices = m.vertices.data();
    std::array<float, 3> *tangent = tangents ? m.tangents.data() : nullptr;
    const MeshVertex *baseVertices = base.vertices.constData();
    const std::array<float, 3> *baseTangent = tangents ? base.tangents.constData() : nullptr;
    if (count < total) { // vertices without bones stay as they are
        std::copy(baseVertices + count, baseVertices + total, vertices + count);
        if (tangent)
            std::copy(baseTangent + count, baseTangent + total, tangent + count);
    }
    const std::array<qint32, 4> *skinBones = base.skinBones.constData();
    const std::array<float, 4> *skinWeights = base.skinWeights.constData();
    // Bones outside the list count as weight 0 through an all-zero matrix at the end, so the
    // loop over a vertex has no branches and the compiler can vectorise the sums.
    QList<float> padded(16 * (bones + 1), 0.0f);
    std::copy(matrices.constData(), matrices.constData() + 16 * bones, padded.data());
    const float *bonesData = padded.constData();
    const auto range = [=](qsizetype from, qsizetype to) {
        for (qsizetype i = from; i < to; ++i) {
            MeshVertex v = baseVertices[i];
            // The weighted matrix, m[col * 4 + row]; row 3 is not used.
            float b[16] = {};
            float total = 0;
            for (int k = 0; k < 4; ++k) {
                const qint32 bone = skinBones[i][size_t(k)];
                const bool valid = bone >= 0 && bone < bones;
                const float w = valid ? skinWeights[i][size_t(k)] : 0.0f;
                const float *x = bonesData + 16 * (valid ? bone : bones);
                for (int e = 0; e < 16; ++e)
                    b[e] += w * x[e];
                total += w;
            }
            std::array<float, 3> t = baseTangent ? baseTangent[i] : std::array<float, 3>{0, 0, 0};
            if (total > 0) {
                const float scale = 1 / total;
                float p[4], n[4], tg[4];
                for (int r = 0; r < 4; ++r) {
                    p[r] = (b[r] * v.px + b[4 + r] * v.py + b[8 + r] * v.pz + b[12 + r]) * scale;
                    n[r] = b[r] * v.nx + b[4 + r] * v.ny + b[8 + r] * v.nz;
                    tg[r] = b[r] * t[0] + b[4 + r] * t[1] + b[8 + r] * t[2];
                }
                v.px = p[0];
                v.py = p[1];
                v.pz = p[2];
                // A direction keeps its old value when the matrix flattens it to nothing.
                const float nl = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
                if (nl > 0) {
                    const float inv = 1 / std::sqrt(nl);
                    v.nx = n[0] * inv;
                    v.ny = n[1] * inv;
                    v.nz = n[2] * inv;
                }
                const float tl = tg[0] * tg[0] + tg[1] * tg[1] + tg[2] * tg[2];
                if (tl > 0) {
                    const float inv = 1 / std::sqrt(tl);
                    t = {tg[0] * inv, tg[1] * inv, tg[2] * inv};
                }
            }
            vertices[i] = v;
            if (tangent)
                tangent[i] = t;
        }
    };
    // Large meshes (a skin is written every frame) are split over a small pool;
    // the calling thread takes the first chunk. Vertices are independent.
    constexpr qsizetype kChunk = 8192;
    static QThreadPool *pool = [] {
        auto *p = new QThreadPool;
        p->setObjectName(QStringLiteral("obc-skin"));
        p->setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 1, 8));
        return p;
    }();
    const qsizetype chunks = std::min<qsizetype>((count + kChunk - 1) / kChunk, pool->maxThreadCount() + 1);
    // A skinned mesh is new every frame: a unique content key instead of hashing all
    // its vertices to find an identical one on the GPU (Renderer gpuMesh).
    static std::atomic<quint64> unique{0};
    m.cachedKey.store((quint64(0xB0) << 56) | (unique.fetch_add(1, std::memory_order_relaxed) & ((quint64(1) << 56) - 1)),
                      std::memory_order_relaxed);
    if (chunks <= 1) {
        range(0, count);
        return m;
    }
    const qsizetype step = (count + chunks - 1) / chunks;
    QSemaphore done;
    for (qsizetype c = 1; c < chunks; ++c) {
        const qsizetype from = c * step, to = std::min(count, from + step);
        pool->start([&range, &done, from, to] {
            range(from, to);
            done.release();
        });
    }
    range(0, std::min(count, step));
    done.acquire(int(chunks - 1));
    return m;
}

BoundingBox skinnedBounds(const Mesh &base, const QList<float> &matrices)
{
    static std::mutex mutex;
    std::shared_ptr<const QList<BoundingBox>> boxes;
    {
        std::lock_guard<std::mutex> lock(mutex);
        boxes = base.boneBoxes;
    }
    const qsizetype count = std::min({base.vertices.size(), base.skinBones.size(), base.skinWeights.size()});
    if (!boxes) {
        // Box 0: the vertices no bone moves; box b + 1: those bone b has a weight on.
        QList<BoundingBox> made(1);
        for (qsizetype i = 0; i < base.vertices.size(); ++i) {
            const MeshVertex &v = base.vertices[i];
            bool any = false;
            if (i < count)
                for (size_t k = 0; k < 4; ++k) {
                    const qint32 bone = base.skinBones[i][k];
                    if (bone < 0 || base.skinWeights[i][k] == 0)
                        continue;
                    if (made.size() < bone + 2)
                        made.resize(bone + 2);
                    made[bone + 1].add(v.px, v.py, v.pz);
                    any = true;
                }
            if (!any)
                made[0].add(v.px, v.py, v.pz);
        }
        boxes = std::make_shared<const QList<BoundingBox>>(std::move(made));
        std::lock_guard<std::mutex> lock(mutex);
        base.boneBoxes = boxes;
    }
    const qsizetype bones = matrices.size() / 16;
    BoundingBox out;
    auto unite = [&out](const BoundingBox &b) {
        if (b.valid) {
            out.add(b.min[0], b.min[1], b.min[2]);
            out.add(b.max[0], b.max[1], b.max[2]);
        }
    };
    unite((*boxes)[0]);
    for (qsizetype b = 1; b < boxes->size(); ++b) {
        const BoundingBox &box = (*boxes)[b];
        if (!box.valid)
            continue;
        if (b - 1 >= bones) { // a bone outside the list has no weight: such vertices stay
            unite(box);
            continue;
        }
        const float *m = matrices.constData() + 16 * (b - 1);
        for (int corner = 0; corner < 8; ++corner) {
            const double x = corner & 1 ? box.max[0] : box.min[0];
            const double y = corner & 2 ? box.max[1] : box.min[1];
            const double z = corner & 4 ? box.max[2] : box.min[2];
            out.add(m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13], m[2] * x + m[6] * y + m[10] * z + m[14]);
        }
    }
    return out;
}

std::shared_ptr<const Mesh> SkinPose::deformed() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_deformed && base)
        m_deformed = std::make_shared<const Mesh>(skinnedMesh(*base, matrices));
    return m_deformed;
}

Mesh meshFromGeom(const codec::GeomMesh &g)
{
    Mesh m;
    const qsizetype n = g.vertexCount();
    const bool tangents = g.hasTangents && g.tangents.size() >= 3 * n;
    const bool skinned = g.skinBones.size() >= 4 * n && g.skinWeights.size() >= 4 * n && n > 0;
    if (n > 0 && g.vertexColors.size() >= 4 * n) { // OBC extension: imported vertex colours
        m.vertexColors = true;
        for (qsizetype i = 0; i < n && !m.vertexAlpha; ++i)
            m.vertexAlpha = g.vertexColors[4 * i + 3] < 1.0f;
    }
    auto vertex = [&](qsizetype i) {
        MeshVertex v = vtx(g.positions[3 * i], g.positions[3 * i + 1], g.positions[3 * i + 2], 0, 0);
        if (g.normals.size() >= 3 * (i + 1)) {
            v.nx = g.normals[3 * i];
            v.ny = g.normals[3 * i + 1];
            v.nz = g.normals[3 * i + 2];
        }
        if (g.uv1.size() >= 2 * (i + 1)) {
            v.u = g.uv1[2 * i];
            v.v = g.uv1[2 * i + 1];
        }
        if (g.vertexColors.size() >= 4 * (i + 1)) { // OBC extension 7F08
            v.r = g.vertexColors[4 * i];
            v.g = g.vertexColors[4 * i + 1];
            v.b = g.vertexColors[4 * i + 2];
            v.a = g.vertexColors[4 * i + 3];
        }
        m.vertices.append(v);
        if (tangents)
            m.tangents.append({g.tangents[3 * i], g.tangents[3 * i + 1], g.tangents[3 * i + 2]});
        if (skinned) {
            const qint32 *b = g.skinBones.constData() + 4 * i;
            const float *w = g.skinWeights.constData() + 4 * i;
            m.skinBones.append({b[0], b[1], b[2], b[3]});
            m.skinWeights.append({w[0], w[1], w[2], w[3]});
        }
    };
    // Strip groups whose vertices are the arrays in order (level 0, AD§3.2).
    bool ok = false;
    const QList<codec::DrawGroup> groups = g.drawGroups(&ok);
    qsizetype total = 0;
    bool strips = ok && !groups.isEmpty();
    for (const codec::DrawGroup &dg : groups) {
        total += dg.vertices.size();
        strips = strips && dg.primitive == codec::DrawGroup::TriangleStrip;
    }
    if (strips && total == n) {
        m.vertices.reserve(n);
        for (qsizetype i = 0; i < n; ++i)
            vertex(i);
        int first = 0;
        for (const codec::DrawGroup &dg : groups) {
            MeshPrimitive p;
            p.type = P::TriangleStrip;
            p.first = first;
            p.count = int(dg.vertices.size());
            first += p.count;
            m.primitives.append(p);
        }
        return m;
    }
    m.vertices.reserve(g.indices.size());
    for (quint32 i : g.indices)
        if (i < quint32(n))
            vertex(qsizetype(i));
    MeshPrimitive p;
    p.type = P::Triangles;
    p.count = int(m.vertices.size());
    m.primitives.append(p);
    return m;
}

} // namespace obc::render
