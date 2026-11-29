// The mesh of a container as the OBJ and FBX exports write it (specs/protocol/obc-export.md,
// cited OX§n): the stored arrays of an inline mesh, or the mesh the renderer draws for the
// container's current state (built-in and plugin geometry, texts, image quads, extrusions;
// render::LiveScene::geometryMesh / textMesh). Shared by ObjExport and FbxExport.
#pragma once

#include "render/LiveScene.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <optional>

namespace obc::native::exportmesh {

struct MeshData {
    QList<float> positions; // xyz per vertex
    QList<float> normals;   // xyz per vertex; empty: none
    QList<float> uv, uv2;   // uv per vertex; empty: none
    QList<float> colors;    // rgba per vertex; empty: none
    QList<quint32> indices; // three per triangle
    QList<qint32> skinBones;  // four bone indices per vertex; empty: not skinned
    QList<float> skinWeights; // four weights per vertex
    qsizetype vertexCount() const { return positions.size() / 3; }
    qsizetype triangleCount() const { return indices.size() / 3; }
};

// `bindPose`: a skinned mesh as stored (with its bone arrays) instead of the deformed mesh the
// renderer draws now. Nullopt: the container draws no mesh (no geometry, the geometry is off,
// or it has no triangles).
std::optional<MeshData> meshOf(render::LiveScene &live, const render::LiveNode &n, bool bindPose);

// The polygons of a triangle list (OX§4.2): the triangles as they are, or — when the list is
// the triangulation an FBX import writes for its polygons (FX§4: every vertex used once, in
// order; a quad as (a b d) (b c d), five and more corners as a fan) — those polygons again.
// Each polygon is a list of vertex indices.
QList<QList<quint32>> polygonsOf(const MeshData &m);

// A PNG of an image asset; empty when the asset has no picture.
QByteArray pngOf(render::AssetLibrary *assets, const codec::AssetId &id);
// The file name (without directory) an exported image gets: the asset's name, made safe for a
// file system and for an MTL line, plus ".png"; unique within `used` (which it extends).
QString imageFileName(render::AssetLibrary *assets, const codec::AssetId &id, QStringList *used);

// The function plugin `name` of a container, or null.
const codec::ScenePlugin *functionOf(const codec::SceneContainer &c, const QString &name);
// A stored parameter of a plugin: number / text; `ok` false when absent.
double paramNumber(const codec::ScenePlugin &p, const QString &name, double fallback, bool *ok = nullptr);
QString paramText(const codec::ScenePlugin &p, const QString &name);

} // namespace obc::native::exportmesh
