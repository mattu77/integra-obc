// obcrender: command-line front end of the OBC Renderer (specs/render/).
//
//   obcrender render <scene.vdb|.via> -o out.png [--time T] [--size WxH] [--camera N]
//                    [--assets DIR|FILE]… [--store DIR] [--item NAME] [--engine v3|v4] [--wireframe]
//                    [--frame v3window|v4snapshot|v4half] [--ids ids.png] [--info]
//                    [--plugins off|animated|live] [--classic-shaders guess|off]
//                    [--ssao] [--ssao-culling C] [--ssr] [--bloom] [--glares] [--ca]
//       --store DIR: the assets also come from an OBC Database store directory (the folder with
//       meta.sqlite and blobs/), opened read-only: the current revision of every file. With it a
//       saved scene renders with the fonts and images it references, e.g. a text-effects case
//       against its private reference frame (specs/render/text-effects.md TE§12 item 4):
//         obcrender render te_sh_on.vdb --store ~/.local/share/obc-db --size 640x360 -o te_sh_on.png
//       renders a scene offscreen: with --time the animation is evaluated at stage
//       time T, without it the stored values are drawn (the scene as loaded). --frame renders in a
//       reference layout (v3window: 1475 × 846; v4half: 1920 × 1080 boxed to 960 × 540).
//       --plugins: function plugins off (the stored values), animated (they run where
//       their inputs differ from the scene as loaded) or live (default, PL§2.1: every frame,
//       except a plugin that measured a system-font text while its inputs are as loaded);
//       A V4 scene renders with its own settings (AO*MODE, GLOBALS*SSR and their parameters,
//       tone mapping, limits, environment; S§13); --ssao forces AO*MODE SSAO (optionally with
//       SSAO*CULLING C, R4P§1), --ssr forces GLOBALS*SSR on (R4P§2); --bloom, --glares, --ca
//       force GLOBALS*BLOOM, *LIGHT_GLARES, *CHROMATIC_ABERRATION on (R4P§3–5; the file has
//       the bloom switch and parameters and the aberration offsets, no glare or aberration
//       switch is known). With SSR the frame is drawn until its history settles.
//       --classic-shaders off draws the classic shader plugins of V3 scenes whose maths is
//       inferred as no-ops (SoftMask, FilterColorBalance and FilterBlur are measured and always drawn)
//       (specs/plugins/README.md).
//   obcrender diff <ours.png> <reference.png> [--kind v3window|v4snapshot|v4half]
//                  [--class flat|lit] [--ids ids.png] [--out diff.png]
//       applies the masks of specs/render/README.md §4 and prints the §6 metrics.
//   obcrender probes [--manifest FILE] [--scenes DIR] [--frames DIR] [--assets DIR]…
//                    [--out DIR] [--only NAME,…]
//       renders every frame of a probe manifest (default: specs/render/vectors) and
//       compares it with its reference; --out writes ours / reference / diff PNGs.
//   obcrender r2-probes [--vectors DIR] [--only EXPERIMENT|FRAME,…] [--all] [--out DIR]
//       replays the recipes of specs/render/v4/vectors through the native interpreter,
//       renders every shot and prints the R4X §3.1 gate per frame (the R2a families by
//       default, --all every experiment); exit status 3 when a gated frame fails.
//   obcrender plugin-probes [--manifest FILE | --refs DIR] [--only PROBE,…] [--frames]
//                           [--out DIR] [--verbose]
//       replays the plugin probe cases (default: specs/plugins/vectors/manifest.json; --refs:
//       the private set's cases.jsonl) and compares the read-backs; --frames also renders
//       the frames after their cases.
//   obcrender bench <scene.vdb|.via|DIR>… [--size WxH] [--frames N] [--warmup N] [--fps F]
//                   [--plugins off|animated|live] [--assets DIR]… [--readback] [--replicate N] [--ssao] [--ssr]
//                   [--bloom] [--glares] [--ca] [--item NAME] [--samples N] [--off ssao,ssr,bloom,glares,ca,fog]
//       renders each scene continuously offscreen (stage time advancing at F fps,
//       default 60; the plugin host persistent, one function pass per frame) and prints
//       frame-time statistics: evaluate (CPU: animation, plugins, draw list), record
//       (CPU: uniforms, uploads, commands), frame (evaluate + the GPU frame, which
//       waits for completion) and GPU time where the backend has timestamps.
//       --replicate N copies every root container N times in memory (a stress scene).
//   obcrender doc-thumbs <out dir> [<cell px>]
//       the geometry plugins with their defaults, one grid picture per category
//       (plugins-geometry-<category>.png) for the user manual (tools/manual/plugin-thumbs.sh).
//   obcrender ltc-fit -o FILE
//       fits the LTC table of area lights (src/render/Ltc.h) and writes it
//       (the shipped src/render/data/ltc_ggx.bin).
//   obcrender [--plugin-path DIR]… [--list-plugins] <command> …
//       --plugin-path replaces the plugin search path (repeatable; a DIR ending in .obcplugin is
//       one bundle); --list-plugins prints every module and class found (loaded or refused, why).
//   obcrender plugin-report <scene.vdb|.via|DIR>…
//       lists the plugins of each scene and counts the scenes whose plugins are all
//       implemented (or neutral) per mode: as saved, animated, live (census.md §3.2).
//
//   obcrender [--reflections ssr|raytraced] <command> …
//       the engine of the V4 reflections (GLOBALS*SSR): the screen-space trace (default) or
//       hardware ray tracing where the Vulkan device has it, else ssr (an OBC extension,
//       specs/render/v4/rt-reflections.md; OBC_REFLECTIONS overrides).
//
// Environment: OBC_RHI=vulkan|gl picks the QRhi backend (default: Vulkan, then OpenGL).
#include "DocThumbs.h"
#include "Dumps.h"
#include "StoreAssets.h"
#include "V4Probes.h"

