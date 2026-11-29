// Custom geometry of the renderer (milestone R2i; specs/format/asset-data.md
// §3, cited AD§3; scene-data.md §8.2): a geometry object 0581 of kind 0 / 1 —
// an inline mesh, or the container tree of a merged / imported geometry.
// Built once per geometry and shared (immutable). The tree's containers are
// drawn as nodes of their own (LiveScene::buildAssetNodes); the inner meshes
// baked into one mesh serve bounds of the meshes and picking.
#pragma once

#include "Geometry.h"
#include "RenderMath.h"

#include "codec/AssetId.h"
#include "codec/ElementStream.h"
#include "codec/SceneData.h"

#include <QList>
#include <QString>

#include <memory>

namespace obc::render {

struct GeometryPart {
    Mat4d local; // the inner containers' matrices (the owner's space)
    std::shared_ptr<const Mesh> mesh;
};

struct GeometryModel {
    // Owned element tree of an asset (null for an inline geometry, whose
    // elements belong to the scene document).
    std::unique_ptr<codec::Element> root;
    QList<codec::SceneContainer> containers; // the decoded tree (pointers into root / the document)
    QList<GeometryPart> parts;
    // What geometryMesh() returns: the inline mesh, or every part baked into
    // the owner's space (bounds, picking, STATISTICS; AD§3.2).
    std::shared_ptr<const Mesh> mesh;
    // The asset's link list 2: what the reference indices inside the tree
    // (images, textures, nested geometry) point at.
    QList<codec::AssetId> references;
    int innerContainers = 0; // containers of the tree (STATISTICS counts them, AD§3.2)
    int notMeshes = 0;       // inner geometries that are not meshes (plugins, texts, references)
    bool tree() const { return !containers.isEmpty(); }
};

// From a geometry object (0581). `root` (may be null) is the owning tree of
// an asset; the model keeps it. Null when the object holds no mesh or tree.
std::shared_ptr<GeometryModel> buildGeometryModel(const codec::Element *g0581, std::unique_ptr<codec::Element> root = {});
// From the Data unit of a geometry asset and its link list 2.
std::shared_ptr<GeometryModel> geometryModelFromData(QByteArrayView data, const QList<codec::AssetId> &references = {});

} // namespace obc::render
