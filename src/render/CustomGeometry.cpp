// Custom geometry (AD§3; S§8.2).
#include "CustomGeometry.h"

#include "codec/GeometryData.h"

namespace obc::render {

namespace {

Vec3d vec(const codec::Vec3 &v) { return {v[0], v[1], v[2]}; }

bool isIdentity(const Mat4d &m)
{
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (m.at(r, c) != (r == c ? 1.0 : 0.0))
                return false;
    return true;
}

Mat4d containerMatrix(const codec::SceneContainer &c)
{
    const codec::SceneTransform &tf = c.transformCopy ? *c.transformCopy : c.transform; // slot 26 (S§6.2)
    const Vec3d scaling = tf.scaling.present() ? vec(tf.scaling.value) : Vec3d{1, 1, 1};
    const int order = c.rotationOrder.present() ? int(std::min<quint32>(c.rotationOrder.value, 5)) : 0;
    return localMatrix(vec(tf.position.value), vec(tf.rotation.value), scaling, vec(tf.center.value), RotationOrder(order));
}

struct Builder {
    GeometryModel &model;
    void walk(const QList<codec::SceneContainer> &list, const Mat4d &parent)
    {
        for (const codec::SceneContainer &c : list) {
            ++model.innerContainers;
            if (c.active.present() && c.active.value == 0)
                continue;
            const Mat4d m = parent * containerMatrix(c);
            const bool geometryOn = !c.geometryActive.present() || c.geometryActive.value != 0;
            if (c.geometry && geometryOn) {
                const codec::SceneGeometry &sg = *c.geometry;
                std::optional<codec::GeomObject> o;
                if (sg.kind == codec::SceneGeometry::Owned && sg.el)
                    o = codec::GeomObject::decode(sg.el);
                if (o && o->drawMesh()) {
                    auto mesh = std::make_shared<Mesh>(meshFromGeom(*o->drawMesh()));
                    model.parts.append({m, mesh});
                } else {
                    ++model.notMeshes;
                }
            }
            walk(c.children, m);
        }
    }
};

Mesh bake(const QList<GeometryPart> &parts)
{
    Mesh out;
    bool anyTangents = false;
    bool allSkinned = !parts.isEmpty();
    for (const GeometryPart &p : parts) {
        anyTangents = anyTangents || !p.mesh->tangents.isEmpty();
        allSkinned = allSkinned && p.mesh->skinBones.size() == p.mesh->vertices.size();
    }
    for (const GeometryPart &p : parts) {
        const int base = int(out.vertices.size());
        const Mat4d nm = p.local.inverted().transposed();
        const bool tangents = !p.mesh->tangents.isEmpty();
        for (qsizetype i = 0; i < p.mesh->vertices.size(); ++i) {
            MeshVertex v = p.mesh->vertices[i];
            const Vec3d q = p.local.mapPoint({v.px, v.py, v.pz});
            const Vec3d n = nm.mapVector({v.nx, v.ny, v.nz}).normalized();
            v.px = float(q.x);
            v.py = float(q.y);
            v.pz = float(q.z);
            v.nx = float(n.x);
            v.ny = float(n.y);
            v.nz = float(n.z);
            out.vertices.append(v);
            if (allSkinned) {
                out.skinBones.append(p.mesh->skinBones[i]);
                out.skinWeights.append(p.mesh->skinWeights[i]);
            }
            if (anyTangents) {
                std::array<float, 3> t{0, 0, 0};
                if (tangents) {
                    const auto &s = p.mesh->tangents[i];
                    const Vec3d w = p.local.mapVector({s[0], s[1], s[2]}).normalized();
                    t = {float(w.x), float(w.y), float(w.z)};
                }
                out.tangents.append(t);
            }
        }
        for (MeshPrimitive prim : p.mesh->primitives) {
            prim.first += base;
            out.primitives.append(prim);
        }
    }
    return out;
}

} // namespace

std::shared_ptr<GeometryModel> buildGeometryModel(const codec::Element *g, std::unique_ptr<codec::Element> root)
{
    const auto o = codec::GeomObject::decode(g);
    if (!o || (!o->tree && !o->drawMesh()))
        return {};
    auto model = std::make_shared<GeometryModel>();
    model->root = std::move(root);
    if (o->tree) {
        model->containers = codec::decodeContainerTree(const_cast<codec::Element *>(o->tree));
        Builder b{*model};
        b.walk(model->containers, Mat4d::identity());
        model->mesh = model->parts.size() == 1 && isIdentity(model->parts[0].local) ? model->parts[0].mesh
                                                                                     : std::make_shared<const Mesh>(bake(model->parts));
    } else {
        model->mesh = std::make_shared<const Mesh>(meshFromGeom(*o->drawMesh()));
    }
    return model;
}

std::shared_ptr<GeometryModel> geometryModelFromData(QByteArrayView data, const QList<codec::AssetId> &references)
{
    codec::ParseResult pr = codec::ElementStream::parse(data);
    if (!pr.ok)
        return {};
    auto root = std::make_unique<codec::Element>(std::move(pr.root));
    const codec::Element *g = root->child(0x0581);
    if (!g)
        return {};
    auto model = buildGeometryModel(g, std::move(root));
    if (model)
        model->references = references;
    return model;
}

} // namespace obc::render
