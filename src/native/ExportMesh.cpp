#include "ExportMesh.h"

#include "codec/GeometryData.h"
#include "render/AssetLibrary.h"
#include "render/CustomGeometry.h"

#include <QBuffer>
#include <QImage>

namespace obc::native::exportmesh {

namespace {

MeshData fromGeom(const codec::GeomMesh &g)
{
    MeshData m;
    const qsizetype n = g.vertexCount();
    m.positions = g.positions;
    if (g.normals.size() >= 3 * n && !g.normalsAllZero())
        m.normals = g.normals.mid(0, 3 * n);
    if (g.hasUv1 && g.uv1.size() >= 2 * n)
        m.uv = g.uv1.mid(0, 2 * n);
    if (g.hasUv2 && g.uv2.size() >= 2 * n)
        m.uv2 = g.uv2.mid(0, 2 * n);
    if (n > 0 && g.vertexColors.size() >= 4 * n)
        m.colors = g.vertexColors.mid(0, 4 * n);
    if (n > 0 && g.skinBones.size() >= 4 * n && g.skinWeights.size() >= 4 * n) {
        m.skinBones = g.skinBones.mid(0, 4 * n);
        m.skinWeights = g.skinWeights.mid(0, 4 * n);
    }
    for (qsizetype t = 0; t + 2 < g.indices.size(); t += 3) {
        const quint32 a = g.indices[t], b = g.indices[t + 1], c = g.indices[t + 2];
        if (a < quint32(n) && b < quint32(n) && c < quint32(n))
            m.indices << a << b << c;
    }
    return m;
}

MeshData fromRender(const render::Mesh &r, bool skin)
{
    MeshData m;
    const qsizetype n = r.vertices.size();
    m.positions.reserve(3 * n);
    m.normals.reserve(3 * n);
    m.uv.reserve(2 * n);
    const bool colors = r.vertexColors || r.vertexAlpha || r.vertexTint;
    for (const render::MeshVertex &v : r.vertices) {
        m.positions << v.px << v.py << v.pz;
        m.normals << v.nx << v.ny << v.nz;
        m.uv << v.u << v.v;
        if (colors)
            m.colors << v.r << v.g << v.b << v.a;
    }
    if (skin && r.skinBones.size() == n && r.skinWeights.size() == n)
        for (qsizetype i = 0; i < n; ++i)
            for (int k = 0; k < 4; ++k) {
                m.skinBones << r.skinBones[i][size_t(k)];
                m.skinWeights << r.skinWeights[i][size_t(k)];
            }
    for (quint32 i : r.triangleIndices())
        m.indices << i;
    // Degenerate strip joints (two equal indices) draw nothing.
    QList<quint32> kept;
    kept.reserve(m.indices.size());
    for (qsizetype t = 0; t + 2 < m.indices.size(); t += 3) {
        const quint32 a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
        if (a != b && b != c && a != c && a < quint32(n) && b < quint32(n) && c < quint32(n))
            kept << a << b << c;
    }
    m.indices = kept;
    return m;
}

} // namespace

std::optional<MeshData> meshOf(render::LiveScene &live, const render::LiveNode &n, bool bindPose)
{
    const render::LiveGeometry &g = n.geometry;
    if (g.source == render::LiveGeometry::None || !g.on)
        return std::nullopt;
    if (!n.assetChildren.isEmpty())
        return std::nullopt; // a merged / imported tree: its containers draw (LiveNode::assetChildren)
    std::optional<MeshData> out;
    const bool deformed = !g.skin.isEmpty();
    if (!g.isText() && g.source == render::LiveGeometry::Custom && g.customElement && !g.extrusion && (bindPose || !deformed)) {
        // An inline mesh: the stored arrays, vertex for vertex.
        const auto object = codec::GeomObject::decode(static_cast<const codec::Element *>(g.customElement));
        if (object && !object->tree && object->hasMesh()) {
            const codec::GeomMesh *mesh = object->base && object->base->vertexCount() > 0 ? &*object->base : object->drawMesh();
            if (mesh && mesh->vertexCount() > 0 && mesh->triangleCount() > 0)
                out = fromGeom(*mesh);
        }
    }
    if (!out) {
        std::shared_ptr<const render::Mesh> mesh;
        if (g.isText()) {
            mesh = live.textMesh(n);
        } else {
            if (bindPose && deformed)
                if (auto model = live.geometryModel(n); model && model->mesh && !model->mesh->skinBones.isEmpty())
                    mesh = model->mesh;
            if (!mesh)
                mesh = live.geometryMesh(n);
        }
        if (!mesh || mesh->vertexCount() == 0)
            return std::nullopt;
        out = fromRender(*mesh, bindPose);
    }
    if (out->indices.isEmpty() || out->positions.isEmpty())
        return std::nullopt;
    return out;
}

QList<QList<quint32>> polygonsOf(const MeshData &m)
{
    const qsizetype n = m.vertexCount();
    const QList<quint32> &ix = m.indices;
    // The triangulation of an FBX import: polygons over consecutive vertices.
    QList<QList<quint32>> polys;
    quint32 base = 0;
    qsizetype t = 0;
    bool regular = true;
    auto tri = [&](qsizetype at, quint32 a, quint32 b, quint32 c) {
        return at + 2 < ix.size() && ix[at] == a && ix[at + 1] == b && ix[at + 2] == c;
    };
    while (t < ix.size() && regular) {
        if (tri(t, base, base + 1, base + 3) && tri(t + 3, base + 1, base + 2, base + 3)) {
            polys.append({base, base + 1, base + 2, base + 3});
            base += 4;
            t += 6;
        } else if (tri(t, base, base + 1, base + 2)) {
            // A triangle, or a fan of five and more corners (a four-corner fan is not what the
            // import writes for a quad: it stays two triangles and ends the regular form).
            quint32 corners = 3;
            while (tri(t + 3 * (corners - 2), base, base + corners - 1, base + corners))
                ++corners;
            if (corners == 4) {
                regular = false;
                break;
            }
            QList<quint32> p;
            for (quint32 i = 0; i < corners; ++i)
                p.append(base + i);
            polys.append(p);
            base += corners;
            t += 3 * (corners - 2);
        } else {
            regular = false;
        }
    }
    if (regular && t == ix.size() && qsizetype(base) == n)
        return polys;
    polys.clear();
    polys.reserve(ix.size() / 3);
    for (qsizetype i = 0; i + 2 < ix.size(); i += 3)
        polys.append({ix[i], ix[i + 1], ix[i + 2]});
    return polys;
}

QByteArray pngOf(render::AssetLibrary *assets, const codec::AssetId &id)
{
    if (!assets || id.isNull())
        return {};
    const QImage image = assets->image(id);
    if (image.isNull())
        return {};
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG"))
        return {};
    return bytes;
}

QString imageFileName(render::AssetLibrary *assets, const codec::AssetId &id, QStringList *used)
{
    QString name;
    if (assets)
        if (const auto item = assets->item(id))
            name = QString::fromUtf8(item->name);
    if (name.isEmpty())
        name = id.toEngineString();
    for (QChar &c : name)
        if (c.isSpace() || c == u'/' || c == u'\\' || c == u':' || c == u'*' || c == u'?' || c == u'"' || c == u'<' || c == u'>' || c == u'|' || c == u'.')
            c = u'_';
    QString file = name + QStringLiteral(".png");
    for (int k = 2; used && used->contains(file, Qt::CaseInsensitive); ++k)
        file = name + u'_' + QString::number(k) + QStringLiteral(".png");
    if (used)
        used->append(file);
    return file;
}

const codec::ScenePlugin *functionOf(const codec::SceneContainer &c, const QString &name)
{
    for (const codec::ScenePlugin &p : c.functions)
        if (codec::fieldText(p.name) == name)
            return &p;
    return nullptr;
}

double paramNumber(const codec::ScenePlugin &p, const QString &name, double fallback, bool *ok)
{
    if (ok)
        *ok = false;
    for (const codec::ScenePluginParam &x : p.params) {
        if (codec::fieldText(x.name) != name)
            continue;
        const QString type = x.typeName();
        if (ok)
            *ok = true;
        if (type == QLatin1String("float"))
            return double(x.toFloat());
        if (type == QLatin1String("bool"))
            return x.toBool() ? 1 : 0;
        return double(x.toInt());
    }
    return fallback;
}

QString paramText(const codec::ScenePlugin &p, const QString &name)
{
    for (const codec::ScenePluginParam &x : p.params)
        if (codec::fieldText(x.name) == name)
            return x.toText();
    return {};
}

} // namespace obc::native::exportmesh
