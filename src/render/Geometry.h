// Meshes of the renderer (specs/render/geometry-plugins.md, cited RP§n): the
// mesh type plugin geometry is built into (the geometry plugins themselves are
// modules, plugins/geometry/), the default image quad and mesh assets. Meshes
// hold the primitives (strips / fans) the engine reports, so the vertex and
// primitive counts are comparable with INFO_STATE (RP§0.2).
#pragma once

#include <QHash>
#include <QList>
#include <QSize>
#include <QString>

#include <atomic>
#include <memory>
#include <mutex>

#include <array>
#include <optional>

namespace obc::codec {
struct ScenePlugin;
struct GeomMesh;
} // namespace obc::codec

namespace obc::render {

struct MeshVertex {
    float px = 0, py = 0, pz = 0;
    float nx = 0, ny = 0, nz = 1;
    float u = 0, v = 0;
    float r = 1, g = 1, b = 1, a = 1; // vertex colour (Fade_Rectangle, Rectangle corners)
};

struct MeshPrimitive {
    enum Type { TriangleStrip, TriangleFan, Triangles };
    Type type = TriangleStrip;
    int first = 0;
    int count = 0;
};

struct BoundingBox {
    std::array<double, 3> min{0, 0, 0}, max{0, 0, 0};
    bool valid = false;
    void add(double x, double y, double z);
};

struct Mesh {
    QList<MeshVertex> vertices;
    QList<MeshPrimitive> primitives;
    // Per-vertex tangents of custom geometry (AD§3.1 0758, for normal maps);
    // empty: none (the shader then builds a derivative frame).
    QList<std::array<float, 3>> tangents;
    // Per-vertex bones and weights of a skinned mesh (specs/plugins/vertex-skin.md); empty: not skinned.
    QList<std::array<qint32, 4>> skinBones;
    QList<std::array<float, 4>> skinWeights;
    bool vertexColors = false;   // the vertex colour replaces the material colour
    bool vertexAlpha = false;    // some vertex alpha < 1
    bool vertexTint = false;     // the vertex colour multiplies the material in V4 too (TFx per-character colour / alpha)
    // Vertices with a zero normal are drawn in their vertex colour alone, unlit, whatever the
    // item's material (classic pipeline): the shadow's quads of a text drawn with its shadow as
    // one item (TE§14, draw merging).
    bool vertexFlat = false;
    // The vertex colour is the classic material's ambient and diffuse colour of a lit item (and
    // its alpha the vertex alpha): a lit classic text in a colour of its own, whose specular
    // term the colour does not tint (TE§4.2).
    bool vertexMaterial = false;
    bool layoutKnown = true;     // false: counts / layout not specified (R-P1, R-P3)
    QString note;                // why the geometry is approximate, if it is

    // A hash of the vertex and primitive data, computed once (the GPU
    // buffers are shared by content; workers precompute it, NF§2.3).
    quint64 contentKey() const;
    mutable std::atomic<quint64> cachedKey{0};
    // The box of the vertices of each bone (skinnedBounds), made once; not copied.
    mutable std::shared_ptr<const QList<BoundingBox>> boneBoxes;
    Mesh() = default;
    Mesh(const Mesh &o) : vertices(o.vertices), primitives(o.primitives), tangents(o.tangents), skinBones(o.skinBones), skinWeights(o.skinWeights), vertexColors(o.vertexColors), vertexAlpha(o.vertexAlpha), vertexTint(o.vertexTint), vertexFlat(o.vertexFlat), vertexMaterial(o.vertexMaterial), layoutKnown(o.layoutKnown), note(o.note) {}
    Mesh &operator=(const Mesh &o)
    {
        vertices = o.vertices;
        primitives = o.primitives;
        tangents = o.tangents;
        skinBones = o.skinBones;
        skinWeights = o.skinWeights;
        vertexColors = o.vertexColors;
        vertexAlpha = o.vertexAlpha;
        vertexTint = o.vertexTint;
        vertexFlat = o.vertexFlat;
        vertexMaterial = o.vertexMaterial;
        layoutKnown = o.layoutKnown;
        note = o.note;
        cachedKey = 0;
        return *this;
    }

