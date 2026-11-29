// Developer dumps for the plugin SDK migration (specs/plugins/sdk/migration.md
// SKM§3.0): meshes, per-frame host state and frames, written so that two
// builds can be compared byte for byte (SKT A13, A14; the baseline archive
// build/premigration/ was written by the same commands before the migration).
//
//   obcrender mesh-dump  --out FILE [--cases geometry.json] <scene|dir>…
//   obcrender state-dump --out FILE [--frames N] [--fps F] <scene|dir>…
//   obcrender frames-dump --out DIR [--size WxH] [--skip-probes] [--skip-plugin-probes] <scene|dir>…
//   obcrender numeric-dump --out FILE
#include "Dumps.h"

#include "render/AssetLibrary.h"
#include "render/LiveScene.h"
#include "render/PluginProbes.h"
#include "render/ProbeSet.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"

#include "codec/SceneData.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QTextStream>

#include <cstdio>

using namespace obc::render;

namespace dumps {

namespace {

// --- the parts that differ between the static plugins and the plugin host ----------------------

QByteArray geometryFingerprint(const LiveNode &n)
{
    return n.geometry.instance ? n.geometry.instance->fingerprint() : n.geometry.params.fingerprint();
}

template<typename P> QByteArray pluginFingerprint(const P &p) { return p.fingerprint(); }
template<typename P> quint64 pluginRevision(const P &p) { return p.revision(); }
template<typename P> QString pluginName(const P &p) { return p.name(); }

std::optional<Mesh> buildCase(const QString &plugin, const PluginParams &params)
{
    return buildPluginGeometry(plugin, params);
}

// ------------------------------------------------------------------------------------------------

QStringList sceneFiles(const QStringList &args)
{
    QStringList files;
    for (const QString &a : args) {
        if (QFileInfo(a).isDir()) {
            QDirIterator it(a, {QStringLiteral("*.vdb"), QStringLiteral("*.via")}, QDir::Files, QDirIterator::Subdirectories);
            QStringList here;
            while (it.hasNext())
                here << it.next();
            here.sort();
            files << here;
        } else {
            files << a;
        }
    }
    return files;
}

QString hex(const QByteArray &b)
{
    return QString::fromLatin1(QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex());
}

QByteArray meshBytes(const Mesh &m)
{
    QByteArray b;
    b.append(reinterpret_cast<const char *>(m.vertices.constData()), m.vertices.size() * qsizetype(sizeof(MeshVertex)));
    for (const MeshPrimitive &p : m.primitives) {
        const qint32 v[3] = {qint32(p.type), qint32(p.first), qint32(p.count)};
        b.append(reinterpret_cast<const char *>(v), sizeof v);
    }
    return b;
}

QJsonObject meshJson(const Mesh &m)
{
    return QJsonObject{{QStringLiteral("v"), m.vertexCount()},
                       {QStringLiteral("p"), m.primitiveCount()},
                       {QStringLiteral("sha"), hex(meshBytes(m))},
                       {QStringLiteral("vc"), m.vertexColors},
                       {QStringLiteral("va"), m.vertexAlpha},
                       {QStringLiteral("lk"), m.layoutKnown},
                       {QStringLiteral("note"), m.note}};
}

bool writeJson(const QString &path, const QJsonDocument &doc)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(doc.toJson(QJsonDocument::Indented));
    return true;
}

QString optionValue(QStringList &args, const QString &name, const QString &def = {})
{
    const qsizetype i = args.indexOf(name);
    if (i < 0 || i + 1 >= args.size())
        return def;
    const QString v = args[i + 1];
    args.remove(i, 2);
    return v;
}

bool optionFlag(QStringList &args, const QString &name)
{
    return args.removeAll(name) > 0;
}

std::optional<LoadedScene> loadScene(const QString &file, AssetLibrary &lib)
{
    lib.addPath(QFileInfo(file).absolutePath());
    QString e;
    auto s = AssetLibrary::loadScene(file, {}, &lib, &e);
    if (!s)
        std::fprintf(stderr, "%s: %s\n", qPrintable(file), qPrintable(e));
    return s;
}

bool hasMesh(const LiveNode &n)
{
    switch (n.geometry.source) {
    case LiveGeometry::PluginGeometry:
    case LiveGeometry::ImageQuad:
    case LiveGeometry::BuiltInRect:
    case LiveGeometry::Asset:
        return true;
    default:
        return false;
    }
}

} // namespace

