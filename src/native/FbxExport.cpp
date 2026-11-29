// FBX scene export: the mapping of specs/protocol/obc-export.md (OX§4).
#include "FbxExport.h"

#include "ExportMesh.h"
#include "FbxImport.h"

#include "codec/FbxWrite.h"
#include "codec/SceneData.h"
#include "render/Animation.h"
#include "render/AssetLibrary.h"
#include "render/SceneEvaluator.h"

#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace obc::native::fbxexport {

namespace fbx = codec::fbx;
using codec::SceneChannel;
using codec::SceneContainer;
using codec::SceneKey;
using exportmesh::MeshData;
using render::LiveNode;

int fbxRotationOrder(quint32 field)
{
    // 034E: 0 XYZ, 1 ZYX, 2 ZXY, 3 YXZ, 4 YZX, 5 XZY (matrix products) → FBX eZYX 5, eXYZ 0,
    // eYXZ 3, eZXY 4, eXZY 1, eYZX 2 (orders of application, FX§3.1).
    static const int map[6] = {5, 0, 3, 4, 1, 2};
    return field < 6 ? map[field] : 0;
}

namespace {

constexpr double kTicks = double(fbx::TicksPerSecond);
// The weights word of a key without weighted tangents: two times 3333 / 9999.
constexpr qint32 kDefaultWeights = 218434821;

qint64 ticks(double seconds)
{
    return qint64(std::llround(seconds * kTicks));
}

double bitsAsFloat(qint32 bits)
{
    float f;
    std::memcpy(&f, &bits, 4);
    return double(f);
}

fbx::Node P(const char *name, const char *type, const char *label, const char *flags, std::initializer_list<fbx::Value> values)
{
    QList<fbx::Value> props{fbx::vString(name), fbx::vString(type), fbx::vString(label), fbx::vString(flags)};
    for (const fbx::Value &v : values)
        props.append(v);
    return fbx::node("P", props);
}

fbx::Node pVec(const char *name, const char *type, const char *label, const char *flags, const std::array<double, 3> &v)
{
    return P(name, type, label, flags, {fbx::vDouble(v[0]), fbx::vDouble(v[1]), fbx::vDouble(v[2])});
}

fbx::Node pColor(const char *name, const std::array<double, 3> &v)
{
    return pVec(name, "Color", "", "A", v);
}

fbx::Node pNumber(const char *name, double v)
{
    return P(name, "Number", "", "A", {fbx::vDouble(v)});
}

fbx::Node pInt(const char *name, int v)
{
    return P(name, "int", "Integer", "", {fbx::vInt(v)});
}

fbx::Node pEnum(const char *name, int v)
{
    return P(name, "enum", "", "", {fbx::vInt(v)});
}

fbx::Node pTime(const char *name, qint64 t)
{
    return P(name, "KTime", "Time", "", {fbx::vLong(t)});
}

// One key of an exported curve (OX§4.7).
struct KeyOut {
    double time = 0; // seconds, stack time
    float value = 0;
    float right = 0, nextLeft = 0; // slopes, value per second
    float rightWeight = 1.0f / 3, nextLeftWeight = 1.0f / 3; // fractions of the interval
    bool constant = false;
};

struct CurveOut {
    QList<KeyOut> keys;
};

struct NodeCurves {
    qint64 target = 0;
    QByteArray property;  // "Lcl Translation", "DiffuseColor", "Visibility"
    QByteArray nodeName;  // T, R, S, Visibility, DiffuseColor …
    QList<QByteArray> channelNames; // d|X …
    QList<double> defaults;
    QList<CurveOut> curves; // per channel; empty keys: no curve
};

bool loops(const SceneChannel &ch)
{
    return (ch.preSwing.present() && ch.preSwing.value) || (ch.postSwing.present() && ch.postSwing.value) || (ch.preLoop.present() && ch.preLoop.value)
        || (ch.postLoop.present() && ch.postLoop.value);
}

// The keys of a float curve, when every segment is a smooth Bézier span (the form the import
// writes, FX§8.3); false: the curve has to be sampled.
bool exactCurve(const SceneChannel &axis, CurveOut *out)
{
    if (loops(axis))
        return false;
    const QList<SceneKey> &keys = axis.keys;
    for (const SceneKey &k : keys) {
        if (!k.time.present() || !k.scalar.present())
            return false;
        KeyOut o;
        o.time = k.time.value;
        o.value = k.scalar.value;
        out->keys.append(o);
    }
    for (qsizetype i = 0; i + 1 < keys.size(); ++i) {
        if (keys[i].handles.isEmpty() || keys[i + 1].handles.isEmpty())
            return false;
        const codec::SceneHandle &a = keys[i].handles.first(), &b = keys[i + 1].handles.first();
        if ((a.rightMode.present() && a.rightMode.value != 0) || (b.leftMode.present() && b.leftMode.value != 0))
            return false;
        const double rb = a.rightBias.present() ? double(a.rightBias.value) : 0.0, lb = b.leftBias.present() ? double(b.leftBias.value) : 0.0;
        const double rw = a.rightWeight.present() ? double(a.rightWeight.value) : 0.3, lw = b.leftWeight.present() ? double(b.leftWeight.value) : 0.3;
        if (std::abs(rb) > 1.5706 || std::abs(lb) > 1.5706) // a vertical handle has no slope
            return false;
        KeyOut &o = out->keys[i];
        o.right = float(std::tan(rb));
        o.nextLeft = float(-std::tan(lb));
        // FX§8.3: weight = sqrt(1 + slope²) / 3 is the unweighted (Hermite) handle.
        o.rightWeight = float(rw / std::sqrt(1.0 + double(o.right) * double(o.right)));
        o.nextLeftWeight = float(lw / std::sqrt(1.0 + double(o.nextLeft) * double(o.nextLeft)));
    }
    return true;
}

// Slopes of sampled keys: central differences.
void sampledSlopes(CurveOut &c)
{
    const qsizetype n = c.keys.size();
    auto slopeAt = [&](qsizetype i) {
        const qsizetype a = qMax<qsizetype>(0, i - 1), b = qMin(n - 1, i + 1);
        const double dt = c.keys[b].time - c.keys[a].time;
        return dt > 0 ? float((double(c.keys[b].value) - double(c.keys[a].value)) / dt) : 0.0f;
    };
    for (qsizetype i = 0; i + 1 < n; ++i) {
        c.keys[i].right = slopeAt(i);
        c.keys[i].nextLeft = slopeAt(i + 1);
    }
}

struct TextureTransform {
    std::array<double, 3> translation{0, 0, 0}, rotation{0, 0, 0}, scaling{1, 1, 1};
};

struct Builder {
    render::LiveScene &live;
    Options options;
    QString fbxFile;
    codec::SceneDocument &doc;
    render::AssetLibrary *assets;
    Result out;

    Builder(render::LiveScene &l, const Options &o, const QString &file)
        : live(l)
        , options(o)
        , fbxFile(file)
        , doc(l.document())
        , assets(l.assets())
    {
    }

