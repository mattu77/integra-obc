// Reader for Autodesk FBX files (binary and ASCII, versions 7.x; the 6.x ASCII
// object layout is read as far as it matches). Written from the publicly
// documented file layout; no third-party code. Two levels:
//   parse()  the generic node tree (name, properties, children);
//   load()   the objects and connections OBC imports: models with their
//            transform properties, meshes with their layers, materials,
//            textures, skin clusters and animation curves.
// How these become a scene is the importer's business (specs/protocol/fbx-import.md).
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>

#include <array>

namespace obc::codec::fbx {

// One property of a node record.
struct Value {
    enum Kind { Int, Double, String, Raw, IntArray, DoubleArray };
    Kind kind = Int;
    // The binary type code the value was read with or is to be written with (codec/FbxWrite.h):
    // Y C I L F D S R, arrays f d l i b; 0: not known (an ASCII file) — a writer picks by kind.
    char code = 0;
    qint64 i = 0;
    double d = 0;
    QByteArray s;     // String (binary: with the "\0\1" class separator kept), Raw
    QList<qint64> ia; // IntArray (also bool arrays)
    QList<double> da; // DoubleArray (also float arrays)

    bool isNumber() const { return kind == Int || kind == Double; }
    double number() const { return kind == Double ? d : double(i); }
    qint64 integer() const { return kind == Double ? qint64(d) : i; }
};

struct Node {
    QByteArray name;
    QList<Value> props;
    QList<Node> children;
    // The record has a nested list (binary: closed by a null record; ASCII: `{ }`), also when
    // it is empty. A writer always writes one for a node with children or without values.
    bool block = false;