int meshDump(QStringList args)
{
    const QString out = optionValue(args, QStringLiteral("--out"));
    const QString cases = optionValue(args, QStringLiteral("--cases"));
    if (out.isEmpty())
        return 2;
    QJsonObject root;
    if (!cases.isEmpty()) {
        QFile f(cases);
        if (!f.open(QIODevice::ReadOnly))
            return 1;
        QJsonArray list;
        for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("cases")).toArray()) {
            const QJsonObject o = v.toObject();
            PluginParams params;
            const QJsonObject p = o.value(QStringLiteral("params")).toObject();
            for (auto it = p.begin(); it != p.end(); ++it)
                params.setNumber(it.key(), it.value().toDouble());
            const QString plugin = o.value(QStringLiteral("plugin")).toString();
            const auto mesh = buildCase(plugin, params);
            QJsonObject e{{QStringLiteral("name"), o.value(QStringLiteral("name"))}, {QStringLiteral("plugin"), plugin}};
            if (mesh)
                e.insert(QStringLiteral("mesh"), meshJson(*mesh));
            // Empty parameters: the generator's fallbacks (the M2 audit).
            if (const auto empty = buildCase(plugin, PluginParams()))
                e.insert(QStringLiteral("defaults"), meshJson(*empty));
            list.append(e);
        }
        root.insert(QStringLiteral("cases"), list);
    }
    QJsonObject scenes;
    for (const QString &file : sceneFiles(args)) {
        AssetLibrary lib;
        auto s = loadScene(file, lib);
        if (!s)
            continue;
        LiveOptions lo;
        lo.mode = PluginMode::Off;
        LiveScene live(*s->document, &lib, lo);
        QJsonArray nodes;
        for (const LiveNode *n : live.nodes()) {
            if (!hasMesh(*n))
                continue;
            QJsonObject e{{QStringLiteral("path"), n->drawPath}, {QStringLiteral("plugin"), n->geometry.plugin}};
            if (auto m = live.geometryMesh(*n))
                e.insert(QStringLiteral("mesh"), meshJson(*m));
            nodes.append(e);
        }
        scenes.insert(QFileInfo(file).fileName(), nodes);
    }
    root.insert(QStringLiteral("scenes"), scenes);
    return writeJson(out, QJsonDocument(root)) ? 0 : 1;
}

namespace {

struct StateHasher {
    QHash<const Mesh *, std::pair<std::shared_ptr<const Mesh>, QByteArray>> meshes;

    void add(QByteArray &b, double v) { b.append(reinterpret_cast<const char *>(&v), sizeof v); }
    void add(QByteArray &b, const Vec3d &v)
    {
        add(b, v.x);
        add(b, v.y);
        add(b, v.z);
    }

    QByteArray meshSha(const std::shared_ptr<const Mesh> &m)
    {
        if (!m)
            return QByteArrayLiteral("none");
        auto it = meshes.find(m.get());
        if (it == meshes.end()) {
            if (meshes.size() > 20000)
                meshes.clear();
            it = meshes.insert(m.get(), {m, QCryptographicHash::hash(meshBytes(*m), QCryptographicHash::Sha256)});
        }
        return it->second;
    }