    qint64 nextId = 1000000;
    QList<fbx::Node> objects, connections;
    QHash<const LiveNode *, qint64> modelIds;
    QHash<const LiveNode *, qint64> geometryIds;
    QHash<const LiveNode *, MeshData> skinnedMeshes;
    QHash<codec::AssetId, qint64> videoIds;
    QHash<codec::AssetId, QString> videoFiles;
    QStringList usedFiles;
    QSet<QString> noted;
    // Animation: per top-level director.
    QStringList directorNames;
    QList<QList<NodeCurves>> stackCurves;

    qint64 id() { return ++nextId; }
    void oo(qint64 child, qint64 parent) { connections.append(fbx::node("C", {fbx::vString("OO"), fbx::vLong(child), fbx::vLong(parent)})); }
    void op(qint64 child, qint64 parent, const QByteArray &property)
    {
        connections.append(fbx::node("C", {fbx::vString("OP"), fbx::vLong(child), fbx::vLong(parent), fbx::vString(property)}));
    }
    void note(const QString &text)
    {
        if (!noted.contains(text)) {
            noted.insert(text);
            out.notes.append(text);
        }
    }

    // --- geometry (OX§4.2) -----------------------------------------------------------------

    qint64 geometry(const QString &name, const MeshData &m)
    {
        const qint64 gid = id();
        const QList<QList<quint32>> polys = exportmesh::polygonsOf(m);
        QList<double> vertices;
        vertices.reserve(m.positions.size());
        for (float f : m.positions)
            vertices.append(double(f));
        QList<qint64> pvi, corner;
        for (const QList<quint32> &p : polys)
            for (qsizetype i = 0; i < p.size(); ++i) {
                pvi.append(i + 1 == p.size() ? ~qint64(p[i]) : qint64(p[i]));
                corner.append(qint64(p[i]));
            }
        QList<fbx::Node> ch{fbx::node("Vertices", {fbx::vDoubles(vertices)}), fbx::node("PolygonVertexIndex", {fbx::vInts(pvi)}),
                            fbx::node("GeometryVersion", {fbx::vInt(124)})};
        QList<QList<QPair<QByteArray, int>>> layers(1);
        const qsizetype n = m.vertexCount();
        if (m.normals.size() >= 3 * n) {
            QList<double> normals;
            normals.reserve(corner.size() * 3);
            for (qint64 c : corner)
                for (int k = 0; k < 3; ++k)
                    normals.append(double(m.normals[3 * c + k]));
            ch.append(fbx::node("LayerElementNormal", {fbx::vInt(0)},
                                {fbx::node("Version", {fbx::vInt(101)}), fbx::node("Name", {fbx::vString("")}),
                                 fbx::node("MappingInformationType", {fbx::vString("ByPolygonVertex")}),
                                 fbx::node("ReferenceInformationType", {fbx::vString("Direct")}), fbx::node("Normals", {fbx::vDoubles(normals)})}));
            layers[0].append({"LayerElementNormal", 0});
        }
        if (m.colors.size() >= 4 * n) {
            QList<double> colors;
            for (float f : m.colors)
                colors.append(double(f));
            ch.append(fbx::node("LayerElementColor", {fbx::vInt(0)},
                                {fbx::node("Version", {fbx::vInt(101)}), fbx::node("Name", {fbx::vString("Col")}),
                                 fbx::node("MappingInformationType", {fbx::vString("ByPolygonVertex")}),
                                 fbx::node("ReferenceInformationType", {fbx::vString("IndexToDirect")}), fbx::node("Colors", {fbx::vDoubles(colors)}),
                                 fbx::node("ColorIndex", {fbx::vInts(corner)})}));
            layers[0].append({"LayerElementColor", 0});
        }
        int uvSet = 0;
        for (const QList<float> *uv : {&m.uv, &m.uv2}) {
            if (uv->size() < 2 * n || uv->isEmpty())
                continue;
            QList<double> values;
            for (float f : *uv)
                values.append(double(f));
            ch.append(fbx::node("LayerElementUV", {fbx::vInt(uvSet)},
                                {fbx::node("Version", {fbx::vInt(101)}), fbx::node("Name", {fbx::vString(uvSet == 0 ? "UVMap" : "UVMap2")}),
                                 fbx::node("MappingInformationType", {fbx::vString("ByPolygonVertex")}),
                                 fbx::node("ReferenceInformationType", {fbx::vString("IndexToDirect")}), fbx::node("UV", {fbx::vDoubles(values)}),
                                 fbx::node("UVIndex", {fbx::vInts(corner)})}));
            while (layers.size() <= uvSet)
                layers.append(QList<QPair<QByteArray, int>>());
            layers[uvSet].append({"LayerElementUV", uvSet});
            ++uvSet;
        }
        ch.append(fbx::node("LayerElementMaterial", {fbx::vInt(0)},
                            {fbx::node("Version", {fbx::vInt(101)}), fbx::node("Name", {fbx::vString("")}),
                             fbx::node("MappingInformationType", {fbx::vString("AllSame")}),
                             fbx::node("ReferenceInformationType", {fbx::vString("IndexToDirect")}), fbx::node("Materials", {fbx::vInts({0})})}));
        layers[0].append({"LayerElementMaterial", 0});
        for (int k = 0; k < layers.size(); ++k) {
            QList<fbx::Node> le{fbx::node("Version", {fbx::vInt(100)})};
            for (const auto &[type, index] : std::as_const(layers[k]))
                le.append(fbx::node("LayerElement", {}, {fbx::node("Type", {fbx::vString(type)}), fbx::node("TypedIndex", {fbx::vInt(index)})}));
            ch.append(fbx::node("Layer", {fbx::vInt(k)}, le));
        }
        objects.append(fbx::node("Geometry", {fbx::vLong(gid), fbx::vName("Geometry", name), fbx::vString("Mesh")}, ch));
        ++out.meshes;
        return gid;
    }

    // --- textures (OX§4.4) -----------------------------------------------------------------

    // The Video of an image (one per image), 0 when the image cannot be read.
    qint64 video(const codec::AssetId &imageId)
    {
        if (auto it = videoIds.constFind(imageId); it != videoIds.cend())
            return *it;
        const QByteArray png = exportmesh::pngOf(assets, imageId);
        if (png.isEmpty()) {
            note(QStringLiteral("image %1 could not be read: its texture is not exported").arg(imageId.toEngineString(true)));
            videoIds.insert(imageId, 0);
            return 0;
        }
        const QString file = exportmesh::imageFileName(assets, imageId, &usedFiles);
        const QString name = QFileInfo(file).completeBaseName();
        // EMBED 1: only the relative name (nothing is written beside the FBX).
        const QString absolute = options.embed ? file : QFileInfo(fbxFile).absolutePath() + u'/' + file;
        const qint64 vid = id();
        QList<fbx::Node> ch{fbx::node("Type", {fbx::vString("Clip")}),
                            fbx::node("Properties70", {}, {P("Path", "KString", "XRefUrl", "", {fbx::vString(absolute)})}),
                            fbx::node("UseMipMap", {fbx::vInt(0)}), fbx::node("Filename", {fbx::vString(absolute)}),
                            fbx::node("RelativeFilename", {fbx::vString(file)})};
        if (options.embed)
            ch.append(fbx::node("Content", {fbx::vRaw(png)}));
        else
            out.files.append({file, png});
        objects.append(fbx::node("Video", {fbx::vLong(vid), fbx::vName("Video", name), fbx::vString("Clip")}, ch));
        videoIds.insert(imageId, vid);
        videoFiles.insert(imageId, file);
        return vid;
    }

