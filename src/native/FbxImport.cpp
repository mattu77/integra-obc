// FBX scene import: the mapping of specs/protocol/fbx-import.md (FX§2–§11).
#include "FbxImport.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace obc::native::fbximport {

namespace fbx = codec::fbx;

namespace {

constexpr double kPi = 3.14159265358979323846;
double deg(double r) { return r * 180.0 / kPi; }
double rad(double d) { return d * kPi / 180.0; }

using V3 = std::array<double, 3>;

V3 cross(const V3 &a, const V3 &b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double length(const V3 &a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

// The column-vector rotation element [r][c] of a row-vector matrix.
double rc(const fbx::Mat4 &m, int r, int c) { return m[size_t(c * 4 + r)]; }

// Euler XYZ (R = Rz·Ry·Rx for column vectors) of a pure rotation, degrees.
V3 eulerXyz(const fbx::Mat4 &r)
{
    const double sy = std::clamp(-rc(r, 2, 0), -1.0, 1.0);
    return {deg(std::atan2(rc(r, 2, 1), rc(r, 2, 2))), deg(std::asin(sy)), deg(std::atan2(rc(r, 1, 0), rc(r, 0, 0)))};
}

// The angles (per axis, degrees) of a pure rotation for an FBX rotation order.
V3 eulerForOrder(const fbx::Mat4 &r, int order)
{
    static const int seq[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}, {1, 0, 2}, {2, 0, 1}, {2, 1, 0}};
    const int *s = seq[order >= 0 && order < 6 ? order : 0];
    const int i = s[0], j = s[1], k = s[2];
    const double e = (j == (i + 1) % 3) ? 1.0 : -1.0; // even permutation
    V3 out{0, 0, 0};
    out[size_t(j)] = deg(std::asin(std::clamp(-e * rc(r, k, i), -1.0, 1.0)));
    out[size_t(i)] = deg(std::atan2(e * rc(r, k, j), rc(r, k, k)));
    out[size_t(k)] = deg(std::atan2(e * rc(r, j, i), rc(r, i, i)));
    return out;
}

struct Split {
    V3 position, scaling;
    fbx::Mat4 rotation; // pure rotation, row vectors
};

Split split(const fbx::Mat4 &m)
{
    Split s;
    s.position = {m[12], m[13], m[14]};
    V3 rows[3];
    for (int i = 0; i < 3; ++i)
        rows[i] = {m[size_t(i * 4)], m[size_t(i * 4 + 1)], m[size_t(i * 4 + 2)]};
    const V3 c = cross(rows[0], rows[1]);
    const double det = c[0] * rows[2][0] + c[1] * rows[2][1] + c[2] * rows[2][2];
    s.rotation = fbx::identity();
    for (int i = 0; i < 3; ++i) {
        double l = length(rows[i]);
        if (det < 0)
            l = -l; // a mirrored matrix: all three factors negative (FX§3.1)
        s.scaling[size_t(i)] = l;
        for (int k = 0; k < 3; ++k)
            s.rotation[size_t(i * 4 + k)] = l != 0 ? rows[i][size_t(k)] / l : (i == k ? 1.0 : 0.0);
    }
    return s;
}

// The model as the SDK evaluates it: RotationActive 0 means XYZ without pre / post rotation.
fbx::Model evaluated(const fbx::Model &m)
{
    if (m.rotationActive)
        return m;
    fbx::Model x = m;
    x.preRotation = x.postRotation = {0, 0, 0};
    x.rotationOrder = 0;
    return x;
}

fbx::Mat4 localOf(const fbx::Model &m)
{
    return fbx::localMatrix(evaluated(m), m.translation, m.rotation, m.scaling);
}

bool isLimb(const fbx::Model &m)
{
    return m.type == "LimbNode" || m.type == "Limb" || m.type == "Root";
}

const QList<double> *prop(const QHash<QByteArray, QList<double>> &p, std::initializer_list<const char *> names)
{
    for (const char *n : names)
        if (auto it = p.constFind(n); it != p.constEnd() && !it->isEmpty())
            return &*it;
    return nullptr;
}

// --- animation (FX§8) --------------------------------------------------------------------

double seconds(qint64 ticks) { return double(ticks) / double(fbx::TicksPerSecond); }

QList<Key> convertCurve(const fbx::Curve &c)
{
    QList<Key> out;
    const qsizetype n = qMin(c.times.size(), c.values.size());
    for (qsizetype i = 0; i < n; ++i) {
        Key k;
        k.time = seconds(c.times[i]);
        k.value = c.values[i];
        out.append(k);
    }
    for (qsizetype i = 0; i + 1 < n; ++i) {
        const qint64 f = c.flags.value(i, 0x4);
        float right = 0, nextLeft = 0, wr = 0, wl = 0;
        const bool constant = f & 0x2, linear = f & 0x4, cubic = f & 0x8;
        if ((cubic && (f & 0x200)) || (!constant && !linear && !cubic)) {
            // Cubic TCB, and keys without an interpolation flag (assimp's exports): almost linear.
            wr = wl = 0.001f;
        } else {
            if (cubic && !constant && !linear) { // cubic: the stored slopes
                right = c.data.value(i)[0];
                nextLeft = c.data.value(i)[1];
            }
            wr = float(std::sqrt(1.0 + double(right) * double(right)) / 3.0);
            wl = float(std::sqrt(1.0 + double(nextLeft) * double(nextLeft)) / 3.0);
        }
        out[i].rightBias = float(std::atan(double(right)));
        out[i].rightWeight = wr;
        out[i + 1].leftBias = -float(std::atan(double(nextLeft)));
        out[i + 1].leftWeight = wl;
    }
    return out;
}

void smoothHandles(QList<Key> &keys)
{
    for (qsizetype i = 0; i + 1 < keys.size(); ++i) {
        keys[i].rightBias = 0.0f;
        keys[i].rightWeight = float(1.0 / 3.0);
        keys[i + 1].leftBias = -0.0f;
        keys[i + 1].leftWeight = float(1.0 / 3.0);
    }
}

const fbx::Curve *axisCurve(const fbx::CurveNode &n, int axis)
{
    static const char *const xyz[3] = {"d|X", "d|Y", "d|Z"};
    static const char *const rgb[3] = {"d|R", "d|G", "d|B"};
    static const char *const plain[3] = {"X", "Y", "Z"};
    for (const char *name : {xyz[axis], rgb[axis], plain[axis]})
        if (auto it = n.channels.constFind(name); it != n.channels.constEnd() && !it->times.isEmpty() && !it->values.isEmpty())
            return &*it;
    return nullptr;
}

bool hasCurves(const fbx::CurveNode &n)
{
    return axisCurve(n, 0) || axisCurve(n, 1) || axisCurve(n, 2);
}

Channel rawChannel(Channel::Kind kind, const fbx::CurveNode &n)
{
    Channel ch;
    ch.kind = kind;
    for (int a = 0; a < 3; ++a)
        if (const fbx::Curve *c = axisCurve(n, a))
            ch.axes[a] = convertCurve(*c);
    return ch;
}

// FX§8.2: the rotation of a node with a non-XYZ order, sampled at 60 keys per second.
Channel bakedRotation(const fbx::Model &m, const fbx::CurveNode &n)
{
    Channel ch;
    ch.kind = Channel::Rotation;
    qint64 t0 = 0, t1 = 0;
    bool any = false;
    for (int a = 0; a < 3; ++a)
        if (const fbx::Curve *c = axisCurve(n, a)) {
            const qsizetype count = qMin(c->times.size(), c->values.size());
            t0 = any ? qMin(t0, c->times.first()) : c->times.first();
            t1 = any ? qMax(t1, c->times[count - 1]) : c->times[count - 1];
            any = true;
        }
    if (!any)
        return ch;
    const double start = seconds(t0), span = seconds(t1) - start;
    const int count = int(std::floor(span * 60.0 + 1e-6)) + 1;
    const fbx::Model ev = evaluated(m);
    for (int i = 0; i < count; ++i) {
        const double t = start + double(i) / 60.0;
        const qint64 ticks = qint64(std::llround(t * double(fbx::TicksPerSecond)));
        fbx::Vec3 r = m.rotation;
        for (int a = 0; a < 3; ++a)
            if (const fbx::Curve *c = axisCurve(n, a))
                r[size_t(a)] = fbx::evaluate(*c, ticks);
        const V3 e1 = eulerXyz(split(fbx::localMatrix(ev, m.translation, r, m.scaling)).rotation);
        for (int a = 0; a < 3; ++a) {
            Key k;
            k.time = t;
            k.value = float(e1[size_t(a)]);
            ch.axes[a].append(k);
        }
    }
    for (QList<Key> &axis : ch.axes)
        smoothHandles(axis);
    return ch;
}

// --- textures (FX§7) -----------------------------------------------------------------------

QString localPath(QString p)
{
    p.replace(u'\\', u'/');
    if (p.size() >= 2 && p[1] == u':' && (p[0] == u'Z' || p[0] == u'z'))
        p = p.mid(2);
    return p;
}

struct Builder {
    const fbx::Scene &scene;
    Options options;
    QString fbxDir, location, name;
    Plan plan;
    QHash<QString, int> imageByKey;
    QHash<qint64, int> boneIndex;
    QHash<qint64, const fbx::Cluster *> clusterOfBone;
    bool anySkin = false;
    // The curve nodes of the first layer of the first stack, by target; `stackNodes` the same per
    // stack ([0] = curveNodes; further stacks only with OBC_IMPORT_ALL_TAKES).
    QHash<qint64, QList<const fbx::CurveNode *>> curveNodes;
    QList<QHash<qint64, QList<const fbx::CurveNode *>>> stackNodes;

    // The transformation (and, as an extension, visibility) channels of a node in one stack.
    void nodeChannels(const fbx::Model &m, qint64 id, int stack, QList<Channel> &out) const
    {
        const QList<const fbx::CurveNode *> anim = stackNodes.value(stack).value(id);
        for (int kind = 0; kind < 3; ++kind) {
            static const char *const props[3] = {"Lcl Translation", "Lcl Rotation", "Lcl Scaling"};
            for (const fbx::CurveNode *c : anim) {
                if (c->property != props[kind] || !hasCurves(*c))
                    continue;
                Channel ch = kind == 1 && m.rotationOrder != 0 && id != 0 ? bakedRotation(m, *c) : rawChannel(Channel::Kind(kind), *c);
                ch.director = stack;
                out.append(ch);
                break;
            }
        }
        if (options.visibility && id != 0)
            for (const fbx::CurveNode *c : anim) {
                if (c->property != "Visibility")
                    continue;
                const fbx::Curve *curve = nullptr;
                for (const char *name : {"d|Visibility", "Visibility", "d|X"})
                    if (auto it = c->channels.constFind(name); !curve && it != c->channels.constEnd() && !it->times.isEmpty() && !it->values.isEmpty())
                        curve = &*it;
                if (!curve)
                    continue;
                Channel ch;
                ch.kind = Channel::Active;
                ch.director = stack;
                for (qsizetype i = 0; i < qMin(curve->times.size(), curve->values.size()); ++i) {
                    Key k;
                    k.time = seconds(curve->times[i]);
                    k.value = curve->values[i] >= 0.5f ? 1.0f : 0.0f;
                    ch.axes[0].append(k);
                }
                out.append(ch);
                break;
            }
    }

    QList<qint64> sortedSkins() const
    {
        QList<qint64> ids = scene.skins.keys();
        std::sort(ids.begin(), ids.end());
        return ids;
    }

    int imageFor(const fbx::Texture &t)
    {
        if (!options.textures)
            return -1;
        Image img;
        QString key;
        const QString folderFbm = (location == QLatin1String("/") ? QString() : location) + u'/' + name + QStringLiteral("_fbm");
        if (!t.content.isEmpty()) {
            const QString media = !t.relativeFileName.isEmpty() ? t.relativeFileName : t.fileName;
            img.mediaName = QFileInfo(localPath(media)).fileName();
            if (img.mediaName.isEmpty())
                img.mediaName = QStringLiteral("embedded");
            img.content = t.content;
            img.name = imageName(img.mediaName);
            img.folder = folderFbm;
            key = QStringLiteral("embedded:") + img.mediaName;
        } else {
            QString found;
            const QString abs = localPath(t.fileName);
            if (!abs.isEmpty() && QFileInfo(abs).isAbsolute() && QFileInfo(abs).isFile())
                found = abs;
            for (const QString &rel : {t.relativeFileName, t.fileName}) {
                if (!found.isEmpty() || rel.isEmpty())
                    continue;
                const QString r = localPath(rel);
                if (QFileInfo(r).isAbsolute())
                    continue;
                const QString candidate = QDir(fbxDir).filePath(r);
                if (QFileInfo(candidate).isFile())
                    found = candidate;
            }
            if (found.isEmpty())
                return -1; // FX§7: a missing file is no error
            img.file = QFileInfo(found).absoluteFilePath();
            img.name = imageName(QFileInfo(found).fileName());
            img.folder = options.v4 ? location : folderFbm;
            key = img.file;
        }
        if (auto it = imageByKey.constFind(key); it != imageByKey.constEnd())
            return *it;
        plan.images.append(img);
        imageByKey.insert(key, int(plan.images.size()) - 1);
        return int(plan.images.size()) - 1;
    }

    Material materialOf(const fbx::Model &m)
    {
        Material out;
        if (m.materials.isEmpty() || !scene.materials.contains(m.materials.first()))
            return out;
        const fbx::Material &fm = scene.materials[m.materials.first()]; // FX§6: the first material wins
        out.present = true;
        auto color = [&](std::initializer_list<const char *> names, std::array<float, 4> *to) {
            if (const QList<double> *v = prop(fm.props, names); v && v->size() >= 3) {
                *to = {float((*v)[0]), float((*v)[1]), float((*v)[2]), 1.0f};
                return true;
            }
            return false;
        };
        auto number = [&](std::initializer_list<const char *> names, double def) {
            const QList<double> *v = prop(fm.props, names);
            return v ? (*v)[0] : def;
        };
        auto texture = [&](const char *property) -> const fbx::Texture * {
            const auto it = fm.textures.constFind(property);
            if (it == fm.textures.constEnd())
                return nullptr;
            const auto t = scene.textures.constFind(*it);
            return t == scene.textures.constEnd() ? nullptr : &*t;
        };
        const QString model = fm.shadingModel.toLower();
        const bool phong = model == QLatin1String("phong"), lambert = model == QLatin1String("lambert");
        const fbx::Texture *diffuseTex = texture("DiffuseColor");
        if (options.v4) {
            std::array<float, 4> d{0.8f, 0.8f, 0.8f, 1};
            if (color({"DiffuseColor"}, &d)) {
                const double f = number({"DiffuseFactor"}, 1.0);
                for (int i = 0; i < 3; ++i)
                    d[size_t(i)] = float(double(d[size_t(i)]) * f);
            }
            out.baseColor = d;
            color({"EmissiveColor"}, &out.emissiveColor);
            out.emissiveIntensity = float(number({"EmissiveFactor"}, 1.0));
            if (diffuseTex) {
                out.colorImage = imageFor(*diffuseTex);
                out.scaleUv = {float(diffuseTex->scaling[0]), float(diffuseTex->scaling[1])};
            }
            if (const fbx::Texture *t = texture("EmissiveColor"))
                out.emissiveImage = imageFor(*t);
            if (const fbx::Texture *t = texture("AmbientColor"))
                out.aoImage = imageFor(*t);
            for (int stack = 0; stack < stackNodes.size(); ++stack) {
                QList<Channel> found;
                for (const fbx::CurveNode *n : stackNodes[stack].value(fm.id)) {
                    if (!hasCurves(*n))
                        continue;
                    if (n->property == "DiffuseColor")
                        found.append(rawChannel(Channel::BaseColor, *n));
                    else if (n->property == "EmissiveColor")
                        found.append(rawChannel(Channel::EmissiveColor, *n));
                }
                std::stable_sort(found.begin(), found.end(), [](const Channel &a, const Channel &b) { return a.kind < b.kind; });
                for (Channel &ch : found) {
                    ch.director = stack;
                    out.channels.append(ch);
                }
            }
        } else {
            if (phong || lambert) {
                color({"AmbientColor"}, &out.ambient);
                color({"DiffuseColor"}, &out.diffuse);
                color({"EmissiveColor"}, &out.emission);
                if (phong) {
                    color({"SpecularColor"}, &out.specular);
                    out.shininess = float(number({"Shininess", "ShininessExponent"}, 20.0));
                } else {
                    out.shininess = 1;
                }
                if (prop(fm.props, {"TransparencyFactor"}))
                    out.alpha = float(1.0 - number({"TransparencyFactor"}, 0.0));
            }
            if (diffuseTex && options.textures) {
                out.classicTexture = true;
                out.classicImage = imageFor(*diffuseTex);
                // FX§7 (one sample, FX-4): scaling 1/s, the rotation, centre 20·translation [I].
                const fbx::Texture &t = *diffuseTex;
                out.texScaling = {float(t.scaling[0] != 0 ? 1.0 / t.scaling[0] : 1.0), float(t.scaling[1] != 0 ? 1.0 / t.scaling[1] : 1.0)};
                out.texRotation = {float(t.rotation[0]), float(t.rotation[1]), float(t.rotation[2])};
                out.texCenter = {float(20.0 * t.translation[0]), float(20.0 * t.translation[1])};
            }
        }
        return out;
    }

    fbx::Mat4 world(qint64 id) const
    {
        fbx::Mat4 w = fbx::identity();
        int guard = 0;
        while (id != 0 && scene.models.contains(id) && guard++ < 10000) {
            const fbx::Model &m = scene.models[id];
            w = fbx::multiply(w, localOf(m));
            id = m.parent;
        }
        return w;
    }

    void numberBones(qint64 id, int parentBone, int &next)
    {
        if (!scene.models.contains(id))
            return;
        const fbx::Model &m = scene.models[id];
        int self = parentBone;
        if (isLimb(m)) {
            self = next++;
            boneIndex.insert(id, self);
            parentOfBone.insert(id, parentBone);
        } else {
            self = -1;
        }
        for (qint64 c : m.children)
            numberBones(c, self, next);
    }
    QHash<qint64, int> parentOfBone;

    void skinMesh(Node &node, const fbx::Mesh &mesh, const QList<qint64> &controlPoints)
    {
        if (!options.skinning || mesh.skins.isEmpty() || !scene.skins.contains(mesh.skins.first()))
            return;
        const fbx::Skin &skin = scene.skins[mesh.skins.first()];
        if (skin.clusters.isEmpty())
            return;
        struct Influence {
            int bone;
            double weight;
        };
        const qsizetype points = mesh.vertices.size() / 3;
        QList<QList<Influence>> perPoint(points);
        for (const fbx::Cluster &c : skin.clusters) {
            const auto b = boneIndex.constFind(c.bone);
            if (b == boneIndex.constEnd())
                continue;
            for (qsizetype i = 0; i < c.indexes.size() && i < c.weights.size(); ++i)
                if (c.indexes[i] >= 0 && c.indexes[i] < points)
                    perPoint[c.indexes[i]].append({*b, c.weights[i]});
        }
        // One entry per stored vertex: the control point of each polygon corner.
        codec::GeomMesh &g = node.mesh;
        for (qint64 cp : controlPoints) {
            QList<Influence> inf = cp < points ? perPoint[cp] : QList<Influence>();
            std::stable_sort(inf.begin(), inf.end(), [](const Influence &a, const Influence &b) { return a.weight > b.weight; });
            if (inf.size() > 4)
                inf.resize(4);
            double sum = 0;
            for (const Influence &i : std::as_const(inf))
                sum += i.weight;
            for (int s = 0; s < 4; ++s) {
                g.skinBones.append(s < inf.size() ? inf[s].bone : 0);
                g.skinWeights.append(s < inf.size() && sum != 0 ? float(inf[s].weight / sum) : 0.0f);
            }
        }
        const fbx::Cluster &first = skin.clusters.first();
        const fbx::Mat4 bind = fbx::multiply(first.transform, first.transformLink); // link · transform for column vectors
        for (int i = 0; i < 16; ++i)
            node.skinMatrix[size_t(i)] = bind[size_t(i)];
        // The parent of the root bone.
        qint64 bone = first.bone;
        int guard = 0;
        while (scene.models.contains(bone) && guard++ < 10000) {
            const qint64 parent = scene.models[bone].parent;
            if (!scene.models.contains(parent) || !isLimb(scene.models[parent])) {
                node.skinRoot = scene.models.contains(parent) ? parent : 0;
                break;
            }
            bone = parent;
        }
        node.skin = node.skinRoot >= 0;
    }

    Node nodeOf(qint64 id)
    {
        const fbx::Model &m = scene.models[id];
        Node n;
        n.fbxId = id;
        n.name = containerName(m.name);
        n.uuid = QString::fromLatin1(m.strings.value("VizUUID")).trimmed();
        n.rotationOrder = rotationOrderField(m.rotationOrder);

        QList<const fbx::CurveNode *> anim = curveNodes.value(id);
        const fbx::CurveNode *rotationCurves = nullptr;
        for (const fbx::CurveNode *c : std::as_const(anim))
            if (c->property == "Lcl Rotation" && hasCurves(*c))
                rotationCurves = c;
        const bool baked = rotationCurves && m.rotationOrder != 0;
        Options o = options;
        if (baked)
            o.correctRotationOrders = false;
        Decomposed d = nodeTransform(m, o);
        if (baked) // FX§8.2: the static rotation is e1, applied once
            d.rotation = decompose(localOf(m)).rotation;
        n.position = d.position;
        n.rotation = d.rotation;
        n.scaling = d.scaling;

        for (int stack = 0; stack < stackNodes.size(); ++stack)
            nodeChannels(m, id, stack, n.channels);
        if (!n.channels.isEmpty())
            plan.animated = true;
        if (options.visibility && m.visibility == 0)
            n.active = false;

        if (m.geometry && scene.meshes.contains(m.geometry)) {
            const fbx::Mesh &mesh = scene.meshes[m.geometry];
            n.hasMesh = true;
            QList<qint64> controlPoints;
            n.mesh = buildMesh(mesh, &controlPoints, options.vertexColors);
            if (n.mesh.vertexCount() > 0) {
                skinMesh(n, mesh, controlPoints);
                n.mesh.deriveFields();
            }
            n.level0 = n.mesh;
            if (n.mesh.vertexCount() > 0 && !n.mesh.hasUv1) { // FX§4 [V]: level 0 carries tangents 1 0 0
                n.level0.hasTangents = true;
                n.level0.tangents.clear();
                for (qsizetype i = 0; i < n.mesh.vertexCount(); ++i)
                    n.level0.tangents << 1.0f << 0.0f << 0.0f;
            }
            n.material = materialOf(m);
            if (!n.material.channels.isEmpty())
                plan.animated = true;
        }
        const auto attrIt = scene.attributes.constFind(m.attribute);
        const fbx::Attribute *attr = attrIt != scene.attributes.constEnd() ? &*attrIt : nullptr;
        if (m.type == "Light" && attr && options.v4) {
            Light l;
            if (const QList<double> *v = prop(attr->props, {"LightType"}))
                l.type = int((*v)[0]);
            if (const QList<double> *v = prop(attr->props, {"Color"}); v && v->size() >= 3)
                l.color = {float((*v)[0]), float((*v)[1]), float((*v)[2])};
            if (const QList<double> *v = prop(attr->props, {"Intensity"}))
                l.intensity = (*v)[0];
            if (const QList<double> *v = prop(attr->props, {"InnerAngle"}))
                l.innerAngle = (*v)[0];
            if (const QList<double> *v = prop(attr->props, {"OuterAngle"}))
                l.outerAngle = (*v)[0];
            n.light = l;
        }
        if (isLimb(m) && options.skinning) {
            n.bone = true;
            if (anySkin) {
                n.boneIndex = boneIndex.value(id, 0);
                n.parentIndex = parentOfBone.value(id, -1);
                fbx::Mat4 inv = fbx::identity();
                if (const fbx::Cluster *c = clusterOfBone.value(id))
                    if (!invert(c->transformLink, &inv))
                        inv = fbx::identity();
                for (int i = 0; i < 16; ++i)
                    n.invBindPose[size_t(i)] = inv[size_t(i)];
            } // FX§10: a file without any skin: index 0, parent 0, an all-zero matrix
        }
        // FX§2: the last child first.
        for (qsizetype i = m.children.size() - 1; i >= 0; --i) {
            const qint64 c = m.children[i];
            if (!scene.models.contains(c))
                continue;
            if (!options.skinning && isLimb(scene.models[c]))
                continue; // FX§10: the limb node and its subtree are not created
            n.children.append(nodeOf(c));
        }
        return n;
    }

    void cameraAndLights()
    {
        qint64 cameraId = 0;
        for (qint64 id : scene.modelOrder)
            if (scene.models.value(id).type == "Camera")
                cameraId = id; // FX§9: the last camera node of the file
        if (cameraId) {
            const fbx::Model &m = scene.models[cameraId];
            const Split w = split(world(cameraId));
            Camera &c = plan.camera;
            c.present = true;
            c.position = w.position;
            // N · Ry(−90°) = Ry(pan) · Rx(tilt) · Rz(z) for column vectors; row vectors: Ry(−90) first.
            const fbx::Mat4 mm = fbx::multiply(fbx::rotationMatrix({0, -90, 0}, 0), w.rotation);
            c.tilt = deg(std::asin(std::clamp(-rc(mm, 1, 2), -1.0, 1.0)));
            c.pan = deg(std::atan2(rc(mm, 0, 2), rc(mm, 2, 2)));
            c.twist = -deg(std::atan2(rc(mm, 1, 0), rc(mm, 1, 1)));
            // The vertical angle of the FBX camera (FX-7: the original's rule is not known).
            if (scene.attributes.contains(m.attribute)) {
                const auto &p = scene.attributes[m.attribute].props;
                auto num = [&](const char *n, double def) {
                    const QList<double> *v = prop(p, {n});
                    return v ? (*v)[0] : def;
                };
                const int mode = int(num("ApertureMode", 2));
                const double filmW = num("FilmWidth", 0.816), filmH = num("FilmHeight", 0.612);
                double fov = num("FieldOfView", 25.114999771118164);
                if (mode == 0)
                    fov = num("FieldOfViewY", fov);
                else if (mode == 1 && filmW > 0)
                    fov = deg(2 * std::atan(std::tan(rad(fov) / 2) * filmH / filmW));
                else if (mode == 3) {
                    const double focal = num("FocalLength", 34.89327621672628);
                    if (focal > 0)
                        fov = deg(2 * std::atan(filmH * 25.4 / 2 / focal));
                }
                if (fov > 0 && fov < 180)
                    c.fovY = fov;
            }
        }
        if (options.v4)
            return;
        for (qint64 id : scene.modelOrder) {
            const fbx::Model &m = scene.models.value(id);
            if (m.type != "Light" || !scene.attributes.contains(m.attribute) || plan.sceneLights.size() >= 8)
                continue;
            if (!options.skinning) { // a light below a skipped limb node does not exist
                bool skipped = false;
                for (qint64 p = id; scene.models.contains(p); p = scene.models[p].parent)
                    skipped = skipped || isLimb(scene.models[p]);
                if (skipped)
                    continue;
            }
            const auto &p = scene.attributes[m.attribute].props;
            SceneLight l;
            if (const QList<double> *v = prop(p, {"LightType"}))
                l.type = int((*v)[0]);
            if (l.type == 3)
                continue; // the area light is skipped
            if (const QList<double> *v = prop(p, {"Color"}); v && v->size() >= 3)
                l.color = {float((*v)[0]), float((*v)[1]), float((*v)[2])};
            if (const QList<double> *v = prop(p, {"OuterAngle"}))
                l.cutoff = (*v)[0] / 2;
            const Split w = split(world(id));
            l.position = w.position;
            // The FBX light looks along −Y.
            l.direction = {-100 * w.rotation[4], -100 * w.rotation[5], -100 * w.rotation[6]};
            plan.sceneLights.append(l);
        }
    }

    void run()
    {
        if (!scene.stacks.isEmpty() && !scene.stacks.first().layers.isEmpty()) // FX§8.1: the first stack only
            for (const fbx::CurveNode &n : scene.stacks.first().layers.first().nodes)
                curveNodes[n.target].append(&n);
        stackNodes.append(curveNodes);
        if (options.allTakes) // OBC extension: one director per further stack
            for (qsizetype i = 1; i < scene.stacks.size(); ++i) {
                QHash<qint64, QList<const fbx::CurveNode *>> nodes;
                if (!scene.stacks[i].layers.isEmpty())
                    for (const fbx::CurveNode &n : scene.stacks[i].layers.first().nodes)
                        nodes[n.target].append(&n);
                stackNodes.append(nodes);
                plan.directors.append(containerName(scene.stacks[i].name));
            }
        for (qint64 sid : sortedSkins()) {
            const fbx::Skin &s = scene.skins[sid];
            if (!s.clusters.isEmpty())
                anySkin = true;
            for (const fbx::Cluster &c : s.clusters)
                if (!clusterOfBone.contains(c.bone))
                    clusterOfBone.insert(c.bone, &c);
        }
        int next = 0;
        for (qint64 r : scene.roots)
            numberBones(r, -1, next);
        Node &root = plan.root;
        root.name = QStringLiteral("RootNode");
        root.rotationOrder = 1;
        // Curves on the scene root (assimp's exports animate it): channels of RootNode.
        {
            const fbx::Model none;
            for (int stack = 0; stack < stackNodes.size(); ++stack)
                nodeChannels(none, 0, stack, root.channels);
            if (!root.channels.isEmpty())
                plan.animated = true;
        }
        // OBC extensions: the axis system and the unit as a transformation of RootNode.
        if (options.convertAxes || options.convertUnits) {
            fbx::Mat4 m = options.convertAxes ? axisConversion(scene.settings) : fbx::identity();
            if (options.convertUnits && scene.settings.unitScaleFactor > 0)
                for (int i = 0; i < 12; ++i)
                    if (i % 4 != 3)
                        m[size_t(i)] *= scene.settings.unitScaleFactor;
            const Decomposed d = decompose(m);
            root.rotation = d.rotation;
            root.scaling = d.scaling;
        }
        for (qsizetype i = scene.roots.size() - 1; i >= 0; --i) {
            const qint64 c = scene.roots[i];
            if (!scene.models.contains(c) || (!options.skinning && isLimb(scene.models[c])))
                continue;
            root.children.append(nodeOf(c));
        }
        cameraAndLights();
    }
};

} // namespace

fbx::Mat4 axisConversion(const fbx::Settings &g)
{
    // A point p of the file has the components (p·right, p·up, p·front) in OBC's system.
    auto axis = [](int index, int sign) {
        V3 v{0, 0, 0};
        v[size_t(std::clamp(index, 0, 2))] = sign < 0 ? -1.0 : 1.0;
        return v;
    };
    const V3 right = axis(g.coordAxis, g.coordAxisSign), up = axis(g.upAxis, g.upAxisSign), front = axis(g.frontAxis, g.frontAxisSign);
    fbx::Mat4 m = fbx::identity();
    for (int i = 0; i < 3; ++i) {
        m[size_t(i * 4)] = right[size_t(i)];
        m[size_t(i * 4 + 1)] = up[size_t(i)];
        m[size_t(i * 4 + 2)] = front[size_t(i)];
    }
    const V3 c = cross(right, up);
    if (std::abs(c[0] * front[0] + c[1] * front[1] + c[2] * front[2]) < 0.5)
        return fbx::identity(); // not three different axes
    return m;
}

QString containerName(const QString &fbxName)
{
    for (QChar c : fbxName)
        if (c == u'%' || c == u'$' || c == u'@' || c == u'?')
            return QStringLiteral("noname");
    QString out = fbxName;
    for (QChar &c : out)
        if (c == u' ' || c == u'*' || c == u'/' || c == u'.' || c == u'\'' || c == u'\\' || c == u'{' || c == u'}')
            c = u'_';
    return out.isEmpty() ? QStringLiteral("noname") : out;
}

QString imageName(const QString &fileName)
{
    QString n = QFileInfo(fileName).completeBaseName();
    n.replace(u'.', u'_');
    return n;
}

quint32 rotationOrderField(int fbxOrder)
{
    static const quint32 map[6] = {1, 4, 5, 2, 3, 0};
    return fbxOrder >= 0 && fbxOrder < 6 ? map[fbxOrder] : 1;
}

Decomposed decompose(const fbx::Mat4 &local)
{
    const Split s = split(local);
    return {s.position, eulerXyz(s.rotation), s.scaling};
}

Decomposed nodeTransform(const fbx::Model &m, const Options &options)
{
    const fbx::Mat4 local = localOf(m);
    Decomposed d = decompose(local);
    if (m.rotationOrder > 0 && m.rotationOrder < 6) {
        if (options.correctRotationOrders)
            d.rotation = eulerForOrder(split(local).rotation, m.rotationOrder);
        else // FX§3.1: the importer applies the order a second time
            d.rotation = eulerXyz(fbx::rotationMatrix({d.rotation[0], d.rotation[1], d.rotation[2]}, m.rotationOrder));
    }
    return d;
}

bool invert(const fbx::Mat4 &in, fbx::Mat4 *out)
{
    double a[4][8];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            a[r][c] = in[size_t(r * 4 + c)];
            a[r][c + 4] = r == c ? 1 : 0;
        }
    for (int c = 0; c < 4; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::abs(a[r][c]) > std::abs(a[pivot][c]))
                pivot = r;
        if (std::abs(a[pivot][c]) < 1e-14)
            return false;
        if (pivot != c)
            for (int k = 0; k < 8; ++k)
                std::swap(a[pivot][k], a[c][k]);
        const double d = a[c][c];
        for (int k = 0; k < 8; ++k)
            a[c][k] /= d;
        for (int r = 0; r < 4; ++r)
            if (r != c) {
                const double f = a[r][c];
                if (f != 0)
                    for (int k = 0; k < 8; ++k)
                        a[r][k] -= f * a[c][k];
            }
    }
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            (*out)[size_t(r * 4 + c)] = a[r][c + 4];
    return true;
}

