// Playback of the selected directors (specs/protocol/animation-commands.md §6,
// ui/stage-editor.md §6). Director-level commands only (OBC never depends on
// the engine's selected-director set, §3.4):
//   play      `#d START [REVERSE]` / `START_NOSTOP`
//   stop      `#d STOP`
//   continue  `#d CONTINUE [REVERSE]`
//   seek      `#d SHOW <t>` (scrubs coalesced to one batch per 33 ms, latest wins, with ids)
// The engine broadcasts nothing while playing (§6.4), so the controller polls:
//   - while any director runs: every 50 ms one pipelined batch of
//     `#d*STATUS GET`, skipping a tick while the previous batch is
//     outstanding; it stops when every director reports STOP;
//   - when idle and `idlePolling` is on (Stage dock or playback bar visible):
//     every 500 ms, to notice playback started by another client.
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>

namespace obc {
class CommandBackend;
}

namespace obc::anim {

class PlaybackController : public QObject
{
    Q_OBJECT
public:
    enum class State { Idle, Playing };
    Q_ENUM(State)

    explicit PlaybackController(CommandBackend *link, QObject *parent = nullptr);

    // The directors the bar acts on (top-level selection); empty = none.
    void setDirectors(const QStringList &directors);
    QStringList directors() const { return m_directors; }

    void play(bool reverse = false, bool ignoreStops = false);
    void stop();
    void continuePlay(bool reverse = false);
    // Seek every selected director (or `only`) to a stage time. `scrub`
    // coalesces to at most one batch per 33 ms.
    void seek(double stageTime, bool scrub = false, const QStringList &only = {});
    void seekDirector(const QString &director, double stageTime) { seek(stageTime, false, {director}); }
    void setIdlePolling(bool on);
    void reset(); // scene switch

    State state() const { return m_state; }
    bool isPlaying() const { return m_state == State::Playing; }
    bool pollOutstanding() const { return m_outstanding > 0; }
    int skippedTicks() const { return m_skipped; }
    int pollBatches() const { return m_batches; }
    void setPollInterval(int ms) { m_fast.setInterval(ms); }

signals:
    // A director's status from a poll (stage time incl. offset).
    void status(const QString &director, bool running, double stageTime);
    // After a seek was sent (the caller re-reads editors, A§6.5).
    void seeked(const QString &director, double stageTime);
    void stateChanged(obc::anim::PlaybackController::State state);

private:
    void tick();
    void sendSeek();
    void setState(State s);

    QPointer<CommandBackend> m_link;
    QStringList m_directors;
    State m_state = State::Idle;
    QTimer m_fast; // 50 ms while playing
    QTimer m_idle; // 500 ms while visible
    QTimer m_scrub;
    int m_outstanding = 0;
    int m_skipped = 0;
    int m_batches = 0;
    int m_gen = 0;
    bool m_seekPending = false;
    double m_seekTime = 0;
    QStringList m_seekOnly;
    QElapsedTimer m_lastSeek;
};

} // namespace obc::anim