    void texture(qint64 material, const char *property, const codec::AssetId &imageId, const TextureTransform &t = TextureTransform())
    {
        if (!options.textures || imageId.isNull())
            return;
        const qint64 vid = video(imageId);
        if (!vid)
            return;
        const QString file = videoFiles.value(imageId);
        const QString name = QFileInfo(file).completeBaseName();
        const QString absolute = options.embed ? file : QFileInfo(fbxFile).absolutePath() + u'/' + file;
        const qint64 tid = id();
        QList<fbx::Node> props{P("UseMaterial", "bool", "", "", {fbx::vInt(1)})};
        if (t.translation != std::array<double, 3>{0, 0, 0})
            props.append(pVec("Translation", "Vector", "", "A", t.translation));
        if (t.rotation != std::array<double, 3>{0, 0, 0})
            props.append(pVec("Rotation", "Vector", "", "A", t.rotation));
        if (t.scaling != std::array<double, 3>{1, 1, 1})
            props.append(pVec("Scaling", "Vector", "", "A", t.scaling));
        objects.append(fbx::node("Texture", {fbx::vLong(tid), fbx::vName("Texture", name), fbx::vString("")},
                                 {fbx::node("Type", {fbx::vString("TextureVideoClip")}), fbx::node("Version", {fbx::vInt(202)}),
                                  fbx::node("TextureName", {fbx::vName("Texture", name)}), fbx::node("Properties70", {}, props),
                                  fbx::node("Media", {fbx::vName("Video", name)}), fbx::node("FileName", {fbx::vString(absolute)}),
                                  fbx::node("RelativeFilename", {fbx::vString(file)}),
                                  fbx::node("ModelUVTranslation", {fbx::vDouble(0), fbx::vDouble(0)}),
                                  fbx::node("ModelUVScaling", {fbx::vDouble(1), fbx::vDouble(1)}),
                                  fbx::node("Texture_Alpha_Source", {fbx::vString("None")}),
                                  fbx::node("Cropping", {fbx::vInt(0), fbx::vInt(0), fbx::vInt(0), fbx::vInt(0)})}));
        oo(vid, tid);
        op(tid, material, property);
        ++out.textures;
    }

    // --- materials (OX§4.3) ----------------------------------------------------------------

    static std::array<double, 3> rgb(const codec::Vec4 &c) { return {double(c[0]), double(c[1]), double(c[2])}; }

    qint64 materialObject(const QString &name, const QList<fbx::Node> &props)
    {
        const qint64 mid = id();
        QList<fbx::Node> all{P("ShadingModel", "KString", "", "", {fbx::vString("phong")})};
        all += props;
        objects.append(fbx::node("Material", {fbx::vLong(mid), fbx::vName("Material", name), fbx::vString("")},
                                 {fbx::node("Version", {fbx::vInt(102)}), fbx::node("ShadingModel", {fbx::vString("phong")}),
                                  fbx::node("MultiLayer", {fbx::vInt(0)}), fbx::node("Properties70", {}, all)}));
        ++out.materials;
        return mid;
    }

    codec::AssetId reference(const LiveNode &n, quint32 index, const QList<codec::AssetId> *own = nullptr)
    {
        const QList<codec::AssetId> &refs = own ? *own : live.referencesOf(n);
        return qsizetype(index) < refs.size() ? refs[qsizetype(index)] : codec::AssetId();
    }

    // The material of a container that draws a mesh; 0: none.
    qint64 material(const LiveNode &n, const SceneContainer &c, qint64 model)
    {
        // V4: the definition of slot 1 (its own, the animated copy, or a referenced asset).
        const codec::SceneV4Material *v4 = n.animV4Material ? &*n.animV4Material : c.v4Material ? &*c.v4Material : nullptr;
        std::shared_ptr<const render::MaterialDefinitionAsset> linked;
        const QList<codec::AssetId> *refs = nullptr;
        if (!v4 && c.v4MaterialRef.present() && assets) {
            linked = assets->materialDefinition(reference(n, c.v4MaterialRef.value));
            if (linked) {
                v4 = &linked->material;
                refs = &linked->references;
            }
        }
        const bool engineV4 = live.engine() == render::RenderEngine::V4;
        if (v4 && (engineV4 || !c.material) && v4->classId != codec::SceneV4Material::ClassInvisible) {
            QList<fbx::Node> props;
            const bool pbr = v4->classId == codec::SceneV4Material::ClassPbr;
            const codec::Vec4 base = pbr ? (v4->baseColor.present() ? v4->baseColor.value : codec::Vec4{0.8f, 0.8f, 0.8f, 1})
                                         : (v4->color.present() ? v4->color.value : v4->diffuseColor.present() ? v4->diffuseColor.value : codec::Vec4{0.8f, 0.8f, 0.8f, 1});
            const codec::Vec4 emissive = v4->emissiveColor.present() ? v4->emissiveColor.value : codec::Vec4{0, 0, 0, 1};
            props.append(pColor("DiffuseColor", rgb(base)));
            props.append(pNumber("DiffuseFactor", 1.0));
            props.append(pColor("EmissiveColor", rgb(emissive)));
            props.append(pNumber("EmissiveFactor", v4->emissiveIntensity.present() ? double(v4->emissiveIntensity.value) : 1.0));
            props.append(pNumber("TransparencyFactor", 1.0 - double(base[3])));
            props.append(pNumber("Opacity", double(base[3])));
            if (pbr) {
                // For other readers (the import ignores them, FX§6.1): the gloss of the roughness and
                // the metallic factor as the reflection factor.
                const double rough = std::clamp(v4->roughness.present() ? double(v4->roughness.value) : 1.0 / 3, 0.0, 1.0);
                const double shininess = (10.0 * (1.0 - rough)) * (10.0 * (1.0 - rough));
                props.append(pColor("SpecularColor", {0.2, 0.2, 0.2}));
                props.append(pNumber("Shininess", shininess));
                props.append(pNumber("ShininessExponent", shininess));
                props.append(pNumber("ReflectionFactor", v4->metallic.present() ? double(v4->metallic.value) : 0.0));
            } else {
                if (v4->ambientColor.present())
                    props.append(pColor("AmbientColor", rgb(v4->ambientColor.value)));
                if (v4->specularColor.present())
                    props.append(pColor("SpecularColor", rgb(v4->specularColor.value)));
                const double shininess = v4->shininess.present() ? double(v4->shininess.value) : 20.0;
                props.append(pNumber("Shininess", shininess));
                props.append(pNumber("ShininessExponent", shininess));
            }
            const qint64 mid = materialObject(n.name, props);
            oo(mid, model);
            TextureTransform t;
            if (v4->scaleUV.present())
                t.scaling = {double(v4->scaleUV.value[0]), double(v4->scaleUV.value[1]), 1.0};
            if (v4->colorTextureRef.present())
                texture(mid, "DiffuseColor", reference(n, v4->colorTextureRef.value, refs), t);
            if (v4->emissiveMap.present())
                texture(mid, "EmissiveColor", reference(n, v4->emissiveMap.ref.value, refs));
            if (pbr ? v4->aoMap.present() : v4->ambientMap.present())
                texture(mid, "AmbientColor", reference(n, pbr ? v4->aoMap.ref.value : v4->ambientMap.ref.value, refs));
            for (const codec::SceneV4Material::TextureSlot *slot : {&v4->normalMap, &v4->roughnessMap, &v4->metallicMap, &v4->heightMap, &v4->specularMaskMap, &v4->environmentMap, &v4->diffuseMap, &v4->specularMap})
                if (slot->present())
                    note(QStringLiteral("V4 material textures other than colour, emissive and ambient occlusion are not exported"));
            if (options.animation && !linked && c.v4Material)
                for (const SceneChannel &ch : c.v4Material->channels)
                    colourChannel(ch, mid, base, emissive);
            return mid;
        }
        const bool textured = c.texture && (!c.textureActive.present() || c.textureActive.value != 0) && c.texture->imageRef.present();
        if (!c.material && !textured)
            return 0;
        QList<fbx::Node> props;
        if (c.material) {
            const codec::SceneMaterial &m = *c.material;
            if (m.ambient.present())
                props.append(pColor("AmbientColor", rgb(m.ambient.value)));
            props.append(pColor("DiffuseColor", m.diffuse.present() ? rgb(m.diffuse.value) : std::array<double, 3>{0.8, 0.8, 0.8}));
            if (m.emission.present())
                props.append(pColor("EmissiveColor", rgb(m.emission.value)));
            if (m.specular.present())
                props.append(pColor("SpecularColor", rgb(m.specular.value)));
            // FX§6.2: the stored shininess is the SET value × 1.28.
            const double shininess = m.shininess.present() ? double(m.shininess.value) / 1.28 : 20.0;
            props.append(pNumber("Shininess", shininess));
            props.append(pNumber("ShininessExponent", shininess));
            const double alpha = m.alpha.present() ? double(m.alpha.value) : 1.0;
            props.append(pNumber("TransparencyFactor", 1.0 - alpha));
            props.append(pNumber("Opacity", alpha));
        } else {
            // A texture without a material is drawn white.
            props.append(pColor("DiffuseColor", {1, 1, 1}));
        }
        const qint64 mid = materialObject(n.name, props);
        oo(mid, model);
        if (textured) {
            // The inverse of FX§7 [I]: scaling 1/s, the rotation, centre = 20 · translation.
            const codec::SceneTexture &t = n.animTexture ? *n.animTexture : *c.texture;
            TextureTransform tt;
            if (t.scale.present())
                tt.scaling = {t.scale.value[0] != 0 ? 1.0 / double(t.scale.value[0]) : 1.0, t.scale.value[1] != 0 ? 1.0 / double(t.scale.value[1]) : 1.0, 1.0};
            if (t.rotation.present())
                tt.rotation = {double(t.rotation.value[0]), double(t.rotation.value[1]), double(t.rotation.value[2])};
            if (t.center.present())
                tt.translation = {double(t.center.value[0]) / 20.0, double(t.center.value[1]) / 20.0, 0.0};
            texture(mid, "DiffuseColor", reference(n, c.texture->imageRef.value), tt);
        }
        return mid;
    }

