// Edits shown on the renderer while an action is built (specs/control/README.md CT§6,
// notes C2.1): a change of a value action in the Action editor is sent, debounced,
// to the Preview channel's renderers (Program when there is no Preview channel) with
// the action's own command forms (Update, or Execute for the types without one).
// Before an action's first change of the scene, the values it changes are read with
// GET and kept as `data.sceneDefaults`, so *Reset to scene values* can put them back.
//
//   value types: Transformation, Text, Image, Alpha, Omo (Update), Visibility On / Off /
//                On-Off (Execute; Toggle sends nothing), Camera (Execute), Template
//                (Update: the field SETs and their `error GET`s);
//   never sent: Scene Loader, Scene Out, Director, Command, Group, Cleanup Renderer.
//
// The scene must be on the layer: an action with a scene (a Template, or a container
// action with its Pick… scene) first asks `RENDERER*<L> GET_OBJECT_LOCATION_PATH`
// (PO-43) and sends nothing when another scene (or none) is there. Nothing is ever
// loaded. The sends are logged, never change a tile's state.
#pragma once

#include "ActionCommands.h"
#include "ControlExecutor.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

class QTimer;

namespace obc::control {

// True for the types whose editor changes are shown on the renderer.
bool isLiveType(ActionType t);
// The verb a live edit sends (Update, or Execute for Visibility and Camera).
Verb liveVerb(const Action &a);
// The commands of a live edit; empty (and `error`) when there is nothing to send
// (Visibility Toggle, a template without values, no container …).
QStringList liveCommands(const Action &a, QString *error = nullptr);
// What a live edit sends, as data: equal for two versions of an action when a live
// edit would send the same.
QJsonObject liveValues(const Action &a);
// The property the action changes: type, layer, container / ControlObject, scene.
// Defaults read for another target do not apply.
QString liveTarget(const Action &a);

// Scene defaults (`data.sceneDefaults`: `{target, <the type's value keys>}`).
// The GETs that read the values a value action changes (Text: `GEOM*OBJECT_TYPE GET`,
// the text GET follows); empty for a Template (its defaults come from Read fields).
QStringList sceneValueQuery(const Action &a);
// The number of values sceneValueQuery() reads.
int sceneValueCount(const Action &a);
// One reply of the query: stores the value into `defaults` (true) and / or gives the
// command that follows (Text).
bool sceneValueReply(const Action &a, const QString &command, const QString &reply, QJsonObject *defaults, QStringList *next);
// True when the action has defaults for its current target.
bool hasSceneDefaults(const Action &a);
// Sets the action's values back to its defaults; false when it has none.
bool applySceneDefaults(Action &a);
// A Template's defaults: the values *Read fields* found in the scene.
void setTemplateDefaults(Action &a, const QHash<QString, QString> &values);

class LivePreview : public QObject
{
    Q_OBJECT
public:
    explicit LivePreview(EnginePool *pool, QObject *parent = nullptr);

    void setEnabled(bool on);
    bool isEnabled() const { return m_enabled; }
    // The debounce (ms) between the last change and the send.
    void setDelay(int ms) { m_delayMs = qMax(0, ms); }
    int delay() const { return m_delayMs; }
    // The channel the edits go to: Preview, else Program ("" = none).
    QString channel() const;

    // The editor changed `before` into `after` (group children are matched by id).
    // A new target (container, layer, scene, type) only reads the scene's values; a
    // new value is sent (after reading the defaults when the action has none yet).
    void edited(const Action &before, const Action &after);
    // Sends the action's values now (debounced), e.g. after Reset.
    void send(const Action &a);
    // Edits waiting for their debounce (tests).
    int pendingCount() const { return int(m_pending.size()); }

signals:
    // Read before the first change (store as data.sceneDefaults of that action).
    void defaultsRead(const QString &actionId, const QJsonObject &defaults);
    // "" when the last edit reached the renderer; else a hint for the editor
    // ("Load the scene … to see edits", the renderer's error).
    void status(const QString &actionId, const QString &text);
    void logged(const obc::control::LogEntry &entry);
    // A live job ended (tests).
    void done(const QString &actionId, bool ok);

private:
    struct Pending
    {
        Action action;
        bool send = false;
        QTimer *timer = nullptr;
    };
    void schedule(const Action &a, bool send);
    void fire(const QString &id);
    void walk(const Action &before, const Action &after);

    QPointer<EnginePool> m_pool;
    bool m_enabled = true;
    int m_delayMs = 150;
    QHash<QString, Pending> m_pending;
};

} // namespace obc::control