    const Node *child(const char *n) const;
    QList<const Node *> all(const char *n) const;
    // The numbers of the node: its array property, or (ASCII 6.x) its number list.
    QList<double> doubles() const;
    QList<qint64> integers() const;
    QByteArray string(int index = 0) const; // "" when absent
};

struct Document {
    int version = 0; // 7400 = 7.4
    bool ascii = false;
    Node root;
};

bool isFbx(const QByteArray &data);
bool parse(const QByteArray &data, Document *doc, QString *error);

// --- the scene level -----------------------------------------------------------------

using Vec3 = std::array<double, 3>;
using Mat4 = std::array<double, 16>; // row-major, row vectors as FBX stores them (translation in 12..14)

constexpr qint64 TicksPerSecond = 46186158000LL;

struct LayerElement {
    QString name;
    QByteArray mapping;   // ByPolygonVertex, ByControlPoint (ByVertice), ByPolygon, AllSame
    QByteArray reference; // Direct, IndexToDirect (Index)
    QList<double> values;
    QList<qint64> index;
};

struct Mesh {
    qint64 id = 0;
    QString name;
    QList<double> vertices;           // xyz per control point
    QList<qint64> polygonVertexIndex; // the last corner of a polygon is stored as ~index
    QList<LayerElement> normals, uvs, colors;
    LayerElement materials;           // index = material slot per polygon (or AllSame)
    bool hasSmoothing = false;        // a LayerElementSmoothing is present
    QList<qint64> smoothing;          // its values (per polygon or per edge, as `smoothingMapping` says)
    QByteArray smoothingMapping;
    QList<qint64> skins;
};

struct Texture {
    qint64 id = 0;
    QString name;
    QString fileName, relativeFileName;
    QByteArray content; // the embedded file, if any
    QString uvSet;
    Vec3 translation{0, 0, 0}, scaling{1, 1, 1};
    Vec3 rotation{0, 0, 0};
};

struct Material {
    qint64 id = 0;
    QString name;
    QString shadingModel;
    QHash<QByteArray, QList<double>> props; // DiffuseColor, Opacity, Shininess, …
    QHash<QByteArray, qint64> textures;     // property name -> texture id
};

struct Cluster {
    qint64 id = 0;
    qint64 bone = 0; // model id
    QList<qint64> indexes;
    QList<double> weights;
    Mat4 transform{}, transformLink{};
};

struct Skin {
    qint64 id = 0;
    qint64 geometry = 0;
    QList<Cluster> clusters;
};

struct Model {
    qint64 id = 0;
    QString name;
    QByteArray type; // Mesh, Null, LimbNode, Root, Camera, Light, …
    qint64 parent = 0;
    QList<qint64> children; // in connection order
    Vec3 translation{0, 0, 0}, rotation{0, 0, 0}, scaling{1, 1, 1};
    Vec3 preRotation{0, 0, 0}, postRotation{0, 0, 0};
    Vec3 rotationOffset{0, 0, 0}, rotationPivot{0, 0, 0}, scalingOffset{0, 0, 0}, scalingPivot{0, 0, 0};
    Vec3 geometricTranslation{0, 0, 0}, geometricRotation{0, 0, 0}, geometricScaling{1, 1, 1};
    int rotationOrder = 0; // 0 XYZ, 1 XZY, 2 YZX, 3 YXZ, 4 ZXY, 5 ZYX
    bool rotationActive = false;
    int inheritType = 0;
    double visibility = 1;
    qint64 geometry = 0;
    qint64 attribute = 0;
    QList<qint64> materials; // slot order
    QHash<QByteArray, QList<double>> props; // every numeric property, as stored
    QHash<QByteArray, QByteArray> strings;  // every string property (user properties such as VizUUID)
};

// The node attribute of a model (camera, light, skeleton …): its type and numeric properties.
struct Attribute {
    qint64 id = 0;
    QByteArray type; // Camera, Light, LimbNode, Null, …
    QHash<QByteArray, QList<double>> props;
};

struct Curve {
    QList<qint64> times;      // ticks
    QList<float> values;
    QList<qint64> flags;      // per key (the run-length list expanded)
    QList<std::array<float, 4>> data; // per key: right slope, next left slope, weights word, velocity
    double defaultValue = 0;
};

struct CurveNode {
    qint64 id = 0;
    qint64 target = 0;   // the object animated (model, material, …)
    QByteArray property; // "Lcl Translation", "Lcl Rotation", "Lcl Scaling", "Visibility", …
    QHash<QByteArray, Curve> channels;   // "d|X", "d|Y", "d|Z", …
    QHash<QByteArray, double> defaults;
};

struct AnimLayer {
    qint64 id = 0;
    QString name;
    QList<CurveNode> nodes;
};

struct AnimStack {
    qint64 id = 0;
    QString name;
    qint64 localStart = 0, localStop = 0; // ticks
    QList<AnimLayer> layers;
};

struct Settings {
    int upAxis = 1, upAxisSign = 1;
    int frontAxis = 2, frontAxisSign = 1;
    int coordAxis = 0, coordAxisSign = 1;
    double unitScaleFactor = 1; // centimetres per unit
    int timeMode = 0;
    double customFrameRate = -1;
    qint64 timeSpanStart = 0, timeSpanStop = 0;
    double frameRate() const; // from timeMode / customFrameRate; 0 when unknown
};

struct Scene {
    int version = 0;
    Settings settings;
    QHash<qint64, Model> models;
    QList<qint64> roots; // models under the scene root, in connection order
    QHash<qint64, Mesh> meshes;
    QHash<qint64, Material> materials;
    QHash<qint64, Texture> textures;
    QHash<qint64, Skin> skins;
    QHash<qint64, Attribute> attributes;
    QList<AnimStack> stacks;
    QList<qint64> modelOrder; // the models in file order
};

bool load(const Document &doc, Scene *scene, QString *error);
bool load(const QByteArray &data, Scene *scene, QString *error);

// A curve at `ticks` (constant, linear and cubic keys; cubic uses the stored slopes
// and is evaluated as a Hermite span without weights).
double evaluate(const Curve &curve, qint64 ticks);

// The local matrix of the FBX transform chain
//   T · Roff · Rp · Rpre · R · Rpost⁻¹ · Rp⁻¹ · Soff · Sp · S · Sp⁻¹
// written for column vectors; returned row-major for row vectors (translation in 12..14).
Mat4 localMatrix(const Model &m, const Vec3 &translation, const Vec3 &rotationDeg, const Vec3 &scaling);
Mat4 multiply(const Mat4 &a, const Mat4 &b); // row vectors: a then b
// The rotation of Euler angles (degrees) applied in an FBX rotation order (0 XYZ … 5 ZYX), row vectors.
Mat4 rotationMatrix(const Vec3 &degrees, int order);
Mat4 identity();

} // namespace obc::codec::fbx
