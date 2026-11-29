// Coordinates the Stage dock, the playback bar and the property editors' key
// buttons (ui/stage-editor.md §2.4, §6): the active director, the directors
// the playback bar acts on (Director popup, Lock Selection), seeking,
// previous / next key of the selected container, Create Keyframe (Set Key).
#pragma once

#include "model/AnimTime.h"

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QTimer>

namespace obc {
class EngineController;
namespace anim {
class StageSession;
class PlaybackController;
} // namespace anim
} // namespace obc

namespace obc::stage {

class StageController : public QObject
{
    Q_OBJECT
public:
    StageController(EngineController *engine, anim::StageSession *session, anim::PlaybackController *playback,
                    QObject *parent = nullptr);

    EngineController *engine() const { return m_engine; }
    anim::StageSession *session() const { return m_session; }
    anim::PlaybackController *playback() const { return m_playback; }

    // --- director selection (§6.1) ---
    QStringList selectedDirectors() const; // the active director when nothing was chosen
    void setSelectedDirectors(const QStringList &directors);
    void selectAllDirectors();
    bool allSelected() const { return m_all; }
    QString selectionLabel() const; // director name, "User Defined" or "All"
    bool lockSelection() const { return m_lock; }
    void setLockSelection(bool on);
    bool reverse() const { return m_reverse; }
    void setReverse(bool on)
    {
        if (on == m_reverse)
            return;
        m_reverse = on;
        emit reverseChanged(on);
    }
    // The user clicked a stage row / key of this director (§2.4).
    void userPickedDirector(const QString &director);
    void selectDirector(const QString &director); // a clicked director row: unless locked
    // The scene selection changed (scene tree / view).
    void containerSelectionChanged(const QList<int> &handles);

    // --- playback (A§6) ---
    bool canPlay() const; // the scene is shown in OBC's view (A§6.3)
    void play();
    void playActiveOnly();
    void stop();
    void stopActiveOnly();
    void continuePlay();
    void toStart();
    void toEnd();
    void seekActive(double stageTime, bool scrub = false);
    void seekSelected(double stageTime, bool scrub = false);
    void stepFields(int fields);
    void jump(int dir); // ± the jump amount
    void prevKey();
    void nextKey();
    double markerTime() const;

    // --- Create Keyframe (§6.3) ---
    void createKeyframe();
    int jumpFields() const { return m_jumpFields; }
    void setJumpFields(int n) { m_jumpFields = std::max(1, n); }
    bool advance() const { return m_advance; }
    void setAdvance(bool on) { m_advance = on; }

    anim::TimeUnit unit() const { return m_unit; }
    void setUnit(anim::TimeUnit u);

signals:
    void directorsChanged();
    void reverseChanged(bool on); // the Reverse toggle of the playback bar (§6)
    void unitChanged(anim::TimeUnit unit);
    void message(const QString &text);
    // A seek or a poll moved the time (property editors re-read, P§12.2 item 6).
    void timeMoved();

private:
    void applyPlaybackDirectors();
    void loadSelection();
    void storeSelection();
    QList<double> containerKeyTimes() const;

    QPointer<EngineController> m_engine;
    anim::StageSession *m_session;
    anim::PlaybackController *m_playback;
    QStringList m_selected;
    QString m_selectionScene; // the scene whose stored selection was read
    bool m_all = false;
    bool m_lock = false;
    bool m_reverse = false;
    bool m_userPicked = false;
    int m_jumpFields = 50;
    bool m_advance = false;
    anim::TimeUnit m_unit = anim::TimeUnit::Fields;
    QSet<int> m_armed; // containers whose Set Key snapshot exists (A§8)
    QList<int> m_containers;
};

} // namespace obc::stage
