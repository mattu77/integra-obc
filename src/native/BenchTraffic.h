// The editor traffic of the benchmark phases P3 and P4 (specs/native/
// performance.md NF§5.2), replayed through a CommandBackend on the GUI thread
// at the editor's real rates: slider and colour-preview SETs inside undo
// brackets, the property, Stage, History, dirty-flag and STATUS polls, a gizmo
// drag, and (P4) edit storms. Reply latencies of the GETs are recorded.
#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QTimer;

namespace obc {
class CommandBackend;
}

namespace obc::native {

class BenchTraffic : public QObject
{
    Q_OBJECT
public:
    enum class Phase { Static, Playback, Editing, Storm };

    BenchTraffic(CommandBackend *backend, const QString &scene, QObject *parent = nullptr);

    // Reads the scene (containers, a PBR material, directors). Synchronous.
    bool prepare(QString *error = nullptr);
    // Starts / stops the playback of every top-level director (P2–P4).
    void playAll(bool on);
    // Runs the traffic of `phase` from a 5 ms GUI-thread timer until stop().
    void start(Phase phase);
    void stop();

    // GET reply latencies (ns) since the last call, edit-to-reply of SETs, command counts.
    QList<qint64> takeGetLatencies();
    int commandsSent() const { return m_sent; }
    // One of each command kind the traffic sends (for single-command timings).
    QStringList probeCommands() const;
    int errors() const { return m_errors; }

private:
    void tick();
    void get(const QString &command);
    void set(const QString &command);
    QString sendSync(const QString &command);

    CommandBackend *m_b;
    QString m_scene;
    QString m_slider;     // a top-level container (Position X drags)
    QString m_pbr;        // a container with a PBR material (colour preview, 101-GET poll)
    QString m_gizmo;      // the container of the gizmo drag
    QStringList m_directors, m_storm;
    QStringList m_pbrGets;
    Phase m_phase = Phase::Static;
    QElapsedTimer m_clock;
    qint64 m_last[8] = {};
    bool m_bracket = false, m_drag = false;
    qint64 m_bracketStart = 0, m_dragStart = 0;
    int m_stormStep = 0;
    int m_sent = 0, m_errors = 0;
    QList<qint64> m_latencies;
    QTimer *m_timer = nullptr;
};

} // namespace obc::native
