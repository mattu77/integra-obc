// The synthetic benchmark scenes of specs/native/performance.md NF§5.1
// (NB-2 V4 "studio", NB-3 classic V3), generated through the native
// backend's own command language from the NP§4 templates and saved with
// SAVE_AS into an in-memory hub; the closure is written as `.vdb` blobs.
#pragma once

#include <QString>
#include <QStringList>

namespace obc::native {

struct BenchSceneOptions {
    QString kind = QStringLiteral("nb2"); // "nb2", "nb3", "ns1", "nbp" or "nbp3" (plugins at scale, SKT A12)
    quint32 seed = 1;
    // Fraction of the NF§5.1 counts (1.0 = the specified scene; smaller for quick runs).
    double scale = 1.0;
    // Large images at full size (64 × 2048² for NB-2); off uses 512² for them.
    bool fullSizeImages = true;
};

struct BenchSceneResult {
    bool ok = false;
    QString error;
    QString sceneFile;    // <out>/<kind>.vdb (the scene)
    QStringList files;    // every blob of the closure (scene first)
    int commands = 0;     // commands sent to the interpreter
    int containers = 0;
    double seconds = 0;
};

BenchSceneResult generateBenchScene(const BenchSceneOptions &options, const QString &outDir);

} // namespace obc::native