    // --- animation (OX§4.7) ----------------------------------------------------------------

    // The stack (top-level director) of a channel and the offset of its director's time in it.
    int stackOf(const SceneChannel &ch, double *offset)
    {
        const QString path = codec::fieldText(ch.director);
        bool ok = false;
        const int top = path.section(u'/', 0, 0).toInt(&ok);
        if (!ok || top < 0 || top >= directorNames.size())
            return -1;
        *offset = -render::SceneEvaluator::directorTime(doc, path, 0.0);
        return top;
    }

    void addCurves(int stack, NodeCurves nc)
    {
        bool any = false;
        for (const CurveOut &c : std::as_const(nc.curves))
            any = any || !c.keys.isEmpty();
        if (!any || stack < 0)
            return;
        while (stackCurves.size() <= stack)
            stackCurves.append(QList<NodeCurves>());
        stackCurves[stack].append(std::move(nc));
    }

    // The per-axis curves of a split or a whole channel; `components`: 3 (vector) or 4 (colour).
    QList<CurveOut> axisCurves(const SceneChannel &ch, int components, double offset, const std::array<double, 4> &subtract)
    {
        QList<CurveOut> curves(components);
        bool exact = !ch.axes.isEmpty() && ch.keys.isEmpty() && !loops(ch);
        if (exact)
            for (int a = 0; a < components && a < ch.axes.size() && exact; ++a) {
                CurveOut c;
                exact = exactCurve(ch.axes[a], &c);
                curves[a] = c;
            }
        if (!exact) {
            // Sampled at 60 keys per second over the key range (the rate of the import's bake, FX§8.2).
            curves = QList<CurveOut>(components);
            double first = 0, last = 0;
            bool any = false;
            auto range = [&](const QList<SceneKey> &keys) {
                for (const SceneKey &k : keys) {
                    if (!k.time.present())
                        continue;
                    first = any ? qMin(first, k.time.value) : k.time.value;
                    last = any ? qMax(last, k.time.value) : k.time.value;
                    any = true;
                }
            };
            range(ch.keys);
            for (const SceneChannel &axis : ch.axes)
                range(axis.keys);
            if (!any)
                return QList<CurveOut>(components);
            const render::PreparedChannel prepared(ch);
            const int count = int(std::floor((last - first) * 60.0 + 1e-6)) + 1;
            for (int i = 0; i <= count; ++i) {
                const double t = i < count ? first + double(i) / 60.0 : last;
                if (i == count && t - (first + double(count - 1) / 60.0) < 1e-6)
                    break;
                const auto v = prepared.evaluate(t);
                if (!v)
                    return QList<CurveOut>(components);
                double values[4] = {0, 0, 0, 0};
                if (v->kind == render::ChannelValue::Color) {
                    for (int a = 0; a < 4; ++a)
                        values[a] = v->color[a];
                } else {
                    values[0] = v->vector.x;
                    values[1] = v->vector.y;
                    values[2] = v->vector.z;
                }
                for (int a = 0; a < components; ++a) {
                    if (!(v->axes & (1u << a)))
                        continue;
                    KeyOut k;
                    k.time = t;
                    k.value = float(values[a]);
                    curves[a].keys.append(k);
                }
            }
            for (CurveOut &c : curves)
                sampledSlopes(c);
        }
        for (int a = 0; a < components; ++a)
            for (KeyOut &k : curves[a].keys) {
                k.time += offset;
                k.value -= float(subtract[size_t(a)]);
            }
        return curves;
    }

    void transformChannel(const SceneChannel &ch, const LiveNode &n, qint64 model, const std::array<double, 3> &translation)
    {
        double offset = 0;
        const int stack = stackOf(ch, &offset);
        NodeCurves nc;
        nc.target = model;
        nc.channelNames = {"d|X", "d|Y", "d|Z"};
        std::array<double, 4> subtract{0, 0, 0, 0};
        switch (ch.classTag) {
        case 0x02B2:
            nc.property = "Lcl Translation";
            nc.nodeName = "T";
            nc.defaults = {translation[0], translation[1], translation[2]};
            subtract = {n.center.x, n.center.y, n.center.z, 0}; // the centre is the pivot (OX§4.1)
            break;
        case 0x02BC:
            nc.property = "Lcl Rotation";
            nc.nodeName = "R";
            nc.defaults = {n.rotation.x, n.rotation.y, n.rotation.z};
            break;
        case 0x02C7:
            nc.property = "Lcl Scaling";
            nc.nodeName = "S";
            nc.defaults = {n.scaling.x, n.scaling.y, n.scaling.z};
            break;
        default:
            note(QStringLiteral("animation channel %1 of a transformation is not exported").arg(codec::fieldText(ch.name)));
            return;
        }
        if (stack < 0)
            return;
        nc.curves = axisCurves(ch, 3, offset, subtract);
        addCurves(stack, nc);
    }

