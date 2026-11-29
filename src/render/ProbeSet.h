// Probe manifests of specs/render/vectors (manifest-probes.json) and of the
// private reference set (manifest-all.json, private/manifest.jsonl): render
// every frame with the OBC Renderer and compare it with the reference
// (README §6.2). Used by tst_render_probes and `obcrender probes`.
#pragma once

#include "ImageDiff.h"
#include "SceneEvaluator.h"

#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>

namespace obc::render {

class AssetLibrary;
class OffscreenRenderer;

struct ProbeFrame {
    QString probe;       // manifest entry name
    QString description;
    QString scenePath;   // absolute
    QString framePath;   // absolute reference image
    QString frameName;   // file name without extension
    bool animate = true; // false: the scene as loaded (private user scenes)
    double time = 0;     // stage time ("director A1 time" of the frame state)
    int camera = 0;      // 1-based, 0 = default + 1
    bool wireframe = false; // "expert wireframe" probes (the scene's Expert DRAW_MODE, read from the file since PRX§2)
    QString area;        // camera, scene graph, geometry, materials/lighting, textures, animation, text, V4, user scene
};

// Entries of a manifest: `manifest-probes.json` / `manifest-all.json` (JSON
// array, scenes relative to the manifest or in `sceneDir`) or the private
// `manifest.jsonl` (one entry per line, scenes in `sceneDir`).
QList<ProbeFrame> loadProbeManifest(const QString &path, const QString &sceneDir, const QString &frameDir,
                                    QString *error = nullptr);

struct ProbeOutcome {
    ProbeFrame frame;
    bool rendered = false;
    QString error;
    ContentClass content = ContentClass::LitOrTextured;
    DiffMetrics metrics;
    QStringList approximations;
    QStringList warnings;
    QImage ours;      // in the reference layout
    QImage reference;
};

ProbeOutcome runProbe(OffscreenRenderer &renderer, AssetLibrary &assets, const ProbeFrame &frame);
// Flat unlit content (white or unlit materials, no textures, no vertex alpha, no wireframe).
ContentClass contentClassOf(const EvaluatedScene &scene);

} // namespace obc::render