    // The canonical bytes of the whole host state (and a readable form when asked).
    QByteArray state(LiveScene &live, QJsonArray *readable)
    {
        QByteArray all;
        for (const LiveNode *n : live.nodes()) {
            QByteArray b;
            b.append(n->drawPath.toUtf8());
            b.append('\0');
            add(b, n->position);
            add(b, n->rotation);
            add(b, n->scaling);
            add(b, n->center);
            b.append(char(n->active ? 1 : 0));
            b.append(char(n->alphaOn ? 1 : 0));
            add(b, n->alpha);
            const LiveGeometry &g = n->geometry;
            b.append(char(g.source));
            b.append(char(g.on ? 1 : 0));
            add(b, double(g.generation));
            b.append(g.plugin.toUtf8());
            b.append('\0');
            b.append(g.text.toUtf8());
            b.append('\0');
            const QByteArray gv = geometryFingerprint(*n);
            b.append(gv);
            QByteArray mesh;
            if (hasMesh(*n))
                mesh = meshSha(live.geometryMesh(*n));
            b.append(mesh);
            QJsonArray plugins;
            for (const auto &f : n->functions) {
                b.append(pluginName(*f).toUtf8());
                b.append(pluginFingerprint(*f));
                add(b, double(pluginRevision(*f)));
                if (readable)
                    plugins.append(QStringLiteral("%1 rev %2 %3").arg(pluginName(*f)).arg(pluginRevision(*f)).arg(hex(pluginFingerprint(*f)).left(12)));
            }
            if (n->shader) {
                b.append(pluginName(*n->shader).toUtf8());
                b.append(pluginFingerprint(*n->shader));
                add(b, double(pluginRevision(*n->shader)));
            }
            all.append(b);
            if (readable) {
                auto v = [](const Vec3d &x) { return QStringLiteral("%1 %2 %3").arg(x.x, 0, 'g', 17).arg(x.y, 0, 'g', 17).arg(x.z, 0, 'g', 17); };
                readable->append(QJsonObject{{QStringLiteral("path"), n->drawPath},
                                             {QStringLiteral("pos"), v(n->position)},
                                             {QStringLiteral("rot"), v(n->rotation)},
                                             {QStringLiteral("scl"), v(n->scaling)},
                                             {QStringLiteral("ctr"), v(n->center)},
                                             {QStringLiteral("active"), n->active},
                                             {QStringLiteral("alpha"), n->alpha},
                                             {QStringLiteral("text"), g.text},
                                             {QStringLiteral("geom"), hex(gv).left(16)},
                                             {QStringLiteral("mesh"), QString::fromLatin1(mesh.toHex().left(16))},
                                             {QStringLiteral("plugins"), plugins}});
            }
        }
        return QCryptographicHash::hash(all, QCryptographicHash::Sha256);
    }
};

} // namespace

int stateDump(QStringList args)
{
    const QString out = optionValue(args, QStringLiteral("--out"));
    const int frames = optionValue(args, QStringLiteral("--frames"), QStringLiteral("120")).toInt();
    const double fps = optionValue(args, QStringLiteral("--fps"), QStringLiteral("60")).toDouble();
    if (out.isEmpty() || frames < 1)
        return 2;
    QJsonObject root;
    for (const QString &file : sceneFiles(args)) {
        AssetLibrary lib;
        auto s = loadScene(file, lib);
        if (!s)
            continue;
        QJsonObject perMode;
        for (const PluginMode mode : {PluginMode::Off, PluginMode::Animated, PluginMode::Live}) {
            LiveOptions lo;
            lo.mode = mode;
            LiveScene live(*s->document, &lib, lo);
            StateHasher h;
            QJsonArray hashes, changes;
            QJsonArray first, last;
            // As loaded, then a still frame, then playback with one pass per frame.
            hashes.append(QString::fromLatin1(h.state(live, &first).toHex()));
            live.prepareFrame(false, 0);
            hashes.append(QString::fromLatin1(h.state(live, nullptr).toHex()));
            for (int i = 0; i < frames; ++i) {
                live.applyAnimation(i / fps);
                changes.append(live.runFunctionPass());
                hashes.append(QString::fromLatin1(h.state(live, i + 1 == frames ? &last : nullptr).toHex()));
            }
            perMode.insert(pluginModeName(mode), QJsonObject{{QStringLiteral("hashes"), hashes},
                                                             {QStringLiteral("changes"), changes},
                                                             {QStringLiteral("approximations"), QJsonArray::fromStringList(live.approximations())},
                                                             {QStringLiteral("warnings"), QJsonArray::fromStringList(live.warnings())},
                                                             {QStringLiteral("first"), first},
                                                             {QStringLiteral("last"), last}});
        }
        root.insert(QFileInfo(file).fileName(), perMode);
        std::fprintf(stderr, "state-dump: %s\n", qPrintable(QFileInfo(file).fileName()));
    }
    return writeJson(out, QJsonDocument(root)) ? 0 : 1;
}

