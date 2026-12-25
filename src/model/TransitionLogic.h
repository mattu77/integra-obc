// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// The editor's Transition Logic tool (specs/plugins/transition-logic.md TL§4, §6.3): the model of
// the Transition Logic dock, without widgets.
//
// A master scene holds layers: a container with the Toggle function plus a top-level director of
// the same name (the layer director) whose stop points are the layer's states, `O` the out state
// (TL§1.2, §1.3). Object scenes in the master's folder carry a ControlObject with Transition Logic
// on and name a layer, a state and the master (TL§3.1).
//
// Everything goes through the command language that Viz Engine understands (no OBC-only command):
// layers and states are built as TL§4 describes the editor's own tool doing it, a take is the
// client sequence of TL§3.2 (object SET, then GOTO_TRIO or SHOW + switch), a jump is SHOW. The
// layer's current state is the client's (the engine does not keep it, TL§1.4).
#pragma once

#include "SceneTree.h"
#include "StageData.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <memory>

namespace obc {

class CommandBackend;
class SceneSession;
struct EngineReply;

namespace anim {
class StageSession;
}

namespace tl {

// A stop, tag or pause of a layer director, in time order.
struct TlEvent {
    QString handle; // "#123"
    QString name;
    QString type;   // STOP, TAG, PAUSE, LOCAL_STOP
    double time = 0;
    bool isStop() const { return type == QLatin1String("STOP"); }
};

struct TlLayer {
    QString name;          // the container's name = the layer director's name
    int container = 0;     // the Toggle container's handle
    QString prefix;        // the Toggle name prefix of its sides and directors (TL§1.2)
    QStringList ancestors; // names of the container's ancestors, root first
    int sideA = 0, sideB = 0;
    QString director;      // the layer director's handle; empty when the layer has none
    QList<TlEvent> events; // every event of the layer director, by time
    double time = 0;       // the layer director's time when read

    // The stops (the states), in time order; a name may repeat (`O A O`).
    QList<TlEvent> stops() const;
    // The state names, each once, in order of their first stop.
    QStringList stateNames() const;
    bool hasState(const QString &name) const { return stateNames().contains(name); }
};

// Classification of an object scene against the master (the colours of TL§4).
enum class SceneKind {
    Valid,      // white: ControlObject, Transition Logic on, a layer and a state of this master
    Unsuitable, // red: a Transition Logic object that does not fit this master
    Unrelated,  // dark grey: no ControlObject or Transition Logic off
    Legacy,     // orange: a layer with a comma (the old combination form)
    Unknown,    // not read (yet), or the read failed
};

struct TlScene {
    QString name;   // the scene's name in the master's folder
    QString path;   // "folder/name" (no leading slash)
    QString uuid;   // the scene's id, as the lister gave it
    bool read = false;
    bool hasControlObject = false;
    bool transitionLogic = false;
    QString layer, state, background;
    SceneKind kind = SceneKind::Unknown;
    QString reason; // why it is not valid (user text)
};

// --- pure helpers (unit-tested) ------------------------------------------------------------

// TL§1.2: the comma-joined names of the container's ancestors and itself, its last 19 characters.
QString togglePrefix(const QStringList &ancestors, const QString &name);
// The pairs of states that GOTO_TRIO can take: adjacent events that are both stops (TL§1.4), each
// pair once with its names in time order ("O","A"). Pairs with equal names are left out.
QList<QPair<QString, QString>> transitions(const QList<TlEvent> &events);
// Whether `from` → `to` is a transition of the layer (either direction of an adjacent pair).
bool canAnimate(const QList<TlEvent> &events, const QString &from, const QString &to);
// The state a layer director rests on: the name of a stop at `time`, else `O`.
QString stateAt(const QList<TlEvent> &events, double time);
// The name of a stop at `time`; empty when the director is not on a stop (between stops, on a tag).
QString stopAt(const QList<TlEvent> &events, double time);
// The default Toggle keys of one segment between two stops (TL§1.5): (button, time, direction).
struct SegmentKey {
    QString button;
    double time = 0;
    QString direction;
};
QList<SegmentKey> segmentKeys(double from, double to);
// TL§4 classification of an object scene's ControlObject values against the master.
void classify(TlScene &scene, const QString &masterName, const QList<TlLayer> &layers);
// A state or layer name as the stage accepts it (spaces become '_'; empty when invalid).
QString validName(const QString &name);
// Location of an object scene as Toggle's `object` takes it (TL§1.6 [V]): "SCENE*/folder/name".
QString objectLocation(const QString &path);

// --- the session --------------------------------------------------------------------------

class Session : public QObject
{
    Q_OBJECT
public:
    // A scene of the master's folder: its name and its id. The lister lists the scenes of a folder
    // ("folder/sub", no leading slash) of the asset server.
    struct SceneRef {
        QString name;
        QString uuid;
    };
    using SceneLister = std::function<void(const QString &folder, QObject *ctx,
                                           std::function<void(const QList<SceneRef> &scenes, const QString &error)>)>;
    using Done = std::function<void(bool ok, const QString &error)>;

    explicit Session(CommandBackend *link, QObject *parent = nullptr);
    ~Session() override;

    void setScene(const QString &scene); // "#3161"; empty: no scene
    QString scene() const { return m_scene; }
    void setSceneLister(SceneLister lister) { m_lister = std::move(lister); }