    int vertexCount() const { return int(vertices.size()); }
    int primitiveCount() const { return int(primitives.size()); }
    BoundingBox bounds() const;
    // Every primitive as a triangle list (indices into vertices).
    QList<quint32> triangleIndices() const;
    // Unique triangle edges, for the wireframe draw mode.
    QList<quint32> edgeIndices() const;

    // Builders used by the generators.
    int add(const MeshVertex &v);
    void beginPrimitive(MeshPrimitive::Type type);
    void endPrimitive();
};

// Plugin parameters by name (S§8.5), with the descriptor defaults applied by
// the generators. Numbers hold FLOAT / INT / BOOL / RADIO / LIST / DATA values,
// texts STRING / TEXT / IMAGE / CONTAINER values (plugins B1).
class PluginParams
{
public:
    PluginParams() = default;
    static PluginParams fromPlugin(const codec::ScenePlugin &plugin);

    double number(const QString &name, double fallback) const;
    bool flag(const QString &name, bool fallback) const { return number(name, fallback ? 1 : 0) != 0; }
    std::array<float, 4> color(const QString &name, std::array<float, 4> fallback = {1, 1, 1, 1}) const;
    QString text(const QString &name) const { return m_text.value(name); }
    bool hasNumber(const QString &name) const { return m_num.contains(name); }
    bool hasText(const QString &name) const { return m_text.contains(name); }
    bool hasColor(const QString &name) const { return m_color.contains(name); }

    void setNumber(const QString &name, double v) { m_num.insert(name, v); }
    void setColor(const QString &name, std::array<float, 4> c) { m_color.insert(name, c); }
    void setText(const QString &name, const QString &v) { m_text.insert(name, v); }

    const QHash<QString, double> &numbers() const { return m_num; }
    const QHash<QString, std::array<float, 4>> &colors() const { return m_color; }
    const QHash<QString, QString> &texts() const { return m_text; }

    bool operator==(const PluginParams &o) const { return m_num == o.m_num && m_color == o.m_color && m_text == o.m_text; }
    // A stable digest of every value (the read signature of the plugin pass).
    QByteArray fingerprint() const;

private:
    QHash<QString, double> m_num;
    QHash<QString, std::array<float, 4>> m_color;
    QHash<QString, QString> m_text;
};

// The quad of a container with a classic texture and no geometry (RP§13):
// width 100, height 100·h/w for an image of w × h pixels, centred at the
// origin; texture coordinates 0…1 over the quad. Without a size (image not
// resolvable, RP§13 [?]) 100 × 100.
Mesh imageQuad(QSize imageSize = {});
// Triangle mesh of a geometry asset (RP§12, asset-data.md §3.1).
// A custom-geometry mesh (AD§3.1, §3.2): the arrays of `m` in the primitive
// structure of its draw buffer (strips stay strips; a triangle group or an
// unreadable buffer: the indexed triangles expanded), with tangents.
// The mesh deformed by `matrices`, 16 floats per bone, m[col * 4 + row] (specs/plugins/vertex-skin.md).
Mesh skinnedMesh(const Mesh &base, const QList<float> &matrices);
// The box of the deformed mesh without deforming it: the boxes of the vertices of each bone
// (found once per mesh), moved by the bone's matrix and united. It contains the deformed
// mesh; it can be a little larger.
BoundingBox skinnedBounds(const Mesh &base, const QList<float> &matrices);

// A skinned mesh in one pose: the mesh as stored and the bone matrices. The renderer deforms
// it on the graphics card (specs/render/gpu-skinning.md); whoever needs the deformed vertices
// on the CPU (export, picking, a renderer without compute shaders) asks for deformed(), which
// is made once per pose.
struct SkinPose {
    std::shared_ptr<const Mesh> base;
    QList<float> matrices; // 16 floats per bone, m[col * 4 + row]
    std::shared_ptr<const Mesh> deformed() const;

private:
    mutable std::mutex m_mutex;
    mutable std::shared_ptr<const Mesh> m_deformed;
};
Mesh meshFromGeom(const codec::GeomMesh &m);

} // namespace obc::render