namespace {

QJsonObject saveFrame(const QImage &img, const QString &dir, const QString &name)
{
    const QImage rgba = img.convertToFormat(QImage::Format_RGBA8888);
    QByteArray raw;
    for (int y = 0; y < rgba.height(); ++y)
        raw.append(reinterpret_cast<const char *>(rgba.constScanLine(y)), qsizetype(rgba.width()) * 4);
    rgba.save(QDir(dir).filePath(name + QStringLiteral(".png")));
    return QJsonObject{{QStringLiteral("w"), rgba.width()}, {QStringLiteral("h"), rgba.height()}, {QStringLiteral("sha"), hex(raw)}};
}

QJsonObject metricsJson(const DiffMetrics &m)
{
    return QJsonObject{{QStringLiteral("mae"), m.meanAbs},       {QStringLiteral("within3"), m.within3},
                       {QStringLiteral("within8"), m.within8},   {QStringLiteral("max"), m.maxDiff},
                       {QStringLiteral("pass"), m.pass},         {QStringLiteral("summary"), m.summary()}};
}

} // namespace

int framesDump(QStringList args)
{
    const QString out = optionValue(args, QStringLiteral("--out"));
    const QString sizeText = optionValue(args, QStringLiteral("--size"), QStringLiteral("1920x1080"));
    const bool skipProbes = optionFlag(args, QStringLiteral("--skip-probes"));
    const bool skipPluginProbes = optionFlag(args, QStringLiteral("--skip-plugin-probes"));
    const QStringList wh = sizeText.split(u'x');
    if (out.isEmpty() || wh.size() != 2)
        return 2;
    QDir().mkpath(out);
    QString e;
    auto renderer = OffscreenRenderer::create(OffscreenRenderer::Backend::Auto, &e);
    if (!renderer) {
        std::fprintf(stderr, "no QRhi backend: %s\n", qPrintable(e));
        return 1;
    }
    QJsonObject root;
    root.insert(QStringLiteral("backend"), renderer->backendName());
    root.insert(QStringLiteral("device"), renderer->deviceName());

    if (!skipProbes) {
        // tst_render_probes: every frame of specs/render/vectors/manifest-probes.json.
        const QString vectors = QStringLiteral(OBC_SPECS_DIR "/render/vectors");
        const QList<ProbeFrame> probes = loadProbeManifest(vectors + QStringLiteral("/manifest-probes.json"), vectors + QStringLiteral("/scenes"),
                                                           vectors + QStringLiteral("/frames"), &e);
        AssetLibrary assets;
        assets.addPath(vectors + QStringLiteral("/images"));
        assets.addPath(vectors + QStringLiteral("/scenes"));
        QJsonObject list;
        const QString dir = QDir(out).filePath(QStringLiteral("probes"));
        QDir().mkpath(dir);
        for (const ProbeFrame &p : probes) {
            const ProbeOutcome o = runProbe(*renderer, assets, p);
            QJsonObject entry{{QStringLiteral("rendered"), o.rendered}, {QStringLiteral("error"), o.error}};
            if (o.rendered) {
                entry.insert(QStringLiteral("frame"), saveFrame(o.ours, dir, p.frameName));
                entry.insert(QStringLiteral("metrics"), metricsJson(o.metrics));
            }
            entry.insert(QStringLiteral("approximations"), QJsonArray::fromStringList(o.approximations));
            entry.insert(QStringLiteral("warnings"), QJsonArray::fromStringList(o.warnings));
            list.insert(p.frameName, entry);
        }
        root.insert(QStringLiteral("probes"), list);
    }
    if (!skipPluginProbes) {
        // tst_render_plugin_frames: every frame of specs/plugins/vectors/manifest.json.
        const QList<PluginProbeSet> sets = loadPluginProbes(QStringLiteral(OBC_SPECS_DIR "/plugins/vectors/manifest.json"), &e);
        QJsonObject list;
        const QString dir = QDir(out).filePath(QStringLiteral("plugin-frames"));
        QDir().mkpath(dir);
        for (const PluginProbeSet &set : sets)
            for (const PluginProbeFrame &f : set.frames) {
                AssetLibrary assets;
                PluginProbeRunner runner(set, &assets);
                if (!runner.load(&e))
                    continue;
                const PluginFrameOutcome o = runPluginFrame(*renderer, runner, f);
                QJsonObject entry{{QStringLiteral("rendered"), o.rendered}, {QStringLiteral("error"), o.error}};
                if (o.rendered) {
                    entry.insert(QStringLiteral("frame"), saveFrame(o.ours, dir, o.frame));
                    entry.insert(QStringLiteral("metrics"), metricsJson(o.metrics));
                }
                entry.insert(QStringLiteral("approximations"), QJsonArray::fromStringList(o.approximations));
                list.insert(o.frame, entry);
            }
        root.insert(QStringLiteral("pluginFrames"), list);
    }
    // obcrender over scenes: as loaded and at 1 s, per plugin mode; V3 scenes also without the shader guess.
    QJsonObject scenes;
    const QString dir = QDir(out).filePath(QStringLiteral("scenes"));
    QDir().mkpath(dir);
    RenderOptions ro;
    ro.size = QSize(wh[0].toInt(), wh[1].toInt());
    for (const QString &file : sceneFiles(args)) {
        AssetLibrary lib;
        auto s = loadScene(file, lib);
        if (!s)
            continue;
        QJsonObject perScene;
        struct Variant { const char *name; bool animate; double time; PluginMode mode; bool guess; };
        const Variant variants[] = {{"loaded", false, 0, PluginMode::Animated, true}, {"off_t1", true, 1, PluginMode::Off, true},
                                    {"animated_t1", true, 1, PluginMode::Animated, true}, {"live_t1", true, 1, PluginMode::Live, true},
                                    {"live_t1_noguess", true, 1, PluginMode::Live, false}};
        for (const Variant &v : variants) {
            EvalOptions eo;
            eo.animate = v.animate;
            eo.time = v.time;
            eo.plugins = v.mode;
            eo.classicShaderGuess = v.guess;
            const EvaluatedScene ev = SceneEvaluator::evaluate(*s->document, &lib, eo);
            const RenderResult r = renderer->render(ev, ro);
            QJsonObject entry{{QStringLiteral("ok"), r.ok}};
            if (r.ok)
                entry.insert(QStringLiteral("frame"),
                             saveFrame(r.image, dir, QFileInfo(file).completeBaseName() + u'_' + QLatin1String(v.name)));
            entry.insert(QStringLiteral("approximations"), QJsonArray::fromStringList(ev.approximations));
            entry.insert(QStringLiteral("warnings"), QJsonArray::fromStringList(ev.warnings));
            perScene.insert(QLatin1String(v.name), entry);
        }
        scenes.insert(QFileInfo(file).fileName(), perScene);
    }
    root.insert(QStringLiteral("scenes"), scenes);
    return writeJson(QDir(out).filePath(QStringLiteral("frames.json")), QJsonDocument(root)) ? 0 : 1;
}