    void activeChannel(const SceneChannel &ch, const LiveNode &n, qint64 model)
    {
        double offset = 0;
        const int stack = stackOf(ch, &offset);
        if (stack < 0)
            return;
        NodeCurves nc;
        nc.target = model;
        nc.property = "Visibility";
        nc.nodeName = "Visibility";
        nc.channelNames = {"d|Visibility"};
        nc.defaults = {n.active ? 1.0 : 0.0};
        CurveOut c;
        for (const SceneKey &k : ch.keys) {
            if (!k.time.present() || !k.flag.present())
                continue;
            KeyOut o;
            o.time = k.time.value + offset;
            o.value = k.flag.value ? 1.0f : 0.0f;
            o.constant = true;
            c.keys.append(o);
        }
        nc.curves = {c};
        addCurves(stack, nc);
    }

    void colourChannel(const SceneChannel &ch, qint64 material, const codec::Vec4 &base, const codec::Vec4 &emissive)
    {
        if (ch.classTag != 0x02DE && ch.classTag != 0x02DD) {
            note(QStringLiteral("material animation channel %1 is not exported").arg(codec::fieldText(ch.name)));
            return;
        }
        double offset = 0;
        const int stack = stackOf(ch, &offset);
        if (stack < 0)
            return;
        const bool baseColor = ch.classTag == 0x02DE;
        NodeCurves nc;
        nc.target = material;
        nc.property = baseColor ? "DiffuseColor" : "EmissiveColor";
        nc.nodeName = nc.property;
        nc.channelNames = {"d|X", "d|Y", "d|Z"};
        const codec::Vec4 &d = baseColor ? base : emissive;
        nc.defaults = {double(d[0]), double(d[1]), double(d[2])};
        QList<CurveOut> curves = axisCurves(ch, baseColor ? 4 : 3, offset, {0, 0, 0, 0});
        if (curves.size() > 3) {
            if (!curves[3].keys.isEmpty())
                note(QStringLiteral("the alpha curve of a BASE_COLOR animation is not exported"));
            curves.resize(3);
        }
        nc.curves = curves;
        addCurves(stack, nc);
    }

    // --- the tree (OX§4.1) -----------------------------------------------------------------

    bool isBone(const SceneContainer &c) const { return options.skinning && exportmesh::functionOf(c, QStringLiteral("VertexBone")); }

    void model(const LiveNode &n, qint64 parent)
    {
        const SceneContainer &c = *n.source;
        const qint64 mid = id();
        modelIds.insert(&n, mid);
        ++out.models;

        const codec::ScenePlugin *skinPlugin = options.skinning ? exportmesh::functionOf(c, QStringLiteral("VertexSkin")) : nullptr;
        std::optional<MeshData> mesh = exportmesh::meshOf(live, n, skinPlugin != nullptr);
        if (!mesh && n.geometry.source != render::LiveGeometry::None && n.geometry.on && n.assetChildren.isEmpty())
            note(QStringLiteral("container %1: its geometry gives no mesh, exported as a null node").arg(n.name));
        const bool bone = isBone(c);
        const bool light = c.hasV4Light && c.v4Light && !mesh && !bone;
        const char *type = bone ? "LimbNode" : mesh ? "Mesh" : light ? "Light" : "Null";

        // The node attribute.
        qint64 attribute = 0;
        if (bone) {
            attribute = id();
            objects.append(fbx::node("NodeAttribute", {fbx::vLong(attribute), fbx::vName("NodeAttribute", n.name), fbx::vString("LimbNode")},
                                     {fbx::node("Properties70", {}, {P("Size", "double", "Number", "", {fbx::vDouble(1.0)})}),
                                      fbx::node("TypeFlags", {fbx::vString("Skeleton")})}));
            ++out.bones;
        } else if (light) {
            const codec::SceneV4Light &l = *c.v4Light;
            const int lightType = l.classId == codec::SceneV4Light::ClassPoint ? 0 : l.classId == codec::SceneV4Light::ClassDirectional ? 1
                                : l.classId == codec::SceneV4Light::ClassSpot ? 2 : 3;
            QList<fbx::Node> props{pEnum("LightType", lightType)};
            if (l.color.present())
                props.append(pColor("Color", rgb(l.color.value)));
            props.append(pNumber("Intensity", (l.intensity.present() ? double(l.intensity.value) : 1.0) * 100.0)); // FX§9: percent
            if (lightType == 2) {
                props.append(pNumber("InnerAngle", render::degrees(l.innerConeAngle.present() ? double(l.innerConeAngle.value) : 0.785398)));
                props.append(pNumber("OuterAngle", render::degrees(l.outerConeAngle.present() ? double(l.outerConeAngle.value) : 1.570796)));
            }
            attribute = id();
            objects.append(fbx::node("NodeAttribute", {fbx::vLong(attribute), fbx::vName("NodeAttribute", n.name), fbx::vString("Light")},
                                     {fbx::node("Properties70", {}, props), fbx::node("TypeFlags", {fbx::vString("Light")}),
                                      fbx::node("GeometryVersion", {fbx::vInt(124)})}));
            ++out.lights;
        } else if (!mesh) {
            attribute = id();
            objects.append(fbx::node("NodeAttribute", {fbx::vLong(attribute), fbx::vName("NodeAttribute", n.name), fbx::vString("Null")},
                                     {fbx::node("TypeFlags", {fbx::vString("Null")})}));
        }

        // The transformation: T(position) · R · S · T(−centre), the centre as both pivots.
        const std::array<double, 3> centre{n.center.x, n.center.y, n.center.z};
        const bool pivot = centre != std::array<double, 3>{0, 0, 0};
        const std::array<double, 3> translation{n.position.x - centre[0], n.position.y - centre[1], n.position.z - centre[2]};
        const int order = fbxRotationOrder(quint32(std::clamp(n.rotationOrder, 0, 5)));
        QList<fbx::Node> props{P("RotationActive", "bool", "", "", {fbx::vInt(1)}), pInt("DefaultAttributeIndex", attribute ? 0 : -1), pEnum("InheritType", 1)};
        if (order != 0)
            props.append(pEnum("RotationOrder", order));
        if (pivot) {
            props.append(pVec("RotationPivot", "Vector3D", "Vector", "", centre));
            props.append(pVec("ScalingPivot", "Vector3D", "Vector", "", centre));
        }
        props.append(pVec("Lcl Translation", "Lcl Translation", "", "A", translation));
        props.append(pVec("Lcl Rotation", "Lcl Rotation", "", "A", {n.rotation.x, n.rotation.y, n.rotation.z}));
        props.append(pVec("Lcl Scaling", "Lcl Scaling", "", "A", {n.scaling.x, n.scaling.y, n.scaling.z}));
        props.append(P("Visibility", "Visibility", "", "A", {fbx::vDouble(n.active ? 1.0 : 0.0)}));
        QString uuid = codec::fieldText(c.uuid).trimmed();
        if (uuid.startsWith(u'<') && uuid.endsWith(u'>'))
            uuid = uuid.mid(1, uuid.size() - 2);
        if (!uuid.isEmpty())
            props.append(P("VizUUID", "KString", "", "U", {fbx::vString(uuid)}));
        objects.append(fbx::node("Model", {fbx::vLong(mid), fbx::vName("Model", n.name), fbx::vString(type)},
                                 {fbx::node("Version", {fbx::vInt(232)}), fbx::node("Properties70", {}, props), fbx::node("Shading", {fbx::vBool(true)}),
                                  fbx::node("Culling", {fbx::vString("CullingOff")})}));
        oo(mid, parent);
        if (attribute)
            oo(attribute, mid);
        if (mesh) {
            const qint64 gid = geometry(n.name, *mesh);
            oo(gid, mid);
            geometryIds.insert(&n, gid);
            if (skinPlugin && !mesh->skinBones.isEmpty())
                skinnedMeshes.insert(&n, *mesh);
            material(n, c, mid);
        }

        if (options.animation && (!n.assetOwner || n.assetAnimated)) {
            for (const SceneChannel &ch : c.transform.channels)
                transformChannel(ch, n, mid, translation);
            for (const SceneChannel &ch : c.channels) {
                if (ch.classTag == 0x02D0 && codec::fieldText(ch.property).compare(QLatin1String("ACTIVE"), Qt::CaseInsensitive) == 0)
                    activeChannel(ch, n, mid);
                else
                    note(QStringLiteral("container animation channel %1 is not exported").arg(codec::fieldText(ch.name)));
            }
            if (c.alpha && !c.alpha->channels.isEmpty())
                note(QStringLiteral("ALPHA animation is not exported"));
            if (c.texture && !c.texture->channels.isEmpty())
                note(QStringLiteral("classic texture animation is not exported"));
            if (c.geometry && c.geometry->plugin && !c.geometry->plugin->channels.isEmpty())
                note(QStringLiteral("geometry plugin parameter animation is not exported (the mesh is the current state)"));
            for (const codec::ScenePlugin &f : c.functions)
                if (!f.channels.isEmpty())
                    note(QStringLiteral("function plugin parameter animation is not exported"));
        }

        // FX§2: the import reverses the sibling order; written last child first, the tree comes back
        // in its own order. The containers of a merged geometry come before the children.
        QList<const LiveNode *> kids;
        for (const LiveNode *k : n.assetChildren)
            kids.append(k);
        for (const LiveNode *k : n.children)
            kids.append(k);
        for (qsizetype i = kids.size() - 1; i >= 0; --i)
            model(*kids[i], mid);
    }

