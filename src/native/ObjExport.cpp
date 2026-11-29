// OBJ / MTL export: specs/protocol/obc-export.md OX§3.
#include "ObjExport.h"

#include "ExportMesh.h"

#include "codec/SceneData.h"
#include "render/AssetLibrary.h"
#include "render/SceneEvaluator.h"

#include <QHash>
#include <QSet>

#include <cmath>

namespace obc::native::objexport {

using codec::SceneContainer;
using exportmesh::MeshData;
using render::LiveNode;
using render::Mat4d;
using render::Vec3d;

namespace {

QByteArray num(double v)
{
    if (!std::isfinite(v) || v == 0)
        return "0";
    return QByteArray::number(v, 'g', 9);
}

// Material values: six digits (0.8, not the float's 0.800000012).
QByteArray num6(double v)
{
    if (!std::isfinite(v) || v == 0)
        return "0";
    return QByteArray::number(v, 'g', 6);
}

bool isIdentity(const Mat4d &m)
{
    const Mat4d i = Mat4d::identity();
    for (size_t k = 0; k < 16; ++k)
        if (std::abs(m.m[k] - i.m[k]) > 1e-12)
            return false;
    return true;
}

struct Writer {
    render::LiveScene &live;
    Options options;
    Result out;
    QByteArray body, mtl;
    QSet<QString> names;
    QHash<codec::AssetId, QString> imageFiles;
    QStringList usedFiles;
    qsizetype v = 0, vt = 0, vn = 0;

    QString uniqueName(QString name)
    {
        name = name.simplified();
        if (name.isEmpty())
            name = QStringLiteral("part");
        QString unique = name;
        for (int k = 2; names.contains(unique); ++k)
            unique = name + u'_' + QString::number(k);
        names.insert(unique);
        return unique;
    }

    QString imageFile(const codec::AssetId &id)
    {
        if (id.isNull())
            return {};
        if (auto it = imageFiles.constFind(id); it != imageFiles.cend())
            return *it;
        QString file;
        const QByteArray png = exportmesh::pngOf(live.assets(), id);
        if (png.isEmpty()) {
            out.notes.append(QStringLiteral("image %1 could not be read: its texture is not exported").arg(id.toEngineString(true)));
        } else {
            file = exportmesh::imageFileName(live.assets(), id, &usedFiles);
            out.files.append({file, png});
        }
        imageFiles.insert(id, file);
        return file;
    }

    // The MTL record of a part; false: the container has neither a material nor a texture.
    bool material(const LiveNode &n, const QString &name)
    {
        const SceneContainer &c = *n.source;
        const QList<codec::AssetId> refs = live.referencesOf(n);
        auto ref = [&](quint32 i) { return qsizetype(i) < refs.size() ? refs[qsizetype(i)] : codec::AssetId(); };
        std::array<float, 4> kd{0.8f, 0.8f, 0.8f, 1}, ka{0.2f, 0.2f, 0.2f, 1}, ks{0, 0, 0, 1};
        double ns = 0, alpha = 1;
        bool any = false;
        codec::AssetId image;
        const codec::SceneV4Material *v4 = n.animV4Material ? &*n.animV4Material : c.v4Material ? &*c.v4Material : nullptr;
        if (v4 && (live.engine() == render::RenderEngine::V4 || !c.material) && v4->classId != codec::SceneV4Material::ClassInvisible) {
            any = true;
            const bool pbr = v4->classId == codec::SceneV4Material::ClassPbr;
            if (pbr && v4->baseColor.present())
                kd = v4->baseColor.value;
            else if (!pbr && v4->color.present())
                kd = v4->color.value;
            ka = {0.25f * kd[0], 0.25f * kd[1], 0.25f * kd[2], 1};
            alpha = double(kd[3]);
            if (v4->colorTextureRef.present())
                image = ref(v4->colorTextureRef.value);
        } else {
            if (c.material) {
                any = true;
                const codec::SceneMaterial &m = *c.material;
                if (m.diffuse.present())
                    kd = m.diffuse.value;
                if (m.ambient.present())
                    ka = m.ambient.value;
                if (m.specular.present())
                    ks = m.specular.value;
                // AD§3.3: the import stores 0.64 · Ns.
                ns = m.shininess.present() ? double(m.shininess.value) / 0.64 : 0.0;
                alpha = m.alpha.present() ? double(m.alpha.value) : 1.0;
            }
            if (c.texture && (!c.textureActive.present() || c.textureActive.value != 0) && c.texture->imageRef.present()) {
                image = ref(c.texture->imageRef.value);
                if (!c.material)
                    kd = {1, 1, 1, 1};
            }
        }
        const QString file = options.textures ? imageFile(image) : QString();
        if (!any && file.isEmpty())
            return false;
        mtl += "newmtl " + name.toUtf8() + '\n';
        mtl += "Ka " + num6(ka[0]) + ' ' + num6(ka[1]) + ' ' + num6(ka[2]) + '\n';
        mtl += "Kd " + num6(kd[0]) + ' ' + num6(kd[1]) + ' ' + num6(kd[2]) + '\n';
        mtl += "Ks " + num6(ks[0]) + ' ' + num6(ks[1]) + ' ' + num6(ks[2]) + '\n';
        mtl += "Ns " + num6(ns) + '\n';
        mtl += "d " + num6(alpha) + '\n';
        if (!file.isEmpty())
            mtl += "map_Kd " + file.toUtf8() + '\n';
        mtl += '\n';
        return true;
    }

