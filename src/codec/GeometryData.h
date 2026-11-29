// Geometry objects 0581 and their meshes (specs/format/asset-data.md §3,
// cited AD§3; scene-data.md §8.2, S§8.2): the mesh arrays of 0750, the draw
// buffer 0752, the base mesh 051E and level 0 of 0527, merged / imported
// container trees 07C0 with the director tree 0587 and the plugin values
// 058A, and the OBJ import of AD§3.3 / §3.4 (normalisation, MTL rules).
#pragma once

#include "ElementStream.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>

#include <array>
#include <optional>

namespace obc::codec {

// One vertex of a draw buffer (AD§3.2): snorm i16 (32767 = 1.0).
struct DrawVertex {
    std::array<qint16, 2> uv{};
    std::array<qint16, 4> normal{};  // xyz, 0
    std::array<qint16, 4> tangent{}; // xyz, 0
    std::array<float, 3> position{};
    // A skinned mesh (0751 bit 0x10) has 16 more bytes per vertex (specs/protocol/fbx-import.md
    // FX§11 [V the size]); their layout is not known: four i16 bone indices and four unorm16
    // weights before the position [I].
    std::array<qint16, 4> bones{};
    std::array<quint16, 4> weights{};
    bool operator==(const DrawVertex &) const = default;
};

struct DrawGroup {
    static constexpr quint32 Triangles = 4, TriangleStrip = 5; // GL primitive
    quint32 primitive = Triangles;
    QList<DrawVertex> vertices;
    bool operator==(const DrawGroup &) const = default;
};

// A mesh 0750 (AD§3.1).
struct GeomMesh {
    // 0751 bits seen: 0x01 positions (+ normals), 0x0B with UVs and tangents.
    static constexpr quint8 FlagPositions = 0x01, FlagUvTangents = 0x0A, FlagSkin = 0x10;
    bool arraysPresent = true; // false: an empty mesh without 0755 / 0756 (FBX import of a mesh without polygons)

    QList<quint32> indices;  // 0755, 3 per triangle
    QList<float> positions;  // 0756, xyz
    QList<float> normals;    // 0757, xyz
    QList<float> tangents;   // 0758, xyz
    QList<float> uv1, uv2;   // 075A, 075B, uv
    QList<qint32> skinBones; // 0764, four bone indices per vertex (specs/plugins/vertex-skin.md)
    QList<float> skinWeights; // 0765, four weights per vertex
    // OBC extension (FBX import option OBC_IMPORT_VERTEX_COLORS; specs/protocol/fbx-import.md "OBC extensions"):
    // rgba per vertex in the private element 7F08 (the original's form for mesh colours is not known).
    QList<float> vertexColors;
    bool hasNormals = true, hasTangents = false, hasUv1 = false, hasUv2 = false; // the elements present
    quint8 unknown0766 = 0;
    quint8 flags = FlagPositions;      // 0751
    std::array<qint16, 3> meanNormal{}; // 0610
    QByteArray drawBuffer;              // 0752 (its u32 dword count is size / 4)

    qsizetype vertexCount() const { return positions.size() / 3; }
    qsizetype triangleCount() const { return indices.size() / 3; }

    static std::optional<GeomMesh> decode(const Element *mesh0750);
    // Writes the stored fields as they are (the round trip).
    Element encode() const;

    // The derived fields from the arrays (a writer that set only the arrays):
    // 0751 from the arrays present, 0610 the mean normal, 0752 one triangle
    // group expanded from 0755 (the base mesh).
    void deriveFields();
    void deriveFlags();
    void deriveMeanNormal();
    QList<DrawGroup> triangleGroups() const;
    // Tangents T = normalise(B × N), B = dP/dv per vertex (AD§3.1).
    void computeTangents();
    // Area-weighted vertex normals (for level 0 of a mesh without normals).
    void computeNormals();
    bool normalsAllZero() const;

    // Level 0 of the LOD list (AD§3.1, §3.2): the triangles as strips, one
    // strip group per strip (more than MaxStripGroups strips: one triangle
    // group), vertices copied per strip (unindexed), indices the triangles of
    // each strip; zero normals computed.
    static GeomMesh levelZero(const GeomMesh &base);
    static constexpr qsizetype MaxStripGroups = 4;

