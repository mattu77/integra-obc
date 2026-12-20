// Stage editing session against the engine (specs/protocol/animation-commands.md):
//  - reads the whole stage with pipelined GETs (§2.7) into a StageModel and
//    keeps the AnimationIndex (§4.5) up to date;
//  - follows the refresh policy of §10.2 (own edits, OBJECT_CHANGED,
//    STAGE_EDITOR REBUILD, UNDO_REDO UPDATE, SELECT_CHANGED, 1 s polling);
//  - sends every edit inside one REMEMBER bracket on the locations of §9
//    (never a tree-operation bracket), one gesture = one undo step;
//  - never reads CURRENT_DIRECTOR / DEFAULT_DIRECTOR (they create a director,
//    §2.2), never calls CREATE_ANIMATION_CHANNEL for an animated property
//    (§4.2), addresses keys by handle (§5.2), sends plain-second times (§1.1)
//    and never sends POPUP_SELECT (§3.4).
// No widgets: unit-tested against FakeEngine.
#pragma once

#include "AnimTime.h"
#include "AnimationIndex.h"
#include "StageData.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <deque>
#include <functional>

namespace obc {
class CommandBackend;
struct EngineReply;
} // namespace obc

namespace obc::anim {

class StageSession : public QObject
{
    Q_OBJECT
public:
    using Done = std::function<void()>;

    explicit StageSession(CommandBackend *link, QObject *parent = nullptr);
    ~StageSession() override;

    void setScene(const QString &scene);
    QString scene() const { return m_scene; }
    void setRate(const FieldRate &r);
    const FieldRate &rate() const { return m_rate; }
    const StageModel &model() const { return m_model; }
    AnimationIndex *index() { return &m_index; }
    const AnimationIndex *index() const { return &m_index; }
    // Called after every REMEMBER_END (default: nothing; the app plugs the
    // scene session's @UNDOREDO*STACK GET in).
    void setStackRefresher(std::function<void()> fn) { m_stackRefresher = std::move(fn); }
    // Polls are skipped while this returns true (a gesture in the Stage).
    void setGestureCheck(std::function<bool()> fn) { m_gestureCheck = std::move(fn); }

    // --- reading -----------------------------------------------------------
    void refresh();
    void scheduleRefresh(); // debounced, 100 ms
    bool isRefreshing() const { return m_reading; }
    bool hasData() const { return m_hasData; }
    // 1 s structure poll while the Stage dock is visible (A§10.2 item 4).
    void setPolling(bool on);
    bool polling() const { return m_poll.isActive(); }
    void handleEngineCommand(const QString &text);
    // Our own UNDO / REDO reply (A§9: re-read when it names a stage object).
    void notifyUndoRedo(const QString &payload);
    // HANDLE*DATA of every key of a channel (for the spline editor).
    void loadHandles(const QString &channel);
    bool hasHandle(const QString &key, const QString &object) const { return m_handles.contains(key + u'|' + object); }
    BezierHandle handle(const QString &key, const QString &object) const { return m_handles.value(key + u'|' + object); }
    // Local optimistic update while a handle drag is in progress.
    void setHandleLocal(const QString &key, const QString &object, const BezierHandle &h)
    {
        m_handles.insert(key + u'|' + object, h);
        emit handleEdited();
    }

    // --- active director and time -------------------------------------------
    QString activeDirector() const { return m_index.activeDirector(); }
    void setActiveDirector(const QString &director);
    double directorTime(const QString &d) const { return m_index.directorTime(d); }
    double activeTime() const { return directorTime(activeDirector()); }
    // Cache update from playback polls and seeks (no engine traffic).
    void setDirectorTime(const QString &d, double stageTime);
    // Local (key) time of a director's stage time (A§1.3).
    double localTime(const QString &director, double stageTime, const QString &actor = {}) const;

    // --- names (A§3.5) ---------------------------------------------------------
    // Spaces become '_'; / $ * # " { } \ and digits-only names are rejected
    // (returns empty).
    static QString sanitizeName(const QString &name);
    QString uniqueDirectorName(const QString &base) const;

    // --- edits ------------------------------------------------------------------
    void addDirector(const QString &name, const QString &parent = {},
                     std::function<void(const QString &handle)> done = {});
    void renameDirector(const QString &director, const QString &name);
    void deleteDirector(const QString &director);
    void copyDirector(const QString &director);
    // where: UNDER, AFTER, BEFORE (A§3.2: copy + delete in one bracket).
    void moveDirector(const QString &src, const QString &dest, const QString &where);
    void setDirectorOffset(const QString &director, double offset);
    void setActorOffset(const QString &actor, double offset);

    // Per-field keys (A§11.2 / §11.3), one bracket for all fields.
    void setFieldKeys(const QList<AnimField> &fields, std::function<void(bool ok)> done = {});
    void deleteFieldKeys(const QList<AnimField> &fields);
    void deleteFieldAnimation(const QList<AnimField> &fields);
    // Actor menu (ui §2.5): a channel with two keys holding the current value,
    // `#ch ADD 0` and `#ch ADD 1`, i.e. at the director's local times 0 s and
    // 1 s (not at the current time: that is Set Key, A§11.2; G9).
    void createChannel(const AnimField &field, const QString &director);