    void part(const LiveNode &n, const Mat4d &world, MeshData m)
    {
        const QString name = uniqueName(n.name);
        const qsizetype count = m.vertexCount();
        bool flip = false;
        if (!isIdentity(world)) {
            bool ok = false;
            const Mat4d normalMatrix = world.inverted(&ok).transposed();
            for (qsizetype i = 0; i < count; ++i) {
                const Vec3d p = world.mapPoint({m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]});
                m.positions[3 * i] = float(p.x);
                m.positions[3 * i + 1] = float(p.y);
                m.positions[3 * i + 2] = float(p.z);
                if (m.normals.size() >= 3 * count && ok) {
                    const Vec3d nn = normalMatrix.mapVector({m.normals[3 * i], m.normals[3 * i + 1], m.normals[3 * i + 2]}).normalized();
                    m.normals[3 * i] = float(nn.x);
                    m.normals[3 * i + 1] = float(nn.y);
                    m.normals[3 * i + 2] = float(nn.z);
                }
            }
            const Vec3d x{world.at(0, 0), world.at(1, 0), world.at(2, 0)}, y{world.at(0, 1), world.at(1, 1), world.at(2, 1)},
                z{world.at(0, 2), world.at(1, 2), world.at(2, 2)};
            flip = render::dot(render::cross(x, y), z) < 0; // a mirroring matrix turns the faces
        }
        const bool normals = m.normals.size() >= 3 * count, uvs = m.uv.size() >= 2 * count;
        body += "o " + name.toUtf8() + '\n';
        body += "g " + name.toUtf8() + '\n';
        if (material(n, name))
            body += "usemtl " + name.toUtf8() + '\n';
        for (qsizetype i = 0; i < count; ++i)
            body += "v " + num(m.positions[3 * i]) + ' ' + num(m.positions[3 * i + 1]) + ' ' + num(m.positions[3 * i + 2]) + '\n';
        if (uvs)
            for (qsizetype i = 0; i < count; ++i)
                body += "vt " + num(m.uv[2 * i]) + ' ' + num(m.uv[2 * i + 1]) + '\n';
        if (normals)
            for (qsizetype i = 0; i < count; ++i)
                body += "vn " + num(m.normals[3 * i]) + ' ' + num(m.normals[3 * i + 1]) + ' ' + num(m.normals[3 * i + 2]) + '\n';
        auto corner = [&](quint32 i) {
            QByteArray c = QByteArray::number(v + i + 1);
            if (uvs || normals)
                c += '/';
            if (uvs)
                c += QByteArray::number(vt + i + 1);
            if (normals)
                c += '/' + QByteArray::number(vn + i + 1);
            return c;
        };
        for (qsizetype t = 0; t + 2 < m.indices.size(); t += 3) {
            const quint32 a = m.indices[t], b = m.indices[t + (flip ? 2 : 1)], c = m.indices[t + (flip ? 1 : 2)];
            body += "f " + corner(a) + ' ' + corner(b) + ' ' + corner(c) + '\n';
        }
        v += count;
        if (uvs)
            vt += count;
        if (normals)
            vn += count;
        ++out.parts;
        out.vertices += count;
        out.triangles += m.triangleCount();
    }

    void visit(const LiveNode &n, const Mat4d &world, bool isRoot)
    {
        if (!isRoot && !n.active)
            return; // not drawn
        if (auto mesh = exportmesh::meshOf(live, n, false))
            part(n, world, std::move(*mesh));
        else if (n.geometry.source != render::LiveGeometry::None && n.geometry.on && n.assetChildren.isEmpty())
            out.notes.append(QStringLiteral("container %1: its geometry gives no mesh").arg(n.name));
        for (const LiveNode *k : n.assetChildren)
            visit(*k, world * k->localMatrix(), false);
        for (const LiveNode *k : n.children)
            visit(*k, world * k->localMatrix(), false);
    }
};

} // namespace

Result build(render::LiveScene &live, const LiveNode &root, const QString &baseName, const Options &options)
{
    Writer w{live, options, {}, {}, {}, {}, {}, {}, 0, 0, 0};
    w.visit(root, Mat4d::identity(), true);
    Result out = std::move(w.out);
    QString mtlBase = baseName;
    for (QChar &c : mtlBase)
        if (c.isSpace())
            c = u'_';
    out.obj = "# Integra OBC geometry export\n";
    if (!w.mtl.isEmpty()) {
        out.mtlName = mtlBase + QStringLiteral(".mtl");
        out.mtl = "# Integra OBC geometry export\n\n" + w.mtl;
        out.obj += "mtllib " + out.mtlName.toUtf8() + '\n';
    }
    out.obj += w.body;
    return out;
}

} // namespace obc::native::objexport
