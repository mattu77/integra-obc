// The plugin probe sets of specs/plugins/vectors (manifest.json with
// numeric/<plugin>.json) and of the private reference set (cases.jsonl):
// replay the cases of a probe set on the plugin host and compare the
// read-backs with the tolerances of specs/plugins/README.md §4, or render the
// state after a case and compare it with its frame. Used by tst_render_plugins,
// tst_render_plugin_frames and `obcrender plugin-probes`.
#pragma once

#include "ImageDiff.h"
#include "LiveScene.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <memory>

namespace obc::render {

class AssetLibrary;
class OffscreenRenderer;
struct LoadedScene;

struct PluginProbeCase {
    QString name;
    QStringList sets;        // "{label}*<property> SET <value>" in order
    QJsonObject reads;       // label → {key: value}
    QList<std::pair<double, QJsonObject>> samples; // stage time → {"label.KEY": value}
};

struct PluginProbeFrame {
    QString file;      // absolute
    QString afterCase;
    double time = 0;   // stage time of a frame after a samples case ("…_t05" = 0.5 s)
};

struct PluginProbeSet {
    QString probe, plugin, description;
    bool v3 = false;
    QString scenePath; // absolute
    QString savedAfter;
    QHash<QString, QString> handles; // label → engine handle (the container is named by its label)
    QList<PluginProbeCase> cases;
    QList<PluginProbeFrame> frames;
};

// specs/plugins/vectors/manifest.json (numeric files and scenes relative to it).
QList<PluginProbeSet> loadPluginProbes(const QString &manifestPath, QString *error = nullptr);
// The private reference set: <dir>/cases.jsonl, scenes in <dir>/scenes, frames in <dir>/frames.
QList<PluginProbeSet> loadPluginProbeRefs(const QString &dir, QString *error = nullptr);

struct ProbeCheck {
    QString label, key;
    QString expected, actual;
    double error = 0;
    bool pass = false;
};

struct ProbeCaseOutcome {
    QString name;
    QList<ProbeCheck> checks;
    QStringList errors; // SETs that could not be applied
    int failures() const;
};

// Replays the cases of one probe set on the plugin host (PluginMode::Live).
// The saved scene holds the state after the last case; the state before the
// first case is rebuilt from the read-backs of the cases before a property's
// first SET, plugin parameter defaults and, for a container whose geometry a
// case replaces, a Rectangle of its first bounding box (the probe scenes start
// from Rectangles, PL§5). A container first named after a case without SETs
// was created by the probe at that case (af_x2 kid, ms kid): it is hidden
// until then.
class PluginProbeRunner
{
public:
    explicit PluginProbeRunner(const PluginProbeSet &set, AssetLibrary *assets = nullptr);
    ~PluginProbeRunner();

    bool load(QString *error = nullptr);
    ProbeCaseOutcome run(const PluginProbeCase &c);
    // Runs the cases up to and including `name`.
    QList<ProbeCaseOutcome> runUntil(const QString &name);

    LiveScene *scene() const { return m_live.get(); }
    LiveNode *node(const QString &label) const;
    // The state for a frame: after its case; a samples case at the frame's time.
    void prepareFrame(const PluginProbeFrame &frame);

private:
    void resetToInitialState();
    bool apply(const QString &set, QString *error);
    void compare(const QString &label, const QString &key, const QJsonValue &expected, ProbeCaseOutcome &out);

    PluginProbeSet m_set;
    QHash<QString, QString> m_appears; // label → the case at which the probe created the container
    AssetLibrary *m_assets;
    std::unique_ptr<LoadedScene> m_loaded;
    std::unique_ptr<LiveScene> m_live;
    int m_next = 0; // the next case to run
};

struct PluginFrameOutcome {
    QString frame;
    bool rendered = false;
    QString error;
    DiffMetrics metrics;
    ContentClass content = ContentClass::Flat;
    QStringList approximations;
    QImage ours, reference;
};

// Renders the state after a frame's case and compares it with the reference
// frame (V4 snapshots; the masks of render/README.md §4).
PluginFrameOutcome runPluginFrame(OffscreenRenderer &renderer, PluginProbeRunner &runner, const PluginProbeFrame &frame);

} // namespace obc::render