// The tangents of an imported mesh (fitted to results/mesh.json, FX§4): dP/du per triangle, made
// perpendicular to the corner's normal and normalised, summed over the vertices that are equal
// in position, normal and UV, and normalised (a mirrored UV turns the tangent).
static void importTangents(codec::GeomMesh &g)
{
    const qsizetype n = g.vertexCount();
    // Vertices equal in position, normal and UV share one tangent (measured on a cube with
    // normals by control point: the corners of adjacent faces with the same UV agree).
    QList<qsizetype> weld(n);
    {
        QHash<QByteArray, qsizetype> first;
        for (qsizetype i = 0; i < n; ++i) {
            float key[8] = {g.positions[3 * i], g.positions[3 * i + 1], g.positions[3 * i + 2], g.normals[3 * i], g.normals[3 * i + 1], g.normals[3 * i + 2],
                            g.uv1[2 * i], g.uv1[2 * i + 1]};
            for (float &f : key)
                f += 0.0f; // −0 → 0
            const QByteArray k(reinterpret_cast<const char *>(key), sizeof key);
            auto it = first.constFind(k);
            if (it == first.constEnd())
                it = first.insert(k, i);
            weld[i] = *it;
        }
    }
    QList<double> acc(3 * n, 0.0);
    for (qsizetype t = 0; t + 2 < g.indices.size(); t += 3) {
        const quint32 i0 = g.indices[t], i1 = g.indices[t + 1], i2 = g.indices[t + 2];
        if (i0 >= quint32(n) || i1 >= quint32(n) || i2 >= quint32(n))
            continue;
        double e1[3], e2[3];
        for (int k = 0; k < 3; ++k) {
            e1[k] = double(g.positions[3 * i1 + k]) - g.positions[3 * i0 + k];
            e2[k] = double(g.positions[3 * i2 + k]) - g.positions[3 * i0 + k];
        }
        const double du1 = double(g.uv1[2 * i1]) - g.uv1[2 * i0], dv1 = double(g.uv1[2 * i1 + 1]) - g.uv1[2 * i0 + 1];
        const double du2 = double(g.uv1[2 * i2]) - g.uv1[2 * i0], dv2 = double(g.uv1[2 * i2 + 1]) - g.uv1[2 * i0 + 1];
        const double det = du1 * dv2 - du2 * dv1;
        if (std::abs(det) < 1e-20)
            continue;
        const V3 du{(e1[0] * dv2 - e2[0] * dv1) / det, (e1[1] * dv2 - e2[1] * dv1) / det, (e1[2] * dv2 - e2[2] * dv1) / det};
        // Per corner: perpendicular to that vertex's normal, unit length; then summed.
        for (quint32 v : {i0, i1, i2}) {
            const double nx = g.normals[3 * v], ny = g.normals[3 * v + 1], nz = g.normals[3 * v + 2];
            const double d = du[0] * nx + du[1] * ny + du[2] * nz;
            const V3 t{du[0] - nx * d, du[1] - ny * d, du[2] - nz * d};
            const double tl = length(t);
            if (tl > 0)
                for (int k = 0; k < 3; ++k)
                    acc[3 * weld[v] + k] += t[size_t(k)] / tl;
        }
    }
    for (qsizetype i = 0; i < n; ++i)
        if (weld[i] != i)
            for (int k = 0; k < 3; ++k)
                acc[3 * i + k] = acc[3 * weld[i] + k];
    g.tangents.fill(0.0f, 3 * n);
    g.hasTangents = true;
    for (qsizetype i = 0; i < n; ++i) {
        const double nx = g.normals[3 * i], ny = g.normals[3 * i + 1], nz = g.normals[3 * i + 2];
        const double d = acc[3 * i] * nx + acc[3 * i + 1] * ny + acc[3 * i + 2] * nz;
        const V3 t{acc[3 * i] - nx * d, acc[3 * i + 1] - ny * d, acc[3 * i + 2] - nz * d};
        const double l = length(t);
        if (l > 0)
            for (int k = 0; k < 3; ++k)
                g.tangents[3 * i + k] = float(t[size_t(k)] / l);
    }
}