    // Reads the master: its path, its layers and their states. A read started while another one
    // runs replaces it; `done` of both runs when the last one ends.
    void refresh(std::function<void()> done = {});

    // --- following the editor (§6.5b) ---------------------------------------------------------
    // Reads again (debounced) when the scene tree or the stage was read again after an edit,
    // an undo or a change by another client, and follows the layer directors' times that the
    // stage shows (scrub, play). Either may be null.
    void followEditor(SceneSession *tree, anim::StageSession *stage);
    // Following reads only while on (the dock is shown); turning it on does not read.
    void setFollowing(bool on);
    bool isFollowing() const { return m_following; }
    // A read after the debounce interval (when following).
    void scheduleRead();
    void setReadDelay(int ms) { m_readTimer.setInterval(ms); }
    // A layer director's time (the stage's scrub or play): the layer's current state becomes the
    // stop it rests on; between stops it stays.
    void followTime(const QString &director, double time);
    bool isRefreshing() const { return m_reading; }
    const QList<TlLayer> &layers() const { return m_layers; }
    const TlLayer *layer(const QString &name) const;
    QString masterPath() const { return m_masterPath; } // "folder/name"; empty while unsaved
    QString masterName() const;
    QString folder() const;

    // The object scenes of the master's folder, read and classified (TL§4).
    void refreshScenes(std::function<void()> done = {});
    const QList<TlScene> &scenes() const { return m_scenes; }
    const TlScene *sceneByName(const QString &name) const;
    // Reads one scene again ("Check scene").
    void checkScene(const QString &name, std::function<void(const TlScene &)> done);

    // --- editing (each one undo step) ---------------------------------------------------------
    // A layer: a container at the end of the tree named `name`, a director of the same name with
    // an `O` stop at 0, Toggle and its three button channels in that director (TL§4).
    void addLayer(const QString &name, Done done = {});
    // The Toggle container with its sides, the layer director and Toggle's four directors.
    void deleteLayer(const QString &name, Done done = {});
    // The container and the layer director get the new name; Toggle's sides and directors the new
    // prefix, so the layer keeps working.
    void renameLayer(const QString &name, const QString &newName, Done done = {});
    // A stop `state` one second after the layer director's last event, and the default Toggle keys
    // of the new segment (TL§1.5).
    void addState(const QString &layer, const QString &state, Done done = {});
    // Every stop of that name on the layer director.
    void renameState(const QString &layer, const QString &state, const QString &newName, Done done = {});
    // Turns the stops of that name into tags and renames them `deleted_<name>` (TL§4: a deleted
    // state becomes a tag; not re-timed). The last `O` cannot be deleted.
    void deleteState(const QString &layer, const QString &state, Done done = {});
    // A new scene `name` in the master's folder: a root container `object` with a ControlObject,
    // Transition Logic on, this layer and state, the master as background (TL§4, §3.1).
    void createObjectScene(const QString &layer, const QString &state, const QString &name, Done done = {});

    // --- playing ----------------------------------------------------------------------------
    QString currentState(const QString &layer) const;
    // Animates the layer to `state` (TL§3.2): GOTO_TRIO from the current state, or SHOW + switch when
    // it is the current state; to `O` the layer's object is emptied first (take out).
    void animate(const QString &layer, const QString &state, Done done = {});
    // Jumps the layer director to the state's stop (SHOW); no key fires.
    void jump(const QString &layer, const QString &state, Done done = {});
    // Loads an object scene into its layer and animates to its state (TL§3.2).
    void take(const QString &sceneName, Done done = {});

signals:
    void changed();         // layers / states read again
    void scenesChanged();   // the scene list read again
    void edited();          // our own edit changed the master's tree and stage
    void played();          // a take / animate / jump was sent
    void currentChanged(const QString &layer); // the layer's current state followed its director
    void objectSceneCreated(const QString &name, const QString &uuid);
    void errorMessage(const QString &text);
    void statusMessage(const QString &text);

private:
    void ask(const QString &command, std::function<void(const EngineReply &)> fn);
    void finishEdit(const QString &what, bool ok, const QString &error, const Done &done);
    void readScene(const QString &name, std::function<void(const TlScene &)> done);
    QString directorLocation(const QString &layer) const; // "#S*STAGE*DIRECTOR*$<layer>"
    QString toggleLocation(const TlLayer &l) const;        // "#c*FUNCTION*Toggle"

    QPointer<CommandBackend> m_link;
    QString m_scene;
    SceneLister m_lister;
    int m_gen = 0;
    int m_scenesGen = 0;
    bool m_reading = false;
    QString m_masterPath;
    QList<SceneTreeRow> m_rows;
    QList<TlLayer> m_layers;
    QList<TlScene> m_scenes;
    // The current state follows a director time on a stop. Right after our own GOTO_TRIO the
    // director still stands on the stop it leaves: that stop is not taken until another time was
    // seen.
    bool applyTime(TlLayer &l, double time);
    void finishWaiting();

    QHash<QString, QString> m_current; // layer -> the state the client took it to
    QHash<QString, QString> m_leaving; // layer -> the state our own GOTO_TRIO left
    QList<std::function<void()>> m_waiting; // `done` of the reads in flight
    QTimer m_readTimer;
    bool m_following = false;
};

} // namespace tl
} // namespace obc