    // Keys of the Stage (by handle).
    void addKeysAtMarker(const QStringList &channels);
    void addKeyValue(const QString &channel, double localTime, const QString &valueArgs);
    void deleteKeys(const QStringList &keys);
    double earliestKeyTime(const QStringList &keys) const; // infinity without a key
    // Keys, events and director offsets moved together in one bracket. A director that moves
    // carries its keys, events and sub-directors, so these are left out. Nothing goes before 0.
    void moveItems(const QStringList &keys, const QStringList &events, const QStringList &directors, double delta);
    double earliestItemTime(const QStringList &keys, const QStringList &events, const QStringList &directors) const;
    void moveKeys(const QStringList &keys, double delta, Done done = {});
    void copyKeysBy(const QStringList &keys, double delta); // C + drag
    // Ctrl+R: the selected keys mirrored in time within their span (stage time), each
    // keeping its value; a key whose new time holds an unselected key stays (A§5.4).
    void reverseKeys(const QStringList &keys);
    void setInterpolation(const QStringList &keys, const QString &preset);
    void deleteChannels(const QStringList &channels);
    void addActionChannel(const QString &director);
    void renameActionChannel(const QString &channel, const QString &name);
    void deleteActor(const QString &director, const QString &actor);
    void deleteContainerAnimation(const QString &container);

    // Clipboard (A§5.8): copied in the client.
    void copyKeys(const QStringList &keys);
    bool hasClipboard() const { return !m_clip.isEmpty(); }
    void pasteKeys(const QStringList &targetChannels, double markerStageTime);

    // Events (A§7).
    void addEvent(const QString &director, double stageTime, const QString &type);
    void deleteEvents(const QStringList &events);

    // The playback bar's Create Keyframe (A§8): CURRENT_DIRECTOR SET, then
    // SET_KEY inside a #S*STAGE bracket.
    void stageSetKey(int advanceFields);
    // The director a new key goes to: the active one, else the first; empty on an empty stage.
    QString keyDirector();

    // A bracket around arbitrary commands (all sent with -1).
    void runBracket(const QStringList &locations, const QString &label, const QStringList &commands);

    bool busy() const { return m_opRunning || !m_ops.empty(); }

    // Pure helpers (unit-tested).
    // Value SETs that write a property reply (`payload`) into a key of class
    // `keyClass` (A§5.5); empty when the class needs the delete + add fallback.
    static QStringList valueSetCommands(const QString &key, const QString &keyClass, const QString &payload,
                                        bool pluginColor);
    // ADD_VALUE arguments of a key's value (A§5.8); empty when not possible.
    static QString addValueArgs(const KeyData &k);

signals:
    void refreshed();
    void timeChanged(const QString &director, double stageTime);
    void activeDirectorChanged(const QString &director);
    void handlesLoaded(const QString &channel);
    void handleEdited(); // a drag in the spline editor changed a handle
    void bracketClosed(const QString &label);
    void statusMessage(const QString &text);
    void errorMessage(const QString &text);

private:
    struct MovedItems {
        QStringList keys, events, directors;
        double earliest = 0;
    };
    MovedItems movedItems(const QStringList &keys, const QStringList &events, const QStringList &directors) const;
    struct ClipKey {
        QString channel;
        QString channelClass;
        KeyData data;
        QHash<QString, BezierHandle> handles; // object -> data
    };
    void enqueue(std::function<void(Done)> op);
    void runNext();
    void bracketOp(const QStringList &locations, const QString &label, std::function<void(Done)> body);
    void addKeyCopy(const QString &channel, double time, const KeyData &data,
                    const std::shared_ptr<QHash<QString, BezierHandle>> &handles, Done done);
    void readHandles(const QString &key, const QString &keyClass, const QString &channelClass,
                     const std::shared_ptr<QHash<QString, BezierHandle>> &out);
    void readKeys(int gen, const QString &channel, int start, int batch);
    void readCountedKeys(int gen, const QString &channel, int count, const QString &lastKey, int probe);
    void readDone(int gen);
    void finishRead(int gen);
    void poll();
    void refreshTimes();
    void sendHandles(const QString &key, const QString &keyClass, const BezierHandle &h, const QString &object);
    void ensureActive();

    QPointer<CommandBackend> m_link;
    QString m_scene;
    FieldRate m_rate;
    StageModel m_model;
    AnimationIndex m_index;
    std::function<void()> m_stackRefresher;
    std::function<bool()> m_gestureCheck;

    // reading
    int m_readGen = 0;
    int m_pending = 0;
    bool m_reading = false;
    bool m_again = false;
    bool m_hasData = false;
    QString m_allPayload;
    QHash<QString, QString> m_dataPayload; // director -> DATA payload
    QHash<QString, QList<KeyData>> m_incomingKeys;
    QHash<QString, QList<Event>> m_incomingEvents;
    QList<BulkEntry> m_bulk;
    QString m_signature;
    QTimer m_debounce;
    QTimer m_timesDebounce;
    QTimer m_poll;
    bool m_pollOutstanding = false;
    bool m_stale = false;
    QHash<QString, BezierHandle> m_handles; // "#k|SPEED_HANDLE" -> data

    // ops
    std::deque<std::function<void(Done)>> m_ops;
    bool m_opRunning = false;
    int m_opGen = 0;

    QList<ClipKey> m_clip;
};

} // namespace obc::anim