codec::GeomMesh buildMesh(const fbx::Mesh &mesh, QList<qint64> *controlPoints, bool vertexColors)
{
    codec::GeomMesh g;
    struct Corner {
        qint64 point;
        qsizetype pv;
    };
    QList<QList<Corner>> polygons;
    {
        QList<Corner> current;
        for (qsizetype i = 0; i < mesh.polygonVertexIndex.size(); ++i) {
            const qint64 raw = mesh.polygonVertexIndex[i];
            current.append({raw < 0 ? ~raw : raw, i});
            if (raw < 0) {
                if (current.size() >= 3) // FX§4: a polygon with 2 corners gives nothing
                    polygons.append(current);
                current.clear();
            }
        }
        if (current.size() >= 3)
            polygons.append(current);
    }
    const qsizetype points = mesh.vertices.size() / 3;
    auto point = [&](qint64 i) -> V3 {
        return i >= 0 && i < points ? V3{mesh.vertices[3 * i], mesh.vertices[3 * i + 1], mesh.vertices[3 * i + 2]} : V3{0, 0, 0};
    };
    if (polygons.isEmpty()) { // FX§4: an empty geometry
        g.hasNormals = false;
        g.arraysPresent = false;
        g.flags = 0;
        return g;
    }
    // Newell vectors: the polygon normal times twice its area.
    QList<V3> newell;
    for (const QList<Corner> &p : std::as_const(polygons)) {
        V3 n{0, 0, 0};
        for (qsizetype i = 0; i < p.size(); ++i) {
            const V3 a = point(p[i].point), b = point(p[(i + 1) % p.size()].point);
            n[0] += (a[1] - b[1]) * (a[2] + b[2]);
            n[1] += (a[2] - b[2]) * (a[0] + b[0]);
            n[2] += (a[0] - b[0]) * (a[1] + b[1]);
        }
        newell.append(n);
    }
    const fbx::LayerElement *normals = mesh.normals.isEmpty() || mesh.normals.first().values.isEmpty() ? nullptr : &mesh.normals.first();
    const fbx::LayerElement *uv1 = mesh.uvs.isEmpty() || mesh.uvs.first().values.isEmpty() ? nullptr : &mesh.uvs.first();
    const fbx::LayerElement *uv2 = mesh.uvs.size() < 2 || mesh.uvs[1].values.isEmpty() ? nullptr : &mesh.uvs[1];
    const fbx::LayerElement *colors = !vertexColors || mesh.colors.isEmpty() || mesh.colors.first().values.isEmpty() ? nullptr : &mesh.colors.first();
    auto smoothPolygon = [&](qsizetype poly) {
        if (!mesh.hasSmoothing)
            return false;
        if (mesh.smoothingMapping == "ByPolygon")
            return mesh.smoothing.value(poly, 0) != 0;
        return true; // by edge: treated as smooth [I]
    };
    QList<V3> smooth; // per control point, when a smoothing layer exists
    if (!normals && mesh.hasSmoothing) {
        smooth.fill(V3{0, 0, 0}, points);
        for (qsizetype p = 0; p < polygons.size(); ++p)
            if (smoothPolygon(p))
                for (const Corner &c : polygons[p])
                    if (c.point < points)
                        for (int k = 0; k < 3; ++k)
                            smooth[c.point][size_t(k)] += newell[p][size_t(k)];
    }
    auto element = [](const fbx::LayerElement &l, qsizetype pv, qint64 cp, qsizetype poly, int stride, double *out) {
        qint64 i = l.mapping == "ByPolygonVertex" ? pv : l.mapping == "ByControlPoint" ? cp : l.mapping == "ByPolygon" ? poly : 0;
        if (l.reference == "IndexToDirect")
            i = i >= 0 && i < l.index.size() ? l.index[i] : -1;
        for (int k = 0; k < stride; ++k)
            out[k] = i >= 0 && (i + 1) * stride <= l.values.size() ? l.values[i * stride + k] : 0.0;
    };
    auto normalized = [](V3 v) {
        const double l = length(v);
        return l > 0 ? V3{v[0] / l, v[1] / l, v[2] / l} : V3{0, 0, 0};
    };
    g.hasNormals = true;
    g.hasUv1 = uv1 != nullptr;
    g.hasUv2 = uv2 != nullptr;
    quint32 base = 0;
    for (qsizetype p = 0; p < polygons.size(); ++p) {
        const QList<Corner> &poly = polygons[p];
        for (const Corner &c : poly) {
            const V3 pos = point(c.point);
            if (controlPoints)
                controlPoints->append(c.point);
            for (int k = 0; k < 3; ++k)
                g.positions.append(float(pos[size_t(k)]));
            V3 n;
            if (normals) {
                double v[3];
                element(*normals, c.pv, c.point, p, 3, v);
                n = {v[0], v[1], v[2]};
            } else if (smoothPolygon(p) && c.point < points) {
                n = normalized(smooth[c.point]);
            } else {
                n = normalized(newell[p]);
            }
            for (int k = 0; k < 3; ++k)
                g.normals.append(float(n[size_t(k)]));
            if (uv1) {
                double v[2];
                element(*uv1, c.pv, c.point, p, 2, v);
                g.uv1.append(float(v[0]));
                g.uv1.append(float(v[1]));
            }
            if (uv2) {
                double v[2];
                element(*uv2, c.pv, c.point, p, 2, v);
                g.uv2.append(float(v[0]));
                g.uv2.append(float(v[1]));
            }
            if (colors) { // OBC extension: the first colour layer, rgba
                double v[4];
                element(*colors, c.pv, c.point, p, 4, v);
                for (double x : v)
                    g.vertexColors.append(float(x));
            }
        }
        const quint32 n = quint32(poly.size());
        if (n == 3) {
            g.indices << base << base + 1 << base + 2;
        } else if (n == 4) { // a b c d → (a b d) (b c d)
            g.indices << base << base + 1 << base + 3 << base + 1 << base + 2 << base + 3;
        } else if (n >= 5) { // a fan from the first corner
            for (quint32 i = 1; i + 1 < n; ++i)
                g.indices << base << base + i << base + i + 1;
        }
        base += n;
    }
    if (g.hasUv1)
        importTangents(g);
    return g;
}

Plan build(const fbx::Scene &scene, const QString &fbxFile, const QString &location, const QString &name, const Options &options)
{
    Builder b{scene, options, QFileInfo(fbxFile).absolutePath(), location, name, {}, {}, {}, {}, false, {}, {}};
    b.run();
    return b.plan;
}

} // namespace obc::native::fbximport
