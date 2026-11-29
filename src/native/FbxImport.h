// FBX scene import, the mapping (specs/protocol/fbx-import.md, cited FX§n): what a
// loaded FBX file (codec/FbxFile.h, our own reader) becomes in a scene. Pure data: the
// commands (CmdFbxImport.cpp) turn a Plan into containers, images and a saved scene.
#pragma once

#include "codec/FbxFile.h"
#include "codec/GeometryData.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <array>
#include <optional>

namespace obc::native::fbximport {

struct Options {
    bool v4 = true;       // IMPORT_RENDERENGINE_VERSION
    bool textures = true; // IMPORT_TEXTURE
    bool skinning = true; // IMPORT_VERTEX_SKINNING
    // FX§3.1 / QUESTIONS FX-2: false stores the original's numbers for nodes whose rotation
    // order is not XYZ (the order applied twice); true stores the angles that give the FBX
    // orientation under the mapped order. Not reachable from a command (the user decides).
    bool correctRotationOrders = false;
    // OBC extensions (FX "OBC extensions"; task properties OBC_*), all off by default.
    bool convertAxes = false;  // OBC_CONVERT_AXES: the file's axis system → Y up, right handed, on RootNode
    bool convertUnits = false; // OBC_CONVERT_UNITS: UnitScaleFactor as scaling on RootNode
    bool vertexColors = false; // OBC_IMPORT_VERTEX_COLORS: the first colour layer
    bool visibility = false;   // OBC_IMPORT_VISIBILITY: Visibility → the container's ACTIVE (static and animated)
    bool allTakes = false;     // OBC_IMPORT_ALL_TAKES: one director per further animation stack
};

// One key of an imported float curve with its handle (FX§8.3; S§12.4.1: bias in radians).
struct Key {
    double time = 0;
    float value = 0;
    float leftBias = 0, leftWeight = 0.3f, rightBias = 0, rightWeight = 0.3f;
};

struct Channel {
    enum Kind { Position, Rotation, Scaling, BaseColor, EmissiveColor, Active };
    Kind kind = Position;
    int director = 0; // 0: `Default`; n: Plan::directors[n − 1] (OBC_IMPORT_ALL_TAKES)
    QList<Key> axes[4]; // X Y Z, or R G B A; an axis without a curve is empty. Active: axes[0], values 0 / 1
};

struct Image {
    QString name;       // the hub name (FX§7)
    QString folder;     // the hub folder, leading slash, no trailing one
    QString file;       // the file on disk, or empty for embedded media
    QByteArray content; // embedded media
    QString mediaName;  // the embedded file's name
};

struct Material {
    bool present = false;
    // V4 (FX§6.1).
    std::array<float, 4> baseColor{0.8f, 0.8f, 0.8f, 1}, emissiveColor{0, 0, 0, 1};
    float emissiveIntensity = 1;
    int colorImage = -1, emissiveImage = -1, aoImage = -1; // indices into Plan::images
    std::array<float, 2> scaleUv{1, 1};
    QList<Channel> channels;
    // V3 (FX§6.2, §7).
    std::array<float, 4> ambient{0.2f, 0.2f, 0.2f, 1}, diffuse{0.8f, 0.8f, 0.8f, 1}, emission{0, 0, 0, 1}, specular{0.2f, 0.2f, 0.2f, 1};
    float shininess = 20; // the SET value (stored × 1.28)
    float alpha = 1;
    bool classicTexture = false; // a diffuse texture is connected (also when its file is missing)
    int classicImage = -1;
    std::array<float, 2> texScaling{1, 1}, texCenter{0, 0};
    std::array<float, 3> texRotation{0, 0, 0};
};

struct Light {
    int type = 0; // FBX LightType: 0 point, 1 directional, 2 spot, 3 area
    std::array<float, 3> color{1, 1, 1};
    double intensity = 100;         // FBX percent
    double innerAngle = 0, outerAngle = 45; // degrees
};

struct Node {
    qint64 fbxId = 0;
    QString name;
    QString uuid;              // from VizUUID ("8-4-4-16"), or empty: a new one
    quint32 rotationOrder = 1; // S§6.1 field 034E
    std::array<double, 3> position{0, 0, 0}, rotation{0, 0, 0}, scaling{1, 1, 1};
    bool active = true; // false only with OBC_IMPORT_VISIBILITY and Visibility 0
    bool hasMesh = false;
    codec::GeomMesh mesh;   // the base mesh
    codec::GeomMesh level0; // level 0: the base, with tangents 1 0 0 when there are no UVs (FX§4)
    Material material;
    std::optional<Light> light; // V4 container light
    QList<Channel> channels;
    bool bone = false;
    int boneIndex = 0, parentIndex = 0;
    std::array<double, 16> invBindPose{}; // M11 M12 … M44 (FX§11)
    bool skin = false;
    qint64 skinRoot = -1;                  // fbxId of the Root container's node; 0 = RootNode
    std::array<double, 16> skinMatrix{};   // M_11 … M_44
    QList<Node> children;                  // in container order (FX§2: reversed)
};

struct Camera {
    bool present = false;
    std::array<double, 3> position{0, 0, 0};
    double tilt = 0, pan = 0, twist = 0;
    double fovY = 45;
};

struct SceneLight { // V3 (FX§9)
    int type = 0;   // FBX LightType
    std::array<double, 3> position{0, 0, 0}, direction{0, 0, -100};
    std::array<float, 3> color{1, 1, 1};
    double cutoff = 45;
};

struct Plan {
    Node root; // the container `RootNode`
    QList<Image> images;
    Camera camera;
    QList<SceneLight> sceneLights;
    bool animated = false;
    QStringList directors; // OBC_IMPORT_ALL_TAKES: one more top-level director per further animation stack
};

// FX§2: the container name of an FBX node.
QString containerName(const QString &fbxName);
// FX§7: the image name of a texture file.
QString imageName(const QString &fileName);

// `fbxFile`: the source path (textures are looked up beside it); `location`, `name`: where
// the scene goes (DB_LOCATION with a leading slash, DB_NAME).
Plan build(const codec::fbx::Scene &scene, const QString &fbxFile, const QString &location, const QString &name, const Options &options);

// The pieces, for tests.
struct Decomposed {
    std::array<double, 3> position, rotation, scaling;
};
Decomposed decompose(const codec::fbx::Mat4 &local); // FX§3.1: translation, Euler XYZ (degrees), scale factors
// The static transformation of a node as the importer stores it (FX§3.1), and its 034E value.
Decomposed nodeTransform(const codec::fbx::Model &m, const Options &options);
quint32 rotationOrderField(int fbxOrder);
bool invert(const codec::fbx::Mat4 &m, codec::fbx::Mat4 *out);
// FX§4: the mesh of a geometry (one vertex per polygon corner).
// `controlPoints`: the control point of every stored vertex.
codec::GeomMesh buildMesh(const codec::fbx::Mesh &mesh, QList<qint64> *controlPoints = nullptr, bool vertexColors = false);
// OBC_CONVERT_AXES: the matrix (row vectors) that takes the file's axis system to Y up, +Z front, +X right.
codec::fbx::Mat4 axisConversion(const codec::fbx::Settings &settings);

} // namespace obc::native::fbximport