    // --- skins (OX§4.8) --------------------------------------------------------------------

    static fbx::Mat4 pluginMatrix(const codec::ScenePlugin &p, const QString &prefix, bool *any)
    {
        fbx::Mat4 m{};
        *any = false;
        for (int i = 0; i < 16; ++i) {
            bool ok = false;
            m[size_t(i)] = exportmesh::paramNumber(p, prefix + QString::number(i / 4 + 1) + QString::number(i % 4 + 1), 0.0, &ok);
            if (ok && m[size_t(i)] != 0)
                *any = true;
        }
        return m;
    }

    void collectBones(const LiveNode &n, QHash<int, const LiveNode *> &bones)
    {
        if (const codec::ScenePlugin *b = exportmesh::functionOf(*n.source, QStringLiteral("VertexBone"))) {
            const int index = int(exportmesh::paramNumber(*b, QStringLiteral("boneIndex"), 0));
            if (!bones.contains(index))
                bones.insert(index, &n);
        }
        for (const LiveNode *k : n.children)
            collectBones(*k, bones);
    }

    void skins()
    {
        QList<fbx::Node> poseNodes;
        QSet<qint64> posed;
        // In tree order, so the file does not depend on hash order.
        for (const LiveNode *n : live.nodes()) {
            const auto meshIt = skinnedMeshes.constFind(n);
            if (meshIt == skinnedMeshes.cend())
                continue;
            const MeshData &mesh = *meshIt;
            const codec::ScenePlugin *skin = exportmesh::functionOf(*n->source, QStringLiteral("VertexSkin"));
            if (!skin)
                continue;
            const LiveNode *root = live.findByTreePath(exportmesh::paramText(*skin, QStringLiteral("Root")), n);
            QHash<int, const LiveNode *> bones;
            if (root) {
                collectBones(*root, bones);
            } else {
                note(QStringLiteral("container %1: the Root of its VertexSkin was not found, bones taken from the whole scene").arg(n->name));
                for (const LiveNode *r : live.roots())
                    collectBones(*r, bones);
            }
            bool anyB = false;
            fbx::Mat4 bind = pluginMatrix(*skin, QStringLiteral("M_"), &anyB);
            if (!anyB)
                bind = fbx::identity();
            // The influences per bone.
            QHash<int, QPair<QList<qint64>, QList<double>>> weights;
            const qsizetype count = mesh.vertexCount();
            for (qsizetype v = 0; v < count; ++v)
                for (int s = 0; s < 4; ++s) {
                    const float w = mesh.skinWeights[4 * v + s];
                    if (w <= 0)
                        continue;
                    auto &entry = weights[mesh.skinBones[4 * v + s]];
                    entry.first.append(v);
                    entry.second.append(double(w));
                }
            QList<int> indexes = bones.keys();
            std::sort(indexes.begin(), indexes.end());
            const qint64 sid = id();
            QList<QPair<qint64, qint64>> clusterLinks; // cluster, bone model
            QList<fbx::Node> clusters;
            for (int index : std::as_const(indexes)) {
                const LiveNode *bone = bones[index];
                const qint64 boneModel = modelIds.value(bone);
                const codec::ScenePlugin *vb = exportmesh::functionOf(*bone->source, QStringLiteral("VertexBone"));
                if (!boneModel || !vb)
                    continue;
                bool anyInv = false;
                fbx::Mat4 inv = pluginMatrix(*vb, QStringLiteral("invBindPose_M"), &anyInv);
                if (!anyInv)
                    inv = fbx::identity(); // FX§10: a bone of a file without a skin
                fbx::Mat4 link = fbx::identity();
                if (!fbximport::invert(inv, &link)) {
                    link = fbx::identity();
                    inv = fbx::identity();
                }
                const bool weighted = weights.contains(index);
                bool identityInv = true;
                for (int i = 0; i < 16; ++i)
                    identityInv = identityInv && std::abs(inv[size_t(i)] - fbx::identity()[size_t(i)]) < 1e-9;
                if (!weighted && identityInv)
                    continue; // FX§11: a limb node without a cluster gets the identity
                // FX§11: mesh bind matrix = Transform · TransformLink (row vectors), inverse bind = TransformLink⁻¹.
                const fbx::Mat4 transform = fbx::multiply(bind, inv);
                auto doubles = [](const fbx::Mat4 &m) {
                    QList<double> v;
                    for (double d : m)
                        v.append(d);
                    return v;
                };
                const qint64 cid = id();
                QList<fbx::Node> ch{fbx::node("Version", {fbx::vInt(100)}), fbx::node("UserData", {fbx::vString(""), fbx::vString("")})};
                if (weighted) {
                    ch.append(fbx::node("Indexes", {fbx::vInts(weights[index].first)}));
                    ch.append(fbx::node("Weights", {fbx::vDoubles(weights[index].second)}));
                }
                ch.append(fbx::node("Transform", {fbx::vDoubles(doubles(transform))}));
                ch.append(fbx::node("TransformLink", {fbx::vDoubles(doubles(link))}));
                clusters.append(fbx::node("Deformer", {fbx::vLong(cid), fbx::vName("SubDeformer", bone->name), fbx::vString("Cluster")}, ch));
                clusterLinks.append({cid, boneModel});
                if (!posed.contains(boneModel)) {
                    posed.insert(boneModel);
                    poseNodes.append(fbx::node("PoseNode", {}, {fbx::node("Node", {fbx::vLong(boneModel)}), fbx::node("Matrix", {fbx::vDoubles(doubles(link))})}));
                }
                ++out.clusters;
            }
            for (auto it = weights.cbegin(); it != weights.cend(); ++it)
                if (!bones.contains(it.key()))
                    note(QStringLiteral("container %1: bone index %2 of its skin has no VertexBone container").arg(n->name).arg(it.key()));
            if (clusters.isEmpty())
                continue;
            objects.append(fbx::node("Deformer", {fbx::vLong(sid), fbx::vName("Deformer", n->name), fbx::vString("Skin")},
                                     {fbx::node("Version", {fbx::vInt(101)}), fbx::node("Link_DeformAcuracy", {fbx::vDouble(50.0)})}));
            objects += clusters;
            oo(sid, geometryIds.value(n));
            for (const auto &[cid, boneModel] : std::as_const(clusterLinks)) {
                oo(cid, sid);
                oo(boneModel, cid);
            }
            const qint64 meshModel = modelIds.value(n);
            if (!posed.contains(meshModel)) {
                posed.insert(meshModel);
                QList<double> v;
                for (double d : bind)
                    v.append(d);
                poseNodes.prepend(fbx::node("PoseNode", {}, {fbx::node("Node", {fbx::vLong(meshModel)}), fbx::node("Matrix", {fbx::vDoubles(v)})}));
            }
        }
        if (poseNodes.isEmpty())
            return;
        QList<fbx::Node> ch{fbx::node("Type", {fbx::vString("BindPose")}), fbx::node("Version", {fbx::vInt(100)}),
                            fbx::node("NbPoseNodes", {fbx::vInt(int(poseNodes.size()))})};
        ch += poseNodes;
        objects.append(fbx::node("Pose", {fbx::vLong(id()), fbx::vName("Pose", QStringLiteral("BIND_POSES")), fbx::vString("BindPose")}, ch));
    }