#include "render/AssetLibrary.h"
#include "render/ImageDiff.h"
#include "render/LiveScene.h"
#include "render/Ltc.h"
#include "render/PluginProbes.h"
#include "render/PostPass.h"
#include "render/ProbeSet.h"
#include "render/ReflectionsEngine.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"

#include "codec/SceneData.h"

#include <QDir>
#include <QFile>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMap>
#include <QTextStream>

#include <QSet>

#include <cstdio>
#include <functional>
#include <numeric>

using namespace obc::render;

namespace {

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

QTextStream &err()
{
    static QTextStream s(stderr);
    return s;
}

int usage()
{
    err() << "usage: obcrender render|diff|probes|r2-probes|plugin-probes|plugin-report|bench … (see the comment at the top of tools/obcrender/main.cpp\n"
             "       or README.md, \"OBC Renderer\")\n";
    return 2;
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

QStringList optionValues(QStringList &args, const QString &name)
{
    QStringList values;
    for (;;) {
        const qsizetype i = args.indexOf(name);
        if (i < 0 || i + 1 >= args.size())
            return values;
        values << args[i + 1];
        args.remove(i, 2);
    }
}

bool optionFlag(QStringList &args, const QString &name)
{
    return args.removeAll(name) > 0;
}

std::optional<FrameKind> parseKind(const QString &s)
{
    if (s == QLatin1String("v3window"))
        return FrameKind::V3Window;
    if (s == QLatin1String("v4snapshot"))
        return FrameKind::V4Snapshot;
    if (s == QLatin1String("v4half"))
        return FrameKind::V4SnapshotHalf;
    return std::nullopt;
}

std::unique_ptr<OffscreenRenderer> makeRenderer()
{
    QString e;
    auto r = OffscreenRenderer::create(OffscreenRenderer::Backend::Auto, &e);
    if (!r)
        err() << "no QRhi backend: " << e << "\n";
    else
        err() << "QRhi backend: " << r->backendName() << " (" << r->deviceName() << ")"
              << (requestedReflections() == ReflectionsEngine::RayTraced
                          ? (r->rayTracingAvailable() ? ", ray-traced reflections" : ", ray-traced reflections not available: ssr")
                          : "")
              << "\n";
    return r;
}

int cmdRender(QStringList args)
{
    const QString output = optionValue(args, QStringLiteral("-o"));
    const QString timeText = optionValue(args, QStringLiteral("--time"));
    const double time = timeText.toDouble();
    const QString sizeText = optionValue(args, QStringLiteral("--size"));
    const int camera = optionValue(args, QStringLiteral("--camera"), QStringLiteral("0")).toInt();
    const QStringList assets = optionValues(args, QStringLiteral("--assets"));
    const QString store = optionValue(args, QStringLiteral("--store"));
    const QString item = optionValue(args, QStringLiteral("--item"));
    const QString engine = optionValue(args, QStringLiteral("--engine"));
    const QString frame = optionValue(args, QStringLiteral("--frame"));
    const QString idsPath = optionValue(args, QStringLiteral("--ids"));
    const bool wireframe = optionFlag(args, QStringLiteral("--wireframe"));
    const bool info = optionFlag(args, QStringLiteral("--info"));
    const QString pluginsText = optionValue(args, QStringLiteral("--plugins"), QStringLiteral("live"));
    const QString shadersText = optionValue(args, QStringLiteral("--classic-shaders"), QStringLiteral("guess"));
    // The scene's AO*MODE and GLOBALS*SSR come from the file (S§13.1); the
    // switches force them on (and SSAO*CULLING, README §2).
    const QString ssaoCulling = optionValue(args, QStringLiteral("--ssao-culling"));
    const bool ssao = optionFlag(args, QStringLiteral("--ssao")) || !ssaoCulling.isEmpty();
    const bool ssr = optionFlag(args, QStringLiteral("--ssr"));
    const bool bloom = optionFlag(args, QStringLiteral("--bloom"));
    const bool glares = optionFlag(args, QStringLiteral("--glares"));
    const bool ca = optionFlag(args, QStringLiteral("--ca"));
    const auto pluginMode = parsePluginMode(pluginsText);
    if (args.size() != 1 || output.isEmpty() || !pluginMode
        || (shadersText != QLatin1String("guess") && shadersText != QLatin1String("off")))
        return usage();

    AssetLibrary library;
    for (const QString &a : assets)
        library.addPath(a);
    if (!store.isEmpty()) {
        // The current blob of every file of an OBC Database store, read-only (StoreAssets.h).
        QString why;
        const QList<obc::storero::StoreFile> files = obc::storero::currentFiles(store, {}, &why);
        if (files.isEmpty()) {
            err() << "--store " << store << ": " << (why.isEmpty() ? QStringLiteral("no files") : why) << "\n";
            return 1;
        }
        for (const obc::storero::StoreFile &f : files)
            library.addPath(f.blobPath);
    }
    library.addPath(QFileInfo(args[0]).absolutePath()); // neighbours of the scene
    QString e;
    auto scene = AssetLibrary::loadScene(args[0], item, &library, &e);
    if (!scene) {
        err() << e << "\n";
        return 1;
    }
    EvalOptions eo;
    eo.animate = !timeText.isEmpty(); // without --time: the stored state (the scene as loaded)
    eo.time = time;
    eo.camera = camera;
    eo.forceWireframe = wireframe;
    eo.plugins = *pluginMode;
    eo.classicShaderGuess = shadersText == QLatin1String("guess");
    if (engine == QLatin1String("v3"))
        eo.engine = RenderEngine::V3;
    else if (engine == QLatin1String("v4"))
        eo.engine = RenderEngine::V4;
    if (ssao || ssr || bloom || glares || ca) {
        V4Settings v4 = v4SettingsFrom(scene->document->globals); // the file's, then the switches
        v4.ssao = v4.ssao || ssao;
        v4.ssr = v4.ssr || ssr;
        v4.bloom = v4.bloom || bloom;
        v4.glares = v4.glares || glares;
        v4.chromaticAberration = v4.chromaticAberration || ca;
        if (!ssaoCulling.isEmpty())
            v4.ssaoCulling = ssaoCulling.toDouble();
        eo.v4 = v4;
    }
    const EvaluatedScene evaluated = SceneEvaluator::evaluate(*scene->document, &library, eo);

    RenderOptions ro;
    std::optional<FrameKind> kind;
    if (!frame.isEmpty()) {
        kind = parseKind(frame);
        if (!kind)
            return usage();
        ro.size = renderSizeFor(*kind);
    }
    if (!sizeText.isEmpty()) {
        const QStringList wh = sizeText.split(u'x');
        if (wh.size() != 2)
            return usage();
        ro.size = QSize(wh[0].toInt(), wh[1].toInt());
    }
    ro.idPass = !idsPath.isEmpty();
    auto renderer = makeRenderer();
    if (!renderer)
        return 1;
    RenderResult r = renderer->render(evaluated, ro);
    for (int f = 1; f < SceneRenderer::SettleFrames && r.ok && ssrActive(evaluated); ++f)
        r = renderer->render(evaluated, ro); // SSR reads the previous frame (R4P§2)
    if (!r.ok) {
        err() << "render failed: " << r.error << "\n";
        return 1;
    }
    const QImage image = kind ? toReferenceLayout(r.image, *kind) : r.image;
    if (!image.save(output)) {
        err() << output << ": cannot write\n";
        return 1;
    }
    if (ro.idPass)
        r.ids.save(idsPath);
    if (info) {
        out() << "scene " << scene->name() << ", " << (evaluated.engine == RenderEngine::V4 ? "V4" : "V3") << ", "
              << evaluated.items.size() << " draw items (" << evaluated.opaqueCount << " opaque), time " << time
              << ", plugins " << pluginModeName(*pluginMode) << "\n";
        for (const DrawItem &i : evaluated.items)
            out() << "  " << i.path << ": " << i.mesh->vertexCount() << " vertices, " << i.mesh->primitiveCount()
                  << " primitives, alpha " << i.alpha << (i.texture ? ", textured" : "") << (i.transparent ? ", transparent" : "")
                  << "\n";
    }
    for (const QString &w : evaluated.warnings)
        err() << "warning: " << w << "\n";
    for (const QString &a : evaluated.approximations)
        err() << "approximate: " << a << "\n";
    for (const QString &a : library.errors())
        err() << "assets: " << a << "\n";
    return 0;
}

int cmdDiff(QStringList args)
{
    const QString kindText = optionValue(args, QStringLiteral("--kind"));
    const QString cls = optionValue(args, QStringLiteral("--class"), QStringLiteral("lit"));
    const QString idsPath = optionValue(args, QStringLiteral("--ids"));
    const QString diffPath = optionValue(args, QStringLiteral("--out"));
    if (args.size() != 2)
        return usage();
    const QImage ours(args[0]), ref(args[1]);
    if (ours.isNull() || ref.isNull()) {
        err() << "cannot read the images\n";
        return 1;
    }
    DiffOptions o;
    o.kind = kindText.isEmpty() ? frameKindForSize(ref.size()) : parseKind(kindText).value_or(FrameKind::V4Snapshot);
    o.content = cls == QLatin1String("flat") ? ContentClass::Flat : ContentClass::LitOrTextured;
    if (!idsPath.isEmpty())
        o.ids = QImage(idsPath);
    if (ours.size() != ref.size()) {
        err() << "size mismatch: " << ours.width() << "x" << ours.height() << " vs " << ref.width() << "x" << ref.height() << "\n";
        return 1;
    }
    const DiffMetrics m = compareFrames(ours, ref, o);
    out() << m.summary() << "\n";
    if (!diffPath.isEmpty())
        m.diff.save(diffPath);
    return m.pass ? 0 : 3;
}

int cmdProbes(QStringList args)
{
    const QString vectors = QStringLiteral(OBC_SPECS_DIR "/render/vectors");
    const QString manifest = optionValue(args, QStringLiteral("--manifest"), vectors + QStringLiteral("/manifest-probes.json"));
    const QString base = QFileInfo(manifest).absolutePath();
    const QString scenes = optionValue(args, QStringLiteral("--scenes"), base + QStringLiteral("/scenes"));
    const QString frames = optionValue(args, QStringLiteral("--frames"), base + QStringLiteral("/frames"));
    QStringList assets = optionValues(args, QStringLiteral("--assets"));
    const QString outDir = optionValue(args, QStringLiteral("--out"));
    const QStringList only = optionValue(args, QStringLiteral("--only")).split(u',', Qt::SkipEmptyParts);
    if (!args.isEmpty())
        return usage();
    if (assets.isEmpty())
        assets << vectors + QStringLiteral("/images") << scenes;
    QString e;
    const QList<ProbeFrame> probes = loadProbeManifest(manifest, scenes, frames, &e);
    if (probes.isEmpty()) {
        err() << e << "\n";
        return 1;
    }
    AssetLibrary library;
    for (const QString &a : assets)
        library.addPath(a);
    auto renderer = makeRenderer();
    if (!renderer)
        return 1;
    if (!outDir.isEmpty())
        QDir().mkpath(outDir);
    QMap<QString, std::pair<int, int>> byArea; // area → (pass, total)
    int failures = 0;
    out() << QStringLiteral("%1 %2 %3 %4 %5 %6 %7  %8\n")
                 .arg(QStringLiteral("frame"), -28)
                 .arg(QStringLiteral("area"), -18)
                 .arg(QStringLiteral("class"), -5)
                 .arg(QStringLiteral("MAE"), 6)
                 .arg(QStringLiteral("≤3 %"), 7)
                 .arg(QStringLiteral("≤8 %"), 7)
                 .arg(QStringLiteral("max"), 4)
                 .arg(QStringLiteral("result"));
    for (const ProbeFrame &p : probes) {
        if (!only.isEmpty() && !only.contains(p.probe) && !only.contains(p.frameName))
            continue;
        const ProbeOutcome o = runProbe(*renderer, library, p);
        auto &area = byArea[p.area];
        ++area.second;
        if (!o.rendered) {
            ++failures;
            out() << QStringLiteral("%1 %2 error: %3\n").arg(p.frameName, -28).arg(p.area, -18).arg(o.error);
            continue;
        }
        const DiffMetrics &m = o.metrics;
        if (m.pass)
            ++area.first;
        else
            ++failures;
        out() << QStringLiteral("%1 %2 %3 %4 %5 %6 %7  %8%9\n")
                     .arg(p.frameName, -28)
                     .arg(p.area, -18)
                     .arg(o.content == ContentClass::Flat ? QStringLiteral("flat") : QStringLiteral("lit"), -5)
                     .arg(m.meanAbs, 6, 'f', 2)
                     .arg(100 * m.within3, 7, 'f', 2)
                     .arg(100 * m.within8, 7, 'f', 2)
                     .arg(m.maxDiff, 4)
                     .arg(m.pass ? QStringLiteral("pass") : QStringLiteral("FAIL"))
                     .arg(o.approximations.isEmpty() ? QString() : QStringLiteral("  (approximate: ") + o.approximations.join(QStringLiteral("; ")) + u')');
        for (const QString &w : o.warnings)
            out() << "    warning: " << w << "\n";
        if (!outDir.isEmpty()) {
            o.ours.save(QDir(outDir).filePath(p.frameName + QStringLiteral("_ours.png")));
            o.reference.save(QDir(outDir).filePath(p.frameName + QStringLiteral("_ref.png")));
            m.diff.save(QDir(outDir).filePath(p.frameName + QStringLiteral("_diff.png")));
        }
        out().flush();
    }
    out() << "\nby area:\n";
    for (auto it = byArea.cbegin(); it != byArea.cend(); ++it)
        out() << QStringLiteral("  %1 %2 / %3\n").arg(it.key(), -20).arg(it.value().first).arg(it.value().second);
    return failures ? 3 : 0;
}

int cmdR2Probes(QStringList args)
{
    const QString vectors = optionValue(args, QStringLiteral("--vectors"), QStringLiteral(OBC_SPECS_DIR "/render/v4/vectors"));
    const QStringList only = optionValue(args, QStringLiteral("--only")).split(u',', Qt::SkipEmptyParts);
    const bool all = optionFlag(args, QStringLiteral("--all"));
    const QString outDir = optionValue(args, QStringLiteral("--out"));
    if (!args.isEmpty())
        return usage();
    QString e;
    const QList<obc::v4probes::Shot> shots = obc::v4probes::loadShots(vectors, {}, &e);
    if (shots.isEmpty()) {
        err() << e << "\n";
        return 1;
    }
    auto renderer = makeRenderer();
    if (!renderer)
        return 1;
    if (!outDir.isEmpty())
        QDir().mkpath(outDir);
    auto wanted = [&](const obc::v4probes::Shot &s) {
        if (!only.isEmpty())
            return only.contains(s.experiment) || only.contains(s.frameName);
        return all || obc::v4probes::inR2aGate(s.frameName);
    };
    QStringList experiments;
    for (const obc::v4probes::Shot &s : shots)
        if (wanted(s) && !experiments.contains(s.experiment))
            experiments << s.experiment;
    obc::v4probes::Replay replay(vectors, *renderer);
    int failures = 0, gated = 0, passed = 0;
    QMap<QString, std::pair<int, int>> byExperiment;
    out() << QStringLiteral("%1 %2 %3 %4 %5  %6\n").arg(QStringLiteral("frame"), -28).arg(QStringLiteral("MAE"), 6).arg(QStringLiteral("≤3 %"), 7)
                 .arg(QStringLiteral("max"), 4).arg(QStringLiteral("px"), 7).arg(QStringLiteral("result"));
    for (const QString &x : experiments) {
        const QList<obc::v4probes::ShotResult> results = replay.run(x, {}, &e);
        if (results.isEmpty()) {
            err() << x << ": " << e << "\n";
            ++failures;
            continue;
        }
        for (const obc::v4probes::ShotResult &r : results) {
            if (!wanted(r.shot))
                continue;
            const bool gate = obc::v4probes::inR2aGate(r.shot.frameName);
            auto &c = byExperiment[x];
            if (!r.rendered) {
                ++failures;
                out() << QStringLiteral("%1 error: %2\n").arg(r.shot.frameName, -28).arg(r.error);
                continue;
            }
            const DiffMetrics &m = r.metrics;
            if (gate) {
                ++gated;
                ++c.second;
                if (m.pass) {
                    ++passed;
                    ++c.first;
                } else
                    ++failures;
            }
            out() << QStringLiteral("%1 %2 %3 %4 %5  %6%7%8\n")
                         .arg(r.shot.frameName, -28)
                         .arg(m.meanAbs, 6, 'f', 2)
                         .arg(100 * m.within3, 7, 'f', 2)
                         .arg(m.maxDiff, 4)
                         .arg(m.pixels, 7)
                         .arg(m.pass ? QStringLiteral("pass") : QStringLiteral("FAIL"))
                         .arg(gate ? QString() : QStringLiteral(" (not gated in R2a)"))
                         .arg(r.approximations.isEmpty() ? QString() : QStringLiteral("  (approximate: ") + r.approximations.join(QStringLiteral("; ")) + u')');
            for (const QString &w : r.warnings)
                out() << "    warning: " << w << "\n";
            if (!outDir.isEmpty()) {
                r.ours.save(QDir(outDir).filePath(r.shot.frameName + QStringLiteral("_ours.png")));
                r.reference.save(QDir(outDir).filePath(r.shot.frameName + QStringLiteral("_ref.png")));
                m.diff.save(QDir(outDir).filePath(r.shot.frameName + QStringLiteral("_diff.png")));
            }
            out().flush();
        }
    }
    out() << "\nby experiment (gated frames):\n";
    for (auto it = byExperiment.cbegin(); it != byExperiment.cend(); ++it)
        out() << QStringLiteral("  %1 %2 / %3\n").arg(it.key(), -16).arg(it.value().first).arg(it.value().second);
    out() << QStringLiteral("R2a gate: %1 / %2 frames pass\n").arg(passed).arg(gated);
    return failures ? 3 : 0;
}

int cmdPluginProbes(QStringList args)
{
    const QString manifest = optionValue(args, QStringLiteral("--manifest"), QStringLiteral(OBC_SPECS_DIR "/plugins/vectors/manifest.json"));
    const QString refs = optionValue(args, QStringLiteral("--refs"));
    const QStringList only = optionValue(args, QStringLiteral("--only")).split(u',', Qt::SkipEmptyParts);
    const QString outDir = optionValue(args, QStringLiteral("--out"));
    const bool frames = optionFlag(args, QStringLiteral("--frames"));
    const bool verbose = optionFlag(args, QStringLiteral("--verbose"));
    if (!args.isEmpty())
        return usage();
    QString e;
    const QList<PluginProbeSet> sets = refs.isEmpty() ? loadPluginProbes(manifest, &e) : loadPluginProbeRefs(refs, &e);
    if (sets.isEmpty()) {
        err() << e << "\n";
        return 1;
    }
    std::unique_ptr<OffscreenRenderer> renderer;
    if (frames && !(renderer = makeRenderer()))
        return 1;
    if (!outDir.isEmpty())
        QDir().mkpath(outDir);
    int checks = 0, failed = 0, framesPass = 0, framesTotal = 0;
    for (const PluginProbeSet &set : sets) {
        if (!only.isEmpty() && !only.contains(set.probe))
            continue;
        AssetLibrary assets;
        PluginProbeRunner runner(set, &assets);
        if (!runner.load(&e)) {
            out() << set.probe << ": " << e << "\n";
            ++failed;
            continue;
        }
        int setChecks = 0, setFailed = 0;
        for (const PluginProbeCase &c : set.cases) {
            const ProbeCaseOutcome o = runner.run(c);
            setChecks += int(o.checks.size());
            setFailed += o.failures();
            for (const QString &err : o.errors)
                out() << "  " << c.name << ": " << err << "\n";
            for (const ProbeCheck &ch : o.checks)
                if (!ch.pass || verbose)
                    out() << QStringLiteral("  %1 %2.%3: want %4, got %5%6\n")
                                 .arg(c.name, ch.label, ch.key, ch.expected, ch.actual, ch.pass ? QString() : QStringLiteral("  FAIL"));
        }
        out() << QStringLiteral("%1 %2 %3 checks, %4 failed\n").arg(set.probe, -12).arg(set.plugin, -18).arg(setChecks).arg(setFailed);
        checks += setChecks;
        failed += setFailed;
        if (!frames)
            continue;
        for (const PluginProbeFrame &f : set.frames) {
            PluginProbeRunner fr(set, &assets);
            if (!fr.load(&e))
                continue;
            const PluginFrameOutcome o = runPluginFrame(*renderer, fr, f);
            ++framesTotal;
            if (!o.rendered) {
                out() << "  frame " << o.frame << ": " << o.error << "\n";
                continue;
            }
            framesPass += o.metrics.pass ? 1 : 0;
            out() << QStringLiteral("  frame %1 %2 %3%4\n")
                         .arg(o.frame, -22)
                         .arg(o.content == ContentClass::Flat ? QStringLiteral("flat") : QStringLiteral("lit"))
                         .arg(o.metrics.summary())
                         .arg(o.approximations.isEmpty() ? QString() : QStringLiteral(" (approximate: ") + o.approximations.join(QStringLiteral("; ")) + u')');
            if (!outDir.isEmpty()) {
                o.ours.save(QDir(outDir).filePath(o.frame + QStringLiteral("_ours.png")));
                o.reference.save(QDir(outDir).filePath(o.frame + QStringLiteral("_ref.png")));
                o.metrics.diff.save(QDir(outDir).filePath(o.frame + QStringLiteral("_diff.png")));
            }
        }
        out().flush();
    }
    out() << QStringLiteral("\n%1 checks, %2 failed").arg(checks).arg(failed);
    if (frames)
        out() << QStringLiteral("; frames %1 / %2 pass").arg(framesPass).arg(framesTotal);
    out() << "\n";
    return failed || framesPass != framesTotal ? 3 : 0;
}

// Frame-time statistics of a continuous offscreen render (the real-time budget:
// 1920 × 1080 at 60 fps, 16.7 ms per frame).
int cmdBench(QStringList args)
{
    const QString sizeText = optionValue(args, QStringLiteral("--size"), QStringLiteral("1920x1080"));
    const int frames = optionValue(args, QStringLiteral("--frames"), QStringLiteral("600")).toInt();
    const int warmup = optionValue(args, QStringLiteral("--warmup"), QStringLiteral("30")).toInt();
    const double fps = optionValue(args, QStringLiteral("--fps"), QStringLiteral("60")).toDouble();
    const auto mode = parsePluginMode(optionValue(args, QStringLiteral("--plugins"), QStringLiteral("live")));
    const QStringList assetPaths = optionValues(args, QStringLiteral("--assets"));
    const bool readback = optionFlag(args, QStringLiteral("--readback"));
    const int replicate = optionValue(args, QStringLiteral("--replicate"), QStringLiteral("0")).toInt();
    const bool ssao = optionFlag(args, QStringLiteral("--ssao")); // AO*MODE SSAO on V4 scenes (as render)
    const bool ssr = optionFlag(args, QStringLiteral("--ssr"));   // GLOBALS*SSR on V4 scenes (as render)
    const bool bloom = optionFlag(args, QStringLiteral("--bloom")); // R4P§3–5 switches on V4 scenes (as render)
    const bool glares = optionFlag(args, QStringLiteral("--glares"));
    const bool ca = optionFlag(args, QStringLiteral("--ca"));
    const QString item = optionValue(args, QStringLiteral("--item"));
    const int samples = optionValue(args, QStringLiteral("--samples"), QStringLiteral("-1")).toInt();
    // --off ssao,ssr,bloom,glares,ca,fog: switch V4 effects of the scene off (which one costs the time)
    const QStringList off = optionValue(args, QStringLiteral("--off")).split(u',', Qt::SkipEmptyParts);
    const QStringList wh = sizeText.split(u'x');
    if (args.isEmpty() || !mode || wh.size() != 2 || frames < 1 || fps <= 0)
        return usage();
    QStringList files;
    for (const QString &a : args) {
        if (QFileInfo(a).isDir()) {
            QDirIterator it(a, {QStringLiteral("*.vdb"), QStringLiteral("*.via")}, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext())
                files << it.next();
        } else {
            files << a;
        }
    }
    files.sort();
    auto renderer = makeRenderer();
    if (!renderer)
        return 1;
    auto stats = [](QList<double> v) {
        std::sort(v.begin(), v.end());
        double sum = 0;
        for (double x : v)
            sum += x;
        auto pct = [&](double q) { return v[std::min<qsizetype>(v.size() - 1, qsizetype(std::ceil(q * v.size())) - 1)]; };
        return QStringLiteral("mean %1  p95 %2  p99 %3  max %4")
            .arg(sum / v.size(), 6, 'f', 2)
            .arg(pct(0.95), 6, 'f', 2)
            .arg(pct(0.99), 6, 'f', 2)
            .arg(v.last(), 6, 'f', 2);
    };
    out() << QStringLiteral("%1 frames at %2, plugins %3, %4 fps stage time%5 (ms)\n")
                 .arg(frames)
                 .arg(sizeText)
                 .arg(pluginModeName(*mode))
                 .arg(fps)
                 .arg(readback ? QStringLiteral(", with read-back") : QString());
    for (const QString &f : files) {
        AssetLibrary library;
        for (const QString &a : assetPaths)
            library.addPath(a);
        library.addPath(QFileInfo(f).absolutePath());
        QString e;
        auto scene = AssetLibrary::loadScene(f, item, &library, &e);
        if (!scene) {
            err() << e << "\n";
            continue;
        }
        if (replicate > 0) {
            QStringList roots;
            for (const auto &c : scene->document->containers)
                roots << c.nameText();
            for (const QString &r : roots)
                for (int k = 0; k < replicate; ++k)
                    scene->document->duplicateContainer(r, r + QStringLiteral("_copy%1").arg(k));
        }
        QElapsedTimer t;
        t.start();
        LiveOptions lo;
        lo.mode = *mode;
        LiveScene live(*scene->document, &library, lo);
        live.prepareFrame(true, 0); // the first frame settles like a still frame
        const double loadMs = t.nsecsElapsed() / 1e6;
        RenderOptions ro;
        ro.size = QSize(wh[0].toInt(), wh[1].toInt());
        ro.readback = readback;
        ro.samples = samples;
        QList<double> eval, record, frame, gpu;
        int items = 0, vertices = 0;
        for (int i = -warmup; i < frames; ++i) {
            const double time = std::max(0, i) / fps;
            t.restart();
            live.applyAnimation(time);
            live.runFunctionPass(); // one pass per field, as the engine (PL§3.3)
            EvalOptions eo;
            eo.animate = true;
            eo.time = time;
            if (ssao || ssr || bloom || glares || ca || !off.isEmpty()) {
                V4Settings v4 = v4SettingsFrom(scene->document->globals);
                v4.ssao = (v4.ssao || ssao) && !off.contains(QStringLiteral("ssao"));
                v4.ssr = (v4.ssr || ssr) && !off.contains(QStringLiteral("ssr"));
                v4.bloom = (v4.bloom || bloom) && !off.contains(QStringLiteral("bloom"));
                v4.glares = (v4.glares || glares) && !off.contains(QStringLiteral("glares"));
                v4.chromaticAberration = (v4.chromaticAberration || ca) && !off.contains(QStringLiteral("ca"));
                v4.fog = v4.fog && !off.contains(QStringLiteral("fog"));
                eo.v4 = v4;
            }
            if (i == -warmup && eo.v4) {
                const V4Settings &v = *eo.v4;
                out() << QStringLiteral("  effects: ssao %1 ssr %2 bloom %3 glares %4 ca %5 fog %6\n")
                             .arg(v.ssao).arg(v.ssr).arg(v.bloom).arg(v.glares).arg(v.chromaticAberration).arg(v.fog);
            }
            const EvaluatedScene ev = SceneEvaluator::evaluate(live, eo);
            const double evalMs = t.nsecsElapsed() / 1e6;
            const RenderResult r = renderer->render(ev, ro);
            if (!r.ok) {
                err() << f << ": " << r.error << "\n";
                break;
            }
            if (i < 0)
                continue;
            items = int(ev.items.size());
            vertices = 0;
            for (const DrawItem &d : ev.items)
                vertices += d.mesh->vertexCount();
            eval << evalMs;
            record << r.cpuMs;
            frame << evalMs + r.frameMs;
            gpu << r.gpuMs;
        }
        if (frame.isEmpty())
            continue;
        out() << QStringLiteral("%1  %2 items, %3 vertices, load %4 ms\n").arg(QFileInfo(f).fileName()).arg(items).arg(vertices).arg(loadMs, 0, 'f', 1);
        out() << "  evaluate  " << stats(eval) << "\n";
        out() << "  record    " << stats(record) << "\n";
        out() << "  frame     " << stats(frame) << QStringLiteral("  (%1 fps mean)").arg(1000.0 * frame.size() / std::accumulate(frame.cbegin(), frame.cend(), 0.0), 0, 'f', 0) << "\n";
        if (std::any_of(gpu.cbegin(), gpu.cend(), [](double g) { return g > 0; }))
            out() << "  gpu       " << stats(gpu) << "\n";
        out().flush();
    }
    return 0;
}

// The LTC table of area lights (R4L§5.1): fitted on all cores, written as shipped.
int cmdLtcFit(QStringList args)
{
    const QString output = optionValue(args, QStringLiteral("-o"));
    if (output.isEmpty())
        return usage();
    const std::vector<obc::render::LtcCell> table = obc::render::fitLtcTable();
    QFile f(output);
    if (!f.open(QIODevice::WriteOnly) || f.write(obc::render::serializeLtcTable(table)) < 0) {
        err() << "cannot write " << output << "\n";
        return 1;
    }
    out() << "wrote " << table.size() << " cells to " << output << "\n";
    return 0;
}

// Plugins of a scene by role; whether the scene is plugin-free per mode (census.md §3.2).
int cmdPluginReport(QStringList args)
{
    QStringList files;
    for (const QString &a : args) {
        if (QFileInfo(a).isDir()) {
            QDirIterator it(a, {QStringLiteral("*.vdb"), QStringLiteral("*.via")}, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext())
                files << it.next();
        } else {
            files << a;
        }
    }
    if (files.isEmpty())
        return usage();
    files.sort();
    int scenes = 0, freeSaved = 0, freeAnimated = 0, freeLive = 0;
    QMap<QString, int> missing; // unimplemented blocking plugin → scenes
    for (const QString &f : files) {
        QString e;
        auto scene = AssetLibrary::loadScene(f, {}, nullptr, &e);
        if (!scene)
            continue;
        ++scenes;
        obc::pluginhost::PluginHost &host = pluginHost();
        auto known = [&host](uint32_t kind, const QString &n) { return host.findClass(kind, n) != nullptr; };
        QSet<QString> blockSaved, blockAnimated, blockLive;
        auto blockAll = [&](const QString &n) {
            blockSaved << n;
            blockAnimated << n;
            blockLive << n;
        };
        std::function<void(const obc::codec::SceneContainer &)> walk = [&](const obc::codec::SceneContainer &c) {
            if (c.geometry && c.geometry->plugin) {
                const QString n = obc::codec::fieldText(c.geometry->plugin->name);
                if (!isKnownPlugin(n))
                    blockAll(n);
            }
            if (c.shader) {
                const QString n = obc::codec::fieldText(c.shader->name);
                if (!known(OBC_KIND_SHADER, n))
                    blockAll(n);
            }
            for (const obc::codec::ScenePlugin &p : c.functions) {
                const QString n = obc::codec::fieldText(p.name);
                if (known(OBC_KIND_CONTAINER_FUNCTION, n))
                    continue;
                switch (classifyUnimplemented(n)) {
                case UnimplementedClass::Neutral:
                    break;
                case UnimplementedClass::RenderEffect:
                case UnimplementedClass::PostEffect:
                    blockAll(n);
                    break;
                case UnimplementedClass::Layout:
                    blockLive << n;
                    if (!p.channels.isEmpty())
                        blockAnimated << n;
                    break;
                }
            }
            for (const auto &k : c.children)
                walk(k);
        };
        for (const auto &c : scene->document->containers)
            walk(c);
        for (const obc::codec::ScenePlugin &p : scene->document->scenePlugins) {
            const QString n = obc::codec::fieldText(p.name);
            if (!known(OBC_KIND_SCENE_FUNCTION, n) && classifyUnimplemented(n) != UnimplementedClass::Neutral)
                blockAll(n);
        }
        freeSaved += blockSaved.isEmpty() ? 1 : 0;
        freeAnimated += blockAnimated.isEmpty() ? 1 : 0;
        freeLive += blockLive.isEmpty() ? 1 : 0;
        for (const QString &n : blockLive)
            ++missing[n];
        QStringList b = blockLive.values();
        b.sort();
        out() << QFileInfo(f).fileName() << ": " << (b.isEmpty() ? QStringLiteral("plugin-free") : QStringLiteral("blocked by ") + b.join(QStringLiteral(", ")))
              << "\n";
    }
    out() << QStringLiteral("\n%1 scenes; plugin-free as saved %2, animated %3, live %4\n").arg(scenes).arg(freeSaved).arg(freeAnimated).arg(freeLive);
    for (auto it = missing.cbegin(); it != missing.cend(); ++it)
        out() << QStringLiteral("  %1 %2 scenes\n").arg(it.key(), -20).arg(it.value());
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    // Rendering is offscreen; without a display use the offscreen platform (OpenGL).
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") && qEnvironmentVariableIsEmpty("DISPLAY")
        && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    // Plugin modules (SK§3.1): --plugin-path DIR… replaces the search path (user, install and
    // development directories; OBC_PLUGIN_PATH); --list-plugins prints the registry and exits.
    const QStringList pluginPath = optionValues(args, QStringLiteral("--plugin-path"));
    if (!pluginPath.isEmpty())
        obc::pluginhost::PluginHost::instance().setSearchPath(pluginPath);
    if (const QString reflections = optionValue(args, QStringLiteral("--reflections")); !reflections.isEmpty()) {
        ReflectionsEngine engine;
        if (!parseReflectionsEngine(reflections, &engine)) {
            err() << "--reflections: ssr or raytraced\n";
            return 2;
        }
        setRequestedReflections(engine);
    }
    if (optionFlag(args, QStringLiteral("--list-plugins"))) {
        for (const QString &line : pluginHost().report())
            out() << line << "\n";
        return 0;
    }
    if (args.isEmpty())
        return usage();
    const QString cmd = args.takeFirst();
    if (cmd == QLatin1String("render"))
        return cmdRender(args);
    if (cmd == QLatin1String("diff"))
        return cmdDiff(args);
    if (cmd == QLatin1String("probes"))
        return cmdProbes(args);
    if (cmd == QLatin1String("r2-probes"))
        return cmdR2Probes(args);
    if (cmd == QLatin1String("plugin-probes"))
        return cmdPluginProbes(args);
    if (cmd == QLatin1String("plugin-report"))
        return cmdPluginReport(args);
    if (cmd == QLatin1String("bench"))
        return cmdBench(args);
    if (cmd == QLatin1String("ltc-fit"))
        return cmdLtcFit(args);
    if (cmd == QLatin1String("mesh-dump"))
        return dumps::meshDump(args);
    if (cmd == QLatin1String("state-dump"))
        return dumps::stateDump(args);
    if (cmd == QLatin1String("frames-dump"))
        return dumps::framesDump(args);
    if (cmd == QLatin1String("numeric-dump"))
        return dumps::numericDump(args);
    if (cmd == QLatin1String("pass-bench"))
        return dumps::passBench(args);
    if (cmd == QLatin1String("doc-thumbs") && !args.isEmpty())
        return obc::doc::geometryThumbs(args.first(), args.size() > 1 ? args[1].toInt() : 150);
    return usage();
}