int numericDump(QStringList args)
{
    // tst_render_plugins / `obcrender plugin-probes`: every check's computed read-back.
    const QString out = optionValue(args, QStringLiteral("--out"));
    if (out.isEmpty())
        return 2;
    QString e;
    const QList<PluginProbeSet> sets = loadPluginProbes(QStringLiteral(OBC_SPECS_DIR "/plugins/vectors/manifest.json"), &e);
    QJsonObject root;
    for (const PluginProbeSet &set : sets) {
        QJsonObject perMode;
        for (const PluginMode mode : {PluginMode::Live, PluginMode::Animated, PluginMode::Off}) {
            AssetLibrary assets;
            PluginProbeRunner runner(set, &assets);
            QJsonArray cases;
            if (!runner.load(&e)) {
                perMode.insert(pluginModeName(mode), e);
                continue;
            }
            runner.scene()->setMode(mode);
            StateHasher h;
            for (const PluginProbeCase &c : set.cases) {
                const ProbeCaseOutcome o = runner.run(c);
                QJsonArray checks;
                for (const ProbeCheck &ch : o.checks)
                    checks.append(QJsonArray{ch.label, ch.key, ch.expected, ch.actual, ch.error, ch.pass});
                cases.append(QJsonObject{{QStringLiteral("case"), c.name},
                                         {QStringLiteral("checks"), checks},
                                         {QStringLiteral("state"), QString::fromLatin1(h.state(*runner.scene(), nullptr).toHex())},
                                         {QStringLiteral("errors"), QJsonArray::fromStringList(o.errors)},
                                         {QStringLiteral("approximations"), QJsonArray::fromStringList(runner.scene()->approximations())},
                                         {QStringLiteral("warnings"), QJsonArray::fromStringList(runner.scene()->warnings())}});
            }
            perMode.insert(pluginModeName(mode), cases);
        }
        root.insert(set.probe, perMode);
    }
    return writeJson(out, QJsonDocument(root)) ? 0 : 1;
}