    // The groups of the stored draw buffer (empty when malformed).
    QList<DrawGroup> drawGroups(bool *ok = nullptr) const;
    static QByteArray encodeDrawBuffer(const QList<DrawGroup> &groups, quint8 flags);
    static QList<DrawGroup> decodeDrawBuffer(const QByteArray &buffer, quint8 flags, bool *ok = nullptr);
    static qint16 snorm(float v);
};

// A plugin value of a merged group (058A): container path + plugin slot,
// and the plugin instance (0709 › 04E1).
struct GeomPluginValue {
    QString path;                    // "CONTAINER|T0/1/1/2/3*SCRIPT"
    const Element *plugin = nullptr; // 04E1
};

// A geometry object 0581 (S§8.2, AD§3).
struct GeomObject {
    static constexpr quint32 KindMerged = 0, KindImported = 1, KindPlugin = 4;
    const Element *el = nullptr;
    QByteArray name;     // 0522
    quint32 kind = 0;    // 0572
    std::optional<GeomMesh> base;   // 0580 › 0580 › 051E › 0750
    std::optional<GeomMesh> level0; // 0580 › 0580 › 0527 › 0001 › 0750
    const Element *tree = nullptr;       // 07C0
    const Element *directors = nullptr;  // 0587 › 042D
    QList<GeomPluginValue> pluginValues; // 058A
    std::optional<quint32> contentFlags; // 1820

    bool hasMesh() const { return base.has_value() || level0.has_value(); }
    // The mesh to draw: level 0 (AD§3.2 STATISTICS counts it), else the base.
    const GeomMesh *drawMesh() const { return level0 ? &*level0 : base ? &*base : nullptr; }
    static std::optional<GeomObject> decode(const Element *g0581);
};

// Decode → encode of every mesh of a geometry Data stream in place: each
// 0750 replaced by GeomMesh::decode(…).encode(). Equal to the input for every
// well-formed stream (the R2i gate (1)); `meshes` counts the 0750 seen.
QByteArray roundTripGeometryData(QByteArrayView data, int *meshes = nullptr, QString *error = nullptr);

// --- OBJ import (AD§3.3, §3.4) ------------------------------------------------------

// A classic material 0600 as the importer derives it from the MTL (AD§3.3).
struct ImportMaterial {
    std::array<float, 4> ambient{0.15686275f, 0.15686275f, 0.15686275f, 1}; // 0602
    std::array<float, 4> diffuse{0.78431374f, 0.78431374f, 0.78431374f, 1}; // 0604 and 0603
    std::array<float, 4> emission{0, 0, 0, 1};                              // 0605
    std::array<float, 4> specular{0, 0, 0, 1};                              // 0608
    float shininess = 25.6f;                                                 // 0607
    float alpha = 1;                                                         // 0601
    bool lit = true;                                                         // 0606
    // MTL `map_Kd` as written (AD§3.3 / FX§13: GEOM IMPORT does not import it; the OBC command
    // GEOM OBC_IMPORT … TEXTURES 1 does).
    QString diffuseMap;
};

struct ImportGroup {
    QString name;           // the OBJ group (`default` without one)
    GeomMesh base, level0;  // centred on the group's box centre, scaled by 100/E
    std::array<double, 3> position{}, scaling{1, 1, 1}; // the group container (original units, E/100)
    ImportMaterial material;
};

struct ImportResult {
    QList<ImportGroup> groups;
    std::array<double, 3> unifyPosition{}, unifyScaling{1, 1, 1}; // UNIFY: −centre·100/E, 100/E
};

// Parses an OBJ file (v, vt, vn, f, g, usemtl, mtllib; `v x y z r g b`
// colours ignored as the original does) and applies the normalisation.
std::optional<ImportResult> importObj(const QString &path, QString *error = nullptr);
std::optional<ImportResult> importObjText(const QByteArray &obj, const QHash<QString, QByteArray> &mtlFiles,
                                          QString *error = nullptr);

} // namespace obc::codec
