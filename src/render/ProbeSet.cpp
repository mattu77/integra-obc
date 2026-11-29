#include "ProbeSet.h"

#include "AssetLibrary.h"
#include "Renderer.h"

#include "codec/SceneData.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace obc::render {

namespace {

QString areaOf(const QString &name)
{
    if (name.startsWith(QLatin1String("cam_")))
        return QStringLiteral("camera");
    if (name.startsWith(QLatin1String("tf_")) || name.startsWith(QLatin1String("ord_")) || name.startsWith(QLatin1String("empty_")))
        return QStringLiteral("scene graph");
    if (name.startsWith(QLatin1String("geo_")) || name.startsWith(QLatin1String("img_geom")) || name.startsWith(QLatin1String("fade3_")))
        return QStringLiteral("geometry");
    if (name.startsWith(QLatin1String("m3_")) || name.startsWith(QLatin1String("l3_")))
        return QStringLiteral("materials/lighting");
    if (name.startsWith(QLatin1String("x3_")))
        return QStringLiteral("textures");
    if (name.startsWith(QLatin1String("anim_")))
        return QStringLiteral("animation");
    if (name.startsWith(QLatin1String("txt")))
        return QStringLiteral("text");
    if (name.startsWith(QLatin1String("m4_")) || name.startsWith(QLatin1String("x4_")) || name.startsWith(QLatin1String("pp_")))
        return QStringLiteral("V4");
    return QStringLiteral("user scene");
}

ProbeFrame frameOf(const QJsonObject &entry, const QJsonObject &frame, const QString &sceneDir, const QString &frameDir)
{
    ProbeFrame f;
    f.probe = entry.value(QStringLiteral("name")).toString();
    f.description = entry.value(QStringLiteral("desc")).toString();
    const QString scene = entry.value(QStringLiteral("scene")).toString();
    f.scenePath = QDir(sceneDir).filePath(QFileInfo(scene).fileName());
    const QString file = frame.value(QStringLiteral("file")).toString();
    f.framePath = QDir(frameDir).filePath(file);
    f.frameName = QFileInfo(file).completeBaseName();
    const QJsonObject state = frame.value(QStringLiteral("state")).toObject();
    if (state.contains(QStringLiteral("director A1 time")))
        f.time = state.value(QStringLiteral("director A1 time")).toDouble();
    f.wireframe = f.description.contains(QLatin1String("expert wireframe"));
    f.area = areaOf(f.probe);
    return f;
}

} // namespace

QList<ProbeFrame> loadProbeManifest(const QString &path, const QString &sceneDir, const QString &frameDir, QString *error)
{
    QList<ProbeFrame> out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = path + QStringLiteral(": ") + file.errorString();
        return out;
    }
    const QByteArray data = file.readAll();
    if (path.endsWith(QLatin1String(".jsonl"))) {
        // Private user scenes: {name, frame, size, current_camera, scene file by name}.
        for (const QByteArray &line : data.split('\n')) {
            const QJsonObject e = QJsonDocument::fromJson(line).object();
            if (e.isEmpty())
                continue;
            ProbeFrame f;
            f.probe = e.value(QStringLiteral("name")).toString();
            f.description = e.value(QStringLiteral("note")).toString();
            f.scenePath = QDir(sceneDir).filePath(f.probe + QStringLiteral(".vdb"));
            f.framePath = QDir(frameDir).filePath(e.value(QStringLiteral("frame")).toString());
            f.frameName = QFileInfo(f.framePath).completeBaseName();
            f.camera = e.value(QStringLiteral("current_camera")).toString().toInt();
            f.animate = false; // "scene as loaded (directors at their load state)"
            f.area = QStringLiteral("user scene");
            out.append(f);
        }
        return out;
    }
    const QJsonArray entries = QJsonDocument::fromJson(data).array();
    for (const QJsonValue &v : entries) {
        const QJsonObject e = v.toObject();
        if (e.value(QStringLiteral("scene")).toString().isEmpty())
            continue; // a frame without a scene (engine-side test pictures)
        for (const QJsonValue &fv : e.value(QStringLiteral("frames")).toArray())
            out.append(frameOf(e, fv.toObject(), sceneDir, frameDir));
    }
    if (out.isEmpty() && error)
        *error = path + QStringLiteral(": no frames");
    return out;
}

ContentClass contentClassOf(const EvaluatedScene &scene)
{
    for (const DrawItem &i : scene.items) {
        const MaterialInfo &m = i.material;
        const bool unlit = m.kind == MaterialInfo::White || !m.lit;
        if (!unlit || i.texture || i.wireframe || (i.mesh && i.mesh->vertexAlpha))
            return ContentClass::LitOrTextured;
    }
    return ContentClass::Flat;
}

ProbeOutcome runProbe(OffscreenRenderer &renderer, AssetLibrary &assets, const ProbeFrame &frame)
{
    ProbeOutcome o;
    o.frame = frame;
    o.reference = QImage(frame.framePath);
    if (o.reference.isNull()) {
        o.error = frame.framePath + QStringLiteral(": cannot read the reference");
        return o;
    }
    QString e;
    auto scene = AssetLibrary::loadScene(frame.scenePath, {}, &assets, &e);
    if (!scene) {
        o.error = e;
        return o;
    }
    EvalOptions eo;
    eo.animate = frame.animate;
    eo.time = frame.time;
    eo.camera = frame.camera;
    // The `_w` probes' Expert DRAW_MODE WIREFRAME is read from the file (PRX§2, R-I1 resolved).
    const EvaluatedScene evaluated = SceneEvaluator::evaluate(*scene->document, &assets, eo);
    o.approximations = evaluated.approximations;
    o.warnings = evaluated.warnings;
    o.content = contentClassOf(evaluated);

    const FrameKind kind = frameKindForSize(o.reference.size());
    RenderOptions ro;
    ro.size = renderSizeFor(kind);
    ro.idPass = true;
    const RenderResult r = renderer.render(evaluated, ro);
    if (!r.ok) {
        o.error = r.error;
        return o;
    }
    o.rendered = true;
    o.ours = toReferenceLayout(r.image, kind);
    DiffOptions d;
    d.kind = kind;
    d.content = o.content;
    d.ids = r.ids;
    o.metrics = compareFrames(o.ours, o.reference, d);
    return o;
}

} // namespace obc::render