int passBench(QStringList args)
{
    // Animation and function-pass time per frame on the scene thread (SKT A10, A12).
    const int frames = optionValue(args, QStringLiteral("--frames"), QStringLiteral("600")).toInt();
    const int warmup = optionValue(args, QStringLiteral("--warmup"), QStringLiteral("60")).toInt();
    const auto mode = parsePluginMode(optionValue(args, QStringLiteral("--plugins"), QStringLiteral("live")));
    const QString json = optionValue(args, QStringLiteral("--json"));
    const bool prebuild = optionFlag(args, QStringLiteral("--prebuild")); // changed pure geometry on workers first (SK§5.2.3)
    const bool async = optionFlag(args, QStringLiteral("--async"));       // … without waiting for them (LiveOptions::asyncGeometry)
    if (!mode || frames < 1)
        return 2;
    QJsonObject root;
    for (const QString &file : sceneFiles(args)) {
        AssetLibrary lib;
        auto s = loadScene(file, lib);
        if (!s)
            continue;
        LiveOptions lo;
        lo.mode = *mode;
        lo.asyncGeometry = async;
        LiveScene live(*s->document, &lib, lo);
        live.prepareFrame(true, 0);
        QList<double> anim, pass, both, built;
        QElapsedTimer t;
        for (int i = -warmup; i < frames; ++i) {
            const double time = std::max(0, i) / 60.0;
            t.start();
            live.applyAnimation(time);
            const qint64 a0 = t.nsecsElapsed();
            if (prebuild)
                live.prebuildMeshes();
            const qint64 a = t.nsecsElapsed();
            live.runFunctionPass();
            const qint64 b = t.nsecsElapsed();
            // Geometry the frame draws (rebuilt meshes are part of the frame's CPU work).
            for (const LiveNode *n : live.nodes())
                if (n->active && hasMesh(*n))
                    live.geometryMesh(*n);
            const qint64 c = t.nsecsElapsed();
            if (i < 0)
                continue;
            anim << a0 / 1e3;
            built << (a - a0) / 1e3;
            pass << (b - a) / 1e3;
            both << c / 1e3;
        }
        auto stat = [](QList<double> v) {
            std::sort(v.begin(), v.end());
            auto pct = [&](double q) { return v[std::min<qsizetype>(v.size() - 1, qsizetype(q * v.size()))]; };
            return QJsonObject{{QStringLiteral("median_us"), pct(0.5)}, {QStringLiteral("p99_us"), pct(0.99)}, {QStringLiteral("max_us"), v.last()}};
        };
        QList<double> animPass;
        for (qsizetype k = 0; k < anim.size(); ++k)
            animPass << anim[k] + built[k] + pass[k];
        QJsonObject r{{QStringLiteral("animation"), stat(anim)}, {QStringLiteral("prebuild"), stat(built)}, {QStringLiteral("pass"), stat(pass)},
                      {QStringLiteral("animation_and_pass"), stat(animPass)}, {QStringLiteral("frame_cpu"), stat(both)}};
        if (qEnvironmentVariableIsSet("OBC_PASS_PROFILE")) {
            // The last frame's execute times by class (the callbacks only, without writes).
            QMap<QString, std::pair<double, int>> byClass;
            for (const InstanceRecord *p : live.instances())
                if (p->function) {
                    auto &e = byClass[p->name()];
                    e.first += p->lastExecuteNs / 1e3;
                    ++e.second;
                }
            QJsonObject prof;
            for (auto it = byClass.cbegin(); it != byClass.cend(); ++it)
                prof.insert(it.key(), QStringLiteral("%1 us in %2").arg(it->first, 0, 'f', 1).arg(it->second));
            r.insert(QStringLiteral("execute_by_class"), prof);
        }
        root.insert(QFileInfo(file).fileName(), r);
        std::printf("%s\n%s\n", qPrintable(QFileInfo(file).fileName()), QJsonDocument(r).toJson(QJsonDocument::Compact).constData());
    }
    if (!json.isEmpty())
        writeJson(json, QJsonDocument(root));
    return 0;
}

} // namespace dumps