    // --- animation objects -----------------------------------------------------------------

    struct StackInfo {
        QString name;
        double start = 0, stop = 0;
    };
    QList<StackInfo> stackInfos;

    void animationObjects()
    {
        for (int s = 0; s < stackCurves.size(); ++s) {
            StackInfo info;
            info.name = directorNames.value(s, QStringLiteral("Take %1").arg(s + 1));
            bool any = false;
            for (const NodeCurves &nc : std::as_const(stackCurves[s]))
                for (const CurveOut &c : nc.curves)
                    for (const KeyOut &k : c.keys) {
                        info.start = any ? qMin(info.start, k.time) : k.time;
                        info.stop = any ? qMax(info.stop, k.time) : k.time;
                        any = true;
                    }
            if (info.start > 0)
                info.start = 0;
            stackInfos.append(info);
            const qint64 stackId = id(), layerId = id();
            objects.append(fbx::node("AnimationStack", {fbx::vLong(stackId), fbx::vName("AnimStack", info.name), fbx::vString("")},
                                     {fbx::node("Properties70", {},
                                                {pTime("LocalStart", ticks(info.start)), pTime("LocalStop", ticks(info.stop)),
                                                 pTime("ReferenceStart", ticks(info.start)), pTime("ReferenceStop", ticks(info.stop))})}));
            objects.append(fbx::block("AnimationLayer", {fbx::vLong(layerId), fbx::vName("AnimLayer", info.name + QStringLiteral("_layer")), fbx::vString("")}));
            oo(layerId, stackId);
            ++out.stacks;
            for (const NodeCurves &nc : std::as_const(stackCurves[s])) {
                const qint64 nodeId = id();
                QList<fbx::Node> props;
                for (int a = 0; a < nc.channelNames.size(); ++a)
                    props.append(P(nc.channelNames[a].constData(), "Number", "", "A", {fbx::vDouble(nc.defaults.value(a))}));
                objects.append(fbx::node("AnimationCurveNode", {fbx::vLong(nodeId), fbx::vName("AnimCurveNode", QString::fromLatin1(nc.nodeName)), fbx::vString("")},
                                         {fbx::node("Properties70", {}, props)}));
                oo(nodeId, layerId);
                op(nodeId, nc.target, nc.property);
                for (int a = 0; a < nc.curves.size() && a < nc.channelNames.size(); ++a) {
                    const CurveOut &c = nc.curves[a];
                    if (c.keys.isEmpty())
                        continue;
                    QList<qint64> times, flags, counts;
                    QList<double> values, data;
                    for (const KeyOut &k : c.keys) {
                        times.append(ticks(k.time));
                        values.append(double(k.value));
                        qint64 f = 0x2; // constant
                        qint32 weights = kDefaultWeights;
                        if (!k.constant) {
                            f = 0x8 | 0x400; // cubic, user tangents
                            const bool wr = std::abs(k.rightWeight - 1.0f / 3) > 1e-3f, wl = std::abs(k.nextLeftWeight - 1.0f / 3) > 1e-3f;
                            if (wr)
                                f |= 0x01000000; // the right tangent is weighted
                            if (wl)
                                f |= 0x02000000; // the next key's left tangent is weighted
                            const int r = std::clamp(int(std::lround(double(k.rightWeight) * 9999.0)), 1, 9999);
                            const int l = std::clamp(int(std::lround(double(k.nextLeftWeight) * 9999.0)), 1, 9999);
                            weights = qint32(quint32(r) | (quint32(l) << 16));
                        }
                        flags.append(f);
                        data << double(k.right) << double(k.nextLeft) << bitsAsFloat(weights) << 0.0;
                        counts.append(1);
                    }
                    const qint64 curveId = id();
                    objects.append(fbx::node("AnimationCurve", {fbx::vLong(curveId), fbx::vName("AnimCurve", QString()), fbx::vString("")},
                                             {fbx::node("Default", {fbx::vDouble(double(c.keys.first().value))}), fbx::node("KeyVer", {fbx::vInt(4008)}),
                                              fbx::node("KeyTime", {fbx::vLongs(times)}), fbx::node("KeyValueFloat", {fbx::vFloats(values)}),
                                              fbx::node("KeyAttrFlags", {fbx::vInts(flags)}), fbx::node("KeyAttrDataFloat", {fbx::vFloats(data)}),
                                              fbx::node("KeyAttrRefCount", {fbx::vInts(counts)})}));
                    op(curveId, nodeId, nc.channelNames[a]);
                    ++out.curves;
                }
            }
        }
    }

