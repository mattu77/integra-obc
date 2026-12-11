// Action execution of OBC Control (specs/control/README.md CT§2, §3): the engine
// pool (one EngineConnection per engine of the setup) and the executor that
// turns a verb on an action into command jobs on the engines of a channel,
// with delays, Action Group order, per-channel tile states and a log.
#pragma once

#include "ControlProject.h"
#include "EngineConnection.h"
#include "EngineSetup.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>

namespace obc::control {

class EnginePool : public QObject
{
    Q_OBJECT
public:
    explicit EnginePool(QObject *parent = nullptr);

    // Rebuilds the connections: one per engine; an engine whose definition did not
    // change keeps its connection (and its queue).
    void apply(const EngineSetup &setup);
    const EngineSetup &setup() const { return m_setup; }
    EngineConnection *connection(const QString &engineId) const { return m_connections.value(engineId); }
    QList<EngineConnection *> connections() const;

    // For tests: shorter reconnect / reply timeouts for every connection.
    void setTimings(int reconnectMs, int replyTimeoutMs);

signals:
    void engineStateChanged(const QString &engineId);
    void setupChanged();

private:
    EngineSetup m_setup;
    QHash<QString, EngineConnection *> m_connections;
    int m_reconnectMs = 3000;
    int m_replyTimeoutMs = 30000;
};

// A tile's state on one channel (CT§3).
enum class StateKind { Idle, Sending, OnAir, Error };

struct ActionState
{
    StateKind kind = StateKind::Idle;
    QString error; // the engine's reply or the local reason (Error)
    int busy = 0;  // verbs in flight
};

struct LogEntry
{
    QDateTime time;
    QString action;
    QString engine;  // "" for a local message
    QString command;
    QString reply;
    bool error = false;
    QString source;  // who asked: "" = the window, "REST" = the REST API (shown in the renderer column)
};

class ControlExecutor : public QObject
{
    Q_OBJECT
public:
    using DoneFn = std::function<void(bool ok, const QString &error)>;

    explicit ControlExecutor(EnginePool *pool, QObject *parent = nullptr);

    // Runs `v` on `a` (a copy is taken): Preview runs Execute on the Preview channel;
    // the other verbs on the action's channel (default: Program). Execute and Preview
    // wait the action's delay first. `done` (optional) after every reply.
    // Returns false (and logs why) when nothing can be sent at all.
    bool trigger(const Action &a, Verb v, DoneFn done = {});
    // Clean Up All Channels (notes C2.1): Cleanup Renderer's commands on every channel
    // (no confirmation here; the window asks first). `done` once every channel answered;
    // false when there is no channel.
    bool cleanUpAllChannels(DoneFn done = {});

    // The state of the action on a channel ("" = Program).
    ActionState state(const QString &actionId, const QString &channel = {}) const;
    // Channels on which the action is not idle.
    QHash<QString, ActionState> states(const QString &actionId) const { return m_states.value(actionId); }
    // Forgets every state (a new project).
    void reset();
    // Notes C2.1: Enter in a tile field sends Update only while the template `id` is on
    // air: it, or its top-level group, owns a layer of its channel. False for anything
    // that is not a template.
    bool templateOnAir(const Project &p, const QString &id) const;

signals:
    void stateChanged(const QString &actionId);
    void logged(const obc::control::LogEntry &entry);
    void finished(const QString &actionId, obc::control::Verb verb, bool ok, const QString &error);

private:
    struct Run; // one top-level trigger
    void runAction(const std::shared_ptr<Run> &run, const Action &a, Verb v, const QString &channel, bool waitDelay, DoneFn done);
    void runGroup(const std::shared_ptr<Run> &run, const Action &g, Verb v, const QString &channel, DoneFn done);
    void runLeaf(const std::shared_ptr<Run> &run, const Action &a, Verb v, const QString &channel, DoneFn done);
    void log(const QString &action, const QString &engine, const QString &command, const QString &reply, bool error);
    void setLayerOwner(const QString &channel, const QString &layer, const QString &owner);
    bool ownsLayer(const QString &actionId, const QString &channel) const;
    void updateState(const QString &actionId, const QString &channel, std::function<void(ActionState &)> fn);
    QString programName() const;

    QPointer<EnginePool> m_pool;
    QHash<QString, QHash<QString, ActionState>> m_states;            // action → channel → state
    QHash<QString, QHash<QString, QString>> m_layerOwner;            // channel → layer → top-level action
};

} // namespace obc::control