    // --- the document (OX§4.10, §5) --------------------------------------------------------

    void run()
    {
        // The top-level directors, in order: one animation stack each (FX§8.1, §15.1).
        for (const codec::SceneDirector &d : std::as_const(doc.directors))
            if (d.depth == 1)
                directorNames.append(codec::fieldText(d.name));
        const QList<LiveNode *> roots = live.roots();
        for (qsizetype i = roots.size() - 1; i >= 0; --i)
            model(*roots[i], 0);
        if (options.skinning)
            skins();
        if (options.animation)
            animationObjects();
        note(QStringLiteral("scene cameras, classic scene lights, the background and scene settings are not exported"));

        double stop = 1;
        for (const StackInfo &s : std::as_const(stackInfos))
            stop = qMax(stop, s.stop);
        int timeMode = 14;
        const double fps = options.frameRate > 0 ? options.frameRate : 50;
        static const QPair<double, int> modes[] = {{120, 1}, {100, 2}, {60, 3}, {50, 4}, {48, 5}, {30, 6}, {25, 10}, {24, 11}};
        for (const auto &[rate, mode] : modes)
            if (std::abs(rate - fps) < 1e-6)
                timeMode = mode;
        const QByteArray creator = "Integra OBC Renderer FBX export";
        const QByteArray firstStack = stackInfos.isEmpty() ? QByteArray() : stackInfos.first().name.toUtf8();

        QHash<QByteArray, int> counts;
        QList<QByteArray> typeOrder;
        for (const fbx::Node &o : std::as_const(objects)) {
            if (!counts.contains(o.name))
                typeOrder.append(o.name);
            ++counts[o.name];
        }
        QList<fbx::Node> definitions{fbx::node("Version", {fbx::vInt(100)}), fbx::node("Count", {fbx::vInt(int(objects.size()) + 1)}),
                                     fbx::node("ObjectType", {fbx::vString("GlobalSettings")}, {fbx::node("Count", {fbx::vInt(1)})})};
        for (const QByteArray &t : std::as_const(typeOrder))
            definitions.append(fbx::node("ObjectType", {fbx::vString(t)}, {fbx::node("Count", {fbx::vInt(counts.value(t))})}));

        QList<fbx::Node> takes{fbx::node("Current", {fbx::vString(firstStack)})};
        for (const StackInfo &s : std::as_const(stackInfos))
            takes.append(fbx::node("Take", {fbx::vString(s.name)},
                                   {fbx::node("FileName", {fbx::vString(s.name + QStringLiteral(".tak"))}),
                                    fbx::node("LocalTime", {fbx::vLong(ticks(s.start)), fbx::vLong(ticks(s.stop))}),
                                    fbx::node("ReferenceTime", {fbx::vLong(ticks(s.start)), fbx::vLong(ticks(s.stop))})}));

        fbx::Document &d = out.document;
        d.version = 7400;
        d.ascii = options.ascii;
        d.root.children = {
            fbx::node("FBXHeaderExtension", {},
                      {fbx::node("FBXHeaderVersion", {fbx::vInt(1003)}), fbx::node("FBXVersion", {fbx::vInt(7400)}),
                       // A fixed time stamp: the same scene gives the same file.
                       fbx::node("CreationTimeStamp", {},
                                 {fbx::node("Version", {fbx::vInt(1000)}), fbx::node("Year", {fbx::vInt(2026)}), fbx::node("Month", {fbx::vInt(1)}),
                                  fbx::node("Day", {fbx::vInt(1)}), fbx::node("Hour", {fbx::vInt(0)}), fbx::node("Minute", {fbx::vInt(0)}),
                                  fbx::node("Second", {fbx::vInt(0)}), fbx::node("Millisecond", {fbx::vInt(0)})}),
                       fbx::node("Creator", {fbx::vString(creator)}),
                       fbx::node("SceneInfo", {fbx::vName("SceneInfo", QStringLiteral("GlobalInfo")), fbx::vString("UserData")},
                                 {fbx::node("Type", {fbx::vString("UserData")}), fbx::node("Version", {fbx::vInt(100)}),
                                  fbx::node("MetaData", {},
                                            {fbx::node("Version", {fbx::vInt(100)}), fbx::node("Title", {fbx::vString("")}), fbx::node("Subject", {fbx::vString("")}),
                                             fbx::node("Author", {fbx::vString("")}), fbx::node("Keywords", {fbx::vString("")}),
                                             fbx::node("Revision", {fbx::vString("")}), fbx::node("Comment", {fbx::vString("")})}),
                                  fbx::node("Properties70", {}, {})})}),
            // The file id and creation time every reader of the format accepts (OX§5.1).
            fbx::node("FileId", {fbx::vRaw(QByteArray::fromHex("28b32aebb624ccc2bfc8b02aa92bfcf1"))}),
            fbx::node("CreationTime", {fbx::vString("1970-01-01 10:00:00:000")}),
            fbx::node("Creator", {fbx::vString(creator)}),
            fbx::node("GlobalSettings", {},
                      {fbx::node("Version", {fbx::vInt(1000)}),
                       fbx::node("Properties70", {},
                                 {pInt("UpAxis", 1), pInt("UpAxisSign", 1), pInt("FrontAxis", 2), pInt("FrontAxisSign", 1), pInt("CoordAxis", 0), pInt("CoordAxisSign", 1),
                                  pInt("OriginalUpAxis", -1), pInt("OriginalUpAxisSign", 1), P("UnitScaleFactor", "double", "Number", "", {fbx::vDouble(1.0)}),
                                  P("OriginalUnitScaleFactor", "double", "Number", "", {fbx::vDouble(1.0)}),
                                  P("AmbientColor", "ColorRGB", "Color", "", {fbx::vDouble(0), fbx::vDouble(0), fbx::vDouble(0)}),
                                  P("DefaultCamera", "KString", "", "", {fbx::vString("Producer Perspective")}), pEnum("TimeMode", timeMode),
                                  pTime("TimeSpanStart", 0), pTime("TimeSpanStop", ticks(stop)),
                                  P("CustomFrameRate", "double", "Number", "", {fbx::vDouble(timeMode == 14 ? fps : -1.0)})})}),
            fbx::node("Documents", {},
                      {fbx::node("Count", {fbx::vInt(1)}),
                       fbx::node("Document", {fbx::vLong(999999), fbx::vString("Scene"), fbx::vString("Scene")},
                                 {fbx::node("Properties70", {},
                                            {P("SourceObject", "object", "", "", {}), P("ActiveAnimStackName", "KString", "", "", {fbx::vString(firstStack)})}),
                                  fbx::node("RootNode", {fbx::vLong(0)})})}),
            fbx::node("References", {}, {}),
            fbx::node("Definitions", {}, definitions),
            fbx::node("Objects", {}, objects),
            fbx::node("Connections", {}, connections),
            fbx::node("Takes", {}, takes),
        };
    }
};

} // namespace

Result build(render::LiveScene &live, const Options &options, const QString &fbxFile)
{
    Builder b(live, options, fbxFile);
    b.run();
    return b.out;
}

} // namespace obc::native::fbxexport
